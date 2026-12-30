#pragma once

// MoveJob — a folder's move, followed for as long as it takes (board 42 §4–§6, DECISIONS C15
// M6, M10–M16, M18, #96).
//
// It starts from a MovePlan and sends its torrents in waves: the smallest alone first (its
// answer is the server's word on "can you write there"), then the rest smallest first, keeping
// three with the server (one moving, two behind it: qBittorrent moves one at a time, so this
// costs no speed). Before each send it reads the room again and pauses itself rather than
// leave the drive under the low-disk threshold.
//
// What it hears is engine-neutral: the torrents as each poll leaves them (setTorrents(),
// onSynced()), a failure with its reason (onFailed()), the answer to a send (onSendResult()),
// whether the server can be reached (setConnected()). What it asks for is a signal,
// sendRequested(hashes, location). MoveFeed ties it to the server through EngineClient;
// another engine would feed it the same way.
//
// A torrent has landed when a poll shows its save path at the target and it isn't moving:
// that reads the same in any language. The one "moving now" is the first one sent that hasn't
// landed (qBittorrent works through its queue in the order sent).
//
// Stuck (M14): nothing landed for 4 × the current torrent's expected time, and at least 10 min
// (a file growing at the destination counts as progress, through growthProbe). It stops
// sending until told to keep waiting, or until the server comes back after a restart, when
// what hadn't landed is sent again.
//
// The job is saved to its file as it goes (at most once a second) and taken up again by
// restore() at the next start (M13); it is kept after the end until the summary is closed
// (closeSummary()), and for 24 h after it, errors and missing files among its torrents are
// tied to its record (M15).
//
// Every move is a job (DECISIONS C16 L1, #103): a folder's, a selection's, a move back's (L11)
// or a retry's. Its `spec` (kind, title, the sheet's inputs) travels with it; a job queued
// behind another is planned again from it when its turn comes (L12), through replan. A job
// that isn't a folder's is quiet (L6): it shows only once it has run for the show delay (3 s)
// or paused itself; one that lands sooner is told in a line (L7). While a torrent moves, its
// bytes at the target are read every 2 s through the growth probe (L10): progress, speed and
// time left for one big torrent, and the progress that tells "stuck" from "slow" (M14).
//
// A copy already there (DECISIONS C61, board 72): a torrent whose whole copy is at its target
// (MovePlan's UseCopy) is not sent. The job stops it, re-points it at the target without
// moving anything, rechecks it there and reads the result itself (FT2): 100 %, not checking,
// no error is Checked (copyChecked(), then the source copy may go: the app's to do, FT3);
// less is Short: pointed back at its old folder, rechecked there and started again if it ran
// (FT5). One at a time, smallest first, beside the waves and needing no room. The job asks
// for each step by a signal (stopRequested, pointAtRequested, recheckRequested,
// startRequested), as it asks for a move by sendRequested; MoveFeed sends them. Only a plan
// whose spec says `useCopies` gets these (planJson); any other leaves them out as before.

#include "core/ApiError.hpp"
#include "core/CheckReading.hpp"
#include "core/MovePlan.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <chrono>
#include <functional>
#include <optional>

namespace omaseed::core {

class TorrentModel;
struct Torrent;

class MoveJob : public QObject
{
    Q_OBJECT

public:
    enum class State {
        Idle,     ///< no job
        Running,  ///< sending and following
        Pausing,  ///< nothing more is sent; waiting for the ones with the server
        Paused,   ///< see pauseReason()
        Ending,   ///< "end the move": as Pausing, then Ended
        Carrying, ///< the torrents are done; loose files are being carried (M17)
        Done,     ///< every torrent landed, failed or was left out; the summary shows
        Ended,    ///< ended early; the summary shows
    };
    Q_ENUM(State)

    enum class PauseReason {
        None,
        User,        ///< pause
        Quit,        ///< "pause and quit" (M13)
        FirstFailed, ///< the first torrent didn't move (M6, T2)
        Refused,     ///< the server refused a send (409, 403)
        NoSpace,     ///< "No space left on device" in the log (T3)
        NearlyFull,  ///< the next one would leave the drive under the threshold (T3)
        Stuck,       ///< M14, T4
    };
    Q_ENUM(PauseReason)

    enum class Step {
        Waiting, ///< not sent yet
        Queued,  ///< with the server, behind another
        Moving,  ///< with the server, the one moving now
        Moved,
        Failed,
        LeftOut,      ///< M8 / spans: never sent
        AlreadyThere, ///< skipped
        Removed,      ///< removed from the server during the job
        Elsewhere,    ///< moved by someone else (its category, automatic management)
        // DECISIONS C61 FT2, FT5: a copy already there (Entry::useCopy). Before its turn it
        // is Waiting; Removed and Elsewhere mean no delete.
        Pointing, ///< stopped and re-pointed at `to`; waiting for a poll to show it there
        Checking, ///< rechecked at `to`; waiting for omaseed's own reading (FT3's gate)
        Checked,  ///< 100 %, not checking, no error at `to`: the source copy may go
        Short,    ///< below 100 % (or in error): pointed back at `from`, the copy left
    };
    Q_ENUM(Step)

    /// With CheckReading for the recheck of a copy already there.
    struct Entry : CheckReading
    {
        QString hash;
        QString name;
        QString from;
        QString to;
        qint64 bytes = 0;
        qint64 sharedBytes = 0; ///< of `bytes`, files one before it has too (#426)
        /// #388: it moves within its own drive, so it needs no room; and the drive it goes to
        /// (MovePlan::Item::drive, "" unknown).
        bool rename = false;
        QString drive;
        Step step = Step::Waiting;
        QString reason;   ///< a failure: libtorrent's text, or the refusal
        QString causeKey; ///< noAccess, diskFull… (TorrentProblem)
        QString line;     ///< the log's line, for details
        QString why;      ///< LeftOut: the path that decided it
        /// LeftOut: what was found at its target (DECISIONS C61 FT1), as `do move` names it:
        /// "differs-at-destination", "partly-at-destination", "cannot-compare", "same" (a copy
        /// not used); empty for a name already there or any other reason. The summary's words.
        QString found;
        QDateTime sentAt;
        QDateTime movingSince; ///< when it became the one moving now
        QDateTime landedAt;
        int sends = 0;
        int quietPolls = 0;   ///< polls in a row it read neither moving nor landed
        bool unsure = false;  ///< a send that got no answer: the next polls tell
        bool autoTmm = false; ///< it used automatic management before the move (L11)
        /// It was running (not stopped, errored or missing its files) when the job first sent
        /// it (when the job started, until then): a recheck after the move starts only these
        /// (DECISIONS C20, #138). Saved with the job, so a pause and quit keeps it. One that
        /// `rejoins` is read, or asked of the server, at its own turn (tellRan).
        bool wasRunning = false;
        /// It was first seen while something hid whether it ran: taken as not, which is said once
        /// its copy is checked (DECISIONS C88 RU 1). Saved.
        bool ranUnknown = false;
        /// It was in error or missing its files when the job stopped it: it starts only once its
        /// files are read whole, never again where it was (DECISIONS C88 PE1). Saved.
        bool wasFailed = false;
        /// How much of it there was while its files were where it is, 0 to 1; -1 not known. In
        /// error it reads 0 % whatever it has (qBittorrent, research/415-point-in-error).
        double had = -1;
        QString later; ///< after the end: "error" or "missingFiles" within 24 h

        // ---- DECISIONS C61: a copy already there ----
        bool useCopy = false;
        /// FT3: its wanted files with their sizes as the plan noted them: the source copy
        /// is deleted file by file only while each is still at this size.
        QList<ContentFile> copyFiles;
        qint64 copyBytes = 0;
        /// FT4, FT6: the source copy stays (the sheet's tick off, `--keep-source`, or a
        /// torrent outside the move uses it: `sharedWith`, by name).
        bool keepSource = false;
        QStringList sharedWith;
        int checkedPercent = -1; ///< the gate's reading at `to` (Checked, Short)
        /// Short: 1 pointing back at `from`, 2 rechecking there, 0 done (FT5).
        int backStage = 0;
        /// C55 SF2 as amended (#402): its files went to `to` with another torrent of this move.
        /// It is pointed and rechecked there as a copy (useCopy) until that ends: then it is
        /// Moved, or Failed and left there, never pointed back.
        bool rejoins = false;
        QDateTime ranAskedAt; ///< whether it runs was asked, no answer yet (not saved)
        int ranAsks = 0;      ///< asks with no answer (not saved)
        /// It was stopped for a check and the next poll asks for that check: one that reaches
        /// qBittorrent before the stop never ends (#415; not saved).
        bool checkNext = false;
        /// Transmission would start it by itself once checked (CheckReading::startsByItself): it is
        /// started and stopped there before its check. Saved until it was.
        bool startsItself = false;
        QDateTime cycleAskedAt; ///< that was asked, no answer yet (not saved)
        QDateTime cycledAt;     ///< it was taken; its stop may still have to land (not saved)
        int cycles = 0;         ///< times it was asked (not saved)
        int cyclePolls = 0;     ///< polls since cycledAt (not saved)
        /// The source copy's bytes deleted after it checked (noteSourceDeleted), -1 none yet.
        qint64 deletedBytes = -1;
        /// FT8: when it was first rechecked at `to` (the story's "Checking in TO"). Saved.
        QDateTime checkingAt;
    };

    /// What the summary band and the notice say (E1, E2).
    struct Summary
    {
        QString kind;  ///< "folder", "selection", "back", "retry"
        QString title; ///< "films", "6 torrents"
        QString root;
        QString newPath;
        int total = 0; ///< torrents the job meant to move
        int moved = 0;
        int failed = 0;
        int leftOut = 0;
        int alreadyThere = 0;
        int removed = 0;
        int elsewhere = 0;
        int notMoved = 0; ///< still waiting when it ended early
        qint64 bytesMoved = 0;
        // DECISIONS C61 FT8: the copies already there.
        int copies = 0;        ///< torrents that were to use a copy at their target
        int copiesChecked = 0; ///< passed the gate
        int copiesShort = 0;   ///< below 100 %: pointed back, the copy left as found
        int copiesChecking = 0;
        qint64 bytesDeleted = 0; ///< from the source copies (noteSourceDeleted)
        QDateTime startedAt;
        QDateTime endedAt;
        bool endedEarly = false;
        QStringList failedHashes; ///< smallest first
    };

    /// #330's B2 (DECISIONS C61 FT5): a recheck of a copy whose reading hasn't changed for
    /// this long is taken as one that never ends: the copy goes Short, cause "copyStuck",
    /// nothing deleted. Half an hour: a check reads on, piece by piece, even on a slow disk,
    /// and one queued behind another check waits rarely that long.
    static constexpr qint64 kCheckStuckSeconds = CheckReading::kCheckStuckSeconds;

    explicit MoveJob(QObject *parent = nullptr);

    // ---- what it needs ---------------------------------------------------------------------

    /// The rows it reads on each poll. Not owned.
    void setTorrents(TorrentModel *torrents);
    /// Tests set the time; the app leaves the system clock.
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }
    /// Free bytes at a server path, -1 when this machine can't tell. Read before every send.
    void setRoomProbe(std::function<qint64(const QString &serverPath)> probe)
    {
        m_roomProbe = std::move(probe);
    }
    /// Bytes of `hash` already at `target`, -1 unknown: a file growing there is progress.
    void setGrowthProbe(std::function<qint64(const QString &hash, const QString &target)> probe)
    {
        m_growthProbe = std::move(probe);
        updateLiveTimer();
    }
    /// Whether the engine says it is moving `hash` although the torrent's state doesn't
    /// (Transmission has no moving state, and holds every answer while it moves: C25 K22).
    /// Read with the state on each poll; a torrent either reads as moving is the one moving.
    void setMovingHint(std::function<bool(const QString &hash)> hint)
    {
        m_movingHint = std::move(hint);
    }
    /// Whether omaseed stopped `hash`, which ran until then (CheckedStart::stoppedRunning).
    void setHeldProbe(std::function<bool(const QString &hash)> probe)
    {
        m_heldProbe = std::move(probe);
    }
    /// Whether Pause Torrents holds (CheckedStart::held): no start goes out, not even one that a
    /// stop follows (DECISIONS C96 PT4).
    void setPausedProbe(std::function<bool()> probe) { m_pausedProbe = std::move(probe); }
    /// #320: why `hash` has none of its files left at `from`, its folder before the move
    /// ("" when they are there, or when this machine can't tell). Read before its first send:
    /// one whose files had left (a torrent sharing them took them elsewhere) fails, rather
    /// than land with nothing moved, its save path pointing at a folder without its files.
    void setSourceProbe(std::function<QString(const QString &hash, const QString &from)> probe)
    {
        m_sourceProbe = std::move(probe);
    }
    /// #402: the torrents of the same content as `hash` whose files are at `to`. Asked when the
    /// source probe says its files left: taken there by a torrent this job moved, `hash` is
    /// pointed at them and rechecked instead of failed.
    void setSharersProbe(std::function<QStringList(const QString &hash, const QString &to)> probe)
    {
        m_sharersProbe = std::move(probe);
    }
    /// Whether the engine can check a torrent in error at all. Deluge can't (it sits in Checking
    /// for good, research/294-locate (5)): the second of a pair fails there as C55 SF2 ruled.
    void setChecksInError(bool can) { m_checksInError = can; }
    void setLowDiskThreshold(qint64 bytes) { m_lowDiskThreshold = bytes; }
    /// The server's engine by name, for a torrent it didn't take ("Transmission didn't take
    /// it"); "" is qBittorrent.
    void setEngineName(const QString &name) { m_engineName = name; }
    /// M13: `~/.config/omaseed/moves/<serverId>.json`, where the app keeps a server's job.
    static QString defaultFilePath(const QString &serverId);
    /// Where the job is saved; empty saves nothing. restore() reads it.
    void setFilePath(const QString &path) { m_filePath = path; }
    QString filePath() const { return m_filePath; }
    /// How many it keeps with the server at once (3).
    void setAhead(int ahead) { m_ahead = std::max(1, ahead); }

    // ---- starting, and the controls ---------------------------------------------------------

    /// Starts `plan` (canMove() must hold). `serverId` names the server in the file. With a
    /// job running, the plan waits behind it instead (M18) and this returns false. `spec`
    /// says what it is (`kind`, `title`) and how to plan it again (replan()).
    bool start(const MovePlan &plan,
               const QString &serverId,
               bool carryLoose = false,
               qint64 looseBytes = 0,
               const QJsonObject &spec = {});
    /// The plan as the job keeps it (the file, the queue).
    /// DECISIONS C61: a UseCopy torrent goes in as "useCopy" only when `spec` says
    /// `"useCopies": true` (the window and `do move` set it once they say so, #330's B1 and
    /// C1); otherwise it is "leftOut", as before. `"keepSource": true` keeps every source
    /// copy (FT4's tick off).
    static QJsonObject
    planJson(const MovePlan &plan, bool carryLoose, qint64 looseBytes, const QJsonObject &spec);
    /// start() for a plan already in planJson()'s form.
    bool startJson(const QJsonObject &plan, const QString &serverId);
    /// L12: plans a queued job again from its spec when its turn comes: the plan's json
    /// (planJson()), or an empty object when it can't move any more (it is dropped), or nothing
    /// when that can't be told yet (lists still to come): it keeps its place, no job runs, and
    /// startQueued() asks again (#388).
    using Replan = std::function<std::optional<QJsonObject>(const QJsonObject &spec)>;
    void setReplan(Replan replan) { m_replan = std::move(replan); }
    /// Starts the next plan waiting, when no job runs nor shows its summary.
    void startQueued();
    /// Plans waiting behind the running one, oldest first: their roots.
    QStringList queuedRoots() const;
    /// The same, by title ("films", "2 torrents"), and their specs.
    QStringList queuedTitles() const;
    QList<QJsonObject> queuedSpecs() const;
    /// Drops a plan waiting behind the running one.
    void dropQueued(int index);

    void pause(PauseReason reason = PauseReason::User);
    void resume();
    /// End the move (J3): nothing more is sent, nothing moves back.
    void end();
    /// T4's "keep waiting": back to running, the clock for stuck starts again.
    void keepWaiting();
    /// Loose files are carried (#98): the job is Done with these figures.
    void finishCarry(int carried, int stayed);
    /// The summary was closed while the job still has something to finish: it shows no more, here
    /// or after a restart, and closeSummary() comes later (#388).
    void hideSummary();
    /// Closes the summary: the job is forgotten (its file goes), and the next queued one starts.
    void closeSummary();

    /// Takes up the job saved in filePath(). False when there is none (or it can't be read).
    bool restore();
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject &json);
    /// Writes the file now (the app calls it on quit).
    void saveNow();

    // ---- what it hears ---------------------------------------------------------------------

    /// One poll was applied. `fullUpdate`: the server may have restarted (its queue is gone).
    void onSynced(bool fullUpdate = false);
    /// The server says `hash` didn't move, at `at` (its log), for `reason`.
    void onFailed(const QString &hash,
                  const QDateTime &at,
                  const QString &reason,
                  const QString &causeKey,
                  const QString &line);
    /// The server took the send of `hash`, but the torrent never moved and its folder didn't
    /// change: a move that failed without a word (Deluge, when it can't make the folder; its
    /// own log says why). Failed with cause "silent", in the engine's name.
    void onNotMoved(const QString &hash);
    /// The answer to a sendRequested().
    void onSendResult(const QStringList &hashes, const ApiError &error);
    /// Whether the server can be reached and is the one open (C12: no requests otherwise).
    void setConnected(bool connected);
    /// DECISIONS C61: the answer to a pointAtRequested() and to a recheckRequested().
    void onPointResult(const QStringList &hashes, const ApiError &error);
    void onRecheckResult(const QStringList &hashes, const ApiError &error);
    /// The answer to a startThenStopRequested(): both were taken, or the error of the one that
    /// wasn't.
    void onStartThenStopResult(const QString &hash, const ApiError &error);
    /// The answer to a ranRequested(): whether `hash` runs, nullopt when the engine can't tell
    /// (then what the job knew holds).
    void
    onRanResult(const QString &hash, std::optional<bool> ran, const ApiError &error = ApiError());
    /// FT3, FT8: `bytes` of `hash`'s source copy were deleted after it checked (the app's
    /// DeleteKeeps::deleteSource, after copyChecked()). Saved: a resume asks no delete again.
    void noteSourceDeleted(const QString &hash, qint64 bytes);

    // ---- what it shows ---------------------------------------------------------------------

    State state() const { return m_state; }
    bool isActive() const;
    QJsonObject spec() const { return m_spec; }
    /// The history record made for it once it finished ("" before, or never: a move back
    /// isn't recorded). Kept in its file, so a job read back still knows its record.
    QString recordId() const { return m_recordId; }
    void setRecordId(const QString &id);
    /// "folder", "selection", "back" (L11), "retry" (M16).
    QString kind() const;
    /// "films" for a folder; a selection's from its spec ("6 torrents").
    QString title() const;
    /// L6: a job that isn't a folder's shows only after the show delay, or once it pauses.
    /// C16 L6: a selection's move shows no band at first. One that carries loose files (a move
    /// back's, C32 D19) shows it as a folder's does, so what stayed is named in its summary.
    bool isQuiet() const { return kind() != QLatin1String("folder") && !m_carryLoose; }
    bool wasShown() const { return m_shown; }
    void setShowDelay(std::chrono::milliseconds delay) { m_showTimer.setInterval(delay); }
    /// L10: how often the moving torrent's bytes at its target are read (2 s).
    void setLiveEvery(std::chrono::milliseconds every) { m_liveTimer.setInterval(every); }
    /// Reads the moving torrent's bytes at its target now (the timer's tick).
    void sampleLive();
    /// L10: `hash`'s bytes at its target while it moves, -1 when it isn't moving or this
    /// machine can't tell.
    qint64 liveBytes(const QString &hash) const;
    /// L11: the torrents that moved, by hash: where they were, and where they are now.
    QHash<QString, QString> movedFrom() const;
    QHash<QString, QString> movedTo() const;
    /// L11: those of them that used automatic management before (it stays off).
    QStringList hadAutoTmm() const;
    PauseReason pauseReason() const { return m_pauseReason; }
    QString serverId() const { return m_serverId; }
    QString root() const { return m_root; }
    QString newPath() const { return m_newPath; }
    bool sameDrive() const { return m_sameDrive; } ///< "renaming": no time left
    bool carryLoose() const { return m_carryLoose; }
    qint64 looseBytes() const { return m_looseBytes; }
    bool isConnected() const { return m_connected; }
    const QList<Entry> &entries() const { return m_entries; }
    const Entry *entry(const QString &hash) const;
    /// The hashes the job follows (to send, with the server, done): for ProblemLog::watchJob.
    QStringList hashes() const;
    /// Where the files of its torrents are, or are about to be, besides the save path the server
    /// says: hash → save paths. One that waits to follow the files another took (`rejoins`) has
    /// them at its `to` already; one on its way has them at both ends. Whoever asks who uses a
    /// file counts these too (OwnershipTorrent::alsoAt, DECISIONS C88 SW6).
    QHash<QString, QStringList> filesAlsoAt() const;
    /// The copies it stopped for their check and that run again after it (DECISIONS C88 PE1).
    QStringList stoppedToRun() const;
    /// A person stopped `hashes`: those of them among stoppedToRun() stay stopped. Which.
    QStringList noteStopped(const QStringList &hashes);
    /// A person started `hashes`: those it stopped for a check run after it, whatever it reads.
    void noteStarted(const QStringList &hashes);
    /// C56 RF7 (#325): what this job and the plans queued behind it still have to write, one
    /// {destination folder, bytes} per torrent not yet landed; a same-drive job writes nothing.
    QList<std::pair<QString, qint64>> promisedMoves() const;

    int total() const; ///< torrents it means to move
    int moved() const { return count(Step::Moved); }
    int failed() const { return count(Step::Failed); }
    int withServer() const { return count(Step::Queued) + count(Step::Moving); }
    int waiting() const { return count(Step::Waiting); }
    /// DECISIONS C61: copies being pointed or checked at their target.
    int copiesBusy() const { return count(Step::Pointing) + count(Step::Checking); }
    /// FT5 (#378): short copies still on their way back (pointed at `from`, rechecked there).
    /// The job isn't over before they are: it stopped them, and is all that starts them again.
    int copiesGoingBack() const;
    int count(Step step) const;
    qint64 bytesTotal() const;
    qint64 bytesMoved() const;
    int percent() const;
    /// Bytes landed per second over the last 10 min of landings; 0 before the first.
    qint64 speed() const;
    /// Seconds left, -1 when it can't tell (no landing yet, or a rename).
    qint64 secondsLeft() const;
    /// The one moving now, or empty.
    QString current() const;
    QDateTime startedAt() const { return m_startedAt; }
    QDateTime lastLandedAt() const { return m_lastLandedAt; }
    /// M14: how long the current one should take at this job's speed (0 unknown).
    std::chrono::seconds expected() const;
    /// J4: landed while omaseed was closed, and for how long it was, after restore().
    int landedWhileAway() const { return m_landedWhileAway; }
    qint64 secondsAway() const { return m_secondsAway; }
    /// T3: what the paused "nearly full" was about.
    QString nearlyFullTorrent() const { return m_nearlyFullHash; }
    qint64 nearlyFullFreeAfter() const { return m_nearlyFullFreeAfter; }
    /// #325 (C56 RF7): free bytes at `serverPath` as the job reads them before a send, -1
    /// unknown; and what the person keeps free there.
    qint64 roomAt(const QString &serverPath) const
    {
        return m_roomProbe ? m_roomProbe(serverPath) : -1;
    }
    qint64 lowDiskThreshold() const { return m_lowDiskThreshold; }
    Summary summary() const;
    /// The torrents saved under the folder now that the job doesn't know and that qBittorrent
    /// added after it started (#164): added during it.
    QStringList addedDuring() const;

Q_SIGNALS:
    /// Ask the server to move `hashes` to `location`; answer with onSendResult().
    void sendRequested(const QStringList &hashes, const QString &location);
    // DECISIONS C61 FT2, FT5: a copy already there. Stop, start: no answer is awaited (the
    // polls tell); pointAt and recheck: answer with onPointResult(), onRecheckResult().
    void stopRequested(const QStringList &hashes);
    void pointAtRequested(const QStringList &hashes, const QString &path);
    void recheckRequested(const QStringList &hashes);
    void startRequested(const QStringList &hashes);
    /// It ran, and it stays stopped (DECISIONS C88 PE1): its check read `percent`, -1 for none.
    void leftStopped(const QString &hash, int percent);
    /// Start `hash`, and stop it as soon as the start was taken (Entry::startsItself). Answer with
    /// onStartThenStopResult().
    void startThenStopRequested(const QString &hash);
    /// Does `hash` run, or did a person stop it? Its state doesn't say (in error, checking), and
    /// the job is about to stop it. Answer with onRanResult().
    void ranRequested(const QString &hash);
    /// #349 (assumed): a Short torrent pointed back at its old folder had automatic
    /// management on there; the re-point turned it off (qBittorrent), so it goes back on.
    void autoManagementRequested(const QStringList &hashes, bool on);
    /// FT3: `hash` passed the gate at its target. Unless its entry keeps the source
    /// (keepSource), the app deletes the source copy (#330's B1, A3's deleteSource), and
    /// says how much with noteSourceDeleted(). Sent again after a restore while no delete
    /// was noted, once omaseed reads the gate again.
    void copyChecked(const QString &hash);
    /// FT5: `hash` checked below 100 % at its target and is being pointed back.
    void copyShort(const QString &hash);
    /// Any figure changed.
    void changed();
    void stateChanged();
    /// The job paused itself (T2–T4): one notice (E2).
    void pausedItself(omaseed::core::MoveJob::PauseReason reason);
    /// The torrents are done and loose files are to be carried (#98).
    void carryWanted();
    /// L12: a queued job that can't move any more was dropped when its turn came.
    void queuedDropped(const QString &title);
    /// Done or Ended: the summary and the one notice.
    void finished();
    /// onNotMoved() took it as failed: the engine dropped the move to `to` without a word
    /// (cause "silent"), seen at `at`. The details' story keeps it after the job (#244).
    void notMoved(const QString &hash, const QString &to, const QDateTime &at);
    /// Done or Ended, and none of its torrents is on the server any more (deleted after the
    /// end): its summary names nothing left, so the app closes it (#244).
    void allGone();

private:
    QDateTime now() const;
    Entry *find(const QString &hash);
    /// Entry::wasRunning as the library has it now, and Entry::ranUnknown.
    void readRuns(Entry &entry) const;
    /// The job stopped it for a check of its copy, and didn't give its start away yet.
    bool hasStopped(const Entry &entry) const;
    void setState(State state);
    void pump();
    /// What free space at `entry`'s target would be once it and those with the server on the
    /// way to that drive have landed. `known` false: it needs no room, or none can be read.
    qint64 freeAfter(const Entry &entry, bool *known) const;
    /// DECISIONS C61 FT2: the next copy, smallest first, one at a time.
    void pumpCopies();
    void sendCopy(Entry &entry);
    /// Stopped where it must be, and pointed at its target.
    void pointCopy(Entry &entry);
    /// Entry::wasRunning as it is now, before the job stops it: read off its state, or asked of
    /// the server. False while the answer is awaited.
    bool tellRan(Entry &entry);
    /// Where it was, its files unread: it runs again there if it did, not if it was in error.
    void startUnread(const Entry &entry);
    /// Its check is over: it runs again if it did.
    void startRead(const Entry &entry, const Torrent &torrent);
    void stopForCheck(Entry &entry);
    /// Writes the file now when it doesn't say yet what a stop about to go must not lose: that
    /// `entry` ran, so it is omaseed's to start again. One that didn't run waits for its second.
    void saveBeforeStop(const Entry &entry);
    /// Entry::startsItself, for a torrent at its target; false until its check may be asked.
    void startThenStop(Entry &entry);
    bool paused() const { return m_pausedProbe && m_pausedProbe(); }
    bool followStartThenStop(Entry &entry, const Torrent &torrent, const QDateTime &at);
    /// One poll's reading of a copy; true when it changed.
    bool followCopy(Entry &entry, const Torrent &torrent, bool fullUpdate, const QDateTime &at);
    void askRecheck(Entry &entry);
    /// Why a copy goes back (FT5): what its check read (or its error); a check that never
    /// ended (cause "copyStuck"); one that never got to its end (#379). The last two have no
    /// percentage.
    enum class ShortWhy { Read, Stuck, Cut };
    void goShort(Entry &entry, const Torrent &torrent, ShortWhy why = ShortWhy::Read);
    /// FT5: the way back is over: started again if it ran, automatic management back on.
    void finishBack(Entry &entry);
    void restoreCopies();
    void settle();
    /// "End the move" can take effect: nothing of the job's is under way with the server.
    bool canEnd() const;
    void finishEnded();
    void checkStuck();
    void landed(Entry &entry);
    bool takenByThisMove(const Entry &entry) const;
    /// C55 SF2: `entry` has no file left where it is. True once dealt with: it rejoins the one
    /// of this move that took them, or fails.
    bool filesGone(Entry &entry);
    void failGone(Entry &entry, const QString &why);
    /// Ending or ended, a torrent landed: those whose files it took still follow them.
    void rejoinTaken();
    /// #415: whether a torrent of the same content and size is with the server now, on its way
    /// from the same folder to the same one: its files go with that one.
    bool takenByOneSent(const Entry &entry) const;
    void finishTorrents();
    void touch();
    void save();
    void reset();
    void startPlan(const QJsonObject &plan);
    void startNext();
    void updateLiveTimer();

    QPointer<TorrentModel> m_torrents;
    std::function<QDateTime()> m_clock;
    std::function<qint64(const QString &)> m_roomProbe;
    std::function<qint64(const QString &, const QString &)> m_growthProbe;
    std::function<bool(const QString &)> m_movingHint;
    std::function<bool(const QString &)> m_heldProbe;
    std::function<bool()> m_pausedProbe;
    std::function<QString(const QString &, const QString &)> m_sourceProbe;
    std::function<QStringList(const QString &, const QString &)> m_sharersProbe;
    Replan m_replan;
    qint64 m_lowDiskThreshold = 2LL * 1024 * 1024 * 1024;
    QString m_engineName;
    int m_ahead = 3;
    bool m_checksInError = true;
    QString m_filePath;

    State m_state = State::Idle;
    PauseReason m_pauseReason = PauseReason::None;
    QString m_serverId;
    QJsonObject m_spec;
    QString m_recordId;
    bool m_shown = false;
    QTimer m_showTimer;
    QTimer m_liveTimer;
    QString m_root;
    QString m_newPath;
    bool m_sameDrive = false;
    bool m_carryLoose = false;
    qint64 m_looseBytes = 0;
    int m_carried = -1;
    int m_stayed = -1;
    QList<Entry> m_entries;
    QList<QJsonObject> m_queued; ///< plans waiting behind this one (M18)
    bool m_connected = true;
    bool m_probeDone = false; ///< the first torrent landed (or the job went past it)
    QDateTime m_startedAt;
    QDateTime m_endedAt;
    QDateTime m_runningSince; ///< for the speed: since the last start or resume
    QDateTime m_lastLandedAt;
    QDateTime m_progressAt; ///< the last sign of progress, for stuck
    // L10: the moving torrent's bytes at its target.
    QString m_liveHash;
    qint64 m_liveBytes = -1;
    qint64 m_liveFirstBytes = -1;
    QDateTime m_liveFirstAt;
    /// #162: its first reading was already its whole size, so its readings mean nothing.
    bool m_liveBlind = false;
    QString m_nearlyFullHash;
    qint64 m_nearlyFullFreeAfter = 0;
    int m_landedWhileAway = 0;
    qint64 m_secondsAway = 0;
    bool m_restored = false; ///< restore() ran and no poll has been applied since
    QDateTime m_savedAt;     ///< from the file, for J4
    QTimer m_saveTimer;
};

} // namespace omaseed::core
