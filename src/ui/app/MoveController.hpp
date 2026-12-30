#pragma once

// MoveController — moving a folder, as the window sees it (board 42, DECISIONS C15, #97).
//
// The core has the parts: FolderTree / FolderModel (the rail's folders), MovePlan (the
// preflight), LooseFiles (the files no torrent owns), MoveJob and MoveFeed (the job). This
// puts them together for the server the window is on and words them for QML:
//
// - `folders`, the rail's group, rebuilt after each poll (a poll that changes nothing changes
//   nothing), with a move's marks on it (F3);
// - plan(), the move sheet's content (S1–S3): every line of the preflight, worded; the file
//   lists it needs (torrents/files) and the walk for loose files (off the main thread) are
//   fetched as it goes, and `planRevision` moves when there is more to read;
// - the job: one MoveJob per server (M18), saved in its file and taken up again at the next
//   start (M13) or when the window comes back to that server; `band` is the band under the
//   hero (J1–J4, T1–T4, E1, L1); `stepFor()` is the Move column's word (J1);
// - the end: one notice (E2) through the hook App gives; the failures' "recheck smallest
//   first, then start the complete ones" (E3) and "retry" (M16).
//
// Every move is a job (board 43, DECISIONS C16, #103): a selection starts one too
// (planSelection(), startSelection(); App::setLocation goes through it), and so do move back
// (planBack(), startBack(), L11) and the failures' retry. A job that isn't a folder's shows
// only after 3 s (L6): one that lands sooner is told by note() (L7), and gives a desktop notice
// only when it showed and ran past a minute or the window was hidden at its end (L8). A move
// started while another runs waits behind it and is checked again when its turn comes (L12).
// The sheet's places (L4): recent destinations per server, the library's folders, the
// categories' folders.
//
// A move that lands goes into the server's MoveHistory (board 45 D7–D8, DECISIONS C18, #133):
// move back stays offered after the summary closes, from the torrent's details, the log and
// the palette (lastMoveOf(), moveLines(), newestMove(), planBackOf(), startBackOf()).
//
// The sheet's half lives in MoveControllerSheet.cpp; the words both use in MoveWords.hpp.

#include "core/CheckReading.hpp"
#include "core/DeleteKeeps.hpp"
#include "core/FolderModel.hpp"
#include "core/FreeSpace.hpp"
#include "core/LooseCarry.hpp"
#include "core/LooseFiles.hpp"
#include "core/MoveHistory.hpp"
#include "core/MoveJob.hpp"
#include "core/MovePlan.hpp"
#include "core/ServerFolder.hpp"
#include "core/engines/EngineFeatures.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace omaseed::core {
class CheckedStart;
class FreeSpaceProbe;
class MoveFeed;
class SyncEngine;
} // namespace omaseed::core

namespace omaseed::app {

class MoveController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(omaseed::core::FolderModel *folders READ folders CONSTANT)
    /// A job the band shows: running, paused, or its summary (not Idle); a quiet one only
    /// once it has run 3 s (C16 L6).
    Q_PROPERTY(bool shown READ shown NOTIFY changed)
    /// A job that is still moving (or would, resumed) and shows: quit asks first (M13, J5).
    Q_PROPERTY(bool active READ active NOTIFY changed)
    /// "folder", "selection", "back", "retry"; "" without a job.
    Q_PROPERTY(QString kind READ kind NOTIFY changed)
    /// "films", "6 torrents", a torrent's name.
    Q_PROPERTY(QString title READ title NOTIFY changed)
    /// L12: the moves waiting behind this one, by title, oldest first.
    Q_PROPERTY(QStringList queued READ queued NOTIFY changed)
    /// "idle", "running", "pausing", "paused", "ending", "carrying", "done", "ended".
    Q_PROPERTY(QString state READ stateName NOTIFY changed)
    Q_PROPERTY(QString root READ root NOTIFY changed)
    Q_PROPERTY(QString newPath READ newPath NOTIFY changed)
    /// The band: kind (accent, yellow, red, green), glyph, headline, line, failedText,
    /// progress (0–1, or -1 for none), actions [{id, text}].
    Q_PROPERTY(QVariantMap band READ band NOTIFY changed)
    /// The job's torrents, in the order they are sent (J1's "show").
    Q_PROPERTY(QStringList jobHashes READ jobHashes NOTIFY changed)
    /// Moves whenever any step or figure changes, for the Move column.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /// J6: "Moving games: 52 %, about 50 min left"; "" without a running job.
    Q_PROPERTY(QString trayLine READ trayLine NOTIFY changed)
    /// J5's line: "212 of 387 moved. Quitting pauses it: …".
    Q_PROPERTY(QString quitLine READ quitLine NOTIFY changed)
    /// Moves when plan() has more to say (a file list or the loose files' walk came in).
    Q_PROPERTY(int planRevision READ planRevision NOTIFY planChanged)
    /// A recheck run (E3) is going: how many are left.
    Q_PROPERTY(int rechecksLeft READ rechecksLeft NOTIFY rechecksChanged)
    /// Moves when the history of finished moves changes (C18 D7–D8): read it again.
    Q_PROPERTY(int historyRevision READ historyRevision NOTIFY historyChanged)

public:
    struct Hooks
    {
        core::SyncEngine *engine = nullptr;
        const core::FreeSpaceProbe *probe = nullptr;
        /// Starts what the job, or a recheck after a move, stopped (DECISIONS C88 PE1).
        core::CheckedStart *checks = nullptr;
        /// Reads the server's save path again if its read failed, for a move that waits on it.
        std::function<void()> readSavePath;
        std::function<qint64()> lowDiskBytes;
        std::function<QString()> serverName;
        /// The server's engine by name ("Transmission"); qBittorrent when empty (C25 K11).
        std::function<QString()> engineName;
        /// One desktop notice: summary, body.
        std::function<void(const QString &, const QString &)> notify;
        /// Tests set the time; the app leaves the system clock.
        std::function<QDateTime()> clock;
        /// L4: a server's recent destinations, newest first, from state.json and back.
        std::function<QStringList(const QString &serverId)> loadRecents;
        std::function<void(const QString &serverId, const QStringList &paths)> saveRecents;
        /// C18 D8: a server's finished moves, from state.json and back.
        std::function<QJsonArray(const QString &serverId)> loadHistory;
        std::function<void(const QString &serverId, const QJsonArray &moves)> saveHistory;
        /// C56 RF6 (#343): where a selection's or a move back's sweep of empty folders stops,
        /// never included; this machine's mount points and the home folder when unset.
        std::function<QStringList()> sweepBounds;
        /// The other saved servers' torrents, as last seen (App::otherUsers, C85 RC1).
        std::function<QList<core::OwnershipTorrent>()> otherUsers;
        /// The line about the saved servers that may use `paths` too, though nothing says whether
        /// (App::unsureText); "" for none.
        std::function<QString(const QStringList &paths)> unsureText;
        /// Where the library's folders are as last read for a selection's shared data.
        std::function<core::FilePlaces()> sharedPlaces;
    };

    explicit MoveController(QObject *parent = nullptr);
    ~MoveController() override;

    void setHooks(Hooks hooks);

    /// The server the window is on now; "" for none (first run, demo). The job of the one it
    /// leaves is saved and let go; that server's file takes it up again on the way back.
    void setServer(const QString &serverId);
    /// The server's finished moves and last destinations read again: a restore of a backup may
    /// have brought them (#394). The job goes on.
    void reloadHistory();
    /// #385 (DECISIONS C70): that server is about to be left, or edited. The moves waiting for its
    /// lists end here; setServer() says so (movesLeft()), once the window is on the next one.
    /// The rechecks one by one end too, said with them.
    void leaveServer();
    QString serverId() const { return m_serverId; }
    /// The server's engine (board 47 §E, C25 K21–K23): where a failed move is learnt, how many
    /// go at once, which checks the sheet runs on the server and how it words them.
    void setFeatures(const core::EngineFeatures &features);

    core::FolderModel *folders() const { return m_folders; }
    core::MoveJob *job() const { return m_job.get(); }

    bool shown() const;
    bool active() const;
    QString stateName() const;
    QString root() const;
    QString newPath() const;
    QString kind() const;
    QString title() const;
    QStringList queued() const;
    QVariantMap band() const;
    QStringList jobHashes() const;
    /// MoveJob's, of the job that runs.
    QStringList stoppedToRun() const;
    QStringList noteStopped(const QStringList &hashes);
    void noteStarted(const QStringList &hashes);
    /// DECISIONS C43 Y6 (#248): `hash`'s save path is omaseed's own move's to change: it is in
    /// the job that runs now (not a held summary, not a queued move), or a job with it ended
    /// within kOwnMoveSeconds. Either holds in the poll that shows the move land, whichever
    /// is told of that poll first (qBittorrent's set location changes save_path only then).
    bool ownsMoveOf(const QString &hash) const;
    static constexpr int kOwnMoveSeconds = 60;
    int revision() const { return m_revision; }
    QString trayLine() const;
    QString quitLine() const;
    int planRevision() const { return m_planRevision; }
    int rechecksLeft() const { return int(m_rechecks.size()) + (m_recheckHash.isEmpty() ? 0 : 1); }
    int historyRevision() const { return m_historyRevision; }
    const core::MoveHistory &history() const { return m_history; }
    /// DECISIONS C45 V11 (`omaseed moves --server`): any server's finished moves as state.json
    /// keeps them (this one's as held), past D8's limits dropped. Read only: nothing is saved.
    core::MoveHistory historyOf(const QString &serverId) const;
    /// C45 V11: the job saved in `serverId`'s file (M13), read with MoveJob::fromJson into a
    /// job with no file path, so nothing is written back; null when it has none. A job paused
    /// to quit reads as running, as it runs again once omaseed is on that server (J5).
    std::unique_ptr<core::MoveJob> savedJobOf(const QString &serverId) const;

    /// C25 (Deluge): a move the engine took and dropped without a word (MoveJob::notMoved):
    /// where it was to go and when omaseed saw it fail. The history keeps only moves made,
    /// and a quiet job's entries go with its strip, so this keeps the last one of each
    /// torrent on this server for the session, for the details' story (#244).
    struct NotMoved
    {
        QString to;
        QDateTime at;
    };
    NotMoved notMovedOf(const QString &hash) const
    {
        return m_notMoved.value(m_serverId + QLatin1Char('\n') + hash);
    }

    /// DECISIONS C61 FT5 (#330's B2): a copy already there that checked short (or whose check
    /// never ended, `stuck`): pointed back at `from`, both copies kept. Kept after the move's
    /// summary closes, until dismissed or "download the rest there"; not across a restart (the
    /// torrent is where it was, working). From the running job too, so a restored one tells.
    struct CopyShort
    {
        QString to;
        QString from;
        int percent = -1; ///< what the check read there; -1 none (stuck, refused)
        bool stuck = false;
        bool back = true; ///< pointed back and checked at `from` (false while that runs)
        QString line;     ///< what went wrong going back, "" for nothing
        QDateTime checkingAt;
        QDateTime at; ///< when it read short
        bool isEmpty() const { return to.isEmpty(); }
    };
    CopyShort copyShortOf(const QString &hash) const;
    /// The story tab's block for it (as TorrentFailure::toMap(), kind "copy"): headline, detail,
    /// advice, actions "copyRest" and "bothFolders"; {} for none.
    Q_INVOKABLE QVariantMap copyShortBlock(const QString &hash) const;
    /// The block's ×: forgotten.
    Q_INVOKABLE void dismissCopyShort(const QString &hash);
    /// FT8: a copy being checked at its target now (the story's "Checking in TO"): where, and
    /// since when; empty `to` for none.
    NotMoved checkingOf(const QString &hash) const;

    // ---- the sheet (S1–S3) ------------------------------------------------------------------

    /// The sheet for moving `root` to `newPath`, with the loose files carried when `carry`.
    /// Keys: title, header, explain, pathRows [{from, to, count}], checks [{kind, glyph, text,
    /// note, hashes}], loose {state, rows, count, bytes}, carryOffered, carryDefault, copiesDefault
    /// (C85 RC1: whether FT4's tick starts on) and `unsure` (the line why it doesn't), blocker,
    /// canMove, moveCount, moveHashes, moveText, queuedBehind.
    Q_INVOKABLE QVariantMap plan(const QString &root, const QString &newPath, bool carry);
    /// S2: every file no torrent owns under `root`, [{path, size, what, kind}], from the last
    /// walk; empty until it has run.
    Q_INVOKABLE QVariantList looseRows(const QString &root) const;
    /// S2's "copy the list": the same, as text.
    Q_INVOKABLE QString looseText(const QString &root) const;
    /// The carried job's loose files that stayed, and why (board 42 L2's "show what stayed").
    Q_INVOKABLE QVariantList carryRows() const;
    /// The same, as text for the clipboard.
    Q_INVOKABLE QString carryText() const;
    /// A picked folder's sentence under the title (C24 H5, board 46; C15 M1's scope line was
    /// F1's): count, bytes on disk, save paths, loose files, its path; while it moves, the move.
    Q_INVOKABLE QString folderLine(const QString &path) const;
    /// The folder a move starts from when nothing is picked: the save path of `hash`.
    Q_INVOKABLE QString folderOf(const QString &hash) const;
    /// Starts the move (or queues it behind the running one, M18). False when the plan
    /// can't move.
    Q_INVOKABLE bool start(const QString &root, const QString &newPath, bool carry);
    /// DECISIONS C28 (#176): the next start (any kind) first deletes these left-out targets,
    /// each only while the plan still finds it an empty file no torrent owns
    /// (MovePlan::replaceable()), then plans again and moves; the move's record keeps what
    /// went (`replaced`), for its line in the log. A start that follows forgets them either way.
    Q_INVOKABLE void replaceNext(const QStringList &paths) { m_replace = paths; }
    /// DECISIONS C45 V18 (#293): who starts the next start (selection, back): "agent" for an
    /// agent's `omaseed do`. It rides in the job's spec (so its file and a queued move keep it)
    /// into the move's record, the story's line and the strip. A start forgets it either way.
    void startNextBy(const QString &by) { m_nextBy = by; }
    /// DECISIONS C61 FT7 (#330): the next start (any kind) uses the copies already at their
    /// targets its plan finds (`useCopies` in its spec): each is pointed there and rechecked
    /// instead of left out. The window's sheet says so when it shows them; `do move` once its
    /// ask has said them. `keepSource` (FT4's tick off, `--keep-source`) keeps every source
    /// copy; otherwise each goes once its copy checks (sourceDeleted()). A start that follows
    /// forgets it either way.
    Q_INVOKABLE void useCopiesNext(bool keepSource)
    {
        m_nextCopies = keepSource ? NextCopies::UseKeep : NextCopies::Use;
    }

    // ---- a selection (board 43, C16) ----------------------------------------------------------

    /// The sheet for moving `hashes` to `newPath` by `rule` ("oneFolder", the default, or
    /// "keepPlaces", L5). The keys of plan(), with `loose` empty, and: savePaths (how many),
    /// commonRoot, ruleOffered (two save paths or more), rule. Its checks speak only when they
    /// have something to say; when all pass, one green line (L3).
    Q_INVOKABLE QVariantMap planSelection(const QStringList &hashes,
                                          const QString &newPath,
                                          const QString &rule);
    /// Starts it as a job (or queues it, L12). The file lists or the server's listings it
    /// needs are fetched first, and it starts once they are in. False when it can't move: the
    /// reason goes out through note().
    Q_INVOKABLE bool
    startSelection(const QStringList &hashes, const QString &newPath, const QString &rule);
    /// L11: the sheet for moving the last job's torrents back, each to where it was. With
    /// `carry` (the sheet's tick, C32 D19), the loose files the move carried go back too: the
    /// sheet's `carryBack` {text, note, rows [{name, detail, verdict, kind}], count, total}
    /// says which, `moveText` counts them, `footNote` names the list.
    Q_INVOKABLE QVariantMap planBack(bool carry = true);
    Q_INVOKABLE bool startBack(bool carry = true);

    // ---- after the summary closes (board 45 D7–D8, C18, #133) --------------------------------

    /// The move back of a finished move in the history, `only` one of its torrents when given
    /// (the details' "this one only"). The sheet's words, as planBack()'s; a torrent not where
    /// that move put it stays, named with the later move that took it ("move that one back
    /// first": a check line's `backFirst`) or as moved outside omaseed.
    /// `carry` as planBack()'s; "this one only" carries no loose files (C32 D19).
    Q_INVOKABLE QVariantMap planBackOf(const QString &id,
                                       const QString &only = QString(),
                                       bool carry = true);
    Q_INVOKABLE bool
    startBackOf(const QString &id, const QString &only = QString(), bool carry = true);
    /// Its torrents still where that move put them: the ones a move back takes.
    QStringList goingBack(const QString &id) const;
    /// The torrent's last move while the history keeps it, for its details: id, title, when,
    /// from, to, others (the other torrents in it), carried ("loose files too" or ""), canBack
    /// (some of the move can go back), canBackThis (this one can); {} for none.
    Q_INVOKABLE QVariantMap lastMoveOf(const QString &hash) const;
    /// The newest move, for the palette's "undo last move": id, title, when, where, count,
    /// canBack; {} for none.
    Q_INVOKABLE QVariantMap newestMove() const;
    /// The history as log lines, oldest first: at (seconds), message, id.
    QVariantList moveLines() const;
    /// L4: places for the field, `typed` narrowing them: [{path, kind (recent, folder,
    /// category), count, name}], recent first.
    Q_INVOKABLE QVariantList places(const QString &typed) const;
    /// L12: drops the `index`th move waiting behind this one.
    Q_INVOKABLE void dropQueued(int index);

    // ---- the job's controls --------------------------------------------------------------

    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void end();
    Q_INVOKABLE void keepWaiting();
    Q_INVOKABLE void closeSummary();
    /// J1: the Move column's word for `hash`: {text, glyph, kind (ok, bad, busy, dim)}, empty
    /// when it isn't in the job.
    Q_INVOKABLE QVariantMap stepFor(const QString &hash) const;
    /// The failed ones, smallest first (E1).
    Q_INVOKABLE QStringList failedHashes() const;
    /// "details": the record as text (old and new path of each, the failures with their log
    /// lines), for the sheet and for c.
    Q_INVOKABLE QString detailsText() const;
    /// E3: the rows of "recheck these", smallest first: [{hash, name, bytes, starts, then,
    /// hybrid, why}]; `starts` when it was running when the job sent it (DECISIONS C20, #138).
    /// A hybrid is not rechecked (C21): `hybrid`, its `then` "not rechecked" and `why` the
    /// line that says why.
    Q_INVOKABLE QVariantList recheckRows(const QStringList &hashes) const;
    /// E3: recheck `hashes` one at a time, smallest first; each that comes out complete
    /// starts, if it was running when the job sent it (C20); the others stay stopped. Hybrids
    /// are left out (C21).
    Q_INVOKABLE void recheckSmallestFirst(const QStringList &hashes);
    /// The same on rows recheckRows() gave earlier, as they said: the sheet's, read when it
    /// opened, so a move again started from it since (which replaces the job) changes nothing.
    Q_INVOKABLE void recheckListed(const QVariantList &rows);
    /// M16 "retry": the failed ones again to the place the job meant for them, as a job of
    /// their own (C16 L9).
    Q_INVOKABLE void retryFailed();
    /// C21: one failed torrent (a hybrid the recheck leaves out) again to the job's target
    /// for it, as retry does. False when it can't start (the reason goes out through note()).
    Q_INVOKABLE bool moveAgain(const QString &hash);
    /// C21: one failed torrent back to where it was before the job, as move back does.
    Q_INVOKABLE bool moveFailedBack(const QString &hash);

    /// J5's "pause and quit" (and any quit): saved now, started again at the next launch.
    Q_INVOKABLE void pauseForQuit();
    /// Writes the job's file now (the app's last breath).
    void saveNow();

Q_SIGNALS:
    void changed();
    void planChanged();
    void rechecksChanged();
    /// L7: a quiet move landed ("2 moved to /srv/media/games"), or didn't (`failed`: the
    /// torrents it is about); also a move that couldn't start, and a queued one dropped.
    void note(const QString &text, const QStringList &hashes, bool failed);
    /// DECISIONS C18 D1–D3 (board 45 §2): the same quiet move for the strip, as
    /// core::ActionOutcome's fields by name (`action` "move" or "moveBack", `hashes`,
    /// `failedHashes`, `name`, `failedName`, `target`, `cause`, `details`).
    void outcome(const QVariantMap &outcome);
    /// #385: moves that ended with their server before they started, and rechecks left, as the
    /// strip's words (ActionOutcomes::reportWords()): no marks, the rows are another server's by
    /// now.
    void movesLeft(const QVariantMap &words);
    void historyChanged();

private:
    void attachJob();
    void detachJob();
    void rebuildFolders();
    void scheduleFolders();
    void updateMarks();
    void onJobChanged();
    void onFinished();
    /// C18 D1: a quiet move's outcome for the strip (see outcome()).
    QVariantMap quietOutcome(const core::MoveJob::Summary &summary,
                             const QString &cause,
                             const QString &details) const;
    void onPausedItself(core::MoveJob::PauseReason reason);
    void onCarryWanted();
    /// #377: file lists the carry needs first: read again since it was wanted, a list that
    /// can't be read a few times more; with none of it, the carry runs and takes nothing.
    void onCarryLists(const QString &serverId, const QStringList &unlisted, bool stopped);
    void forgetCarryLists();
    void onCarryRan(const QString &serverId,
                    const QString &root,
                    const QString &from,
                    const QString &to,
                    const core::LooseCarry::Result &result);
    QString carryFilePath() const;
    bool
    loadCarry(const QString &root, QString *from, QString *to, QList<core::CarryFile> *files) const;
    void stopCarry();
    void onSynced();
    void bump();

    QList<core::Torrent> library() const;
    QString mountRootOf(const QString &serverPath) const;
    /// What a walk for loose files compares with, gathered on the main thread.
    struct LooseAsk
    {
        QString folder;                   ///< the folder walked, on this machine
        QStringList owned;                ///< what the torrents own (M9)
        QStringList folders;              ///< it and every save path, for FilePlaces
        QHash<QString, QString> unlisted; ///< torrents without a folder of their own whose
                                          ///< list isn't in: hash → save path here
    };
    /// A list read before `since` may miss a file renamed after it: not in either (#377).
    LooseAsk looseAsk(const QString &folder, const QDateTime &since) const;
    struct LooseAnswer
    {
        core::LooseFiles::Result result; ///< not complete while `unlisted` meets the folder
        core::FilePlaces places;
        QStringList unlisted; ///< those that do: any file there could be theirs (#376)
    };
    /// The walk (LooseFiles::scan) by where the files really are (#397). On a worker.
    static LooseAnswer walkLoose(const LooseAsk &ask, const QDateTime &now);
    QStringList ownedLocalPaths() const;
    /// Those not read yet, and those read before `since` when it is given.
    void fetchFiles(const QStringList &hashes, const QDateTime &since = {});
    bool canAsk() const; ///< there is a server to ask
    // C16 L13 (#102): a server whose disks this machine can't see answers for them.
    QStringList ownedServerPaths(const QString &root) const;
    QStringList foldersToList(const QString &root) const;
    core::LooseFiles::OnServer looseOnServer(const QString &root) const;
    void fetchListings(const QStringList &folders);
    /// K23: free space read on the server for `folders` (EngineFeatures::roomOnServer).
    void fetchRoom(const QStringList &folders);
    /// The probe the plans read: App's, with what the server read for folders (K23).
    core::FreeSpaceProbe planProbe() const;
    /// Whether a room the server is asked for is still on its way, for one of `folders`.
    bool roomPending(const QStringList &folders) const;
    void scanLoose(const QString &root);
    core::MovePlan makePlan(const QString &root, const QString &newPath, bool carry) const;
    /// A job's spec (kind, title, hashes, rule, newPath, targets, expectedAt; a folder's root
    /// and carry) as a plan.
    core::MovePlan planFor(const QJsonObject &spec) const;
    /// Fetches what planFor(spec) still needs; true while something is on its way.
    bool fetchFor(const core::MovePlan &plan);
    QVariantMap selectionWords(const core::MovePlan &plan, const QJsonObject &spec);
    /// `unsure`: copiesUnsure().
    QVariantList checkLines(const core::MovePlan &plan,
                            const QString &newPath,
                            const QString &name,
                            const QString &unsure);
    /// C85 RC1: MovePlan::Input::usedElsewhere for `hashes`, by `places` where they are read.
    QHash<QString, QStringList> usedElsewhere(const QStringList &hashes,
                                              const core::FilePlaces &places) const;
    /// C85 RC1: the line that has FT4's tick start off, about the source copies `plan` would
    /// delete; "" while it starts on.
    QString copiesUnsure(const core::MovePlan &plan) const;
    QJsonObject
    selectionSpec(const QStringList &hashes, const QString &newPath, const QString &rule) const;
    QJsonObject backSpec() const;
    /// C18 D7: a history record's move back, `only` one torrent when given.
    QJsonObject backSpecOf(const QString &id, const QString &only) const;
    /// C32 D19: a move back of `record` carries back what it carried (`carryFrom`, `carryTo`,
    /// `carryFiles`: LooseCarry::backList() now, `carry` when one can go), when this machine
    /// sees the disks.
    void addCarryBack(QJsonObject *spec, const core::MoveRecord &record) const;
    /// The sheet's words for that (planBack()'s `carryBack`), {} when there is nothing to carry.
    QVariantMap carryBackWords(const QJsonObject &spec);
    /// Where the job's loose files are carried from and to (a move back's run the other way).
    QString carrySource() const;
    QString carryTarget() const;
    /// The library's save path by hash, for MoveHistory::check().
    QHash<QString, QString> savePaths() const;
    /// The record of the job that ran last (by its start), "" for none.
    QString recordIdOfJob() const;
    /// The job landed: its record into the history, or a move back out of it.
    void recordFinished();
    /// DECISIONS C61 FT8 (#330's B2): a source copy's delete, into a used copy's record.
    static void applyDeleted(core::UsedCopy &copy, const core::DeleteKeeps::SourceDeleted &result);
    /// The same, once the record exists: the delete may answer after the move ended.
    void noteCopyDeleted(const QString &hash, const core::DeleteKeeps::SourceDeleted &result);
    /// DECISIONS C61 FT8 (#330): the journal's line for a copy used, `result` its source
    /// copy's delete (null: kept, as asked or for a sharer).
    static void journalCopyUsed(const core::MoveJob::Entry &entry,
                                const core::DeleteKeeps::SourceDeleted *result);
    /// M17 (#203): the folders the torrents' own move left empty at its source, removed.
    void removeEmptied();
    void saveHistory();
    bool startSpec(const QJsonObject &spec);
    /// C28 (#176): deletes those of `paths` that `plan` finds replaceable; what went.
    QStringList removeReplaced(const core::MovePlan &plan, const QStringList &paths) const;
    void tryPending();
    /// The strip and the note for a move dropped before it started, `why` it was.
    void sayDropped(const QString &title, const QString &why);
    /// The queued move's plan now (MoveJob::setReplan): nothing while what it needs is read.
    std::optional<QJsonObject> replan(const QJsonObject &spec);
    QString m_dropWhy; ///< why replan() just dropped one, when not for its torrents
    void rememberDestination(const QString &path);
    void closeQuietSummary();
    /// The job's summary goes, and the next queued move starts; both once sourcesDue() is over.
    void forgetSummary();
    /// A shown job's summary is kept while the next move runs under it, unseen (#105).
    void holdSummary();
    bool holding() const;
    /// The job's record (or its held summary's): `hash` was running when the job sent it.
    bool wasRunning(const QString &hash) const;
    QJsonObject retrySpec() const;
    /// C21: retrySpec() for `hash` alone, or (`back`) that torrent to where it was.
    QJsonObject failedSpec(const QString &hash, bool back) const;
    bool noticeWanted() const;
    QDateTime now() const;
    QString serverName() const;
    /// "qBittorrent", "Transmission": who moves, in the words (C25 K11).
    QString engineName() const;
    void recheckNext();
    /// It is stopped, checked and started (when it `ran`) by Hooks::checks.
    void recheckStopped(const QString &hash, std::optional<bool> ran);

    QPointer<core::FolderModel> m_folders;
    Hooks m_hooks;
    QString m_serverId;
    QHash<QString, NotMoved> m_notMoved; ///< by server id, a line break, then the hash
    /// C61 FT5: copyShortOf()'s, the same way; an empty one is a dismissal.
    QHash<QString, CopyShort> m_copyShorts;
    CopyShort copyShortFrom(const core::MoveJob::Entry &entry) const;
    void refreshCopyShorts();
    std::unique_ptr<core::MoveJob> m_job;
    std::unique_ptr<core::MoveFeed> m_feed;
    QTimer m_foldersTimer;
    int m_revision = 0;
    int m_planRevision = 0;
    QStringList m_recents;       ///< L4, the server's, newest first
    core::MoveHistory m_history; ///< C18 D7–D8, the server's
    int m_historyRevision = 0;
    /// ownsMoveOf(): by server id, a line break, then the hash → when its job ended.
    QHash<QString, QDateTime> m_ownMoveEndedAt;
    QList<QJsonObject> m_pending; ///< starts waiting for lists, listings or the disks, in order
    QStringList m_left;           ///< leaveServer()'s, by title, for setServer() to say
    int m_rechecksCut = 0;        ///< and how many rechecks it ended
    void sayLeft();
    QStringList m_replace;  ///< C28 (#176): replaceNext()'s, for the next start
    QString m_nextBy;       ///< C45 V18: startNextBy()'s, for the next start
    QDateTime m_restoredAt; ///< J4's line shows for a while after a restore
    /// DECISIONS C61: useCopiesNext()'s, for the next start.
    enum class NextCopies { No, Use, UseKeep };
    NextCopies m_nextCopies = NextCopies::No;
    /// Puts useCopiesNext()'s into `spec` and forgets it; whether it uses copies.
    bool takeCopies(QJsonObject &spec);
    /// C61 FT3, FT6: the source copies of the job's checked copies whose sharers in the move
    /// have all passed, deleted (DeleteKeeps::deleteSource); after copyChecked, copyShort.
    void deleteCopiedSources();
    /// Those due now, one at a time through deleteSourceOf().
    QStringList dueSources() const;
    bool sourceOwed(const core::MoveJob::Entry &entry) const; ///< to delete, no answer yet
    /// #388: the ended job still has a source copy to delete, or a copy to see to its end: its
    /// summary, and the move after it, wait for that.
    bool sourcesDue() const;
    /// Closes the summary that waited (m_closeDue) once nothing holds it.
    void closeWaiting();
    bool closeHeldBack() const;
    bool m_closeDue = false;
    void deleteSourceOf(const QString &hash);
    /// FT8: the summary's parts for the copies (used, bytes deleted, what stayed and why).
    QStringList copySummary(const core::MoveJob::Summary &summary) const;
    /// FT5: the summary's red line for the copies that checked short; "" for none.
    QString copyShortText() const;
    QSet<QString> m_deletingSource; ///< deleteSourceOf()'s, running
    /// What each source delete did (or why it didn't), by hash, for the summary (FT3, FT6).
    QHash<QString, core::DeleteKeeps::SourceDeleted> m_sourceDeleted;
    /// C95 DM1: a source delete refused for a folder that didn't answer isn't over yet.
    struct SourceRetry
    {
        int looks = 0;
        QDateTime next; ///< not before this
    };
    QHash<QString, SourceRetry> m_sourceRetries;
    void forgetSourceDeletes();

    // A shown job's summary, as it read at its end, kept while the move after it runs unseen
    // (L6, L12): the band and its actions read it until it is closed or the job under it
    // shows. Not saved: a restart forgets it.
    struct Held
    {
        QVariantMap band;
        QString kind;
        QString title;
        QString state;
        QString root;
        QString newPath;
        QString details;
        QStringList hashes;
        QStringList failed;
        QSet<QString> running; ///< MoveJob::Entry::wasRunning, for the recheck (C20)
        QVariantList carryRows;
        QHash<QString, QVariantMap> steps;
        QJsonObject back;
        QJsonObject retry;
    };
    std::optional<Held> m_held;

    // M17: the loose files' carry, run off the main thread after the torrents.
    std::shared_ptr<std::atomic_bool> m_carryStop;
    std::shared_ptr<std::atomic_bool> m_carryRunning;
    bool m_carryPaused = false;
    /// #377: what the carry waits for before it takes a file: the server's first answer (a
    /// restart: no torrent is known before it), or file lists.
    enum class CarryWait { None, Sync, Lists };
    CarryWait m_carryWait = CarryWait::None;
    QDateTime m_carrySince; ///< the file lists it trusts are read after this
    int m_carryTries = 0;
    bool m_carryBlind = false; ///< it runs with a list missing: takes nothing
    bool m_synced = false;     ///< this server answered since setServer() or an edit
    /// #388: whether omaseed sees the server's disks isn't known yet: its free space and save
    /// path come after its first answer. Given up after a while (disksNeverKnown()).
    bool disksUnknown() const;
    bool disksNeverKnown() const;
    /// The server has said what tells it. A full default drive (0 free) has; a 0 this machine's
    /// own reading disputes only once it was said a few times (#407, DECISIONS C86 FD1).
    bool disksSaid() const;
    /// Transmission with its default folder missing: no figure will tell whether its disks are
    /// seen, for as long as it is, so the names are checked at each destination instead, for a
    /// new move and a queued one alike (DECISIONS C85 RC3).
    bool defaultFolderMissing() const;
    /// The server has said that it has no figure for its default folder.
    bool noFigureSaid() const;
    /// MovePlan::Input::checksTargets and what it needs, while defaultFolderMissing().
    void checkTargets(core::MovePlan::Input *input) const;
    /// disksUnknown() for a move not started yet: planChanged says when it is over. A default
    /// folder that isn't there (-1) tells nothing of the disks, and nothing more would come.
    bool awaitDisks();
    QString namesUnchecked() const; ///< why one is dropped when it is given up
    void disksAnswered();           ///< the end of that wait, known or given up
    bool m_disksWait = false;       ///< something waits in awaitDisks(), or for a target's room
    int m_blindAnswers = 0;         ///< the server's answers without them, as m_synced
    core::LooseCarry::Progress m_carryProgress;
    QDateTime m_carryStartedAt;
    qint64 m_carryStartBytes = -1;
    core::LooseCarry::Result m_carryResult;
    bool m_carryDone = false;

    // EngineClient::files, by hash: the names below the save path (for torrents added without a
    // subfolder). Kept for the server it was read from.
    QHash<QString, QStringList> m_files;
    QSet<QString> m_filesUnread;         ///< #376: of those, the lists the server didn't give
    QHash<QString, QDateTime> m_filesAt; ///< when each was asked for (#377)
    /// The same lists with sizes and progress (DECISIONS C61 FT1: a copy already there is
    /// compared file by file). Filled with m_files.
    QHash<QString, QList<core::ContentFile>> m_contents;
    QSet<QString> m_filesPending;

    // EngineClient::folderContent, by folder as the server writes it (C16 L13, #102), for a server
    // whose disks this machine can't see. Kept for the server it was read from; read again in
    // the background once a minute old, the old listing standing until the new one is in.
    QHash<QString, core::ServerFolder> m_serverFolders;
    QHash<QString, QDateTime> m_serverFoldersAt;
    QSet<QString> m_listingsPending;
    bool m_serverLists = true; ///< false once the server said it can't list folders
    // K23: free space the server read, by folder as it writes it: {bytes, the folder read}.
    QHash<QString, QPair<qint64, QString>> m_serverRoom;
    QHash<QString, QDateTime> m_serverRoomAt;
    QSet<QString> m_serverRoomUnread; ///< of those, the ones it didn't say when last asked
    QSet<QString> m_roomPending;
    core::EngineFeatures m_features;

    struct LooseWalk
    {
        QString root;
        QString local;
        QDateTime at;
        bool running = false;
        core::LooseFiles::Result result;
        core::FilePlaces places; ///< #397: where the library's folders really are
    };
    QHash<QString, LooseWalk> m_loose; ///< by root
    int m_walkSerial = 0;

    // E3: the recheck run.
    QStringList m_rechecks;
    QSet<QString> m_recheckStarts; ///< the ones that start once complete (C20)
    QString m_recheckHash;
    bool m_recheckSeenChecking = false;
    int m_recheckPolls = 0;
    bool m_recheckStopped = false;    ///< Hooks::checks has it
    bool m_recheckAsksRan = false;    ///< whether it ran was asked, no answer yet
    core::CheckReading m_recheckRead; ///< its stuck clock (#418)
};

} // namespace omaseed::app
