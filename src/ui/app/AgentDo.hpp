#pragma once

// AgentDo — the app's side of `omaseed do` (DECISIONS C45 V14, V15; C50 GT3, GT5, GT8): the
// options read, every check made before anything runs, then the act through App as the window
// runs it, answered once the server has.
//
// The order (each a whole-call failure, nothing run):
// 1. the options (usage); `list` answers the gate's lines as they stand, whatever it says;
// 2. a demo acts on nothing (not-allowed; PLAN Q15);
// 3. the gate (AgentGate::decide): never, not-allowed (reads off, or the kind's line off);
// 4. an action not in this build yet (usage);
// 5. the server, as the reads check it: --server, not-current, first-sync, unreachable;
//    the call belongs to that server: switched or edited since, by the ask's allow or halfway
//    through, it ends not-current and nothing more is sent (DECISIONS C70);
// 6. every torrent matched (unknown-torrent, ambiguous) and checked for its action
//    (start-here, dismiss, resume: refused, with why);
// 7. --dry-run answers what would happen; ask opens the `omaseed · agent` window (AgentAsk,
//    V17) and, once allowed there, makes every check again before it runs (a setting turned
//    off meanwhile wins); allow runs it.
//
// Moves (#293, C45 V14, V15): `move --to FOLDER` and `move-back MOVE` plan as the window's move
// sheet does (MoveController, C15/C16: room, names there) and wait for the plan's every check;
// one that blocks is refused with the sheet's words, else they ask (never allow, C50 GT3) with
// where to, how much and the room. Allowed, the job starts (or queues, L12) and the word
// answers at its start with the job's id; the job, its record and the story say "by an agent".
//
// A move paused for room (#325, C56 RF7): `move-resume MOVE` and `move-end MOVE`, the band's
// own resume and end (MoveController), on the running move whose id `omaseed moves` gives, only
// while it is paused for room; under the Moves line, always asked.
//
// Locate (#294, C50 GT2), a fix: `locate --to FOLDER` re-points torrents whose files are
// missing at a folder this machine sees, once each wanted file is found there by its relative
// path and size (LocateCheck), then rechecks them; a short find is not-found, nothing run.
//
// The fixes here: retry, start-here (a start, for a torrent the engine stopped after a failed
// move; on an engine that pauses on error, recheck first), recheck, reannounce, dismiss, and
// pause and resume (C36 M10's hold, the whole server).
//
// Remove (#295, C50 GT1, GT6): `remove <hash…>`, the torrent only, never its files (the CLI
// takes no --delete-files), and only one whose files are gone: the engine says so, and where
// omaseed sees the disk none of its files is at its save path (LocateCheck::present); else
// not-removable. It always asks. Allowed, each torrent is kept first (App::keepRemoved, 30
// days to add back); a keep that fails refuses the remove.
//
// Delete (C53): `delete <hash…>`, a torrent and its files, for good. Refused (`shares-files`,
// with the other torrents named) while a torrent outside the delete uses the same files, as
// the window's delete confirm finds them (docs/26, App::sharedData). It always asks; nothing
// is kept to add back.
//
// Stop, start and the queue's order (C54 QD1, QD2), fixes: `stop` and `start` as the window's
// (start through the queue, never forced); stop leaves a checking or moving torrent alone, so a
// recheck is never cut short. `top`, `bottom`, `up`, `down` need the server's queueing on; top
// and bottom keep the order given. What each leaves alone is skipped[], not an error.
//
// Queueing (C54 QD3): `queueing on|off` with any of the limits, qBittorrent's one named
// setting. It reads the preferences again, always asks with each value now → after, and writes
// only the keys that change (queueing_enabled with them) through app/setPreferences, as
// Settings › qBittorrent › Queue does. Nothing to change answers done, already. Transmission
// and Deluge: not-offered, with what that engine has.
//
// A plan (#296, C50 GT4, GT5): `{plan: TEXT}`, the file's text as the CLI read it; see
// AgentDoPlan.cpp. Its lines run through proceed with two keys only the app itself sets
// (`probe`: answer the ask's map instead of opening it, or `runs` where Settings allows the line
// now, acting on nothing either way; `inPlan`: a line Settings allowed that
// would ask now is refused, not asked); the bus refuses both.

#include "core/DeleteKeeps.hpp"
#include "core/IncomingRoom.hpp"
#include "core/LandingFiles.hpp"
#include "core/MoveHistory.hpp"
#include "core/ProcParent.hpp"
#include "core/ServerSession.hpp"
#include "core/engines/DetailsData.hpp"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <optional>

namespace omaseed::app {

class App;
class AgentService;

class AgentDo : public QObject
{
    Q_OBJECT

public:
    using Reply = std::function<void(const QString &json)>;

    AgentDo(App *app, AgentService *service);

    /// `options` as the Agent interface's Do got them; `reply` is called exactly once.
    void run(const QString &options, uint callerPid, const Reply &reply);

    /// The folder standing for /proc, where the caller's parent is read (V17); a test's own.
    void setProcRoot(const QString &root) { m_procRoot = root; }

    /// #325, C56 RF7: a move's room per destination drive, from its plan's `landing`, summed
    /// by core::IncomingRoom with the server's pre-allocation and what is promised there.
    QJsonArray roomOf(const QVariantList &landing) const;
    /// C56 RF7: one summed drive as JSON: {drive, needs, room, keep, lines (a plan's, from 1),
    /// free, promised, onDisk, fullSize, growing, preallocated, seen, over, hashes}; room and
    /// free -1 where this machine can't see the drive.
    static QJsonObject roomJson(const core::IncomingRoom::Drive &drive);
    /// C56 RF7: roomJson's fields back as one landing (line `line`), for a plan's sum.
    static core::IncomingRoom::Incoming incomingOf(const QJsonObject &drive, int line);
    /// #325: whether what lands on `drive` overfills it (needs more than its room).
    static bool overfills(const QJsonObject &drive);
    /// #325: "no room on D: needs X at full size (…), has Y free and keeps Z free".
    static QString noRoomWords(const QJsonObject &drive);
    /// #320: "A would go to F and its files with it, from under B (staying in G)": a move's
    /// torrent and `with[]`, the ones sharing its files ({name, folder}, or {name, line, to}
    /// for one another line of the plan moves).
    static QString splitWords(const QString &name, const QString &to, const QJsonArray &with);
    /// #320: the refusal's message, from each torrent's splitWords; `back`: a move back's.
    static QString splitMessage(const QStringList &words, bool back = false);
    /// #324: "3 left out: their folder is already there", from a move's `skipped`.
    static QString leftOutWords(const QJsonArray &skipped);
    /// C56 RF5 (#341): the torrents a move (or a plan's moves) would land on one file, each
    /// once: {hash, name, code `lands-on-same-file`, message, to, path, line (a plan's, from
    /// 1), with[] {hash, name, tracker, folder, to, path, line}}.
    QJsonArray sameFileRefused(const QList<core::LandingFiles::Landing> &landings,
                               const QList<core::LandingFiles::Clash> &clashes) const;
    /// C56 RF5: the refusal's message, from each torrent's own.
    static QString sameFileMessage(const QStringList &words);
    /// C56 RF5: `hashes` as a move to `to` (plan line `line`, -1 for none) lands them.
    QList<core::LandingFiles::Landing>
    landingsOf(const QStringList &hashes, const QString &to, int line) const;
    /// C56 RF5: which of `landings` meet on a file, with the file lists fetched as the shared
    /// files' check fetches them; `*pending` while one is awaited (sharedFilesLoaded).
    core::LandingFiles::Result landingClashes(const QList<core::LandingFiles::Landing> &landings,
                                              bool *pending) const;
    /// Calls `again` once, when the file lists the shared-files check asked for are in, or half a
    /// second from now; `came`: some came since, so the wait goes on however many there are.
    void awaitSharedLists(const std::function<void(bool came)> &again);

private:
    /// Who called (V17), and the server it called about: every step after a wait asks
    /// switched() first (#385, DECISIONS C70).
    struct Caller : core::ProcParent::Caller
    {
        core::ServerSession session;
        QString server; ///< its name
    };
    /// Whether that server was left since; the failure (`not-current`) is replied then.
    static bool switched(const Caller &caller, const Reply &reply);
    static QString switchedWords(const QString &server);

    /// The checks and the act; `asked` once the person allowed it in the window.
    void proceed(const QString &options, const Caller &caller, const Reply &reply, bool asked);
    /// The person's answer in the `omaseed · agent` window (V17), then the act once allowed
    /// (proceed again, `asked`); refused, unanswered or another ask open, the answer says so.
    void askFirst(const QString &json,
                  const Caller &caller,
                  const Reply &reply,
                  const QString &action,
                  const QString &subject,
                  const QVariantMap &request);
    /// A move or a move back (#293): planned, checked, asked, started. #320: a move of a
    /// torrent whose files another torrent outside it uses is refused first (`splits-shared`),
    /// as the window asks to move both, and so is a move back (#417); `tries` counts the waits for
    /// the file lists that needs.
    void proceedMove(const QString &json,
                     const Caller &caller,
                     const Reply &reply,
                     bool asked,
                     bool dryRun,
                     const QString &action,
                     const QStringList &hashes,
                     const QString &to,
                     const QString &moveId,
                     int tries = 0);
    /// #325 (C56 RF7): move-resume and move-end on the running move `moveQuery` paused for room
    /// (T3), as its band's resume and end: checked, always asked, then MoveController's own.
    void proceedRoomChoice(const QString &json,
                           const Caller &caller,
                           const Reply &reply,
                           bool asked,
                           bool dryRun,
                           const QString &action,
                           const QString &moveQuery);
    /// #320: the failure of a move that would take shared files from under a torrent left
    /// outside it (`splits-shared`, exit 5): `failed[]` and `refused[]` name each torrent with
    /// `with[]`, the ones sharing its files, and where they are. #417: a move back gives its
    /// record (`back`), and each torrent says where it would go (`to`).
    QString splitsShared(const QVariantList &sharing,
                         const QString &to,
                         const core::MoveRecord *back) const;
    /// C56 RF5 (#341): the failure of a move whose torrents would land on one file
    /// (`lands-on-same-file`, exit 5), each named with the others and the path.
    QString landsOnSameFile(const QList<core::LandingFiles::Landing> &landings,
                            const QList<core::LandingFiles::Clash> &clashes,
                            const QString &to) const;
    /// A locate (#294, C50 GT2): the checks that need no disk, then every torrent's file list
    /// read from the server, then locateFound.
    void proceedLocate(const QString &json,
                       const Caller &caller,
                       const Reply &reply,
                       bool asked,
                       bool dryRun,
                       bool asks,
                       const QStringList &hashes,
                       const QString &to);
    /// The find in `localTo` (LocateCheck) on each torrent's `files`, then the dry run's
    /// answer, the ask, or the re-point and the recheck.
    void locateFound(const QString &json,
                     const Caller &caller,
                     const Reply &reply,
                     bool asked,
                     bool dryRun,
                     bool asks,
                     const QStringList &hashes,
                     const QString &to,
                     const QString &localTo,
                     const QHash<QString, QList<core::ContentFile>> &files);
    /// A remove (#295, C50 GT1): the engine's word that the files are gone, then every
    /// torrent's file list read from the server, then removeChecked.
    /// C53: a torrent with its files; board 26's shared-data guard first (`tries`: how many
    /// times it waited for the file lists that guard needs).
    void proceedDelete(const QString &json,
                       const Caller &caller,
                       const Reply &reply,
                       bool asked,
                       bool dryRun,
                       const QStringList &hashes,
                       int tries);
    /// C56 RF2 (#346): the delete once its folders are checked (`check`): what else is in
    /// them is named and kept. Then each torrent's file list for RF3's measure.
    void deleteChecked(const QString &json,
                       const Caller &caller,
                       const Reply &reply,
                       bool asked,
                       bool dryRun,
                       const QStringList &hashes,
                       qint64 bytes,
                       const core::DeleteKeeps &check);
    /// C56 RF3: the delete once every torrent's file list is read (`files` empty when omaseed
    /// doesn't see a torrent's folder): what it frees by allocated bytes, with the files'
    /// size beside it when they differ; then the dry run's answer, the ask, or the delete.
    void deleteMeasured(const QString &json,
                        const Caller &caller,
                        const Reply &reply,
                        bool asked,
                        bool dryRun,
                        const QStringList &hashes,
                        qint64 bytes,
                        const QHash<QString, QList<core::ContentFile>> &files,
                        const core::DeleteKeeps &check);
    /// C54 QD1, QD2: stop, start, top, bottom, up, down. The queue's order is refused while
    /// queueing is off (queueing-off); the torrents left alone go in skipped[] with why
    /// (checking, moving, already, not-queued); then the dry run's answer, the ask, or the act
    /// (top and bottom in the order given).
    void proceedQueue(const QString &json,
                      const Caller &caller,
                      const Reply &reply,
                      bool asked,
                      bool dryRun,
                      bool asks,
                      const QString &action,
                      const QStringList &hashes);
    /// C54 QD3: qBittorrent's preferences read again, then the dry run's answer, the ask
    /// (always: each value now → after), or the values written through app/setPreferences.
    void proceedQueueing(const QString &json,
                         const Caller &caller,
                         const Reply &reply,
                         bool asked,
                         bool dryRun,
                         const QJsonObject &wanted);
    /// The same once the preferences are read (`error` "" when they were).
    void queueingRead(const QString &json,
                      const Caller &caller,
                      const Reply &reply,
                      bool asked,
                      bool dryRun,
                      const QJsonObject &wanted,
                      const QString &error);
    /// C56 RF4: board 26's sharers that stay (outside `hashes` and a plan's `planGoing`) are
    /// read first (`tries`: how many times it waited for the file lists they need); a torrent
    /// that doesn't say its files are gone goes on only when it has such a sharer.
    void proceedRemove(const QString &json,
                       const Caller &caller,
                       const Reply &reply,
                       bool asked,
                       bool dryRun,
                       const QStringList &hashes,
                       int tries);
    /// Where omaseed sees the disk, none of the files at the save path (LocateCheck::present)
    /// but those another torrent downloads (RF3) or a sharer that stays seeds (RF4, `sharers`:
    /// hash → its sharers; `leaving`: what goes with it); then the dry run's answer, the ask
    /// (always, GT1), or the keep (GT6) and the remove.
    void removeChecked(const QString &json,
                       const Caller &caller,
                       const Reply &reply,
                       bool asked,
                       bool dryRun,
                       const QStringList &hashes,
                       const QHash<QString, QList<core::ContentFile>> &files,
                       const QStringList &leaving,
                       const QHash<QString, QStringList> &sharers);
    /// Keeps `hashes` one after another (App::keepRemoved), then removes them; the first keep
    /// that fails refuses the whole remove, and what was kept for it goes. `keptFor`: C56 RF4's
    /// sharers of each torrent whose files stay, for the answer.
    void keepThenRemove(const Caller &caller,
                        const Reply &reply,
                        bool asked,
                        const QStringList &hashes,
                        int plan,
                        const QHash<QString, QJsonArray> &keptFor);
    struct KeepRun;
    void keepNext(const std::shared_ptr<KeepRun> &run);
    /// MoveController's plan (`make`), once it has every check in (`pending` false), or after
    /// a while with what it has: `done` gets it.
    void whenPlanned(const std::function<QVariantMap()> &make,
                     const std::function<void(const QVariantMap &)> &done);
    /// The ask's map for a move: its torrents, where, how much and the room (C45 V17).
    QVariantMap moveRequest(const QString &action,
                            const QVariantMap &words,
                            const QString &to,
                            const QString &moveId,
                            const Caller &caller) const;
    /// The caller's part of an ask's map (word, parent, when).
    static void addCaller(QVariantMap *request, const Caller &caller);

    /// The `omaseed · agent` window's map for one act (AgentAsk's `request`).
    QVariantMap askRequest(const QString &action,
                           const QStringList &hashes,
                           const QString &serverName,
                           const Caller &caller) const;

    /// A plan (#296, C50 GT4, GT5; AgentDoPlan.cpp): every line checked as a dry run, one ask
    /// for the lines that ask, then each line run in turn as a `do` of its own.
    void runPlan(const QString &text,
                 const QString &server,
                 bool dryRun,
                 const Caller &caller,
                 const Reply &reply);
    struct PlanRun;
    int m_lastPlan = 0; ///< the last plan's id (#304, App::AgentAct::plan)
    void planCheckNext(const std::shared_ptr<PlanRun> &run);
    void planChecked(const std::shared_ptr<PlanRun> &run);
    /// C56 RF5 (#341): the move lines' landings checked across the plan, refusing the lines
    /// whose torrents meet on a file; false while it waits for file lists (planChecked again).
    bool planLanded(const std::shared_ptr<PlanRun> &run);
    /// #389 (C68 FP10): a delete or move line that would take the files another line of the plan
    /// points a torrent at refused, by where things are once that line has run; false while it
    /// waits for file lists (planChecked again).
    bool planPointed(const std::shared_ptr<PlanRun> &run);
    /// planPointed's look at line `i`: its check with the refusal in it, {} when it takes nobody's
    /// files, nothing while it waits (then `again`, or `fail` past its tries). With `only`, the
    /// torrents it takes at its turn, it counts the moves and moves back that ran before it (#401).
    std::optional<QJsonObject> planTakes(const std::shared_ptr<PlanRun> &run,
                                         int i,
                                         const std::optional<QStringList> &only,
                                         const std::function<void()> &again,
                                         const Reply &fail);
    /// #401: line `i` at its turn, unless it would take the files a move or a move back that ran
    /// before it goes to: those may be queued or half way, so the library doesn't say so yet.
    void planWhenFree(const std::shared_ptr<PlanRun> &run,
                      int i,
                      const QStringList &hashes,
                      const std::function<void()> &go,
                      const std::function<void()> &onward);
    /// `again` once the file lists or places it awaits are in; past its tries, `fail` with
    /// `failure`.
    void planWait(const std::shared_ptr<PlanRun> &run,
                  const QString &failure,
                  const std::function<void()> &again,
                  const Reply &fail);
    /// #389: line `i` once the library shows every torrent the plan located where it was
    /// pointed, so its guard never reads one from before; else it fails.
    void planWhenSeen(const std::shared_ptr<PlanRun> &run,
                      int i,
                      const std::function<void()> &go,
                      const std::function<void()> &onward);
    /// A refused line's every torrent and why (#303), before the plan's answer.
    void planRefusals(const std::shared_ptr<PlanRun> &run);
    void planRefusalNext(const std::shared_ptr<PlanRun> &run);
    /// The dry run's answer, or the failure of a plan with a line off or refused.
    QString planChecks(const std::shared_ptr<PlanRun> &run) const;
    void planProbeNext(const std::shared_ptr<PlanRun> &run);
    /// The `omaseed · agent` window's map for a plan (board 67 §4): its groups.
    QVariantMap planRequest(const std::shared_ptr<PlanRun> &run) const;
    void planAsk(const std::shared_ptr<PlanRun> &run);
    void planRunNext(const std::shared_ptr<PlanRun> &run);
    void planDone(const std::shared_ptr<PlanRun> &run);

    QString m_procRoot = QStringLiteral("/proc");
    App *m_app;
    AgentService *m_service;
};

} // namespace omaseed::app
