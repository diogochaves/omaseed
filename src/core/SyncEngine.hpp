#pragma once

// SyncEngine — one sync poll loop for one server, and the models it feeds.
//
// It polls through an EngineClient (docs/DECISIONS.md C14), and each answer reaches the
// models as a SyncDelta (engines/SyncDelta.hpp); for qBittorrent, QbtTranslate::syncDelta()
// turns sync/maindata into one, 1:1.
//
// Protocol (WebUI API v2). The first call sends rid=0 and gets `full_update: true` with the
// whole world; every later call sends the rid the server last answered with and gets only
// what moved. Exactly one poll is ever in flight: the next one is scheduled when the
// previous one has been applied, so a slow server slows the loop down instead of queueing up.
//
// Cadence: 1.5 s while the window is visible, 5 s when it is not, 15 s after an error that is
// not a lost connection, and every 10 s with a visible countdown while the server is gone
// (spec §7 Fig. 23). The engine sets the client's maxRetries to 0 while it runs so it owns
// the cadence by itself; the previous value is restored by stop().
//
// Events, for the tray and the notifier (spec §6):
//   torrentCompleted  a known torrent reached progress 1 or got a completion_on in a
//                     *partial* update — never from the full one, which would fire for the
//                     whole library at startup.
//   torrentRenamed    a known torrent's name changed between two applied polls, and it had
//                     its metadata (a size) both times (DECISIONS C38 R4): a magnet's name
//                     filling in is no rename. Never from the first full update after
//                     setClient() (R5: renames while omaseed wasn't looking are left out), nor
//                     for a torrent's first appearance. Whose rename it was is the caller's to
//                     work out (C38's echo); the engine only sees the change.
//   torrentsEdited    known torrents' category, tags or save path changed between two applied
//                     polls (DECISIONS C43 Y2–Y4, Y8): SeenEdit below, once per poll, after
//                     torrentRenamed. The same silences as a rename, and none in a torrent's
//                     first minute (its add: Deluge files the add's label just after it, Y5).
//                     Who made the edit is the caller's to work out, as for a rename.
//   diskAlmostFull    server_state.free_space_on_disk crossed the threshold downwards.
//   serverLost        the first network or timeout failure, once, not once per poll; also
//                     deluge-web with no daemon (C25 K10, ErrorWords::isNoDaemon).
//   serverBack        the first success after that.
//   authRequired      401/403: polling stops until start() is called again.
//   versionRefused    the probe's Conflict (C25 K8, an engine too old; not K10's no daemon):
//                     the same.
//   busyTick          a poll held back because the engine is busy moving (below).
//
// Busy moving (C25 K22, board 47 §E): an engine that answers nothing until a move's copy ends
// (Transmission) names the torrents it is moving (EngineClient::busyMoving). Meanwhile no
// poll is sent (it would only wait behind the copy), a poll already out that times out is the
// move and not a lost server, GlobalState::busyMoving says so, and busyTick keeps the poll's
// cadence for whoever follows the move (MoveFeed, for M14's stuck clock). When the move
// answers, the next poll goes at once. A move given up as stuck (releaseBusyMoving) ends it:
// the next silence is C12's "didn't answer" again.

#include "core/ApiError.hpp"
#include "core/Reply.hpp"
#include "core/engines/SyncDelta.hpp"

#include <QDateTime>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include <chrono>
#include <functional>
#include <optional>

class QTimer;

namespace omaseed::core {

class CategoryModel;
class FilterCounts;
class EngineClient;
class LocalDay;
class GlobalState;
class ProblemLog;
class ServerLog;
class TagModel;
class TorrentModel;
class TrackerModel;

/// One filing or place edit a poll saw on a known torrent (DECISIONS C43, board 58 §8).
struct SeenEdit
{
    enum class What { Category, Tags, Place };
    QString hash;
    What what = What::Category;
    /// Category: the old and new category ("" none). Place: the old and new save path, with
    /// no trailing "/".
    QString was;
    QString now;
    /// Tags: the names put on and taken off (trimmed).
    QStringList tagged;
    QStringList untagged;
    /// Category: the old category left the server's list in that poll. Tags: these names did
    /// (their own SeenEdit, untagged only; Y8).
    bool removed = false;
    /// Place: false while the torrent waits in its incomplete folder for that path (Y4).
    bool landed = true;
};

class SyncEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(bool visible READ isVisible WRITE setVisible NOTIFY visibleChanged)
    Q_PROPERTY(qint64 lowDiskThreshold READ lowDiskThreshold WRITE setLowDiskThreshold NOTIFY
                   lowDiskThresholdChanged)

public:
    explicit SyncEngine(QObject *parent = nullptr);
    ~SyncEngine() override;

    /// The client to poll. Not owned; changing it stops the loop and clears the models.
    void setClient(EngineClient *client);
    EngineClient *client() const { return m_client; }

    TorrentModel *torrents() const { return m_torrents; }
    CategoryModel *categories() const { return m_categories; }
    TagModel *tags() const { return m_tags; }
    TrackerModel *trackers() const { return m_trackers; }
    GlobalState *globalState() const { return m_globalState; }
    FilterCounts *counts() const { return m_counts; }
    /// Today, by the local clock: the counts' and the library filter's "landed today".
    LocalDay *day() const { return m_day; }
    /// docs/28: why errored torrents are in error, read from the server's log after each poll.
    ProblemLog *problems() const { return m_problemLog; }
    /// docs/32 §6 (#56): the whole log for the log face, read after each poll while it shows.
    ServerLog *serverLog() const { return m_serverLog; }

    bool isRunning() const { return m_running; }
    bool isVisible() const { return m_visible; }
    void setVisible(bool visible);

    /// The last rid the server answered with; 0 means "ask for a full update next".
    int rid() const { return m_rid; }

    qint64 lowDiskThreshold() const { return m_lowDiskThreshold; }
    void setLowDiskThreshold(qint64 bytes);

    /// Applies one delta straight into the models, with no network and no poll loop behind
    /// it: `--demo table` and the tests fill the views with fictional data through this
    /// (QbtTranslate::syncDelta() reads their maindata-shaped JSON). Everything a real poll does to
    /// the models happens (firstSyncFinished included, on the first full update); nothing that
    /// belongs to the loop does — the engine stays stopped, no client is needed, and `rid` only
    /// moves if the delta carries a cursor.
    void applyDemoData(const SyncDelta &data);

    /// Torrent fields the server has been asked to change (a torrent option from the menu or
    /// General, M12): `value` carries them for one torrent. The model shows them at once
    /// instead of 1.5–5 s later, and no poll puts the old value back while the request is
    /// out: a poll that carries one of the fields for that torrent only tells the engine what
    /// the server holds. Until a poll says otherwise, the server holds what the model showed
    /// before. Calls stack: each one is answered by one settlePendingTorrentValue() per field.
    void setPendingTorrentValue(const TorrentPatch &value);
    /// The server answered one request for `field` on `hash`. Refused, and with nothing else
    /// asked meanwhile, the model goes back to what the server holds at once; accepted, it
    /// keeps the value until a poll sent after this answer has been applied, and from then on
    /// the polls are authoritative again — the value the server reported (or, when no poll
    /// carried the field, the one it held before) replaces it. A server that took the request
    /// and ignored it therefore ends up showing its real value.
    void settlePendingTorrentValue(const QString &hash, TorrentField field, bool refused);
    /// The value a pending change is heading to (a patch with just `field`), or nothing when
    /// `field` is not pending on `hash`.
    std::optional<TorrentPatch> pendingTorrentValue(const QString &hash, TorrentField field) const;
    /// How many torrent fields are pending; the tests read it.
    int pendingTorrentValueCount() const;

    /// DECISIONS C20 (#142): which errored torrents are stopped, from the engine's
    /// EngineClient::stoppedAmong() (qBittorrent's `state` says only `error`), into
    /// TorrentModel::setErrorStops(). Runs after every
    /// sync, and is called after a stop or start was sent; one small request while some
    /// torrent is in error, none otherwise. A call while a read is out reads again after it.
    void readErrorStops();

    /// Which of some torrents run, as far as it is known (DECISIONS C88 PE1).
    struct Ran
    {
        QStringList ran; ///< running, or in error with nobody having stopped it
        /// Stopped, by the engine's own record: a stop sent to one would change nothing. One in
        /// neither isn't known to run: a check hid that it was stopped, or whether it was.
        QStringList stopped;
        /// Nothing for one in neither.
        std::optional<bool> of(const QString &hash) const
        {
            return ran.contains(hash)       ? std::optional(true)
                   : stopped.contains(hash) ? std::optional(false)
                                            : std::nullopt;
        }
    };
    /// Asks the engine (EngineClient::stoppedAmong()), and reads its answer with what each torrent
    /// read before an error or a check hid its stop (TorrentModel::stoppedUnder()).
    void askRan(const QStringList &hashes, const std::function<void(const Result<Ran> &)> &done);

    /// Shortens every interval; the tests use it to watch the cadence without waiting.
    void setIntervals(std::chrono::milliseconds visible,
                      std::chrono::milliseconds hidden,
                      std::chrono::milliseconds error,
                      std::chrono::milliseconds retry);
    /// The first retry after the server is lost (1 s by default, #306); the tests shorten it.
    void setFirstRetry(std::chrono::milliseconds first) { m_firstRetry = first; }
    /// The wait before retry number `attempt` (0 = the first) of a lost server (#306): `first`,
    /// doubled each time up to `steady` (the countdown's 10 s), so a server that restarts is seen
    /// back within a second or two and one that stays down is asked every `steady`. `cheap` (a
    /// refused connection on this computer: nothing crosses a network, nobody is woken) holds the
    /// wait at twice `first`, so a local qBittorrent that takes a minute to restart is still seen
    /// within 2 s of answering.
    static std::chrono::milliseconds lostRetryDelay(int attempt,
                                                    std::chrono::milliseconds first,
                                                    std::chrono::milliseconds steady,
                                                    bool cheap);
    /// The clock torrentsEdited's first minute is timed by (ms); the tests set their own.
    void setNowForTest(std::function<qint64()> nowMs) { m_nowMs = std::move(nowMs); }

public Q_SLOTS:
    /// Probes the server (version, API) and starts polling. Calling it again while running
    /// does nothing; calling it after authRequired() starts a fresh attempt.
    void start();
    /// Stops the loop and leaves the models as they are (the disconnected state shows them).
    void stop();
    /// Skips the rest of the countdown and polls now.
    void retryNow();
    /// Polls now rather than at the next turn, so what the server just did on omaseed's word
    /// (a rename it answered OK, #249) shows without waiting out the interval. A poll already
    /// out may have been answered before the change: another goes as soon as it is back.
    /// Nothing while the server is lost (its countdown runs on) or the loop is stopped.
    void pollSoon();

Q_SIGNALS:
    void runningChanged();
    void visibleChanged();
    void lowDiskThresholdChanged();

    /// The first full update for this client has been applied (once per setClient(), not
    /// again after a stop() and start()).
    void firstSyncFinished();
    /// Every applied poll, full or partial.
    void synced(bool fullUpdate);

    void torrentCompleted(const QString &hash,
                          const QString &name,
                          qint64 sizeBytes,
                          const QString &category,
                          const QString &contentPath);
    /// C38 R4: `hash`'s name went from `oldName` to `newName` between two polls (above).
    void torrentRenamed(const QString &hash, const QString &oldName, const QString &newName);
    /// C43: the filing and place edits one poll saw (above), the models already applied.
    void torrentsEdited(const QList<omaseed::core::SeenEdit> &edits);
    void diskAlmostFull(qint64 freeBytes);
    void serverLost(const omaseed::core::ApiError &error);
    void serverBack();
    void authRequired(const omaseed::core::ApiError &error);
    /// C25 K8: the probe refused the server's version (a Conflict: Transmission older than
    /// 4.1). Polling stops until start() is called again, as after authRequired().
    void versionRefused(const omaseed::core::ApiError &error);
    /// A poll's turn came while the engine is busy moving: nothing was asked.
    void busyTick();

private:
    void schedule(std::chrono::milliseconds delay);
    void poll();
    void onPollResult(const SyncDelta &data);
    void onPollError(const ApiError &error);
    void applyData(const SyncDelta &data);
    void enterLostState(const ApiError &error);
    /// K22: the engine is busy moving; says so and holds the poll. False when it isn't.
    bool holdForMove();
    void onBusyMovingChanged();
    void tickCountdown();
    /// docs/44 W1: silentSeconds from m_lastReply, and the timer that counts it, on while
    /// the latest failure is a timeout.
    void updateSilence(bool timedOut);
    std::chrono::milliseconds normalInterval() const;
    /// Keeps pending values over what a poll carries, noting what the server reported.
    QList<TorrentPatch>
    withPendingValues(QList<TorrentPatch> torrents, const QStringList &removed, bool full);
    /// Hands the fields whose pending time is over back to what the server holds.
    void settleAnsweredValues();
    /// Puts `values` into the rows that still exist.
    void patchTorrents(const QList<TorrentPatch> &values);
    /// C43: torrentsEdited's edits in `torrents` against the rows held (before the merge).
    QList<SeenEdit> seenEdits(const QList<TorrentPatch> &torrents, const SyncDelta &data);

    /// setPendingTorrentValue()'s bookkeeping for one field of one torrent.
    struct PendingValue
    {
        Torrent target;              ///< its field is what the model shows meanwhile
        Torrent server;              ///< its field is what the server holds, as the polls said
        int unanswered = 0;          ///< requests sent and not answered yet
        bool answered = false;       ///< every request answered and accepted
        quint64 settleAfterPoll = 0; ///< answered: settle once a later poll is applied
        QDeadlineTimer expiry;       ///< a server that never answers does not pin it forever
    };
    /// hash → field → the pending change.
    QHash<QString, QHash<TorrentField, PendingValue>> m_pending;
    /// sync/maindata requests sent so far, and the number of the last one applied; a poll
    /// sent after an answer is the first that is sure to show it.
    quint64 m_pollsSent = 0;
    quint64 m_appliedPoll = 0;

    EngineClient *m_client = nullptr;
    QMetaObject::Connection m_busyConnection;

    TorrentModel *m_torrents = nullptr;
    CategoryModel *m_categories = nullptr;
    TagModel *m_tags = nullptr;
    TrackerModel *m_trackers = nullptr;
    GlobalState *m_globalState = nullptr;
    FilterCounts *m_counts = nullptr;
    LocalDay *m_day = nullptr;
    ProblemLog *m_problemLog = nullptr;
    ServerLog *m_serverLog = nullptr;

    QTimer *m_pollTimer = nullptr;
    QTimer *m_countdownTimer = nullptr;
    /// docs/44 W1: counts GlobalState::silentSeconds up while the server times out.
    QTimer *m_silenceTimer = nullptr;
    /// Since the server last replied (or the run started, before it ever did).
    QElapsedTimer m_lastReply;

    bool m_running = false;
    bool m_visible = true;
    bool m_pollInFlight = false;
    /// pollSoon() asked while a poll was out: the next one goes as soon as it is answered.
    bool m_pollAgain = false;
    /// The probe or sync/maindata request in flight, so stop() can abort it.
    QPointer<ReplyBase> m_pollReply;
    /// C20 (#142): the read of which errored torrents are stopped, in flight, and whether
    /// another was asked for meanwhile.
    QPointer<ReplyBase> m_errorStopsReply;
    bool m_errorStopsAgain = false;
    /// Bumped by stop() (and so by setClient()); a reply from an older generation is dropped.
    quint64 m_generation = 0;
    bool m_probed = false;
    bool m_hadFullUpdate = false;
    bool m_lost = false;
    bool m_lowDiskReported = false;
    int m_rid = 0;
    int m_savedMaxRetries = -1;

    std::function<qint64()> m_nowMs;
    /// C43 Y5, C38 R8: when a hash appeared after the first full update (ms, m_nowMs); no
    /// edit is seen for a minute after (the add's own filing).
    QHash<QString, qint64> m_appearedAt;
    /// C43 Y6: a finish out of the incomplete folder seen as a save path change (Deluge's
    /// transit reading) → the save path it is heading back to, skipped once too.
    QHash<QString, QString> m_transit;

    qint64 m_lowDiskThreshold = 2LL * 1024 * 1024 * 1024; ///< 2 GiB (spec §6 "disk almost full")

    std::chrono::milliseconds m_visibleInterval{1500};
    std::chrono::milliseconds m_hiddenInterval{5000};
    std::chrono::milliseconds m_errorInterval{15000};
    std::chrono::milliseconds m_retryInterval{10000};
    std::chrono::milliseconds m_firstRetry{1000};
    /// Retries sent since the server was lost; the next waits lostRetryDelay(this).
    int m_lostRetries = 0;
};

} // namespace omaseed::core

Q_DECLARE_METATYPE(omaseed::core::SeenEdit)
