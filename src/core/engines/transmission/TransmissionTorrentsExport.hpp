#pragma once

// TransmissionTorrentsExport — writes a Transmission's torrents to a TorrentsBackup file
// (docs/57 §2, §4; docs/DECISIONS.md C40 X1, X3; #88), in TorrentsExport's shape: the same
// start, cancel, progress and Outcome, so whoever drives an export needs to know the engine
// only to make one.
//
// It reads the session (version, default folders, the speed unit), then every torrent's hash,
// labels and place in the queue, writes the manifest, and goes through the torrents 20 at a
// time (`kBatch`): one torrent_get per batch for what a record holds, then each .torrent, the
// batch written as soon as it is in. A torrent removed while the export runs is left out and
// counted.
//
// The .torrent (C40 X3). Transmission's API never hands over the bytes, only `torrent_file`:
// a path on the daemon's disk (`<config_dir>/torrents/<hash>.torrent`). It is read where the
// daemon says it is, or, with setTorrentsFolder(), under that folder by its file name (the
// daemon's folder as this machine sees it: a container's volume, a share). A file that can't
// be read, or whose info hash isn't the torrent's, makes that torrent go in as its magnet link
// (`magnet_link`) with its whole record but its renames, which only the .torrent's own names
// can tell. A magnet that never got its metadata is always a link. reach() answers beforehand
// whether the files can be read from here.
//
// A record keeps qBittorrent's fields (TorrentsBackup's header): `category` empty and `tags`
// the labels in the daemon's order; the queue position counted among the unfinished torrents
// from 1, as qBittorrent's; file priorities in qBittorrent's values (not wanted 0, normal 1,
// high 6) and 2 for low, which qBittorrent has not: its importer reads a 2 as normal.
//
// The file is written to a temporary name beside the target and only takes its place when
// every torrent is in; it is private (0600) from the start (DECISIONS C9).
//
// Names back (DECISIONS C66). With "Add .part to unfinished files" on (Transmission's
// default), every check names a torrent's unfinished files NAME.part, which qBittorrent and
// Deluge don't look for. partialFiles() counts beforehand the torrents that would leave so
// (PB1). With setNameBack(), the run first asks a check of those (Transmission names their
// files back when the setting is off at the check), with the setting held off as C64 PN2 holds
// it for an import: off before the first check and said in the import's journal, on again
// once none of them checks, only if it is still off. The file is written after, so its records
// read the percents those checks found. omaseed renames nothing itself (PB3).

#include "core/Reply.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/qbt/TorrentsExport.hpp"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>

namespace omaseed::core {

class TransmissionEngine;
class TransmissionRpc;

class TransmissionTorrentsExport : public QObject
{
    Q_OBJECT

public:
    static constexpr int kBatch = TorrentsExport::kBatch;
    /// How many torrents' .torrent files reach() tries.
    static constexpr int kReachSample = 20;

    /// The qBittorrent export's, so one handler takes either engine's `finished`. `magnets`
    /// counts every torrent that went in as a link: without metadata, or without a .torrent
    /// this machine could read.
    using Outcome = TorrentsExport::Outcome;

    /// Whether the daemon's .torrent files can be read from this machine (C40 X3).
    struct Reach
    {
        bool readable = false;
        /// Where the daemon keeps them, in its own words: the folder of a `torrent_file`, or
        /// `<config_dir>/torrents` when it has no torrent to ask about.
        QString daemonFolder;
        int tried = 0;   ///< .torrent files looked for (up to kReachSample)
        int missing = 0; ///< of which not there, unreadable, or another torrent's
    };

    /// The folder on this machine for a server path, "" where it can't see it (App's
    /// FreeSpaceProbe::localPathFor), as TorrentsImportPlan::Options has it.
    using LocalPathFor = std::function<QString(const QString &)>;

    /// DECISIONS C66 PB1: the torrents that would leave with files named NAME.part.
    struct PartialFiles
    {
        /// The daemon's "Add .part to unfinished files" as it is now. The switch is offered
        /// either way (files keep a .part name from an earlier check until the next one).
        bool renamePartialFiles = false;
        /// Every torrent with its metadata short of 100 % (`percent_done`), lower case.
        QStringList shortHashes;
        /// Of those whose folder this machine sees, the ones with at least one NAME.part
        /// under their download folder or the incomplete folder (when it is on).
        QStringList partHashes;
        /// Short torrents without a .part found whose own download folder this machine
        /// doesn't see (the incomplete folder alone isn't enough: one added before it was on
        /// keeps its files in its own folder).
        int unseen = 0;
        /// A `localPathFor` was given and every short torrent's folder was seen here: the
        /// count is of torrents with a .part file, not of short ones.
        bool disksSeen = false;
        /// The N, the torrents a name-back run checks: `partHashes` and the unseen short
        /// ones; `shortHashes` itself when no `localPathFor` was given.
        QStringList hashes;

        int count() const { return int(hashes.size()); }
    };

    /// Talks to `engine`'s wire; null for none.
    explicit TransmissionTorrentsExport(TransmissionEngine *engine, QObject *parent = nullptr);
    ~TransmissionTorrentsExport() override;

    /// The daemon's `torrents` folder as this machine sees it; empty (the default) reads each
    /// `torrent_file` path as the daemon gives it. Set before start().
    void setTorrentsFolder(const QString &folder);
    QString torrentsFolder() const { return m_torrentsFolder; }

    /// DECISIONS C66 PB2: name unfinished files back before writing the file (the pane's
    /// "name unfinished files back" switch). Off by default. Set before start(), as are the
    /// three below. With start()'s `only`, just those of them are checked.
    void setNameBack(bool on);
    bool nameBack() const { return m_nameBack; }
    /// The import journal of this server (TorrentsImportPlan::Journal::pathFor): where the
    /// setting held off is said (`partialNamesOff`), the rest of it kept as it is.
    void setJournalPath(const QString &path);
    /// Where this machine sees the daemon's folders, for counting .part files (PB1) and telling
    /// which unfinished torrents are in the incomplete folder.
    void setLocalPathFor(LocalPathFor localPathFor);
    /// How often the checks are polled; 2000 ms by default.
    void setPollMs(int ms);

    /// Writes the daemon's torrents to `path`; with `only` (hashes, any case), just those, as
    /// the removed folder keeps one (DECISIONS C50 GT6). A hash the daemon lacks is left out.
    void start(const QString &path,
               const QString &serverName,
               const QString &serverUrl,
               const QString &appVersion,
               const QStringList &only = {});
    void cancel();
    bool isBusy() const { return m_busy; }

    /// Asks `engine`'s daemon where its .torrent files are and tries up to kReachSample of
    /// them from here: under `torrentsFolder` when given, else where the daemon says.
    /// `readable` when every one tried is the torrent's own .torrent; with no torrent that has
    /// its metadata, when the folder itself can be read. `parent` owns the reply until it
    /// settles (the engine when null).
    static Reply<Reach> *reach(TransmissionEngine *engine,
                               const QString &torrentsFolder = {},
                               QObject *parent = nullptr);

    /// DECISIONS C66 PB1: reads the session (`rename_partial_files`, the incomplete folder)
    /// and every torrent, and says which would leave with .part names. Disk reads are one
    /// QFileInfo::exists per file, stopping at a torrent's first .part. `parent` owns the reply
    /// until it settles (the engine when null).
    static Reply<PartialFiles> *partialFiles(TransmissionEngine *engine,
                                             const LocalPathFor &localPathFor = {},
                                             QObject *parent = nullptr);
    /// partialFiles()'s answer from a session_get (with `rename_partial_files`,
    /// `incomplete_dir`, `incomplete_dir_enabled`) and torrent_get rows (partialFields()).
    static PartialFiles partialFilesFrom(const QJsonObject &session,
                                         const QList<QJsonObject> &torrents,
                                         const LocalPathFor &localPathFor);
    /// The torrent_get fields partialFilesFrom() reads.
    static QStringList partialFields();

    /// Where this machine reads the .torrent the daemon calls `torrentFile`: the path itself,
    /// or its file name under `torrentsFolder` when one is given. Empty for an empty path.
    static QString localTorrentPath(const QString &torrentFile, const QString &torrentsFolder);
    /// The .torrent at `path` when it can be read and is `hash`'s (its v1 info hash, which is
    /// what Transmission keys a torrent by); empty otherwise.
    /// `damaged`: there and read, but not `hash`'s.
    static QByteArray
    readTorrent(const QString &path, const QString &hash, bool *damaged = nullptr);
    /// The torrent_get fields a record is made of.
    static QStringList recordFields();
    /// One torrent's record from its torrent_get object (recordFields()). `speedBytes` is the
    /// session's `units.speed_bytes`; `queuePosition` its place among the unfinished torrents
    /// from 1, 0 for none; `torrent` its .torrent, empty to make it a link.
    static TorrentRecord recordFrom(const QJsonObject &json,
                                    qint64 speedBytes,
                                    int queuePosition,
                                    const QByteArray &torrent);

Q_SIGNALS:
    /// `done` of `total` torrents are in the file.
    void progress(int done, int total);
    /// DECISIONS C66 PB2: before the file is written, `done` of the `total` torrents asked to
    /// check have ended their check. Emitted with 0 once the checks are asked, and with `total`
    /// when the last ends; progress() follows only once the file is being written.
    void checking(int done, int total);
    void finished(const omaseed::core::TorrentsExport::Outcome &outcome);

private:
    using PartialNames = TorrentsImportPlan::PartialNames;

    static Reply<PartialFiles> *
    askPartialFiles(TransmissionRpc *rpc, const LocalPathFor &localPathFor, QObject *parent);
    /// C66 PB2: the count, the setting off (or found off), the checks asked.
    void prepareNames();
    void verify();
    void poll();
    /// The checks are over: the setting put back, then the file.
    void afterChecks();
    void holdInJournal();
    void releaseJournal();
    void readSession();
    void readList();
    void open();
    void nextBatch();
    /// An unfinished torrent whose files are in the daemon's incomplete folder.
    bool inIncompleteFolder(const QJsonObject &row, const TorrentRecord &record) const;
    void writeBatch(const QList<QJsonObject> &rows);
    void fail(const QString &error);
    /// The end: with the setting held off, put back first when none of the checks runs.
    void finish(Outcome outcome);
    /// The held setting back on, if it can be; the run then ends with `m_closingWith`.
    void putHoldBack();
    void finishNow(Outcome outcome);

    QPointer<TransmissionRpc> m_rpc;
    QString m_torrentsFolder;
    bool m_nameBack = false;
    QString m_journalPath;
    LocalPathFor m_localPathFor;
    int m_pollMs = 2000;
    QStringList m_checkHashes;    ///< C66: the torrents asked to check
    QStringList m_checkLeft;      ///< of which still checking, or not yet seen to
    QSet<QString> m_seenChecking; ///< seen in a check
    int m_quietPolls = 0;         ///< polls in a row with none of them checking
    QTimer m_pollTimer;
    bool m_holding = false;    ///< the journal holds the setting off for this run
    bool m_holdAll = false;    ///< an earlier import's hold: waits for every torrent on the daemon
    bool m_turningOff = false; ///< the hold's session_set isn't answered yet
    bool m_closing = false;    ///< putting the setting back at the end
    Outcome m_closingWith;
    TorrentsManifest m_manifest;
    qint64 m_speedBytes = 1000;
    QStringList m_hashes;        ///< every torrent, in the daemon's order
    QHash<QString, int> m_queue; ///< hash → place among the unfinished, from 1
    QSet<QString> m_only;        ///< lower case; empty: every torrent
    std::unique_ptr<QSaveFile> m_file;
    std::unique_ptr<TarWriter> m_writer;
    QString m_path;
    int m_next = 0;
    int m_generation = 0;
    Outcome m_outcome;
    bool m_busy = false;
};

} // namespace omaseed::core
