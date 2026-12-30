#pragma once

// AddAgainJob — what frees a hybrid's or a v2-only torrent's leftover files (C29: added
// again, a v2-only torrent reads 100 % of what it wants), and clears libtorrent's
// torrent_inconsistent_hashes on a hybrid already in it (board 28; docs/44 §2 F2, DECISIONS
// C17 D3, #118): remove the torrent keeping its files, delete the leftovers, add the same
// .torrent (torrents/export) stopped with its save path, layout, category, tags, limits, file
// names and priorities, then start it if it ran. Its ratio, seeding time and added date
// are lost; the sheet says so before it runs.
//
// The start is App's CheckedStart's (`startOnceRead`; DECISIONS C88 RU, C93 CN6): qBittorrent looks
// for a new torrent's files once, as it is added, under the .torrent's names. Renamed files read
// 0 % until a recheck, and one started before it downloads them again
// (research/410-names-already-there, sent.py).
//
// Its files stay where they are, under the names they have now. Names that chase each other (01 to
// 02, 02 to 03) go back only from names none of its files has (TorrentsImportPlan::startApart);
// where that can't be seen to, nothing is removed. A name refused leaves it stopped (#410).
//
// Nothing goes before it can come back (DECISIONS C69, #389): the export is checked, and the
// torrent kept in the removed folder (RemovedKeep) until it is back. Whatever stops the job in
// between (a refusal, a server that stops answering, omaseed quitting, a crash) leaves it there
// to add back. The job is one server's: on a switch to another it stops, and sends it nothing.
//
// A qBittorrent surface (docs/36 §4.4): the record it keeps is C9's TorrentRecord, read from
// torrents/info, files, trackers and export, so it takes the engine and talks to its
// transport. App offers it when EngineFeatures::addAgain says the server can.
//
// Each step is logged ("free space: …"), the way omaseed logs what it does to a server.

#include "core/TorrentsBackup.hpp"

#include "core/engines/qbt/QbtClient.hpp"

#include <QFile>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <memory>
#include <optional>

namespace omaseed::core {

class QbtEngine;

class AddAgainJob : public QObject
{
    Q_OBJECT

public:
    struct Input
    {
        QString hash;
        /// Who the server is, for the kept file: its name, URL and engine (RemovedKeep).
        TorrentsManifest server;
        /// Local paths by file id, deleted once the torrent is gone and before it comes back: a
        /// hybrid's or a v2-only torrent's skipped files that hold downloaded pieces (C29).
        /// One wanted again by then stays (C30 F16). Empty for an errored hybrid (board 28).
        QMap<int, QString> leftovers;
        std::function<bool(const QString &)> remove = [](const QString &path) {
            return QFile::remove(path);
        };
        /// A server path as this machine sees it, "" when it doesn't (#410).
        std::function<QString(const QString &)> localPathFor;
        /// Whether it ran before all this (SyncEngine::askRan, C88 RU 1), asked before it goes: an
        /// error or a check hides a person's stop from the server. Nothing when that isn't known.
        std::optional<bool> ran = true;
        /// The server listed it as stopped by then, by omaseed's own stop if it ran (a Pause). One
        /// it lists so only as it is removed was stopped since, by a person.
        bool stopped = false;
        /// Rechecks the torrent and starts it once its files are read, if it ran. Without one, or
        /// for one a person had stopped, it is left stopped.
        std::function<void(const QString &hash)> startOnceRead;
        int pollMs = 500;
        int waitMs = 30000;
    };
    struct Outcome
    {
        bool ok = false;
        QString error;
        QString hash; ///< the torrent as it came back
        int deleted = 0;
        QStringList warnings; ///< steps after the add that the server refused
        /// It didn't come back: its RemovedKeep id, to add it back from. "" otherwise.
        QString keptId;
    };

    explicit AddAgainJob(QbtEngine *engine, QObject *parent = nullptr);

    /// The add's options for `record`: stopped, at its save path and incomplete folder, in its
    /// layout, category and tags, with its speed limits and download options.
    static QbtClient::AddOptions addOptions(const TorrentRecord &record);
    /// File ids by priority, for the non-normal priorities of `record` (one filePrio each).
    static QMap<int, QList<int>> priorityGroups(const TorrentRecord &record);

    void start(const Input &input);
    bool isBusy() const { return m_busy; }

Q_SIGNALS:
    /// "reading", "removing", "deleting", "adding", "restoring", "starting".
    void step(const QString &what);
    void finished(const omaseed::core::AddAgainJob::Outcome &outcome);

private:
    void readRecord();
    /// The record's names can be put back with no file moved; made ready for its add (#410).
    bool namesCanGoBack();
    /// Goes on once the server lists the files under their names: a rename that fails on disk is
    /// answered OK all the same, and the torrent then stays stopped (#410).
    void awaitNames(int waited, const std::function<void()> &go);
    void keepAndRemove();
    void waitGone(int waited);
    void add();
    void waitAdded(int waited);
    void restore();
    void finish(const QString &error = QString());
    /// The client points at another server now: finishes, and true.
    bool switched();
    /// The torrent is still on the server: no way back is needed.
    void forgetKept();

    QPointer<QbtClient> m_client;
    Input m_input;
    Outcome m_outcome;
    TorrentRecord m_record;
    QByteArray m_torrent;
    QString m_apiVersion;
    QUrl m_url;     ///< the server it began on
    QString m_kept; ///< its RemovedKeep id, once kept
    std::shared_ptr<std::function<void()>> m_chain;
    bool m_misnamed = false; ///< a name was refused: it stays stopped
    bool m_busy = false;
};

} // namespace omaseed::core
