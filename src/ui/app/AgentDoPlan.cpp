// AgentDo's plan (DECISIONS C50 GT4, GT5; board 67 §4, §6): `omaseed do --plan FILE|-`.
//
// Each line is a `do` of its own, run through AgentDo::proceed, so a line gets every check a
// single `do` gets, in the same words:
// 1. every line checked as a dry run (the gate, GT1's guard, GT2's find, the move's plan); one
//    off or refused line runs none, and the answer says which (or, with --dry-run, says what
//    each line would do and stops there);
// 2. each line that asks is checked once more up to its ask, whose map is kept instead of
//    opened (`probe`), for the plan's one window; a line Settings allows by then runs nothing
//    there (`runs`) and joins the dim lines, run after the person's allow;
// 3. one ask (AgentAsk) lists the plan grouped by action and folder: the lines Settings
//    allows dim, each torrent of a line that asks a box, ticked; the answer's ticks are
//    "LINE:HASH" (or "LINE" for a line with no torrents);
// 4. the lines run in the file's order, each checked again as it runs (a line that asks runs
//    as allowed in the window; one Settings allowed that asks now is refused, `inPlan`), and
//    the answer lists, per line, what was done, what failed and what was left unticked.

#include "core/AgentAnswers.hpp"
#include "core/AgentGate.hpp"
#include "core/AgentPlan.hpp"
#include "core/AgentWords.hpp"
#include "core/AnnounceMask.hpp"
#include "core/Format.hpp"
#include "core/IncomingRoom.hpp"
#include "core/SharedData.hpp"
#include "core/StallProbe.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/Version.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace omaseed::app {

namespace AgentPlan = core::AgentPlan;
namespace Answers = core::AgentAnswers;
namespace AgentWords = core::AgentWords;

namespace {

const QString kCommand = QStringLiteral("do");

QList<std::pair<QString, QJsonValue>> envelope()
{
    return {{QStringLiteral("v"), 1},
            {QStringLiteral("command"), kCommand},
            {QStringLiteral("at"), AgentWords::isoUtc(QDateTime::currentDateTimeUtc())},
            {QStringLiteral("omaseed"), core::version()}};
}

QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

bool isFailure(const QJsonObject &answer)
{
    return answer.contains(QStringLiteral("error"));
}

QString codeOf(const QJsonObject &answer)
{
    return answer.value(QStringLiteral("error"))
        .toObject()
        .value(QStringLiteral("code"))
        .toString();
}

QString messageOf(const QJsonObject &answer)
{
    return answer.value(QStringLiteral("error"))
        .toObject()
        .value(QStringLiteral("message"))
        .toString();
}

/// A line's torrents as its check matched them: [{hash, name, …}].
QJsonArray resolved(const QJsonObject &check)
{
    return check.value(QStringLiteral("torrents")).toArray();
}

/// A line's options; a remove line's also name every torrent the plan's remove and delete
/// lines take (`planGoing`): a sharer among them doesn't stay to keep the files (C56 RF4).
QJsonObject lineOptions(const AgentPlan::Plan &plan,
                        const AgentPlan::Line &line,
                        const QString &server,
                        bool dryRun)
{
    QJsonObject options = AgentPlan::options(line, server, dryRun);
    if (line.action != QLatin1String("remove"))
        return options;
    QJsonArray going;
    for (const AgentPlan::Line &other : plan.lines)
        if (other.action == QLatin1String("remove") || other.action == QLatin1String("delete"))
            for (const QString &query : other.torrents)
                going.append(query);
    options.insert(QStringLiteral("planGoing"), going);
    return options;
}

/// A line about the whole server, no torrents: pause, resume, and queueing (C54 QD3).
bool serverWide(const QString &action)
{
    return action == QLatin1String("pause") || action == QLatin1String("resume") ||
           action == QLatin1String("queueing");
}

/// A line counts its torrents; one with none (pause, resume, a move back) counts as one.
int weightOf(const AgentPlan::Line &line, const QJsonObject &check)
{
    if (serverWide(line.action) || line.action == QLatin1String("move-back"))
        return 1;
    return int(resolved(check).size());
}

QString countOf(qsizetype n, const QString &one, const QString &many)
{
    return QStringLiteral("%1 %2").arg(n).arg(n == 1 ? one : many);
}

/// An action counted: "remove", "removes"; "move back", "moves back".
std::pair<QString, QString> unitsOf(const QString &action)
{
    if (action == QLatin1String("move-back"))
        return {QStringLiteral("move back"), QStringLiteral("moves back")};
    if (action == QLatin1String("start-here"))
        return {QStringLiteral("start-here"), QStringLiteral("start-heres")};
    if (action == QLatin1String("top") || action == QLatin1String("bottom") ||
        action == QLatin1String("up") || action == QLatin1String("down"))
        return {QStringLiteral("queue move"), QStringLiteral("queue moves")}; // C54 QD2
    if (action == QLatin1String("queueing"))
        return {QStringLiteral("queueing change"), QStringLiteral("queueing changes")};
    return {action, action + QLatin1Char('s')};
}

/// "6 removes", "1 move back": what an asking line asks for, as the plan's last line counts it.
QString asksFor(const QString &action, int n)
{
    const auto [one, many] = unitsOf(action);
    return countOf(n, one, many);
}

core::AgentOrigin originOf(const core::ProcParent::Caller &caller, bool asked)
{
    core::AgentOrigin origin;
    origin.caller = caller.parent;
    origin.pid = caller.parentPid != 0 ? caller.parentPid : caller.wordPid;
    origin.asked = asked;
    return origin;
}

} // namespace

struct AgentDo::PlanRun
{
    AgentPlan::Plan plan;
    QString server; ///< the --server or the plan's
    bool dryRun = false;
    Caller caller;
    Reply reply;
    QList<QJsonObject> checks;   ///< each line's dry run, or its failure
    QList<bool> asks;            ///< each line asks (its dry run said `would: ask`)
    QList<QVariantMap> requests; ///< each asking line's ask, kept (`probe`)
    QSet<QString> ticks;         ///< what the person left ticked (a set: #323)
    bool asked = false;
    QList<QJsonObject> answers; ///< each line's answer as it ran
    QList<QJsonArray> unticked; ///< each line's torrents left unticked
    int next = 0;
    QHash<int, QJsonArray> refused;       ///< a refused line's torrents, each with why (#303)
    QList<std::pair<int, QString>> alone; ///< a refused line's torrents still to check alone
    int nextAlone = 0;
    int planId = 0; ///< its lines' acts wait for the plan's one strip (#304, App::AgentAct::plan)
    bool landed = false; ///< C56 RF5: the moves' landings across lines checked
    int waits = 0;       ///< waits for the file lists that check or `pointed`'s needs
    int pointed = 0;     ///< C68 FP10: the next line to check against what others point at
    QHash<QString, QString> located; ///< a torrent the plan located → its folder, as it ran
};

void AgentDo::runPlan(const QString &text,
                      const QString &server,
                      bool dryRun,
                      const Caller &caller,
                      const Reply &reply)
{
    core::StallProbe::note("plan");
    AgentPlan::Plan plan = AgentPlan::parse(text);
    if (!plan.usage.isEmpty()) {
        reply(AgentService::failure(kCommand, QStringLiteral("usage"), plan.usage));
        return;
    }
    if (!server.isEmpty() && !plan.server.isEmpty() &&
        server.compare(plan.server, Qt::CaseInsensitive) != 0) {
        reply(AgentService::failure(
            kCommand,
            QStringLiteral("usage"),
            QStringLiteral("omaseed: the plan names %1 and --server %2: a plan acts on one "
                           "server, the one omaseed is on.")
                .arg(plan.server, server)));
        return;
    }
    auto run = std::make_shared<PlanRun>();
    run->server = server.isEmpty() ? plan.server : server;
    run->plan = std::move(plan);
    run->dryRun = dryRun;
    run->caller = caller;
    run->reply = reply;
    planCheckNext(run);
}

void AgentDo::planCheckNext(const std::shared_ptr<PlanRun> &run)
{
    // GT4: every line checked first, as its own dry run (GT5), nothing asked or done.
    if (switched(run->caller, run->reply))
        return;
    const int i = int(run->checks.size());
    if (i == run->plan.lines.size()) {
        planChecked(run);
        return;
    }
    const QJsonObject options = lineOptions(run->plan, run->plan.lines.at(i), run->server, true);
    QPointer<AgentDo> self(this);
    proceed(
        compact(options),
        run->caller,
        [self, run](const QString &json) {
            run->checks << QJsonDocument::fromJson(json.toUtf8()).object();
            // Queued: a line answered at once doesn't nest the next inside it.
            QTimer::singleShot(0, self, [self, run]() {
                if (!self.isNull())
                    self->planCheckNext(run);
            });
        },
        false);
}

namespace {

/// C56 RF7 (#325): the plan's move lines summed per destination drive (core::IncomingRoom),
/// each drive with the lines landing there. A line already refused adds nothing.
QList<core::IncomingRoom::Drive> planRoom(const AgentPlan::Plan &plan,
                                          const QList<QJsonObject> &checks)
{
    QList<core::IncomingRoom::Incoming> incoming;
    bool preallocated = true;
    for (qsizetype i = 0; i < plan.lines.size(); ++i) {
        const QJsonObject check = checks.value(i);
        if (plan.lines.at(i).action != QLatin1String("move") || isFailure(check))
            continue;
        for (const QJsonValue &value : check.value(QStringLiteral("room")).toArray()) {
            incoming << AgentDo::incomingOf(value.toObject(), int(i));
            preallocated = value.toObject().value(QStringLiteral("preallocated")).toBool();
        }
    }
    return core::IncomingRoom::sum(incoming, preallocated);
}

/// #325: a drive the plan's moves overfill together refuses each move line landing there (one
/// line alone was refused by its own check).
void refuseOverfilled(const AgentPlan::Plan &plan, QList<QJsonObject> *checks)
{
    QHash<int, QJsonObject> refused;
    for (const core::IncomingRoom::Drive &drive : planRoom(plan, *checks)) {
        if (drive.lines.size() < 2 || !drive.over)
            continue;
        QStringList numbers;
        for (int i : drive.lines)
            numbers << QString::number(i + 1);
        const QString message = QStringLiteral("Not moved: %1 (lines %2 of the plan together).")
                                    .arg(AgentDo::noRoomWords(AgentDo::roomJson(drive)),
                                         numbers.join(QStringLiteral(", ")));
        for (int i : drive.lines) {
            if (refused.contains(i))
                continue;
            QJsonArray failed;
            for (const QJsonValue &value :
                 checks->at(i).value(QStringLiteral("torrents")).toArray()) {
                const QJsonObject torrent = value.toObject();
                if (!drive.hashes.contains(torrent.value(QStringLiteral("hash")).toString()))
                    continue;
                failed.append(
                    QJsonObject{{QStringLiteral("hash"), torrent.value(QStringLiteral("hash"))},
                                {QStringLiteral("name"), torrent.value(QStringLiteral("name"))},
                                {QStringLiteral("code"), QStringLiteral("no-room")},
                                {QStringLiteral("message"), message}});
            }
            QJsonObject failure = checks->at(i);
            failure.insert(QStringLiteral("failed"), failed);
            failure.insert(QStringLiteral("error"),
                           QJsonObject{{QStringLiteral("code"), QStringLiteral("no-room")},
                                       {QStringLiteral("message"), message}});
            refused.insert(i, failure);
        }
    }
    for (auto it = refused.cbegin(); it != refused.cend(); ++it)
        (*checks)[it.key()] = it.value();
}

/// #320: a move line refused for splitting torrents that share their files says, for a sharer
/// another move line of the plan takes, that line and its folder rather than where it is now.
/// Sharers go in one line (as a delete's, C53 DF3), so the line stays refused either way.
void nameSplitLines(const AgentPlan::Plan &plan, QList<QJsonObject> *checks)
{
    const auto moves = [&plan](qsizetype i) {
        const QString action = plan.lines.at(i).action;
        return action == QLatin1String("move") || action == QLatin1String("move-back");
    };
    QHash<QString, int> lineOf;   // a hash some move line (or move back, #417) takes → its index
    QHash<QString, QString> toOf; // and the folder it takes it to
    for (qsizetype i = 0; i < plan.lines.size(); ++i) {
        if (!moves(i))
            continue;
        const QJsonObject check = checks->value(i);
        for (const char *key : {"torrents", "failed"})
            for (const QJsonValue &value : check.value(QLatin1String(key)).toArray()) {
                const QJsonObject torrent = value.toObject();
                const QString hash = torrent.value(QStringLiteral("hash")).toString();
                if (hash.isEmpty() || lineOf.contains(hash))
                    continue;
                lineOf.insert(hash, int(i));
                toOf.insert(hash,
                            torrent.value(QStringLiteral("to")).toString(plan.lines.at(i).to));
            }
    }
    for (qsizetype i = 0; i < plan.lines.size(); ++i) {
        QJsonObject check = checks->value(i);
        if (codeOf(check) != QLatin1String("splits-shared"))
            continue;
        const bool back = plan.lines.at(i).action == QLatin1String("move-back");
        QJsonArray failed;
        QStringList words;
        for (const QJsonValue &value : check.value(QStringLiteral("failed")).toArray()) {
            QJsonObject torrent = value.toObject();
            QJsonArray with;
            for (const QJsonValue &each : torrent.value(QStringLiteral("with")).toArray()) {
                QJsonObject other = each.toObject();
                const QString hash = other.value(QStringLiteral("hash")).toString();
                const int j = lineOf.value(hash, -1);
                if (j >= 0 && j != i) {
                    other.insert(QStringLiteral("line"), j + 1);
                    other.insert(QStringLiteral("to"), toOf.value(hash));
                }
                with.append(other);
            }
            torrent.insert(QStringLiteral("with"), with);
            const QString message = AgentDo::splitWords(
                torrent.value(QStringLiteral("name")).toString(),
                torrent.value(QStringLiteral("to")).toString(plan.lines.at(i).to),
                with);
            torrent.insert(QStringLiteral("message"), message);
            words << message;
            failed.append(torrent);
        }
        check.insert(QStringLiteral("failed"), failed);
        check.insert(QStringLiteral("refused"), failed);
        check.insert(QStringLiteral("error"),
                     QJsonObject{{QStringLiteral("code"), QStringLiteral("splits-shared")},
                                 {QStringLiteral("message"), AgentDo::splitMessage(words, back)}});
        (*checks)[i] = check;
    }
}

/// C56 RF5 (#341): each move line with a torrent that lands on another line's file (or its
/// own's) refused, naming them (`refused`, from AgentDo::sameFileRefused).
void refuseSameFile(const QJsonArray &refused, QList<QJsonObject> *checks)
{
    QMap<int, QJsonArray> byLine;
    for (const QJsonValue &value : refused) {
        const QJsonObject torrent = value.toObject();
        byLine[torrent.value(QStringLiteral("line")).toInt() - 1].append(torrent);
    }
    for (auto it = byLine.cbegin(); it != byLine.cend(); ++it) {
        if (it.key() < 0 || it.key() >= checks->size())
            continue;
        QStringList words;
        for (const QJsonValue &value : it.value())
            words << value.toObject().value(QStringLiteral("message")).toString();
        QJsonObject check = checks->at(it.key());
        check.insert(QStringLiteral("failed"), it.value());
        check.insert(QStringLiteral("refused"), it.value());
        check.insert(QStringLiteral("error"),
                     QJsonObject{{QStringLiteral("code"), QStringLiteral("lands-on-same-file")},
                                 {QStringLiteral("message"), AgentDo::sameFileMessage(words)}});
        (*checks)[it.key()] = check;
    }
}

/// How many times in a row a plan waits for the file lists a check across its lines needs with
/// none coming in (as a move waits for its sharers', kSharedTries).
constexpr int kPlanWaits = 40;

/// #389: how long a line waits to see where the plan's locates pointed (a hidden window polls
/// every 5 s, and qBittorrent says the new folder a moment after it takes it).
constexpr int kSeenWaitMs = 15000;

} // namespace

bool AgentDo::planLanded(const std::shared_ptr<PlanRun> &run)
{
    // C56 RF5 (#341): every move line's torrents where they'd land, across the plan, before
    // anything is asked: two that meet on one file are refused together, with both lines. A move
    // back's torrents land too, each in its own folder (#417).
    if (run->landed)
        return true;
    const auto goesBack = [&run](int line) {
        return run->plan.lines.at(line).action == QLatin1String("move-back");
    };
    QList<core::LandingFiles::Landing> landings;
    for (qsizetype i = 0; i < run->plan.lines.size(); ++i) {
        const AgentPlan::Line &line = run->plan.lines.at(i);
        const QJsonObject check = run->checks.value(i);
        if ((line.action != QLatin1String("move") && !goesBack(int(i))) || isFailure(check))
            continue;
        for (const QJsonValue &value : resolved(check)) {
            const QJsonObject torrent = value.toObject();
            landings << landingsOf({torrent.value(QStringLiteral("hash")).toString()},
                                   torrent.value(QStringLiteral("to")).toString(line.to),
                                   int(i));
        }
    }
    bool pending = false;
    core::LandingFiles::Result found = landingClashes(landings, &pending);
    if (pending) {
        planWait(
            run,
            QStringLiteral("omaseed couldn't read the file lists it needs from %1 to "
                           "know where the plan's moves would land: nothing done.")
                .arg(m_service->currentServer().name),
            [this, run]() { planChecked(run); },
            run->reply);
        return false;
    }
    run->landed = true;
    run->waits = 0;
    // Only beside a move: two moves back that meet aren't refused (C88 LM1, C96 MB1).
    found.clashes.removeIf([&](const core::LandingFiles::Clash &clash) {
        return goesBack(landings.at(clash.a).line) && goesBack(landings.at(clash.b).line);
    });
    if (!found.clashes.isEmpty())
        refuseSameFile(sameFileRefused(landings, found.clashes), &run->checks);
    return true;
}

void AgentDo::planWait(const std::shared_ptr<PlanRun> &run,
                       const QString &failure,
                       const std::function<void()> &again,
                       const Reply &fail)
{
    if (run->waits++ >= kPlanWaits) {
        fail(AgentService::failure(
            kCommand, QStringLiteral("failed"), core::AnnounceMask::maskText(failure)));
        return;
    }
    awaitSharedLists([run, again](bool came) {
        if (came)
            run->waits = 1; // never 0: that reads them all again (planTakes)
        again();
    });
}

bool AgentDo::planPointed(const std::shared_ptr<PlanRun> &run)
{
    for (; run->pointed < run->plan.lines.size(); ++run->pointed, run->waits = 0) {
        const std::optional<QJsonObject> taken = planTakes(
            run, run->pointed, std::nullopt, [this, run]() { planChecked(run); }, run->reply);
        if (!taken)
            return false;
        if (!taken->isEmpty())
            run->checks[run->pointed] = *taken;
    }
    return true;
}

std::optional<QJsonObject> AgentDo::planTakes(const std::shared_ptr<PlanRun> &run,
                                              int i,
                                              const std::optional<QStringList> &only,
                                              const std::function<void()> &again,
                                              const Reply &fail)
{
    // Each line's own check reads the library as it is now; here it is read as the other lines
    // leave it. A locate counts wherever it stands in the plan (its files are found now, so a
    // delete before it takes them too), a move or a move back (#401) only for the lines after it
    // (before it, its files are still its own).
    const core::TorrentModel *model = m_app->engine()->torrents();
    const AgentPlan::Line &line = run->plan.lines.at(i);
    const bool deletes = line.action == QLatin1String("delete");
    const bool back = line.action == QLatin1String("move-back"); // #417 (C96 MB1)
    const QJsonObject check = run->checks.value(i);
    if ((!deletes && !back && line.action != QLatin1String("move")) || isFailure(check))
        return QJsonObject();
    QHash<QString, QString> placed; // a torrent another line points → its folder then
    QHash<QString, int> by;         // and that line
    for (int j = 0; j < run->plan.lines.size(); ++j) {
        const AgentPlan::Line &other = run->plan.lines.at(j);
        const bool moves = j < i && (other.action == QLatin1String("move") ||
                                     other.action == QLatin1String("move-back"));
        // At its turn the library shows where a locate pointed (planWhenSeen).
        const bool locates = !only && other.action == QLatin1String("locate");
        const QJsonObject answer = only ? run->answers.value(j) : run->checks.value(j);
        if ((!locates && !moves) || isFailure(answer))
            continue;
        for (const QJsonValue &value :
             only ? answer.value(QStringLiteral("done")).toArray() : resolved(answer)) {
            const QJsonObject torrent = value.toObject();
            // Before another move, only one onto the copy there: any other lands on no file
            // that is there now, and moves queue one behind the other.
            if (moves && !deletes && !torrent.value(QStringLiteral("copy")).toBool())
                continue;
            const QString hash = torrent.value(QStringLiteral("hash")).toString();
            // A move back's torrents each go to their own.
            placed.insert(hash, torrent.value(QStringLiteral("to")).toString(other.to));
            by.insert(hash, j);
        }
    }
    if (placed.isEmpty())
        return QJsonObject();
    QStringList hashes;
    QHash<QString, QString> backTo; // a move back's torrents each go to their own
    for (const QJsonValue &value : resolved(check)) {
        const QString hash = value.toObject().value(QStringLiteral("hash")).toString();
        if (back)
            backTo.insert(hash, value.toObject().value(QStringLiteral("to")).toString());
        // A move onto the copy there leaves its own files to whoever shares them (C61 FT6).
        if ((deletes || !value.toObject().value(QStringLiteral("copy")).toBool()) &&
            (!only || only->contains(hash)))
            hashes << hash;
    }
    const QVariantMap shared = m_app->sharedDataPlaced(hashes, placed, run->waits == 0);
    // C85 RC1: a delete's, where another saved server has a torrent on the folder it is then in.
    const QVariantMap elsewhere =
        deletes ? m_app->sharedElsewherePlaced(hashes, placed) : QVariantMap();
    const bool unread = !shared.value(QStringLiteral("unread")).toStringList().isEmpty() ||
                        !elsewhere.value(QStringLiteral("unread")).toStringList().isEmpty();
    if (unread || shared.value(QStringLiteral("pending")).toBool() ||
        elsewhere.value(QStringLiteral("pending")).toBool()) {
        if (unread)
            run->waits = kPlanWaits; // #376: the server didn't give one: waiting won't
        planWait(run,
                 QStringLiteral("omaseed couldn't read the file lists it needs from %1 to "
                                "know whether another torrent uses these files: nothing done.")
                     .arg(m_service->currentServer().name),
                 again,
                 fail);
        return std::nullopt;
    }
    QVariantList sharing = shared.value(QStringLiteral("sharing")).toList();
    QHash<QString, QStringList> servers; // hash → those servers
    for (const QVariant &entry : elsewhere.value(QStringLiteral("torrents")).toList()) {
        const QVariantMap one = entry.toMap();
        const QString hash = one.value(QStringLiteral("hash")).toString();
        if (!placed.contains(hash))
            continue; // the line's own check has answered for it
        servers.insert(hash, one.value(QStringLiteral("servers")).toStringList());
        if (std::none_of(sharing.cbegin(), sharing.cend(), [&hash](const QVariant &known) {
                return known.toMap().value(QStringLiteral("hash")).toString() == hash;
            }))
            sharing << one;
    }
    QJsonArray refused;
    QStringList words;
    for (const QVariant &entry : std::as_const(sharing)) {
        const QVariantMap one = entry.toMap();
        const QString hash = one.value(QStringLiteral("hash")).toString();
        const QString name = one.value(QStringLiteral("name")).toString();
        QJsonArray with;
        QStringList names;
        QString pointed = placed.contains(hash) ? hash : QString();
        for (const QVariant &sharer : one.value(QStringLiteral("sharers")).toList()) {
            const QVariantMap other = sharer.toMap();
            const QString otherHash = other.value(QStringLiteral("hash")).toString();
            // Neither pointed anywhere: the line's own check has answered for them.
            if (!placed.contains(hash) && !placed.contains(otherHash))
                continue;
            if (pointed.isEmpty())
                pointed = otherHash;
            const QString otherName = other.value(QStringLiteral("name")).toString();
            with.append(QJsonObject{
                {QStringLiteral("hash"), otherHash},
                {QStringLiteral("name"), otherName},
                {QStringLiteral("tracker"), other.value(QStringLiteral("tracker")).toString()},
                {QStringLiteral("folder"),
                 placed.value(otherHash, model->torrent(otherHash).savePath)}});
            names << otherName;
        }
        for (const QString &server : servers.value(hash)) {
            names << core::OtherLibraries::torrentOn(server);
            with.append(QJsonObject{{QStringLiteral("name"), names.constLast()},
                                    {QStringLiteral("server"), server},
                                    {QStringLiteral("folder"), placed.value(hash)}});
        }
        if (with.isEmpty())
            continue;
        const int because = by.value(pointed);
        const QString said =
            deletes ? core::AnnounceMask::maskText(
                          QStringLiteral("%1 would share its files with %2 once line %3 (%4 to "
                                         "%5) has run")
                              .arg(name, names.join(QStringLiteral(", ")))
                              .arg(because + 1)
                              .arg(run->plan.lines.at(because).action, placed.value(pointed)))
                    : splitWords(name, backTo.value(hash, line.to), with);
        words << said;
        QJsonObject torrent{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("name"), name},
            {QStringLiteral("code"),
             deletes ? QStringLiteral("shares-files") : QStringLiteral("splits-shared")},
            {QStringLiteral("message"), said},
            {QStringLiteral("with"), with}};
        if (back)
            torrent.insert(QStringLiteral("to"), backTo.value(hash));
        refused.append(torrent);
    }
    if (refused.isEmpty())
        return QJsonObject();
    QJsonObject failure = check;
    failure.insert(QStringLiteral("failed"), refused);
    failure.insert(QStringLiteral("refused"), refused);
    failure.insert(
        QStringLiteral("error"),
        QJsonObject{{QStringLiteral("code"),
                     deletes ? QStringLiteral("shares-files") : QStringLiteral("splits-shared")},
                    {QStringLiteral("message"),
                     deletes ? QStringLiteral("Not deleted: %1.\nDeleting the files would take "
                                              "them from under the other torrent.")
                                   .arg(words.join(QStringLiteral("; ")))
                             : splitMessage(words, back)}});
    return failure;
}

void AgentDo::planChecked(const std::shared_ptr<PlanRun> &run)
{
    if (switched(run->caller, run->reply))
        return;
    if (!planLanded(run) || !planPointed(run))
        return;
    refuseOverfilled(run->plan, &run->checks);
    nameSplitLines(run->plan, &run->checks);
    run->asks.clear();
    bool failing = false;
    bool asking = false;
    for (const QJsonObject &check : std::as_const(run->checks)) {
        const bool asks = check.value(QStringLiteral("would")).toString() == QLatin1String("ask");
        run->asks << asks;
        failing = failing || isFailure(check);
        asking = asking || asks;
    }
    if (failing) {
        planRefusals(run);
        return;
    }
    if (run->dryRun) {
        run->reply(planChecks(run));
        return;
    }
    run->requests = QList<QVariantMap>(run->plan.lines.size());
    if (asking) {
        run->next = 0;
        planProbeNext(run);
        return;
    }
    run->next = 0;
    planRunNext(run);
}

namespace {

/// One torrent a refused line names, as its `torrents` lists it (#303): {hash, name, code,
/// message}, the hash and name as the library has them (the query when none matches).
QJsonObject refusalOf(const Answers::TorrentIndex &library,
                      const QString &query,
                      const QString &serverName,
                      const QJsonObject &check)
{
    const Answers::TorrentMatch match = library.match(query, serverName);
    return QJsonObject{
        {QStringLiteral("hash"), match.code.isEmpty() ? match.torrent.hash : query},
        {QStringLiteral("name"), match.code.isEmpty() ? match.torrent.name : QString()},
        {QStringLiteral("code"), codeOf(check)},
        {QStringLiteral("message"), messageOf(check)}};
}

} // namespace

void AgentDo::planRefusals(const std::shared_ptr<PlanRun> &run)
{
    // #303: a refused line names every torrent it refuses, each with why, so one dry run finds
    // them all. A line's check stops at its first refusal (or, for a short find, lists them in
    // `failed`); a line of more torrents is checked again one torrent at a time. A line that is
    // off is off for every torrent: its error says so once.
    const Answers::TorrentIndex library(m_service->logLibrary());
    const QString serverName = m_service->currentServer().name;
    run->refused.clear();
    run->alone.clear();
    for (qsizetype i = 0; i < run->plan.lines.size(); ++i) {
        const QJsonObject check = run->checks.value(i);
        const AgentPlan::Line &line = run->plan.lines.at(i);
        if (!isFailure(check) || codeOf(check) == QLatin1String("not-allowed"))
            continue;
        const QJsonArray failed = check.value(QStringLiteral("failed")).toArray();
        if (!failed.isEmpty()) {
            run->refused.insert(int(i), failed);
        } else if (line.torrents.isEmpty()) {
            continue; // a move back names its move, not its torrents
        } else if (line.torrents.size() == 1) {
            run->refused.insert(
                int(i),
                QJsonArray{refusalOf(library, line.torrents.constFirst(), serverName, check)});
        } else {
            for (const QString &query : line.torrents)
                run->alone.append({int(i), query});
        }
    }
    run->nextAlone = 0;
    planRefusalNext(run);
}

void AgentDo::planRefusalNext(const std::shared_ptr<PlanRun> &run)
{
    if (switched(run->caller, run->reply))
        return;
    const auto library = std::make_shared<const Answers::TorrentIndex>(m_service->logLibrary());
    const QString serverName = m_service->currentServer().name;
    if (run->nextAlone == run->alone.size()) {
        // Every torrent passing alone: the line refuses them together; each says the line's why.
        for (const auto &[i, query] : std::as_const(run->alone))
            if (run->refused.value(i).isEmpty())
                for (const QString &each : run->plan.lines.at(i).torrents)
                    run->refused[i].append(
                        refusalOf(*library, each, serverName, run->checks.at(i)));
        run->reply(planChecks(run));
        return;
    }
    const auto [i, query] = run->alone.at(run->nextAlone++);
    AgentPlan::Line line = run->plan.lines.at(i);
    line.torrents = QStringList{query};
    QPointer<AgentDo> self(this);
    proceed(
        compact(lineOptions(run->plan, line, run->server, true)),
        run->caller,
        [self, run, i, query, library, serverName](const QString &json) {
            const QJsonObject check = QJsonDocument::fromJson(json.toUtf8()).object();
            if (isFailure(check)) {
                const QJsonArray failed = check.value(QStringLiteral("failed")).toArray();
                if (!failed.isEmpty()) {
                    for (const QJsonValue &each : failed)
                        run->refused[i].append(each);
                } else {
                    run->refused[i].append(refusalOf(*library, query, serverName, check));
                }
            }
            QTimer::singleShot(0, self, [self, run]() {
                if (!self.isNull())
                    self->planRefusalNext(run);
            });
        },
        false);
}

QString AgentDo::planChecks(const std::shared_ptr<PlanRun> &run) const
{
    // GT5's table (board 67 §6): each line, what it would do; and, when one is off or refused,
    // the failure that runs none of it (GT4).
    QJsonArray lines;
    QList<int> failing;
    int torrents = 0;
    int leftOut = 0; ///< #324: torrents the plan's moves leave out
    QStringList askWords;
    QHash<QString, int> asked;
    QStringList askedOrder;
    for (qsizetype i = 0; i < run->plan.lines.size(); ++i) {
        const AgentPlan::Line &line = run->plan.lines.at(i);
        const QJsonObject check = run->checks.value(i);
        QJsonObject out{{QStringLiteral("action"), line.action}};
        if (!line.to.isEmpty())
            out.insert(QStringLiteral("to"), line.to);
        if (!line.move.isEmpty())
            out.insert(QStringLiteral("move"), line.move);
        if (isFailure(check)) {
            failing << int(i);
            const QString code = codeOf(check);
            out.insert(QStringLiteral("would"),
                       code == QLatin1String("not-allowed") ? QStringLiteral("off")
                                                            : QStringLiteral("refused"));
            // #303: every torrent it refuses, each with why; `of` counts the line's torrents.
            out.insert(QStringLiteral("torrents"), run->refused.value(int(i)));
            if (!line.torrents.isEmpty())
                out.insert(QStringLiteral("of"), int(line.torrents.size()));
            out.insert(QStringLiteral("error"),
                       QJsonObject{{QStringLiteral("code"), code},
                                   {QStringLiteral("message"), messageOf(check)}});
            torrents += serverWide(line.action) || line.action == QLatin1String("move-back")
                            ? 1
                            : int(line.torrents.size());
        } else {
            out.insert(QStringLiteral("would"), check.value(QStringLiteral("would")));
            out.insert(QStringLiteral("torrents"), resolved(check));
            if (check.contains(QStringLiteral("skipped"))) { // C54 QD1, QD2; #324
                out.insert(QStringLiteral("skipped"), check.value(QStringLiteral("skipped")));
                if (line.action == QLatin1String("move"))
                    leftOut += int(check.value(QStringLiteral("skipped")).toArray().size());
            }
            if (check.contains(QStringLiteral("room"))) // #325
                out.insert(QStringLiteral("room"), check.value(QStringLiteral("room")));
            out.insert(QStringLiteral("outcome"), check.value(QStringLiteral("outcome")));
            torrents += weightOf(line, check);
            if (run->asks.value(i)) {
                if (!asked.contains(line.action))
                    askedOrder << line.action;
                asked[line.action] += weightOf(line, check);
            }
        }
        lines.append(out);
    }
    for (const QString &action : std::as_const(askedOrder))
        askWords << asksFor(action, asked.value(action));

    auto fields = envelope();
    fields.append({QStringLiteral("plan"), true});
    fields.append({QStringLiteral("server"), m_service->currentServer().name});
    if (run->dryRun)
        fields.append({QStringLiteral("dryRun"), true});
    fields.append({QStringLiteral("torrents"), torrents});
    fields.append({QStringLiteral("lines"), lines});
    // C56 RF7: what the move lines take on each drive together, and what's left.
    QJsonArray room;
    for (const core::IncomingRoom::Drive &drive : planRoom(run->plan, run->checks))
        room.append(roomJson(drive));
    if (!room.isEmpty())
        fields.append({QStringLiteral("room"), room});
    if (failing.isEmpty()) {
        QString said = askWords.isEmpty() ? QStringLiteral("Every line would run.")
                                          : QStringLiteral("Would ask once, for %1.")
                                                .arg(askWords.join(QStringLiteral(", ")));
        // #324: a move's left-out torrents are never only a smaller count.
        if (leftOut > 0)
            said +=
                QStringLiteral(" %1 left out: each line's skipped says why.")
                    .arg(countOf(leftOut, QStringLiteral("torrent"), QStringLiteral("torrents")));
        fields.append({QStringLiteral("outcome"), said});
        return QString::fromUtf8(AgentWords::orderedJson(fields));
    }
    int off = 0;
    for (int i : std::as_const(failing))
        off += codeOf(run->checks.at(i)) == QLatin1String("not-allowed") ? 1 : 0;
    const QString how = off == failing.size() ? QStringLiteral("off")
                        : off == 0            ? QStringLiteral("refused")
                                              : QStringLiteral("off or refused");
    const QString said =
        QStringLiteral("%1 %2: nothing %3. Fix the plan and try again.")
            .arg(countOf(failing.size(), QStringLiteral("line"), QStringLiteral("lines")),
                 how,
                 run->dryRun ? QStringLiteral("would run") : QStringLiteral("ran"));
    fields.append({QStringLiteral("outcome"), said});
    // The first line's failure says why; its code is the exit (C45 V13).
    const int first = failing.constFirst();
    const AgentPlan::Line &line = run->plan.lines.at(first);
    fields.append({QStringLiteral("error"),
                   QJsonObject{{QStringLiteral("code"), codeOf(run->checks.at(first))},
                               {QStringLiteral("message"),
                                QStringLiteral("%1 Line %2 (%3): %4")
                                    .arg(said)
                                    .arg(first + 1)
                                    .arg(line.action, messageOf(run->checks.at(first)))}}});
    return QString::fromUtf8(AgentWords::orderedJson(fields));
}

void AgentDo::planProbeNext(const std::shared_ptr<PlanRun> &run)
{
    if (switched(run->caller, run->reply))
        return;
    // Each line that asks, up to its ask: its map, for the plan's one window.
    while (run->next < run->plan.lines.size() && !run->asks.value(run->next))
        ++run->next;
    if (run->next == run->plan.lines.size()) {
        planAsk(run);
        return;
    }
    const int i = run->next++;
    QJsonObject options = lineOptions(run->plan, run->plan.lines.at(i), run->server, false);
    options.insert(QStringLiteral("probe"), true);
    QPointer<AgentDo> self(this);
    proceed(
        compact(options),
        run->caller,
        [self, run, i](const QString &json) {
            const QJsonObject answer = QJsonDocument::fromJson(json.toUtf8()).object();
            if (answer.contains(QStringLiteral("probe"))) {
                run->requests[i] = answer.value(QStringLiteral("probe")).toObject().toVariantMap();
            } else if (isFailure(answer)) {
                // Refused since its check a moment ago: the plan runs none (GT4).
                run->checks[i] = answer;
                run->reply(self.isNull() ? json : self->planChecks(run));
                return;
            } else {
                // Settings allow it now (its line turned to allow since the check): nothing
                // ran; it shows dim in the window and runs with the plan once allowed (GT4).
                run->asks[i] = false;
            }
            QTimer::singleShot(0, self, [self, run]() {
                if (!self.isNull())
                    self->planProbeNext(run);
            });
        },
        false);
}

QVariantMap AgentDo::planRequest(const std::shared_ptr<PlanRun> &run) const
{
    // Board 67 §4's window: the groups, the who, the yellow line.
    const core::TorrentModel *model = m_app->engine()->torrents();
    const QString serverName = m_service->currentServer().name;
    QVariantList groups;
    for (const AgentPlan::Group &group : AgentPlan::groups(run->plan.lines, run->asks)) {
        const QString title = AgentPlan::actionTitle(group.action);
        int count = 0;
        QStringList names;
        QStringList folders;
        QHash<QString, int> perFolder;
        QVariantList rows;
        QStringList wheres;
        QStringList checks;
        int unchecked = 0; // C56 RF2: a delete's folders this machine can't check
        // DECISIONS C61 FT7: a move's copies already there, a group of their own after it.
        QVariantList copyRows;
        QStringList copyChecks; // C85 RC1: why their source copies stay
        QJsonArray copies;
        for (int i : group.lines) {
            const AgentPlan::Line &line = run->plan.lines.at(i);
            const QJsonArray torrents = resolved(run->checks.at(i));
            // As its ask's probe read them (with what stays at each source), else as its dry
            // run did: do move --dry-run's copies[].
            const QVariantMap probed = run->requests.value(i);
            const QJsonArray lineCopies =
                probed.contains(QStringLiteral("copies"))
                    ? QJsonArray::fromVariantList(probed.value(QStringLiteral("copies")).toList())
                    : run->checks.at(i).value(QStringLiteral("copies")).toArray();
            QHash<QString, QJsonObject> copyOf;
            for (const QJsonValue &copy : lineCopies)
                copyOf.insert(copy.toObject().value(QStringLiteral("hash")).toString(),
                              copy.toObject());
            count += weightOf(line, run->checks.at(i)) - int(copyOf.size());
            if (!line.to.isEmpty()) {
                if (!perFolder.contains(line.to))
                    folders << line.to;
                perFolder[line.to] += int(torrents.size());
            }
            const QVariantMap request = run->requests.value(i);
            const QString where = request.value(QStringLiteral("where")).toString();
            if (!where.isEmpty() && !wheres.contains(where))
                wheres << where;
            const QString unsure = request.value(QStringLiteral("unsure")).toString();
            for (const QVariant &check : request.value(QStringLiteral("checks")).toList()) {
                const QString said = check.toString();
                QStringList &to = said == unsure ? copyChecks : checks;
                if (!to.contains(said))
                    to << said;
            }
            unchecked += request.value(QStringLiteral("unchecked")).toInt();
            const QVariantMap kept = request.value(QStringLiteral("kept")).toMap();
            if (torrents.isEmpty() || line.action == QLatin1String("move-back")) {
                // A line with no torrents of its own (a move back, pause, resume): one box.
                QStringList said;
                for (const QJsonValue &torrent : torrents)
                    said << torrent.toObject().value(QStringLiteral("name")).toString();
                // C54 QD3: a queueing line's box says each value now → after.
                const QString changes = request.value(QStringLiteral("changes")).toString();
                rows.append(
                    QVariantMap{{QStringLiteral("key"), QString::number(i)},
                                {QStringLiteral("name"),
                                 said.isEmpty() ? request.value(QStringLiteral("head")).toString()
                                                : said.join(QStringLiteral(", "))},
                                {QStringLiteral("line"),
                                 line.action == QLatin1String("move-back")
                                     ? QStringLiteral("back, each to where it was")
                                 : !changes.isEmpty() ? changes
                                                      : serverName}});
                names << rows.constLast().toMap().value(QStringLiteral("name")).toString();
                continue;
            }
            for (const QJsonValue &value : torrents) {
                const QJsonObject torrent = value.toObject();
                const QString hash = torrent.value(QStringLiteral("hash")).toString();
                const QString name = torrent.value(QStringLiteral("name")).toString();
                if (const auto copy = copyOf.constFind(hash); copy != copyOf.cend()) {
                    // Board 72 §6: "12 files · 3.4 GB", what is there and rechecked.
                    const qint64 files = copy->value(QStringLiteral("files")).toInteger();
                    copyRows.append(QVariantMap{
                        {QStringLiteral("key"), QStringLiteral("%1:%2").arg(i).arg(hash)},
                        {QStringLiteral("name"), name},
                        {QStringLiteral("line"),
                         QStringLiteral("%1 · %2").arg(
                             countOf(files, QStringLiteral("file"), QStringLiteral("files")),
                             core::Format::size(
                                 copy->value(QStringLiteral("bytes")).toInteger()))}});
                    copies.append(*copy);
                    continue;
                }
                names << name;
                QStringList said;
                if (const int row = model->indexOfHash(hash); row >= 0) {
                    const core::Torrent &t = model->torrentAt(row);
                    if (!t.savePath.isEmpty())
                        said << t.savePath;
                    said << core::Format::size(t.size);
                }
                rows.append(
                    QVariantMap{{QStringLiteral("key"), QStringLiteral("%1:%2").arg(i).arg(hash)},
                                {QStringLiteral("name"), name},
                                {QStringLiteral("line"), said.join(QStringLiteral(" · "))},
                                {QStringLiteral("kept"), kept.value(hash).toString()}});
            }
        }
        if (unchecked > 0)
            checks << core::DeleteKeeps::uncheckedText(unchecked, count);

        QString head;
        if (group.action == QLatin1String("queueing"))
            head = QStringLiteral("Queueing on %1").arg(serverName);
        else if (serverWide(group.action))
            head = QStringLiteral("%1 everything on %2").arg(title, serverName);
        else if (group.action == QLatin1String("move-back"))
            head = count == 1 ? title : QStringLiteral("%1 %2 moves").arg(title).arg(count);
        else if (group.action == QLatin1String("remove"))
            head = QStringLiteral("%1 %2 from %3").arg(title).arg(count).arg(serverName);
        else if (group.action == QLatin1String("delete"))
            // C53 DF4: what goes for good says so in the group's head.
            head = QStringLiteral("%1 %2 and their files from %3, for good")
                       .arg(title)
                       .arg(count)
                       .arg(serverName);
        else if (group.action == QLatin1String("top") || group.action == QLatin1String("bottom"))
            // C54 QD2: the rows below are in the order the line gives.
            head = QStringLiteral("Move %1 to the %2 of the queue, in this order")
                       .arg(count)
                       .arg(group.action == QLatin1String("top") ? QStringLiteral("top")
                                                                 : QStringLiteral("end"));
        else if (group.action == QLatin1String("up") || group.action == QLatin1String("down"))
            head = QStringLiteral("Move %1 %2 the queue").arg(count).arg(group.action);
        else if (group.asks && !group.to.isEmpty())
            head = QStringLiteral("%1 %2 → %3").arg(title).arg(count).arg(group.to);
        else
            head = QStringLiteral("%1 %2").arg(title).arg(count);

        // #305: the window's foot counts the boxes ticked by action, the allowed lines apart.
        const auto [unit, units] = unitsOf(group.action);
        QVariantMap out{{QStringLiteral("action"), group.action},
                        {QStringLiteral("head"), head},
                        {QStringLiteral("asks"), group.asks},
                        {QStringLiteral("count"), count},
                        {QStringLiteral("unit"), unit},
                        {QStringLiteral("units"), units}};
        if (group.asks) {
            out.insert(QStringLiteral("rows"), rows);
            out.insert(QStringLiteral("more"), wheres.join(QStringLiteral(" · ")));
            out.insert(QStringLiteral("checks"), checks);
        } else {
            // Board 67: the dim group's line, a few names and where they go.
            QStringList more;
            if (!serverWide(group.action) && !names.isEmpty())
                more << names.mid(0, 2).join(QStringLiteral(", ")) +
                            (names.size() > 2 ? QStringLiteral("…") : QString());
            for (const QString &folder : std::as_const(folders))
                more << QStringLiteral("%1 → %2").arg(perFolder.value(folder)).arg(folder);
            if (group.action == QLatin1String("locate"))
                more << QStringLiteral("every file found");
            out.insert(QStringLiteral("more"), more.join(QStringLiteral(" · ")));
        }
        if (count > 0 || copyRows.isEmpty())
            groups.append(out);
        if (!copyRows.isEmpty()) {
            // FT7: "Use the copies in TO · N", a box per torrent, its sentence summed once.
            groups.append(QVariantMap{
                {QStringLiteral("action"), QStringLiteral("use-copy")},
                {QStringLiteral("head"),
                 QStringLiteral("Use the copies in %1 · %2").arg(group.to).arg(copyRows.size())},
                {QStringLiteral("asks"), true},
                {QStringLiteral("count"), int(copyRows.size())},
                {QStringLiteral("unit"), QStringLiteral("copy")},
                {QStringLiteral("units"), QStringLiteral("copies")},
                {QStringLiteral("rows"), copyRows},
                {QStringLiteral("more"), AgentPlan::copiesLine(copies)},
                {QStringLiteral("checks"), copyChecks}});
        }
    }
    QVariantMap request{{QStringLiteral("action"), QStringLiteral("plan")},
                        {QStringLiteral("plan"), true},
                        {QStringLiteral("head"), QStringLiteral("An agent asks to run a plan")},
                        {QStringLiteral("groups"), groups}};
    addCaller(&request, run->caller);
    if (request.value(QStringLiteral("word")).toString() == QLatin1String("omaseed do"))
        request.insert(QStringLiteral("word"), QStringLiteral("omaseed do --plan"));
    request.insert(QStringLiteral("allowText"), QStringLiteral("allow these"));
    return request;
}

void AgentDo::planAsk(const std::shared_ptr<PlanRun> &run)
{
    if (!run->asks.contains(true)) {
        // Settings allow every line that asked now: the plan runs as an allowed one.
        planRunNext(run);
        return;
    }
    const QString subject =
        QStringLiteral("a plan of %1")
            .arg(countOf(run->plan.lines.size(), QStringLiteral("line"), QStringLiteral("lines")));
    const core::AgentOrigin origin = originOf(run->caller, false);
    const auto notRun = [run](const QString &code, const QString &message, bool shown) {
        auto fields = envelope();
        fields.append({QStringLiteral("plan"), true});
        fields.append({QStringLiteral("asked"), shown});
        fields.append({QStringLiteral("answer"),
                       code == QLatin1String("refused") ? QStringLiteral("refused")
                                                        : QStringLiteral("no-answer")});
        fields.append(
            {QStringLiteral("error"),
             QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}});
        run->reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
    };
    QPointer<AgentDo> self(this);
    const bool opened = m_app->agentAsk()->ask(
        planRequest(run),
        [self, run, subject, origin, notRun](const QString &answer, const QVariantList &ticks) {
            if (answer == QLatin1String("allowed") && !self.isNull()) {
                run->asked = true;
                for (const QVariant &tick : ticks)
                    run->ticks.insert(tick.toString());
                run->next = 0;
                self->planRunNext(run);
                return;
            }
            const bool refused = answer == QLatin1String("refused");
            const bool left = answer == QLatin1String("switched");
            if (!self.isNull())
                self->m_app->noteAgentRefusal(QStringLiteral("plan"),
                                              refused ? QStringLiteral("refused in the window")
                                              : left  ? QStringLiteral("the server was switched")
                                                      : QStringLiteral("no answer in the window"),
                                              origin,
                                              subject);
            if (left) {
                notRun(QStringLiteral("not-current"), switchedWords(run->caller.server), true);
                return;
            }
            notRun(refused ? QStringLiteral("refused") : QStringLiteral("no-answer"),
                   refused ? QStringLiteral("Refused in omaseed's window: none of the plan ran.")
                   : answer == QLatin1String("allowed")
                       ? QStringLiteral("omaseed went away before it could run the plan: none "
                                        "of it ran.")
                       : QStringLiteral("Nobody answered in omaseed's window for 2 minutes: "
                                        "none of the plan ran."),
                   true);
        });
    if (opened) {
        // docs/67 §6: "Asking in omaseed's window… 6 removes ask." on the CLI's stderr.
        QStringList order;
        QHash<QString, int> asked;
        for (qsizetype i = 0; i < run->plan.lines.size(); ++i) {
            if (!run->asks.value(i))
                continue;
            const AgentPlan::Line &line = run->plan.lines.at(i);
            if (!asked.contains(line.action))
                order << line.action;
            asked[line.action] += weightOf(line, run->checks.value(i));
        }
        QStringList words;
        int total = 0;
        for (const QString &action : std::as_const(order)) {
            words << asksFor(action, asked.value(action));
            total += asked.value(action);
        }
        m_service->sayAsking(run->caller.wordPid,
                             QStringLiteral("Asking in omaseed's window… %1 %2.")
                                 .arg(words.join(QStringLiteral(", ")),
                                      total == 1 ? QStringLiteral("asks") : QStringLiteral("ask")));
    } else {
        m_app->noteAgentRefusal(QStringLiteral("plan"),
                                QStringLiteral("not asked: another ask was open"),
                                origin,
                                subject);
        notRun(QStringLiteral("no-answer"),
               QStringLiteral("Another ask is open in omaseed's window, so the plan wasn't asked: "
                              "none of it ran. Ask again once it is answered."),
               false);
    }
}

void AgentDo::planRunNext(const std::shared_ptr<PlanRun> &run)
{
    if (run->answers.size() < run->plan.lines.size()) {
        run->answers = QList<QJsonObject>(run->plan.lines.size());
        run->unticked = QList<QJsonArray>(run->plan.lines.size());
        run->planId = ++m_lastPlan;
    }
    if (run->next >= run->plan.lines.size()) {
        planDone(run);
        return;
    }
    const int i = run->next++;
    const QPointer<AgentDo> self(this);
    const auto onward = [self, run]() {
        QTimer::singleShot(0, self, [self, run]() {
            if (!self.isNull())
                self->planRunNext(run);
        });
    };
    const AgentPlan::Line &given = run->plan.lines.at(i);
    const QJsonArray torrents = resolved(run->checks.at(i));
    AgentPlan::Line line = given;
    const bool asks = run->asks.at(i);
    if (asks) {
        // Only what the person left ticked (GT4); the rest is said as unticked.
        if (torrents.isEmpty() || given.action == QLatin1String("move-back")) {
            if (!run->ticks.contains(QString::number(i))) {
                run->unticked[i] =
                    torrents.isEmpty()
                        ? QJsonArray{QJsonObject{{QStringLiteral("name"), given.action}}}
                        : torrents;
                onward();
                return;
            }
        } else {
            line.torrents.clear();
            QJsonArray left;
            for (const QJsonValue &value : torrents) {
                const QJsonObject torrent = value.toObject();
                const QString hash = torrent.value(QStringLiteral("hash")).toString();
                if (run->ticks.contains(QStringLiteral("%1:%2").arg(i).arg(hash)))
                    line.torrents << hash;
                else
                    left.append(QJsonObject{
                        {QStringLiteral("hash"), hash},
                        {QStringLiteral("name"), torrent.value(QStringLiteral("name"))}});
            }
            run->unticked[i] = left;
            if (line.torrents.isEmpty()) {
                onward();
                return;
            }
        }
    } else if (!torrents.isEmpty() && given.action != QLatin1String("move-back")) {
        // The hashes its check matched, so a prefix can't match another torrent since.
        line.torrents.clear();
        for (const QJsonValue &value : torrents)
            line.torrents << value.toObject().value(QStringLiteral("hash")).toString();
    }
    QJsonObject options = lineOptions(run->plan, line, run->server, false);
    options.insert(QStringLiteral("inPlan"), true);
    options.insert(QStringLiteral("planId"), run->planId);
    const auto go = [self, run, i, onward, options, asks, given]() {
        if (self.isNull())
            return;
        self->proceed(
            compact(options),
            run->caller,
            [run, i, onward, given](const QString &json) {
                run->answers[i] = QJsonDocument::fromJson(json.toUtf8()).object();
                if (given.action == QLatin1String("locate"))
                    for (const QJsonValue &value :
                         run->answers.at(i).value(QStringLiteral("done")).toArray())
                        run->located.insert(
                            value.toObject().value(QStringLiteral("hash")).toString(), given.to);
                onward();
            },
            asks);
    };
    // The lines that ask who else uses the files, from the library as omaseed last read it.
    if (given.action == QLatin1String("delete") || given.action == QLatin1String("remove") ||
        given.action == QLatin1String("move") || given.action == QLatin1String("move-back")) {
        QStringList hashes = line.torrents;
        if (given.action == QLatin1String("move-back")) // it names its move, not its torrents
            for (const QJsonValue &value : torrents)
                hashes << value.toObject().value(QStringLiteral("hash")).toString();
        const auto free = [self, run, i, hashes, go, onward]() {
            if (!self.isNull())
                self->planWhenFree(run, i, hashes, go, onward);
        };
        run->waits = 0;
        planWhenSeen(run, i, free, onward);
    } else {
        go();
    }
}

void AgentDo::planWhenFree(const std::shared_ptr<PlanRun> &run,
                           int i,
                           const QStringList &hashes,
                           const std::function<void()> &go,
                           const std::function<void()> &onward)
{
    const auto fail = [run, i, onward](const QString &json) {
        run->answers[i] = QJsonDocument::fromJson(json.toUtf8()).object();
        onward();
    };
    const std::optional<QJsonObject> taken = planTakes(
        run,
        i,
        hashes,
        [this, run, i, hashes, go, onward]() { planWhenFree(run, i, hashes, go, onward); },
        fail);
    if (!taken)
        return;
    if (taken->isEmpty()) {
        go();
        return;
    }
    run->answers[i] = *taken;
    onward();
}

void AgentDo::planWhenSeen(const std::shared_ptr<PlanRun> &run,
                           int i,
                           const std::function<void()> &go,
                           const std::function<void()> &onward)
{
    core::SyncEngine *sync = m_app->engine();
    // The server says a folder its own way, without the line's "//" or "..".
    const auto folderOf = [](const QString &path) {
        return QDir::cleanPath(core::SharedData::normalize(path));
    };
    const auto seen = [sync, run, folderOf]() {
        const core::TorrentModel *model = sync->torrents();
        for (auto it = run->located.cbegin(); it != run->located.cend(); ++it)
            if (const int row = model->indexOfHash(it.key());
                row >= 0 && folderOf(model->torrentAt(row).savePath) != folderOf(it.value()))
                return false;
        return true;
    };
    if (seen()) {
        go();
        return;
    }
    QPointer<AgentDo> self(this);
    auto connection = std::make_shared<QMetaObject::Connection>();
    auto over = std::make_shared<bool>(false);
    const auto end = [self, run, i, go, onward, connection, over](bool shown) {
        if (*over)
            return;
        *over = true;
        QObject::disconnect(*connection);
        if (self.isNull())
            return;
        if (shown) {
            go();
            return;
        }
        run->answers[i] =
            QJsonDocument::fromJson(
                AgentService::failure(
                    kCommand,
                    QStringLiteral("failed"),
                    core::AnnounceMask::maskText(
                        QStringLiteral("%1 doesn't say yet where the plan's locate put its "
                                       "torrents, so omaseed can't know who uses these files: "
                                       "nothing done.")
                            .arg(self->m_service->currentServer().name)))
                    .toUtf8())
                .object();
        onward();
    };
    *connection = connect(sync, &core::SyncEngine::synced, this, [seen, end](bool) {
        if (seen())
            end(true);
    });
    QTimer::singleShot(kSeenWaitMs, this, [end]() { end(false); });
    sync->pollSoon();
}

void AgentDo::planDone(const std::shared_ptr<PlanRun> &run)
{
    // Board 67 §6's answer: per line done, failed and unticked; the plan's last line.
    QJsonArray lines;
    int of = 0;
    int done = 0;
    // #304: what the plan's one strip, journal and last line say.
    int rechecking = 0;
    int leftOut = 0; ///< C56 RF5: torrents a move line left out at its turn, never done
    int acted = 0;
    int didnt = 0;
    QStringList actedOrder;
    QHash<QString, int> actedBy;
    QStringList torrentLines;
    for (qsizetype i = 0; i < run->plan.lines.size(); ++i) {
        const AgentPlan::Line &line = run->plan.lines.at(i);
        const QJsonObject &check = run->checks.at(i);
        const QJsonObject &answer = run->answers.at(i);
        of += weightOf(line, check);
        QJsonObject out{{QStringLiteral("action"), line.action}};
        if (!line.to.isEmpty())
            out.insert(QStringLiteral("to"), line.to);
        if (!line.move.isEmpty())
            out.insert(QStringLiteral("move"), line.move);
        QJsonArray lineDone;
        QJsonArray failed;
        const bool ran = !answer.isEmpty();
        if (ran && isFailure(answer)) {
            // Refused or failed as it ran (a setting changed, a torrent gone): this line alone.
            const QJsonObject failure{{QStringLiteral("code"), codeOf(answer)},
                                      {QStringLiteral("message"), messageOf(answer)}};
            const QJsonArray torrents = resolved(check);
            if (torrents.isEmpty()) {
                failed.append(failure);
            } else {
                QSet<QString> unticked;
                for (const QJsonValue &left : run->unticked.at(i))
                    unticked.insert(left.toObject().value(QStringLiteral("hash")).toString());
                for (const QJsonValue &value : torrents) {
                    const QJsonObject torrent = value.toObject();
                    if (unticked.contains(torrent.value(QStringLiteral("hash")).toString()))
                        continue;
                    QJsonObject entry = failure;
                    entry.insert(QStringLiteral("hash"), torrent.value(QStringLiteral("hash")));
                    entry.insert(QStringLiteral("name"), torrent.value(QStringLiteral("name")));
                    failed.append(entry);
                }
            }
        } else if (ran) {
            lineDone = answer.value(QStringLiteral("done")).toArray();
            failed = answer.value(QStringLiteral("failed")).toArray();
            const bool none = serverWide(line.action) ||
                              (line.action == QLatin1String("move-back") && lineDone.isEmpty());
            done += none && failed.isEmpty() ? 1 : int(lineDone.size());
            if (line.action == QLatin1String("move")) {
                // C56 RF5 (#341): what its turn left out counts in `of` and never as done (one
                // its check had already left out wasn't counted there).
                QSet<QString> counted;
                for (const QJsonValue &value : resolved(check))
                    counted.insert(value.toObject().value(QStringLiteral("hash")).toString());
                for (const QJsonValue &value : answer.value(QStringLiteral("skipped")).toArray()) {
                    ++leftOut;
                    if (!counted.contains(
                            value.toObject().value(QStringLiteral("hash")).toString()))
                        ++of;
                }
            }
            for (const QString &key : {QStringLiteral("job"),
                                       QStringLiteral("queued"),
                                       QStringLiteral("count"),
                                       QStringLiteral("skipped")})
                if (answer.contains(key))
                    out.insert(key, answer.value(key));
            out.insert(QStringLiteral("outcome"), answer.value(QStringLiteral("outcome")));
        }
        out.insert(QStringLiteral("done"), lineDone);
        out.insert(QStringLiteral("failed"), failed);
        if (line.action == QLatin1String("locate") || line.action == QLatin1String("recheck"))
            rechecking += int(lineDone.size());
        if (ran) {
            const bool wide = serverWide(line.action);
            const int count = wide ? 1 : int(lineDone.size() + failed.size());
            // DECISIONS C61 FT8: the journal's "(34 move, 4 use the copy there)".
            int copies = 0;
            for (const QJsonValue &value : std::as_const(lineDone))
                copies += value.toObject().value(QStringLiteral("copy")).toBool() ? 1 : 0;
            const QString usesCopy = QStringLiteral("use the copy there");
            if (count > copies && !actedBy.contains(line.action))
                actedOrder << line.action;
            if (copies > 0 && !actedBy.contains(usesCopy))
                actedOrder << usesCopy;
            if (count > copies)
                actedBy[line.action] += count - copies;
            if (copies > 0)
                actedBy[usesCopy] += copies;
            acted += count;
            didnt += int(failed.size());
            const QString where = line.to.isEmpty() ? QString()
                                  : line.action == QLatin1String("locate")
                                      ? QStringLiteral(" in %1").arg(line.to)
                                      : QStringLiteral(" to %1").arg(line.to);
            if (wide && failed.isEmpty())
                torrentLines << QStringLiteral("agent: %1 on %2, in the plan")
                                    .arg(line.action, run->caller.server);
            for (const QJsonValue &value : std::as_const(lineDone))
                // DECISIONS C61 FT8: a copy already there is said as the move's own landing.
                torrentLines << QStringLiteral("agent: %1 on %2%3%4, in the plan")
                                    .arg(line.action,
                                         value.toObject().value(QStringLiteral("name")).toString(),
                                         where,
                                         value.toObject().value(QStringLiteral("copy")).toBool()
                                             ? QStringLiteral(", using the copy there")
                                             : QString());
            for (const QJsonValue &value : std::as_const(failed)) {
                const QJsonObject each = value.toObject();
                const QString name = each.value(QStringLiteral("name")).toString();
                torrentLines << QStringLiteral("agent: %1%2%3, in the plan, didn't: %4")
                                    .arg(line.action,
                                         name.isEmpty() ? QString() : QStringLiteral(" on ") + name,
                                         where,
                                         each.value(QStringLiteral("message")).toString());
            }
        }
        if (run->asks.at(i))
            out.insert(QStringLiteral("unticked"), run->unticked.at(i));
        lines.append(out);
    }
    auto fields = envelope();
    fields.append({QStringLiteral("plan"), true});
    fields.append({QStringLiteral("server"), run->caller.server});
    fields.append({QStringLiteral("asked"), run->asked});
    fields.append({QStringLiteral("answer"),
                   run->asked ? QStringLiteral("allowed") : QStringLiteral("not-asked")});
    fields.append({QStringLiteral("torrents"), of});
    fields.append({QStringLiteral("rechecking"), rechecking});
    fields.append({QStringLiteral("lines"), lines});
    fields.append({QStringLiteral("outcome"), AgentPlan::outcome(done, of, rechecking, leftOut)});
    if (acted > 0) {
        QStringList by;
        for (const QString &action : std::as_const(actedOrder))
            by << QStringLiteral("%1 %2").arg(actedBy.value(action)).arg(action);
        const QString subject =
            countOf(acted, QStringLiteral("torrent"), QStringLiteral("torrents"));
        m_app->noteAgentPlan(run->planId,
                             originOf(run->caller, run->asked),
                             subject,
                             QStringLiteral("%1 (%2)").arg(subject, by.join(QStringLiteral(", "))),
                             didnt > 0 ? QStringLiteral("%1 didn't").arg(didnt) : QString(),
                             torrentLines,
                             AgentPlan::doneLine(done, of, rechecking, leftOut));
    }
    run->reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
}

} // namespace omaseed::app
