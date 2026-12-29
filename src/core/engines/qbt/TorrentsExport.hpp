#pragma once

// TorrentsExport — writes a qBittorrent's torrents to a TorrentsBackup file (docs/24 §2, §4,
// §7 "Huge libraries"; #33).
//
// It reads the server's versions, default folders, categories, tags and torrents/info, writes
// the manifest, then goes through the torrents 20 at a time (`kBatch`): each one's .torrent
// (torrents/export), files and trackers, written as soon as its batch is in, so memory holds
// one batch whatever the library's size. A magnet without metadata (409 Missing metadata) goes
// in as its link; a torrent deleted while the export runs is left out and counted, and one whose
// .torrent came damaged is left out and named (C85 RC6). With nothing else to write it fails.
//
// The file is written to a temporary name beside the target and only takes its place when
// every torrent is in: a failure or `cancel()` leaves no half file behind. It is private
// (0600) from the start: announce URLs carry private trackers' passkeys (DECISIONS C9).

#include "core/TorrentsBackup.hpp"
#include "core/TorrentsImportPlan.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>

namespace omaseed::core {

class QbtClient;
class QbtEngine;

class TorrentsExport : public QObject
{
    Q_OBJECT

public:
    static constexpr int kBatch = 20;

    struct Outcome
    {
        bool ok = false;
        bool cancelled = false;
        QString error;
        QString path;
        int torrents = 0; ///< written, magnets included
        int magnets = 0;
        int gone = 0; ///< deleted on the server while the export ran
        /// C85 RC6: the names of those left out, their .torrent damaged.
        QStringList damaged;
        /// The same on a Transmission or a Deluge, which has a link to put in instead (C40 X3):
        /// in the file, among `magnets`.
        QStringList damagedLinks;
        /// DECISIONS C66 PB2, PB4 (a Transmission's export only): the torrents checked so
        /// Transmission names their unfinished files back from NAME.part, and what became of
        /// its "Add .part to unfinished files" (C64 PN3's words). Untouched and 0 elsewhere.
        int namedBack = 0;
        TorrentsImportPlan::PartialNames partialNames = TorrentsImportPlan::PartialNames::Untouched;
        QString partialNamesWhy; ///< the daemon's answer, for NotTurnedOff
    };

    /// Talks to `engine`'s transport (docs/36 §4.4: a qBittorrent surface); null for none.
    explicit TorrentsExport(QbtEngine *engine, QObject *parent = nullptr);
    ~TorrentsExport() override;

    /// Writes the server's torrents to `path`; with `only` (hashes, any case), just those, as
    /// the removed folder keeps one (DECISIONS C50 GT6). A hash the server lacks is left out.
    void start(const QString &path,
               const QString &serverName,
               const QString &serverUrl,
               const QString &appVersion,
               const QStringList &only = {});
    void cancel();
    bool isBusy() const { return m_busy; }

Q_SIGNALS:
    /// `done` of `total` torrents are in the file.
    void progress(int done, int total);
    void finished(const omaseed::core::TorrentsExport::Outcome &outcome);

private:
    struct Item
    {
        QJsonObject info;
        QByteArray torrent;
        QJsonArray files;
        QJsonArray trackers;
        bool gone = false;
        bool damaged = false;
        int waiting = 0;
    };

    void step();
    void nextBatch();
    void writeBatch();
    void fail(const QString &error);
    void finish(Outcome outcome);

    QPointer<QbtClient> m_client;
    TorrentsManifest m_manifest;
    QJsonArray m_infos;
    QSet<QString> m_only; ///< lower case; empty: every torrent
    std::unique_ptr<QSaveFile> m_file;
    std::unique_ptr<TarWriter> m_writer;
    QList<Item> m_batch;
    QString m_path;
    int m_step = 0;
    int m_next = 0;
    int m_waiting = 0;
    int m_generation = 0;
    Outcome m_outcome;
    bool m_busy = false;
};

} // namespace omaseed::core

Q_DECLARE_METATYPE(omaseed::core::TorrentsExport::Outcome)
