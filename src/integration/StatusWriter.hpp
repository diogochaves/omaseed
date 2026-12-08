#pragma once

// StatusWriter — the file the bar widget `chaves.omaseed` mirrors (T6.1, #12):
// `$XDG_RUNTIME_DIR/omaseed/status.json`, schema v3 as plugin/STATUS.md spells it
// (DECISIONS C67 WT10).
//
// It reads what the app already knows (SyncEngine's GlobalState, torrents, counts and
// categories, the server's preferences), and says what is below the widget's rows in the
// app's own words: the library's sentence (ScopeSentence), what needs you, what is arriving
// and what landed today (RowWords, through the window's TorrentFilterModel), the move and
// recheck jobs, the agent's ask and the skin in force, which the App hands it. It also keeps
// the completions and ratio milestones (state.json "status" › "recent") the seed console
// reads (recent()); the status file no longer carries them.
//
// Cadence: a change is written at most once per `minInterval` (1 s); with no change the file is
// rewritten every `heartbeat` (10 s) so the widget can tell a live app from a dead one. Speeds
// are rounded to three significant figures before the change test.
//
// Cost (#36): the parts worked out from every torrent (the sentence, needs you, arriving,
// landed) are kept until the torrents, their logged trouble or the day change, and the ratio
// milestones follow each poll's diff, so an idle poll costs the same at ten torrents as at
// thousands. Each write goes to
// `status.json.tmp` (0600, in a 0700 directory) and is renamed into place, so a reader never
// sees half a file. `removeFile()` on a clean quit.
//
// No secret is ever written: the server is its name and host:port, and an error is a phrase.

#include "core/StatusDigest.hpp"

#include <QDate>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <functional>

class QFileSystemWatcher;

namespace omaseed::core {
class AltPresets;
class AltSpeed;
class PauseHold;
class ServerPreferences;
class SyncEngine;
class TorrentFilterModel;
} // namespace omaseed::core

namespace omaseed::integration {

class BarMenu;

class StatusWriter : public QObject
{
    Q_OBJECT

public:
    static constexpr int schemaVersion = 3;

    explicit StatusWriter(QObject *parent = nullptr);
    ~StatusWriter() override;

    /// "$XDG_RUNTIME_DIR/omaseed/status.json" (Qt's runtime location, then the temporary
    /// directory, when it is unset).
    static QString defaultPath();
    /// Where the file goes; the default until set. Tests point it into a temporary directory.
    void setPath(const QString &path);
    QString path() const { return m_path; }

    /// Defaults 1000 and 10000 ms; tests shorten them.
    void setIntervals(int minIntervalMs, int heartbeatMs);
    /// The time the figures use ("now", "today"); the system clock until set.
    void setClock(std::function<QDateTime()> clock);

    // --- sources ----------------------------------------------------------------------------
    void setEngine(omaseed::core::SyncEngine *engine);
    void setPreferences(omaseed::core::ServerPreferences *preferences);
    /// docs/31 D12: what `alt` says beyond on and the limits (kind, until, byHand). Without
    /// one the set reads as today's "alt", with no end.
    void setAltSpeed(const omaseed::core::AltSpeed *alt);
    /// DECISIONS C36 M8: the preset in force, written as `alt.pick` (added within v2): "off",
    /// "turtle" or "burst". Without one it reads "turtle" while the limits are on, else "off".
    void setAltPresets(const omaseed::core::AltPresets *presets);
    /// C67 WT10: the window's filter model, whose words (RowWords) the rows of `needsYou`,
    /// `arriving` and `landed` say. Without one those rows carry no words.
    void setFilterModel(const omaseed::core::TorrentFilterModel *filtered);
    /// C67 WT10: the move and recheck jobs `arriving` lists after the downloads, each
    /// {kind, name, meta, fact, caption, sentence, progress, job}, as the App words them.
    void setJobs(const QJsonArray &jobs);
    /// C67 WT10: the agent's ask (AgentAsk): whether one is open, its words and since when
    /// (unix seconds).
    void setAsk(bool open, const QString &words, qint64 since);
    /// C67 WT9, WT10: the skin in force, and the skin.json it is drawn from as the app
    /// resolved it (SkinReader::resolvedJson: a built-in's, a user skin's without its dropped
    /// tokens, or Omarchy's for a broken one). The writer keeps that file beside the status
    /// file (skinPath()), 0600 and atomic, rewritten only when it changes, and names it in
    /// `skin.path`; removeFile() takes it away too. An empty `resolved` writes no file.
    void setSkin(const QString &name, const QJsonObject &resolved);
    /// Where the resolved skin.json is kept: `skin.json` beside the status file.
    QString skinPath() const;
    /// docs/33 §11 (D24, DECISIONS C13): the shared menu, written as `servers` and `menu`
    /// (added within v2). Without one both lists are empty and the widget shows no ⋯.
    void setMenu(const BarMenu *menu);
    /// DECISIONS C36 M10: what Pause Torrents holds on the current server, written as
    /// `paused.count` (added within v2) for Omarchy's menu's `when`. Without one it is 0.
    void setPauseHold(const omaseed::core::PauseHold *hold);
    /// The server the engine is on. A different `id` starts the milestones over and loads
    /// that server's recent list. `url` keeps only host:port.
    void setServer(const QString &id, const QString &name, const QUrl &url);
    /// Why the server cannot be reached, as a short phrase; empty while it can.
    void setServerError(const QString &error);
    /// #84: the engine the server runs, as servers.json writes it ("qbittorrent"); "" with
    /// none. `server.engine`, added within v2.
    void setServerEngine(const QString &engine);
    void setWindowShown(bool shown);
    /// A server path to a local one (the server's path map). Identity until set.
    void setPathMapper(std::function<QString(const QString &)> mapper);
    /// Whether the library already holds a torrent with these info-hashes (`inLibrary`).
    void setLibraryCheck(std::function<bool(const QString &, const QString &)> check);
    /// The folder `downloads` lists today's .torrent files from; watched while it exists.
    void setDownloadsFolder(const QString &folder);

    /// SyncEngine::torrentCompleted, with the server's content path.
    void addCompletion(const QString &hash,
                       const QString &name,
                       qint64 size,
                       const QString &category,
                       const QString &contentPath);

    /// Starts sampling and writing; the first write follows at once.
    void start();
    /// Stops the timers, saves the recent list, and deletes the file (a clean quit). Does nothing
    /// to the file when start() never ran.
    void removeFile();

    /// The document the next write would carry, `t` included.
    QJsonObject snapshot() const;
    int writeCount() const { return m_writeCount; }
    /// How many times the per-torrent parts were worked out from the whole library (tests).
    int torrentPartsBuilds() const { return m_partsBuilds; }
    /// Completions and ratio milestones, newest first (state.json "status" › "recent"): the
    /// seed console's list. Not in the status file since v3.
    QJsonArray recent() const { return m_recent; }

public Q_SLOTS:
    /// Something the file shows may have moved: write it within `minInterval`.
    void markDirty();
    /// Re-reads the category the widget's last add used (state.json "widgetAdd" › "category").
    void reloadAddCategory();

Q_SIGNALS:
    void written();
    /// #24 T7: a torrent's ratio crossed 1, 2 or 5 (the same crossings `recent` keeps).
    void milestone(const QString &hash, const QString &name, int ratio);

private:
    QDateTime now() const;
    void tick();
    /// Writes the document when it changed, or always with `force` (the heartbeat).
    void write(bool force);
    void heartbeat();
    void onSynced();
    void rescanDownloads();
    void applyDownloads(const QJsonArray &found);
    void loadServerState();
    void saveServerState();
    void pushRecent(const QJsonObject &entry);
    bool writeFile(const QByteArray &bytes);
    /// The resolved skin.json, when it differs from what is on disk (C67 WT9).
    void writeSkinFile();
    /// `bytes` to `path` through a .tmp beside it and rename(2), 0600, its folder 0700.
    static bool writeAtomic(const QString &path, const QByteArray &bytes);
    QJsonObject content() const;
    QString serverKey() const;

    struct TorrentParts
    {
        QString sentence;
        QJsonObject needsYou;
        QJsonArray downloads; ///< `arriving`'s downloads; the jobs follow them
        QJsonArray landed;
    };
    /// The parts of the document that walk every torrent, for `now`: the kept ones while
    /// they still hold.
    const TorrentParts &torrentParts(const QDateTime &now) const;

    QString m_path;
    int m_minInterval = 1000;
    int m_heartbeatInterval = 10000;
    std::function<QDateTime()> m_clock;

    QPointer<omaseed::core::SyncEngine> m_engine;
    QPointer<omaseed::core::ServerPreferences> m_preferences;
    QPointer<const omaseed::core::AltSpeed> m_alt;
    QPointer<const omaseed::core::AltPresets> m_altPresets;
    QPointer<const BarMenu> m_menu;
    QPointer<const omaseed::core::PauseHold> m_pauseHold;
    QPointer<const omaseed::core::TorrentFilterModel> m_filtered;
    QJsonArray m_jobs;
    bool m_askOpen = false;
    QString m_askWords;
    qint64 m_askSince = 0;
    QString m_skinName = QStringLiteral("omarchy");
    QByteArray m_skinJson;
    QByteArray m_skinWritten;
    QString m_serverId;
    QString m_serverName;
    QString m_serverEngine;
    QString m_serverHostPort;
    QString m_serverError;
    bool m_windowShown = false;
    std::function<QString(const QString &)> m_pathMapper;
    std::function<bool(const QString &, const QString &)> m_libraryCheck;

    QString m_downloadsFolder;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_rescanTimer;
    QDate m_scanDate;
    int m_scanGeneration = 0;
    /// `path`, `name`, `size`, `at`, `infoHashV1`, `infoHashV2` of today's files.
    QJsonArray m_downloads;

    omaseed::core::StatusDigest::RatioMilestones m_milestones;
    /// TorrentModel::revision() at the last milestone check; false until a whole-list one.
    quint64 m_milestonesRevision = 0;
    bool m_milestonesFed = false;

    mutable TorrentParts m_parts;
    mutable bool m_partsValid = false;
    mutable const void *m_partsModel = nullptr;
    mutable quint64 m_partsRevision = 0;
    mutable QDate m_partsDay;
    mutable quint64 m_partsTrouble = 0;
    mutable int m_partsBuilds = 0;
    /// Goes up with every problemsChanged(): a torrent's logged trouble moves it to needs you.
    quint64 m_troubleRevision = 0;
    QJsonArray m_recent;
    QString m_addCategory;

    bool m_started = false;
    QTimer m_writeTimer;
    QTimer m_heartbeatTimer;
    QElapsedTimer m_sinceWrite; ///< invalid until the first write
    QJsonObject m_lastContent;
    int m_writeCount = 0;
};

} // namespace omaseed::integration
