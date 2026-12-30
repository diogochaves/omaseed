#include "ui/app/AgentDo.hpp"

#include "core/ActionOutcome.hpp"
#include "core/AgentAnswers.hpp"
#include "core/AgentGate.hpp"
#include "core/AgentWords.hpp"
#include "core/AnnounceMask.hpp"
#include "core/DeleteKeeps.hpp"
#include "core/Format.hpp"
#include "core/FreeSpace.hpp"
#include "core/LocateCheck.hpp"
#include "core/MoveHistory.hpp"
#include "core/MoveJob.hpp"
#include "core/OtherLibraries.hpp"
#include "core/PauseHold.hpp"
#include "core/ProblemLog.hpp"
#include "core/RemovedKeep.hpp"
#include "core/SharedData.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/TorrentProblem.hpp"
#include "core/Version.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/MoveController.hpp"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QTime>
#include <QTimer>
#include <QUrl>

#include <memory>

namespace omaseed::app {

namespace Answers = core::AgentAnswers;
namespace AgentWords = core::AgentWords;
using core::AgentGate;

namespace {

const QString kCommand = QStringLiteral("do");

/// What Do's options say (C45 V3: only what was given).
struct DoOptions
{
    bool list = false;
    bool dryRun = false;
    /// DECISIONS C61 FT4: `do move --keep-source`: the copies a move uses keep their source.
    bool keepSource = false;
    QString action;
    QStringList torrents;
    QString to;
    QString move;
    QString server;
    QString plan;        ///< a plan's text (#296)
    bool probe = false;  ///< the app's own: answer the ask's map, open nothing (a plan's)
    bool inPlan = false; ///< the app's own: a plan's line, never asked on its own
    int planId = 0;      ///< the app's own: the plan it is a line of (#304, App::AgentAct::plan)
    /// The app's own: the torrents the plan's remove and delete lines name, as given; a
    /// sharer among them doesn't stay for a remove line (C56 RF4).
    QStringList planGoing;
    /// C54 QD3: queueing's {on, downloads, uploads, torrents, ignoreSlow}; empty otherwise.
    QJsonObject queueing;
    QString usage; ///< "" when the options are good
};

DoOptions parseOptions(const QString &json)
{
    DoOptions options;
    if (json.trimmed().isEmpty())
        return options;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        options.usage = AgentWords::doesNotTake(kCommand, json);
        return options;
    }
    const QJsonObject object = document.object();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        const QString key = it.key();
        const QJsonValue value = it.value();
        bool good = true;
        if (key == QLatin1String("list") || key == QLatin1String("dryRun") ||
            key == QLatin1String("probe") || key == QLatin1String("inPlan") ||
            key == QLatin1String("keepSource")) {
            good = value.isBool();
            (key == QLatin1String("list")         ? options.list
             : key == QLatin1String("dryRun")     ? options.dryRun
             : key == QLatin1String("probe")      ? options.probe
             : key == QLatin1String("keepSource") ? options.keepSource
                                                  : options.inPlan) = value.toBool();
        } else if (key == QLatin1String("planId")) {
            good = value.isDouble() && value.toInt() > 0;
            options.planId = value.toInt();
        } else if (key == QLatin1String("planGoing")) {
            good = value.isArray();
            for (const QJsonValue &query : value.toArray())
                options.planGoing << query.toString().toLower();
        } else if (key == QLatin1String("torrents")) {
            good = value.isArray();
            for (const QJsonValue &hash : value.toArray()) {
                good = good && hash.isString() && !hash.toString().trimmed().isEmpty();
                options.torrents << hash.toString().toLower();
            }
        } else if (key == QLatin1String("action") || key == QLatin1String("to") ||
                   key == QLatin1String("move") || key == QLatin1String("server")) {
            good = value.isString();
            const QString text = value.toString();
            if (key == QLatin1String("action"))
                options.action = text;
            else if (key == QLatin1String("to"))
                options.to = text;
            else if (key == QLatin1String("move"))
                options.move = text;
            else
                options.server = text;
        } else if (key == QLatin1String("queueing")) {
            good = value.isObject() && !value.toObject().isEmpty();
            options.queueing = value.toObject();
        } else if (key == QLatin1String("plan")) {
            // C50 GT4: the plan's text, as the CLI read it (PLAN Q13).
            good = value.isString() && !value.toString().trimmed().isEmpty();
            options.plan = value.toString();
        } else {
            good = false;
        }
        if (!good) {
            options.usage = AgentWords::doesNotTake(kCommand, key);
            return options;
        }
    }
    if (!options.plan.isEmpty()) {
        // A plan names its own actions, torrents and folders.
        if (options.list || !options.action.isEmpty() || !options.torrents.isEmpty() ||
            !options.to.isEmpty() || !options.move.isEmpty())
            options.usage = QStringLiteral("omaseed: do --plan takes the plan alone, with "
                                           "--dry-run or --server: its lines name the actions.");
        return options;
    }
    if (options.keepSource && options.action != QLatin1String("move")) {
        options.usage = AgentWords::doesNotTake(kCommand, QStringLiteral("keepSource"));
        return options;
    }
    if (!options.list && options.action.isEmpty())
        options.usage = QStringLiteral("omaseed: do takes an action and its torrents: omaseed do "
                                       "recheck 3f9a1c0e. omaseed do --list says what it may do.");
    return options;
}

QString countOf(qsizetype n, const QString &one, const QString &many)
{
    return QStringLiteral("%1 %2").arg(n).arg(n == 1 ? one : many);
}

QJsonArray torrentsJson(const QList<Answers::LogTorrent> &torrents)
{
    QJsonArray out;
    for (const Answers::LogTorrent &torrent : torrents)
        out.append(QJsonObject{{QStringLiteral("hash"), torrent.hash},
                               {QStringLiteral("name"), torrent.name}});
    return out;
}

/// The envelope every do answer starts with (C45 V4).
QList<std::pair<QString, QJsonValue>> envelope(const QString &action)
{
    QList<std::pair<QString, QJsonValue>> fields{
        {QStringLiteral("v"), 1},
        {QStringLiteral("command"), kCommand},
        {QStringLiteral("at"), AgentWords::isoUtc(QDateTime::currentDateTimeUtc())},
        {QStringLiteral("omaseed"), core::version()},
    };
    if (!action.isEmpty())
        fields.append({QStringLiteral("action"), action});
    return fields;
}

/// The subject as the strip says it: the one torrent's name, else the count.
QString subjectOf(const QList<Answers::LogTorrent> &torrents)
{
    if (torrents.size() == 1)
        return torrents.constFirst().name;
    return countOf(torrents.size(), QStringLiteral("torrent"), QStringLiteral("torrents"));
}

/// An answer that ran nothing because of the ask: refused, unanswered, or not asked at all.
QString
notAskedAnswer(const QString &action, const QString &code, const QString &message, bool shown)
{
    auto fields = envelope(action);
    fields.append({QStringLiteral("asked"), shown});
    fields.append({QStringLiteral("answer"),
                   code == QLatin1String("refused") ? QStringLiteral("refused")
                                                    : QStringLiteral("no-answer")});
    fields.append(
        {QStringLiteral("error"),
         QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}});
    return QString::fromUtf8(AgentWords::orderedJson(fields));
}

/// The journal names what started the word (V17), else the word's own pid.
core::AgentOrigin originOf(const core::ProcParent::Caller &caller, bool asked)
{
    core::AgentOrigin origin;
    origin.caller = caller.parent;
    origin.pid = caller.parentPid != 0 ? caller.parentPid : caller.wordPid;
    origin.asked = asked;
    return origin;
}

/// How long an agent's move waits for its plan's file lists, listings and room (#293).
constexpr int kPlanWaitMs = 20000;

/// C53 DF3, #320: how many times in a row `do delete`, `do remove` and `do move` wait half a
/// second for the file lists the shared-data check needs with none coming in: about 20 s.
constexpr int kSharedTries = 40;

/// A plan's probe of a line Settings allows now (its line turned to allow since the plan's
/// check): nothing runs, the answer says it would (`{"runs": true}`), and the line shows dim in
/// the plan's window and runs with the plan once the person allows it (C50 GT4), never before.
bool probeRuns(bool probe, const std::function<void(const QString &)> &reply)
{
    if (!probe)
        return false;
    reply(QStringLiteral(R"({"runs":true})"));
    return true;
}

/// C54 QD3: on a bool, each limit a whole number of -1 or more, ignoreSlow a bool, nothing else.
bool queueingGood(const QJsonObject &queueing)
{
    if (!queueing.value(QLatin1String("on")).isBool())
        return false;
    for (auto it = queueing.constBegin(); it != queueing.constEnd(); ++it) {
        const QString key = it.key();
        const QJsonValue value = it.value();
        if (key == QLatin1String("on") || key == QLatin1String("ignoreSlow")) {
            if (!value.isBool())
                return false;
        } else if (key == QLatin1String("downloads") || key == QLatin1String("uploads") ||
                   key == QLatin1String("torrents")) {
            if (!value.isDouble() || value.toDouble() != double(value.toInt()) ||
                value.toInt() < -1)
                return false;
        } else {
            return false;
        }
    }
    return true;
}

/// C54 QD3's words for an engine omaseed can't set queueing on: what that engine has.
QString queueingNotOffered(const Answers::Server &server)
{
    if (server.engine == QLatin1String("transmission"))
        return QStringLiteral("omaseed do queueing is qBittorrent's for now. %1 is a Transmission: "
                              "it has a download queue and a seed queue, each with its own size, "
                              "no total and no rule for slow torrents; set them in Transmission's "
                              "own settings.")
            .arg(server.name);
    if (server.engine == QLatin1String("deluge"))
        return QStringLiteral("omaseed do queueing is qBittorrent's for now. %1 is a Deluge: it "
                              "always queues, with limits on active downloading, seeding and the "
                              "total; set them in Deluge's own preferences.")
            .arg(server.name);
    return QStringLiteral("omaseed do queueing is qBittorrent's for now, and %1 isn't one.")
        .arg(server.name);
}

} // namespace

AgentDo::AgentDo(App *app, AgentService *service)
    : QObject(service)
    , m_app(app)
    , m_service(service)
{}

void AgentDo::run(const QString &json, uint callerPid, const Reply &reply)
{
    // probe, inPlan, planId and planGoing are the plan's own (AgentDoPlan.cpp): never
    // from the bus.
    const QJsonObject given = QJsonDocument::fromJson(json.toUtf8()).object();
    for (const QString &key : {QStringLiteral("probe"),
                               QStringLiteral("inPlan"),
                               QStringLiteral("planId"),
                               QStringLiteral("planGoing")})
        if (given.contains(key)) {
            reply(AgentService::failure(
                kCommand, QStringLiteral("usage"), AgentWords::doesNotTake(kCommand, key)));
            return;
        }
    // V17: who asked, read once: the word's process as the bus named it, and its parent.
    proceed(json,
            Caller{core::ProcParent::callerOf(callerPid, m_procRoot),
                   m_app->serverSession(),
                   m_service->currentServer().name},
            reply,
            false);
}

bool AgentDo::switched(const Caller &caller, const Reply &reply)
{
    if (!caller.session.over())
        return false;
    reply(AgentService::failure(
        kCommand, QStringLiteral("not-current"), AgentDo::switchedWords(caller.server)));
    return true;
}

QString AgentDo::switchedWords(const QString &server)
{
    return QStringLiteral("The server was switched or edited before this ran on %1: not done.")
        .arg(server);
}

void AgentDo::proceed(const QString &json, const Caller &caller, const Reply &reply, bool asked)
{
    const auto fail = [&reply](const QString &code, const QString &message) {
        reply(AgentService::failure(kCommand, code, message));
    };
    const DoOptions options = parseOptions(json);
    if (!options.usage.isEmpty()) {
        fail(QStringLiteral("usage"), options.usage);
        return;
    }
    const AgentGate &gate = m_app->agentGate();

    // GT3: do --list says the lines as they stand. It reads no library, so it answers with
    // Reads off too: that is how an agent learns why it gets nothing (assumed, S3).
    if (options.list) {
        auto fields = envelope(QString());
        fields.append({QStringLiteral("list"), true});
        fields.append({QStringLiteral("lines"), gate.listLines()});
        fields.append(
            {QStringLiteral("never"), QJsonArray::fromStringList(AgentGate::neverActions())});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    // C50 GT4: a plan, each of its lines a do of its own (AgentDoPlan.cpp).
    if (!options.plan.isEmpty()) {
        runPlan(options.plan, options.server, options.dryRun, caller, reply);
        return;
    }

    const QString action = options.action;
    if (m_app->isDemoMode()) {
        fail(QStringLiteral("not-allowed"), QStringLiteral("A demo acts on nothing.")); // Q15
        return;
    }
    const AgentGate::Decision decision = gate.decide(action);
    // C45 V18: a refusal by the gate is still an agent's try, for the journal and the row's
    // last line; a dry run tried nothing (GT5).
    const core::AgentOrigin origin = originOf(caller, asked);
    const auto noteRefused = [this, &options, &action, &origin](const QString &how,
                                                                const QString &subject = {}) {
        if (!options.dryRun)
            m_app->noteAgentRefusal(action, how, origin, subject);
    };
    if (decision == AgentGate::Decision::Never) {
        noteRefused(QStringLiteral("never"));
        // C45 V14, docs/62 V13's words.
        fail(QStringLiteral("never"),
             QStringLiteral("omaseed do doesn't rename or change settings: those stay "
                            "with the person, in the window."));
        return;
    }
    if (decision == AgentGate::Decision::Off) {
        if (const QString off = m_service->readsOff(kCommand); !off.isEmpty()) {
            noteRefused(QStringLiteral("not allowed: Reads is off"));
            reply(off); // C50 GT8
            return;
        }
        const AgentGate::Kind kind = AgentGate::kindOf(action);
        const QString line = AgentGate::keyOf(kind);
        noteRefused(
            QStringLiteral("not allowed: %1 is off").arg(line.left(1).toUpper() + line.mid(1)));
        fail(QStringLiteral("not-allowed"),
             QStringLiteral("omaseed doesn't let agents %1: %2 is off in Settings › General › "
                            "Agents. Only the person can change that.")
                 .arg(action, line.left(1).toUpper() + line.mid(1)));
        return;
    }

    static const QStringList built{
        QStringLiteral("retry"),       QStringLiteral("start-here"), QStringLiteral("recheck"),
        QStringLiteral("reannounce"),  QStringLiteral("dismiss"),    QStringLiteral("pause"),
        QStringLiteral("resume"),      QStringLiteral("move"),       QStringLiteral("move-back"),
        QStringLiteral("move-resume"), QStringLiteral("move-end"),   QStringLiteral("locate"),
        QStringLiteral("remove"),      QStringLiteral("delete"),     QStringLiteral("stop"),
        QStringLiteral("start"),       QStringLiteral("top"),        QStringLiteral("bottom"),
        QStringLiteral("up"),          QStringLiteral("down"),       QStringLiteral("queueing")};
    if (!built.contains(action)) {
        fail(QStringLiteral("usage"), AgentWords::notYet(QStringLiteral("do ") + action));
        return;
    }
    const bool serverWide = action == QLatin1String("pause") || action == QLatin1String("resume");
    const bool isMove = action == QLatin1String("move");
    const bool isBack = action == QLatin1String("move-back");
    // C56 RF7: the band's choices on a move paused for room.
    const bool isRoomChoice =
        action == QLatin1String("move-resume") || action == QLatin1String("move-end");
    const bool isLocate = action == QLatin1String("locate");
    const bool isQueueing = action == QLatin1String("queueing");
    if (isQueueing != !options.queueing.isEmpty() ||
        (isQueueing && (!options.torrents.isEmpty() || !options.to.isEmpty() ||
                        !options.move.isEmpty() || !queueingGood(options.queueing)))) {
        // The CLI never sends these (AgentWords::parse); busctl might.
        fail(QStringLiteral("usage"),
             isQueueing ? QStringLiteral("omaseed: do queueing takes on or off and the limits to "
                                         "set, no torrents: omaseed do queueing on --downloads "
                                         "15.")
                        : AgentWords::doesNotTake(kCommand, QStringLiteral("queueing")));
        return;
    }
    if (isLocate &&
        (options.to.trimmed().isEmpty() || !options.move.isEmpty() || options.torrents.isEmpty())) {
        fail(QStringLiteral("usage"),
             QStringLiteral("omaseed: do locate takes the torrents' hashes and --to FOLDER, the "
                            "folder that holds their files: omaseed do locate 3f9a1c0e --to "
                            "/data/music."));
        return;
    }
    if (isMove &&
        (options.to.trimmed().isEmpty() || !options.move.isEmpty() || options.torrents.isEmpty())) {
        fail(QStringLiteral("usage"),
             QStringLiteral("omaseed: do move takes the torrents' hashes and --to FOLDER: "
                            "omaseed do move 3f9a1c0e --to /data/music."));
        return;
    }
    if ((isBack || isRoomChoice) && (options.move.trimmed().isEmpty() || !options.to.isEmpty() ||
                                     !options.torrents.isEmpty())) {
        fail(QStringLiteral("usage"),
             QStringLiteral("omaseed: do %1 takes one move's id: omaseed moves --json "
                            "gives them.")
                 .arg(action));
        return;
    }
    if (!isMove && !isBack && !isRoomChoice && !isLocate && !isQueueing &&
        (!options.to.isEmpty() || !options.move.isEmpty() ||
         serverWide != options.torrents.isEmpty())) {
        // The CLI never sends these (AgentWords::parse); busctl might.
        fail(QStringLiteral("usage"),
             serverWide ? QStringLiteral("omaseed: do %1 takes no torrents: it holds the whole "
                                         "server, as the window's %1 does.")
                              .arg(action)
                        : QStringLiteral("omaseed: do %1 takes the torrents' hashes, or 8 or more "
                                         "of their first characters: omaseed errors gives them.")
                              .arg(action));
        return;
    }

    if (switched(caller, reply))
        return;
    // The server, as the reads check it (C45 V6): only the one omaseed is on can act.
    const Answers::Server current = m_service->currentServer();
    if (!options.server.isEmpty()) {
        QString id;
        if (const QString refused = m_service->serverFailure(kCommand, options.server, &id);
            !refused.isEmpty()) {
            reply(refused);
            return;
        }
        if (id != current.id) {
            reply(m_service->notCurrent(kCommand, current.name, id));
            return;
        }
    }
    if (isQueueing && current.engine != QLatin1String("qbittorrent")) {
        // C54 QD3: only qBittorrent's for now; the words say what the other engine has.
        noteRefused(QStringLiteral("not offered on %1").arg(current.name));
        fail(QStringLiteral("not-offered"), queueingNotOffered(current));
        return;
    }
    if (m_service->firstSync(current)) {
        reply(m_service->firstSyncFailure(kCommand, current.name));
        return;
    }
    if (!current.reachable || !m_app->hasServer()) {
        fail(QStringLiteral("unreachable"),
             core::AnnounceMask::maskText(
                 QStringLiteral("%1 is unreachable, so it can't %2 now: %3")
                     .arg(current.name,
                          action,
                          current.problem ? current.problem->line : QString())));
        return;
    }

    // Every torrent named, before anything runs (V15).
    // Looked up, not walked: a plan's line may name thousands (#323).
    const Answers::TorrentIndex library(m_service->logLibrary());
    QList<Answers::LogTorrent> torrents;
    QStringList hashes;
    QSet<QString> named;
    for (const QString &query : options.torrents) {
        const Answers::TorrentMatch match = library.match(query, current.name);
        if (!match.code.isEmpty()) {
            fail(match.code, match.message);
            return;
        }
        if (named.contains(match.torrent.hash))
            continue;
        named.insert(match.torrent.hash);
        hashes << match.torrent.hash;
        torrents << match.torrent;
    }

    // Queueing reads qBittorrent's preferences first (C54 QD3).
    if (isQueueing) {
        proceedQueueing(json, caller, reply, asked, options.dryRun, options.queueing);
        return;
    }

    // Moves plan first, as the window's sheet does (#293).
    if (isMove || isBack) {
        proceedMove(json,
                    caller,
                    reply,
                    asked,
                    options.dryRun,
                    action,
                    hashes,
                    options.to.trimmed(),
                    options.move.trimmed());
        return;
    }

    // C56 RF7: a running move paused for room, resumed or ended as its band does.
    if (isRoomChoice) {
        if (options.inPlan) {
            fail(QStringLiteral("usage"),
                 QStringLiteral("omaseed: %1 is not a plan's line: run it as a do of its own.")
                     .arg(action));
            return;
        }
        proceedRoomChoice(
            json, caller, reply, asked, options.dryRun, action, options.move.trimmed());
        return;
    }

    // Locate finds the files first (#294, C50 GT2).
    if (isLocate) {
        proceedLocate(json,
                      caller,
                      reply,
                      asked,
                      options.dryRun,
                      decision == AgentGate::Decision::Ask,
                      hashes,
                      options.to.trimmed());
        return;
    }

    // Remove looks at the disk first (#295, C50 GT1).
    if (action == QLatin1String("remove")) {
        proceedRemove(json, caller, reply, asked, options.dryRun, hashes, 0);
        return;
    }

    // Delete looks for other torrents on the same files first (C53 DF3).
    if (action == QLatin1String("delete")) {
        proceedDelete(json, caller, reply, asked, options.dryRun, hashes, 0);
        return;
    }

    // Stop, start and the queue's order leave some torrents alone first (C54 QD1, QD2).
    static const QStringList queueWords{QStringLiteral("stop"),
                                        QStringLiteral("start"),
                                        QStringLiteral("top"),
                                        QStringLiteral("bottom"),
                                        QStringLiteral("up"),
                                        QStringLiteral("down")};
    if (queueWords.contains(action)) {
        const bool asks = decision == AgentGate::Decision::Ask;
        const bool dryRun = options.dryRun;
        core::SyncEngine *sync = m_app->engine();
        if (action != QLatin1String("stop") || !sync->isRunning()) {
            proceedQueue(json, caller, reply, asked, dryRun, asks, action, hashes);
            return;
        }
        // QD1: a recheck that began a moment ago shows only in the next poll, and a stop read
        // from the last one would cut it short (seen on a box's qBittorrent, 2026-12-02). So
        // stop polls now and sorts its torrents on what that poll says: two polls, since one
        // already out may predate the check (SyncEngine::pollSoon), or 4 s at most.
        QPointer<AgentDo> self(this);
        auto polls = std::make_shared<int>(0);
        auto done = std::make_shared<bool>(false);
        auto connection = std::make_shared<QMetaObject::Connection>();
        const auto go =
            [self, done, connection, json, caller, reply, asked, dryRun, asks, action, hashes]() {
                if (*done)
                    return;
                *done = true;
                QObject::disconnect(*connection);
                if (!self.isNull())
                    self->proceedQueue(json, caller, reply, asked, dryRun, asks, action, hashes);
            };
        *connection = connect(sync, &core::SyncEngine::synced, this, [polls, go](bool) {
            if (++*polls >= 2)
                go();
        });
        QTimer::singleShot(4000, this, go);
        sync->pollSoon();
        return;
    }

    // What each action needs of its torrents (refused: nothing runs).
    const core::ProblemLog *problems = m_app->engine()->problems();
    core::PauseHold *hold = m_app->pauseHold();
    if (action == QLatin1String("start-here")) {
        if (m_app->features().pausesOnError) {
            // C25 K24: the engine paused it, and only a recheck clears its error (the strip's
            // recheckFirst).
            fail(QStringLiteral("refused"),
                 QStringLiteral("Not started: %1 pauses a torrent whose move failed, and only a "
                                "recheck clears it. Recheck first.")
                     .arg(current.name));
            return;
        }
        for (const Answers::LogTorrent &torrent : std::as_const(torrents)) {
            if (problems == nullptr ||
                !problems->problem(torrent.hash).actions.contains(QStringLiteral("startHere"))) {
                fail(QStringLiteral("refused"),
                     QStringLiteral("Not started: %1 wasn't stopped by a failed move, and "
                                    "start-here is for one. retry starts it as it is.")
                         .arg(torrent.name));
                return;
            }
        }
    } else if (action == QLatin1String("dismiss")) {
        for (const Answers::LogTorrent &torrent : std::as_const(torrents)) {
            if (problems == nullptr || problems->failure(torrent.hash).isEmpty()) {
                fail(QStringLiteral("refused"),
                     QStringLiteral("Not dismissed: %1 shows no failure, so there is nothing to "
                                    "dismiss.")
                         .arg(torrent.name));
                return;
            }
        }
    } else if (serverWide) {
        if (hold == nullptr || hold->busy()) {
            fail(QStringLiteral("refused"),
                 QStringLiteral("A pause or a resume is already on its way on %1: ask again in a "
                                "moment.")
                     .arg(current.name));
            return;
        }
        if (action == QLatin1String("resume") && !hold->held()) {
            fail(QStringLiteral("refused"),
                 QStringLiteral("omaseed holds nothing paused on %1, so there is nothing to "
                                "resume.")
                     .arg(current.name));
            return;
        }
    }

    // GT5: every check made, nothing asked, nothing done.
    if (options.dryRun) {
        const bool asks = decision == AgentGate::Decision::Ask;
        auto fields = envelope(action);
        fields.append({QStringLiteral("dryRun"), true});
        fields.append(
            {QStringLiteral("would"), asks ? QStringLiteral("ask") : QStringLiteral("run")});
        fields.append({QStringLiteral("torrents"), torrentsJson(torrents)});
        fields.append(
            {QStringLiteral("outcome"),
             QStringLiteral("%1 would %2%3")
                 .arg(action,
                      asks ? QStringLiteral("ask in omaseed's window") : QStringLiteral("run"),
                      serverWide ? QStringLiteral(" on %1").arg(current.name)
                                 : QStringLiteral(" · ") + subjectOf(torrents))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    if (decision == AgentGate::Decision::Ask && !asked) {
        askFirst(json,
                 caller,
                 reply,
                 action,
                 serverWide ? current.name : subjectOf(torrents),
                 askRequest(action, hashes, current.name, caller));
        return;
    }

    if (probeRuns(options.probe, reply))
        return;

    // Allowed: run it as the window does, and answer once the server has.
    App::AgentAct act;
    act.word = action;
    act.origin = origin;
    act.plan = options.planId;
    const QString serverName = current.name;
    QPointer<AgentDo> self(this);
    const QString answered = asked ? QStringLiteral("allowed") : QStringLiteral("not-asked");
    act.answered = [self, reply, action, torrents, serverName, asked, answered](
                       const core::ActionOutcome &outcome) {
        if (self.isNull())
            return;
        if (action == QLatin1String("pause") || action == QLatin1String("resume")) {
            const int count = outcome.target.toInt();
            if (!outcome.cause.isEmpty()) {
                reply(AgentService::failure(
                    kCommand,
                    QStringLiteral("failed"),
                    core::AnnounceMask::maskText(QStringLiteral("%1 didn't %2: %3")
                                                     .arg(serverName, action, outcome.cause))));
                return;
            }
            const QString many =
                countOf(count, QStringLiteral("torrent"), QStringLiteral("torrents"));
            const QString said =
                action == QLatin1String("pause")
                    ? (count == 0 ? QStringLiteral("Nothing was running on %1: nothing paused.")
                                        .arg(serverName)
                                  : QStringLiteral("Paused %1 on %2: omaseed holds them until "
                                                   "resume.")
                                        .arg(many, serverName))
                    : QStringLiteral("Resumed %1 on %2.").arg(many, serverName);
            auto fields = envelope(action);
            fields.append({QStringLiteral("asked"), asked});
            fields.append({QStringLiteral("answer"), answered});
            fields.append({QStringLiteral("count"), count});
            fields.append({QStringLiteral("done"), QJsonArray()});
            fields.append({QStringLiteral("failed"), QJsonArray()});
            fields.append({QStringLiteral("outcome"), said});
            reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
            return;
        }
        QJsonArray done;
        QJsonArray failed;
        const QSet<QString> failedHashes(outcome.failedHashes.cbegin(),
                                         outcome.failedHashes.cend());
        for (const Answers::LogTorrent &torrent : torrents) {
            if (!failedHashes.contains(torrent.hash)) {
                done.append(QJsonObject{{QStringLiteral("hash"), torrent.hash},
                                        {QStringLiteral("name"), torrent.name}});
                continue;
            }
            const QString cause = outcome.cause.isEmpty()
                                      ? QStringLiteral("%1 refused it").arg(serverName)
                                      : outcome.cause;
            failed.append(QJsonObject{{QStringLiteral("hash"), torrent.hash},
                                      {QStringLiteral("name"), torrent.name},
                                      {QStringLiteral("code"), QStringLiteral("failed")},
                                      {QStringLiteral("message"), cause}});
        }
        QString said;
        if (action == QLatin1String("dismiss"))
            said = torrents.size() == 1
                       ? QStringLiteral("Failure dismissed · %1").arg(torrents.constFirst().name)
                       : QStringLiteral("%1 dismissed")
                             .arg(countOf(torrents.size(),
                                          QStringLiteral("failure"),
                                          QStringLiteral("failures")));
        else
            said = outcome.words().value(QStringLiteral("headline")).toString();
        auto fields = envelope(action);
        fields.append({QStringLiteral("asked"), asked});
        fields.append({QStringLiteral("answer"), answered});
        fields.append({QStringLiteral("done"), done});
        fields.append({QStringLiteral("failed"), failed});
        fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
    };

    bool sent = false;
    if (action == QLatin1String("retry") || action == QLatin1String("start-here"))
        sent = m_app->retryTorrents(hashes, act); // start-here is the strip's start (C25 K24)
    else if (action == QLatin1String("recheck"))
        sent = m_app->recheck(hashes, act);
    else if (action == QLatin1String("reannounce"))
        sent = m_app->reannounce(hashes, act);
    else if (action == QLatin1String("dismiss"))
        sent = m_app->dismissFailures(hashes, act);
    else if (action == QLatin1String("pause"))
        sent = m_app->pauseTorrents(act);
    else if (action == QLatin1String("resume"))
        sent = m_app->resumeTorrents(act);
    if (!sent)
        fail(QStringLiteral("failed"),
             QStringLiteral("omaseed couldn't send %1 to %2.").arg(action, serverName));
}

QVariantMap AgentDo::askRequest(const QString &action,
                                const QStringList &hashes,
                                const QString &serverName,
                                const Caller &caller) const
{
    // docs/62 §5's ask: what, on which torrents (four, then "and N more"), who started the word.
    constexpr qsizetype kShown = 4;
    QVariantMap request;
    request.insert(QStringLiteral("action"), action);
    const bool serverWide = hashes.isEmpty();
    if (serverWide) {
        request.insert(
            QStringLiteral("head"),
            QStringLiteral("An agent asks to %1 everything on %2").arg(action, serverName));
        request.insert(QStringLiteral("server"),
                       QVariantMap{{QStringLiteral("name"), serverName},
                                   {QStringLiteral("line"),
                                    action == QLatin1String("pause")
                                        ? QStringLiteral("every running torrent, held until resume")
                                        : QStringLiteral("what omaseed holds paused there")}});
    } else {
        request.insert(
            QStringLiteral("head"),
            hashes.size() == 1
                ? QStringLiteral("An agent asks to %1 a torrent").arg(action)
                : QStringLiteral("An agent asks to %1 %2 torrents").arg(action).arg(hashes.size()));
        const core::TorrentModel *model = m_app->engine()->torrents();
        QVariantList torrents;
        for (const QString &hash : hashes) {
            if (torrents.size() == kShown)
                break;
            const int row = model->indexOfHash(hash);
            if (row < 0)
                continue;
            const core::Torrent &torrent = model->torrentAt(row);
            QStringList line;
            if (!torrent.savePath.isEmpty())
                line << QStringLiteral("in %1").arg(torrent.savePath);
            line << core::Format::size(torrent.size) << torrent.stateText().toLower();
            torrents.append(
                QVariantMap{{QStringLiteral("name"), torrent.name},
                            {QStringLiteral("line"), line.join(QStringLiteral(" · "))}});
        }
        request.insert(QStringLiteral("torrents"), torrents);
        request.insert(QStringLiteral("more"),
                       hashes.size() > kShown
                           ? QStringLiteral("and %1 more").arg(hashes.size() - kShown)
                           : QString());
    }
    addCaller(&request, caller);
    request.insert(QStringLiteral("allowText"), QStringLiteral("allow"));
    return request;
}

void AgentDo::addCaller(QVariantMap *request, const Caller &caller)
{
    // V17: the word as the person typed it when it is omaseed's, else the program's own name.
    const bool ours = caller.word.isEmpty() || caller.word == QLatin1String("omaseed");
    request->insert(QStringLiteral("word"), ours ? QStringLiteral("omaseed do") : caller.word);
    request->insert(QStringLiteral("wordPid"), caller.wordPid);
    request->insert(QStringLiteral("parent"), caller.parent);
    request->insert(QStringLiteral("parentPid"), caller.parentPid);
    request->insert(QStringLiteral("at"), QTime::currentTime().toString(QStringLiteral("HH:mm")));
}

void AgentDo::askFirst(const QString &json,
                       const Caller &caller,
                       const Reply &reply,
                       const QString &action,
                       const QString &subject,
                       const QVariantMap &request)
{
    // V17: the person answers in the `omaseed · agent` window. Refused or unanswered, the
    // answer says so and nothing runs; allowed, every check is made again (a setting turned
    // off meanwhile wins, a torrent gone is unknown) and it runs as asked.
    // A plan's (AgentDoPlan.cpp): its check keeps the map for the plan's one window; a line
    // Settings allowed when the window was drawn, asking now, wasn't asked: refused alone.
    const DoOptions given = parseOptions(json);
    if (given.probe) {
        reply(QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("probe"),
                                                           QJsonObject::fromVariantMap(request)}})
                                    .toJson(QJsonDocument::Compact)));
        return;
    }
    if (given.inPlan) {
        reply(AgentService::failure(
            kCommand,
            QStringLiteral("refused"),
            QStringLiteral("Not run: Settings › General › Agents asks for %1 now, and the plan's "
                           "window didn't ask for it.")
                .arg(action)));
        return;
    }
    if (switched(caller, reply))
        return;
    const core::AgentOrigin origin = originOf(caller, false);
    QPointer<AgentDo> self(this);
    const bool opened = m_app->agentAsk()->ask(
        request,
        [self, json, caller, reply, action, subject, origin](const QString &answer,
                                                             const QVariantList &) {
            if (answer == QLatin1String("allowed")) {
                if (!self.isNull()) {
                    self->proceed(json, caller, reply, true);
                    return;
                }
                reply(notAskedAnswer(action,
                                     QStringLiteral("no-answer"),
                                     QStringLiteral("omaseed went away before it could run it: "
                                                    "not done."),
                                     true));
                return;
            }
            const bool refused = answer == QLatin1String("refused");
            const bool left = answer == QLatin1String("switched");
            if (!self.isNull())
                self->m_app->noteAgentRefusal(action,
                                              refused ? QStringLiteral("refused in the window")
                                              : left  ? QStringLiteral("the server was switched")
                                                      : QStringLiteral("no answer in the window"),
                                              origin,
                                              subject);
            if (left) {
                reply(notAskedAnswer(
                    action, QStringLiteral("not-current"), switchedWords(caller.server), true));
                return;
            }
            // docs/62 V13's words.
            reply(refused ? notAskedAnswer(action,
                                           QStringLiteral("refused"),
                                           QStringLiteral("Refused in omaseed's window: not done."),
                                           true)
                          : notAskedAnswer(action,
                                           QStringLiteral("no-answer"),
                                           QStringLiteral("Nobody answered in omaseed's window for "
                                                          "2 minutes: not done."),
                                           true));
        });
    if (opened) {
        // docs/62 §5, docs/67 §2: the CLI says so on stderr before it waits; moves and
        // removes add that they always ask (C50 GT3).
        const bool always =
            action == QLatin1String("move") || action == QLatin1String("move-back") ||
            action == QLatin1String("move-resume") || action == QLatin1String("move-end") ||
            action == QLatin1String("remove") || action == QLatin1String("delete");
        const QString kind = action == QLatin1String("remove")   ? QStringLiteral("removes")
                             : action == QLatin1String("delete") ? QStringLiteral("deletes")
                                                                 : QStringLiteral("moves");
        m_service->sayAsking(
            caller.wordPid,
            action == QLatin1String("queueing") // C54 QD3
                ? QStringLiteral("Asking in omaseed's window… queueing always asks.")
                : always ? QStringLiteral("Asking in omaseed's window… %1 always ask.").arg(kind)
                         : QStringLiteral("Asking in omaseed's window…"));
    } else {
        // PLAN Q5: one ask at a time, no queue.
        m_app->noteAgentRefusal(
            action, QStringLiteral("not asked: another ask was open"), origin, subject);
        reply(notAskedAnswer(action,
                             QStringLiteral("no-answer"),
                             QStringLiteral("Another ask is open in omaseed's window, so this one "
                                            "wasn't asked: not done. Ask again once it is "
                                            "answered."),
                             false));
    }
}

// ---- a copy already there (#330, DECISIONS C61) ----------------------------------------------

namespace {

/// FT3: by hash, the files no torrent owns under each copy's folders at its source: they stay.
using KeptAtSource = QHash<QString, QList<core::FileOwnership::File>>;

/// Whether a copy's source copy goes once it checks (FT4: not with --keep-source; FT6: not
/// while a torrent outside the move seeds it).
bool deletesSource(const QVariantMap &copy, bool keepSource)
{
    return !keepSource && copy.value(QStringLiteral("deletes")).toBool();
}

/// FT7: a move's `copies[]` for --dry-run: {hash, name, from, files, bytes, deletes {files,
/// bytes}, keeps [{path, size}] (relative to `from`), sharedWith [names]}.
QJsonArray copiesJson(const QVariantList &copies, bool keepSource, const KeptAtSource &kept)
{
    QJsonArray out;
    for (const QVariant &value : copies) {
        const QVariantMap copy = value.toMap();
        const QString hash = copy.value(QStringLiteral("hash")).toString();
        const QString from = copy.value(QStringLiteral("from")).toString();
        const int files = copy.value(QStringLiteral("files")).toInt();
        const qint64 bytes = copy.value(QStringLiteral("bytes")).toLongLong();
        const bool deletes = deletesSource(copy, keepSource);
        QJsonArray keeps;
        const QString below = from.endsWith(QLatin1Char('/')) ? from : from + QLatin1Char('/');
        for (const core::FileOwnership::File &file : kept.value(hash))
            keeps.append(
                QJsonObject{{QStringLiteral("path"),
                             file.path.startsWith(below) ? file.path.mid(below.size()) : file.path},
                            {QStringLiteral("size"), file.size}});
        out.append(QJsonObject{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("name"), copy.value(QStringLiteral("name")).toString()},
            {QStringLiteral("from"), from},
            {QStringLiteral("files"), files},
            {QStringLiteral("bytes"), bytes},
            {QStringLiteral("deletes"),
             QJsonObject{{QStringLiteral("files"), deletes ? files : 0},
                         {QStringLiteral("bytes"), deletes ? bytes : 0}}},
            {QStringLiteral("keeps"), keeps},
            {QStringLiteral("sharedWith"),
             QJsonArray::fromStringList(copy.value(QStringLiteral("sharedWith")).toStringList())}});
    }
    return out;
}

QString filesOf(qint64 files, qint64 bytes)
{
    return QStringLiteral("%1 file%2 (%3)")
        .arg(files)
        .arg(files == 1 ? QString() : QStringLiteral("s"))
        .arg(core::Format::size(bytes));
}

/// FT7: the ask's sentence for the copies, with the bytes the move deletes: "Its files are
/// already in TO, the same names and sizes. omaseed points it there and rechecks; nothing is
/// copied. Once it checks, its 12 files (3.4 GB) in FROM are deleted. 2 files no torrent owns
/// stay. If it doesn't check, it goes back, both copies kept." `alone`: the move is that copy;
/// `flagged`: the sources stay because the agent said --keep-source.
QString copiesSentence(const QVariantList &copies,
                       const QString &to,
                       bool keepSource,
                       bool flagged,
                       bool alone,
                       const KeptAtSource &kept)
{
    if (copies.isEmpty())
        return {};
    int keptFiles = 0;
    qint64 files = 0;
    qint64 bytes = 0;
    QStringList seeders;
    int staying = 0;
    for (const QVariant &value : copies) {
        const QVariantMap copy = value.toMap();
        if (!deletesSource(copy, keepSource)) {
            ++staying;
            for (const QString &name : copy.value(QStringLiteral("sharedWith")).toStringList())
                if (!seeders.contains(name))
                    seeders << name;
            continue;
        }
        keptFiles += int(kept.value(copy.value(QStringLiteral("hash")).toString()).size());
        files += copy.value(QStringLiteral("files")).toLongLong();
        bytes += copy.value(QStringLiteral("bytes")).toLongLong();
    }
    QStringList said;
    if (copies.size() == 1) {
        const QVariantMap copy = copies.constFirst().toMap();
        const QString from = copy.value(QStringLiteral("from")).toString();
        said << QStringLiteral("%1 files are already in %2, the same names and sizes. omaseed "
                               "points it there and rechecks; nothing is copied.")
                    .arg(alone
                             ? QStringLiteral("Its")
                             : copy.value(QStringLiteral("name")).toString() + QStringLiteral("'s"),
                         to);
        if (staying == 0)
            said << QStringLiteral("Once it checks, its %1 in %2 are deleted.")
                        .arg(filesOf(files, bytes), from);
        else if (keepSource)
            said << (flagged ? QStringLiteral("Its copy in %1 stays (--keep-source).")
                             : QStringLiteral("Its copy in %1 stays."))
                        .arg(from);
        else
            said << QStringLiteral("Its copy in %1 stays: %2 seeds it.")
                        .arg(from, seeders.join(QStringLiteral(", ")));
    } else {
        said << QStringLiteral("%1 of them are already in %2, the same names and sizes. "
                               "omaseed points them there and rechecks each; nothing is copied.")
                    .arg(copies.size())
                    .arg(to);
        if (keepSource)
            said << (flagged ? QStringLiteral("Their copies where they were stay (--keep-source).")
                             : QStringLiteral("Their copies where they were stay."));
        else if (files > 0)
            said << QStringLiteral("Once each checks, its files where it was are deleted: %1 in "
                                   "all.")
                        .arg(filesOf(files, bytes));
        if (!keepSource && staying > 0)
            said << QStringLiteral("%1 where %2: %3 seed%4 %5.")
                        .arg(staying == 1 ? QStringLiteral("1 copy stays")
                                          : QStringLiteral("%1 copies stay").arg(staying),
                             staying == 1 ? QStringLiteral("it was") : QStringLiteral("they were"),
                             seeders.join(QStringLiteral(", ")),
                             seeders.size() == 1 ? QStringLiteral("s") : QString(),
                             staying == 1 ? QStringLiteral("it") : QStringLiteral("them"));
    }
    if (keptFiles > 0)
        said << (keptFiles == 1 ? QStringLiteral("1 file no torrent owns stays.")
                                : QStringLiteral("%1 files no torrent owns stay.").arg(keptFiles));
    said << (copies.size() == 1
                 ? QStringLiteral("If it doesn't check, it goes back, both copies kept.")
                 : QStringLiteral("One that doesn't check goes back, both copies kept."));
    return said.join(QLatin1Char(' '));
}

/// FT7: the copies in an outcome: "1 pointed at the copy already there and rechecked, its
/// source copy deleted once it checks".
QString copiesTail(const QVariantList &copies, bool keepSource, bool would)
{
    if (copies.isEmpty())
        return {};
    int deleting = 0;
    for (const QVariant &copy : copies)
        deleting += deletesSource(copy.toMap(), keepSource) ? 1 : 0;
    const bool one = copies.size() == 1;
    QString said = QStringLiteral("%1 %2 at the %3 already there and rechecked")
                       .arg(copies.size())
                       .arg(would ? QStringLiteral("would be pointed") : QStringLiteral("pointed"),
                            one ? QStringLiteral("copy") : QStringLiteral("copies"));
    if (deleting == int(copies.size()))
        said += one ? QStringLiteral(", its source copy deleted once it checks")
                    : QStringLiteral(", each source copy deleted once it checks");
    else if (deleting == 0)
        said += one ? QStringLiteral(", its source copy kept")
                    : QStringLiteral(", their source copies kept");
    else
        said += QStringLiteral(", %1 source copies deleted once they check").arg(deleting);
    return said;
}

} // namespace

// ---- moves (#293, C45 V14, V15, V17) ---------------------------------------------------------

QJsonArray AgentDo::roomOf(const QVariantList &landing) const
{
    // C56 RF7 (#325): incomplete torrents at full size where the server pre-allocates (or
    // doesn't say), else at what they have on disk; the room less what is promised there.
    const bool preallocates = m_app->preallocatesForMoves();
    QList<core::IncomingRoom::Incoming> incoming;
    for (const QVariant &value : landing) {
        const QVariantMap drive = value.toMap();
        core::IncomingRoom::Incoming one;
        one.drive = drive.value(QStringLiteral("drive")).toString();
        one.onDisk = drive.value(QStringLiteral("bytes")).toLongLong();
        one.fullSize = drive.value(QStringLiteral("fullBytes")).toLongLong();
        one.growing = drive.value(QStringLiteral("growing")).toInt();
        one.free = drive.value(QStringLiteral("free")).toLongLong();
        one.keep = drive.value(QStringLiteral("keep")).toLongLong();
        one.promised = one.free >= 0 ? m_app->promisedRoomOn(one.drive, preallocates) : 0;
        one.hashes = drive.value(QStringLiteral("hashes")).toStringList();
        incoming << one;
    }
    QJsonArray out;
    for (const core::IncomingRoom::Drive &drive : core::IncomingRoom::sum(incoming, preallocates))
        out.append(roomJson(drive));
    return out;
}

QJsonObject AgentDo::roomJson(const core::IncomingRoom::Drive &drive)
{
    QJsonArray lines;
    for (int line : drive.lines)
        lines.append(line + 1);
    return QJsonObject{{QStringLiteral("drive"), drive.drive},
                       {QStringLiteral("needs"), drive.needs},
                       {QStringLiteral("room"), drive.room},
                       {QStringLiteral("keep"), drive.keep},
                       {QStringLiteral("lines"), lines},
                       {QStringLiteral("free"), drive.free},
                       {QStringLiteral("promised"), drive.promised},
                       {QStringLiteral("onDisk"), drive.onDisk},
                       {QStringLiteral("fullSize"), drive.fullSize},
                       {QStringLiteral("growing"), drive.growing},
                       {QStringLiteral("preallocated"), drive.preallocated},
                       {QStringLiteral("seen"), drive.seen},
                       {QStringLiteral("over"), drive.over},
                       {QStringLiteral("hashes"), QJsonArray::fromStringList(drive.hashes)}};
}

core::IncomingRoom::Incoming AgentDo::incomingOf(const QJsonObject &drive, int line)
{
    core::IncomingRoom::Incoming one;
    one.drive = drive.value(QStringLiteral("drive")).toString();
    one.onDisk = drive.value(QStringLiteral("onDisk")).toInteger();
    one.fullSize = drive.value(QStringLiteral("fullSize")).toInteger();
    one.growing = drive.value(QStringLiteral("growing")).toInt();
    one.free = drive.value(QStringLiteral("free")).toInteger(-1);
    one.keep = drive.value(QStringLiteral("keep")).toInteger();
    one.promised = drive.value(QStringLiteral("promised")).toInteger();
    for (const QJsonValue &hash : drive.value(QStringLiteral("hashes")).toArray())
        one.hashes << hash.toString();
    one.line = line;
    return one;
}

bool AgentDo::overfills(const QJsonObject &drive)
{
    // #325: a drive this machine can't see is never "full": the move's own pause still guards
    // it.
    return drive.value(QStringLiteral("over")).toBool();
}

QString AgentDo::noRoomWords(const QJsonObject &drive)
{
    const int growing = drive.value(QStringLiteral("growing")).toInt();
    QString needs = core::Format::size(drive.value(QStringLiteral("needs")).toInteger());
    if (growing > 0) {
        const QString incomplete = countOf(
            growing, QStringLiteral("incomplete torrent"), QStringLiteral("incomplete torrents"));
        const QString onDisk =
            core::Format::size(drive.value(QStringLiteral("onDisk")).toInteger());
        needs += drive.value(QStringLiteral("preallocated")).toBool()
                     ? QStringLiteral(" (%1 counted at full size, pre-allocated; %2 on disk now)")
                           .arg(incomplete, onDisk)
                     : QStringLiteral(" (%1 counted at what is on disk: not pre-allocated)")
                           .arg(incomplete);
    }
    QString said =
        QStringLiteral("no room on %1: what lands there needs %2, it has %3 free and you keep %4 "
                       "free")
            .arg(drive.value(QStringLiteral("drive")).toString(),
                 needs,
                 core::Format::size(drive.value(QStringLiteral("free")).toInteger()),
                 core::Format::size(drive.value(QStringLiteral("keep")).toInteger()));
    if (const qint64 promised = drive.value(QStringLiteral("promised")).toInteger(); promised > 0)
        said += QStringLiteral(", and %1 is promised there to moves and downloads")
                    .arg(core::Format::size(promised));
    return said;
}

QString AgentDo::leftOutWords(const QJsonArray &skipped)
{
    if (skipped.isEmpty())
        return {};
    const auto phrase = [](const QString &why) {
        if (why == QLatin1String("exists-at-destination"))
            return QStringLiteral("their folder is already there");
        // DECISIONS C61 FT1.
        if (why == QLatin1String("differs-at-destination"))
            return QStringLiteral("a copy is there at other sizes");
        if (why == QLatin1String("partly-at-destination"))
            return QStringLiteral("part of them is already there");
        if (why == QLatin1String("cannot-compare"))
            return QStringLiteral("something of their name is there, not compared");
        if (why == QLatin1String("already-there"))
            return QStringLiteral("already there");
        if (why == QLatin1String("spans"))
            return QStringLiteral("they span the folder");
        if (why == QLatin1String("moved-since"))
            return QStringLiteral("moved since");
        if (why == QLatin1String("into-itself"))
            return QStringLiteral("inside their own folder");
        return QStringLiteral("no place to go");
    };
    QStringList order;
    QHash<QString, int> counts;
    for (const QJsonValue &value : skipped) {
        const QString why = value.toObject().value(QStringLiteral("why")).toString();
        if (!counts.contains(why))
            order << why;
        ++counts[why];
    }
    QStringList parts;
    for (const QString &why : std::as_const(order))
        parts << (order.size() == 1
                      ? phrase(why)
                      : QStringLiteral("%1 %2").arg(counts.value(why)).arg(phrase(why)));
    return QStringLiteral("%1 left out: %2")
        .arg(skipped.size())
        .arg(parts.join(QStringLiteral(", ")));
}

QString AgentDo::splitWords(const QString &name, const QString &to, const QJsonArray &with)
{
    QStringList others;
    for (const QJsonValue &value : with) {
        const QJsonObject other = value.toObject();
        const QString otherName = other.value(QStringLiteral("name")).toString();
        others << (other.contains(QStringLiteral("line"))
                       ? QStringLiteral("%1 (line %2 moves it to %3)")
                             .arg(otherName)
                             .arg(other.value(QStringLiteral("line")).toInt())
                             .arg(other.value(QStringLiteral("to")).toString())
                       : QStringLiteral("%1 (staying in %2)")
                             .arg(otherName, other.value(QStringLiteral("folder")).toString()));
    }
    return core::AnnounceMask::maskText(
        QStringLiteral("%1 would go to %2 and its files with it, from under %3")
            .arg(name, to, others.join(QStringLiteral(", "))));
}

QString AgentDo::splitMessage(const QStringList &words, bool back)
{
    return QStringLiteral("Not moved%1: %2. Torrents that share their files move together, to one "
                          "folder: put them in one move, or neither.")
        .arg(back ? QStringLiteral(" back") : QString(), words.join(QStringLiteral("; ")));
}

QString AgentDo::splitsShared(const QVariantList &sharing,
                              const QString &to,
                              const core::MoveRecord *back) const
{
    // #320: each torrent of the move with the ones outside it that use its files, and where
    // each would end up: the move's folder, theirs where they are.
    const core::TorrentModel *model = m_app->engine()->torrents();
    QJsonArray refused;
    QStringList words;
    for (const QVariant &entry : sharing) {
        const QVariantMap one = entry.toMap();
        QJsonArray with;
        for (const QVariant &sharer : one.value(QStringLiteral("sharers")).toList()) {
            const QVariantMap other = sharer.toMap();
            const QString hash = other.value(QStringLiteral("hash")).toString();
            with.append(QJsonObject{
                {QStringLiteral("hash"), hash},
                {QStringLiteral("name"), other.value(QStringLiteral("name")).toString()},
                {QStringLiteral("tracker"), other.value(QStringLiteral("tracker")).toString()},
                {QStringLiteral("folder"), model->torrent(hash).savePath}});
        }
        const QString moved = one.value(QStringLiteral("hash")).toString();
        const QString name = one.value(QStringLiteral("name")).toString();
        const QString message =
            splitWords(name, back != nullptr ? back->from.value(moved) : to, with);
        QJsonObject torrent{{QStringLiteral("hash"), moved},
                            {QStringLiteral("name"), name},
                            {QStringLiteral("code"), QStringLiteral("splits-shared")},
                            {QStringLiteral("message"), message},
                            {QStringLiteral("with"), with}};
        if (back != nullptr)
            torrent.insert(QStringLiteral("to"), back->from.value(moved));
        refused.append(torrent);
        words << message;
    }
    QJsonObject answer =
        QJsonDocument::fromJson(AgentService::failure(kCommand,
                                                      QStringLiteral("splits-shared"),
                                                      splitMessage(words, back != nullptr))
                                    .toUtf8())
            .object();
    if (back == nullptr)
        answer.insert(QStringLiteral("to"), to);
    answer.insert(QStringLiteral("done"), QJsonArray());
    answer.insert(QStringLiteral("failed"), refused);
    answer.insert(QStringLiteral("refused"), refused);
    return QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact));
}

QList<core::LandingFiles::Landing>
AgentDo::landingsOf(const QStringList &hashes, const QString &to, int line) const
{
    const core::TorrentModel *model = m_app->engine()->torrents();
    QList<core::LandingFiles::Landing> out;
    out.reserve(hashes.size());
    for (const QString &hash : hashes) {
        const int row = model->indexOfHash(hash);
        if (row < 0)
            continue;
        const core::Torrent &torrent = model->torrentAt(row);
        core::LandingFiles::Landing landing;
        landing.hash = torrent.hash;
        landing.name = torrent.name;
        landing.line = line;
        landing.to = to;
        landing.source = {torrent.hash, torrent.savePath, torrent.contentPath, torrent.size};
        out << landing;
    }
    return out;
}

void AgentDo::awaitSharedLists(const std::function<void(bool)> &again)
{
    auto connection = std::make_shared<QMetaObject::Connection>();
    auto over = std::make_shared<bool>(false);
    const auto end = [app = m_app, connection, over, again, had = m_app->sharedListsIn()]() {
        if (*over)
            return;
        *over = true;
        QObject::disconnect(*connection);
        again(app->sharedListsIn() > had);
    };
    // Not at each list: the whole selection is looked at again each time.
    *connection = connect(m_app, &App::sharedFilesLoaded, this, [app = m_app, end]() {
        if (!app->awaitsSharedLists())
            end();
    });
    QTimer::singleShot(500, this, end);
}

core::LandingFiles::Result
AgentDo::landingClashes(const QList<core::LandingFiles::Landing> &landings, bool *pending) const
{
    // Without file lists every pair that could meet asks for both; with them, the answer.
    core::LandingFiles::Result found = core::LandingFiles::find(landings, {});
    if (found.needFiles.isEmpty())
        return found;
    bool waiting = false;
    const QHash<QString, QStringList> files = m_app->fileListsOf(found.needFiles, &waiting);
    if (waiting) {
        *pending = true;
        return {};
    }
    return core::LandingFiles::find(landings, files);
}

QString AgentDo::sameFileMessage(const QStringList &words)
{
    return QStringLiteral("Not moved: %1. Two torrents can't land on one file: leave one out, or "
                          "move it elsewhere.")
        .arg(words.join(QStringLiteral("; ")));
}

QJsonArray AgentDo::sameFileRefused(const QList<core::LandingFiles::Landing> &landings,
                                    const QList<core::LandingFiles::Clash> &clashes) const
{
    // C56 RF5 (#341): both torrents of each pair, each with the others it meets and where.
    const core::TorrentModel *model = m_app->engine()->torrents();
    const auto trackerOf = [model](const QString &hash) {
        const QString url = model->torrent(hash).tracker;
        const QString host = QUrl(url).host();
        return host.isEmpty() ? url : host;
    };
    const auto named = [](const core::LandingFiles::Landing &landing) {
        return landing.line >= 0
                   ? QStringLiteral("%1 (line %2)").arg(landing.name).arg(landing.line + 1)
                   : landing.name;
    };
    QList<qsizetype> order;
    QHash<qsizetype, QJsonArray> with;
    QHash<qsizetype, QString> pathOf;
    QHash<qsizetype, QStringList> others;
    const auto add = [&](qsizetype i, qsizetype j, const QString &path) {
        if (!with.contains(i)) {
            order << i;
            pathOf.insert(i, path);
        }
        const core::LandingFiles::Landing &other = landings.at(j);
        QJsonObject entry{{QStringLiteral("hash"), other.hash},
                          {QStringLiteral("name"), other.name},
                          {QStringLiteral("tracker"), trackerOf(other.hash)},
                          {QStringLiteral("folder"), other.source.savePath},
                          {QStringLiteral("to"), other.to},
                          {QStringLiteral("path"), path}};
        if (other.line >= 0)
            entry.insert(QStringLiteral("line"), other.line + 1);
        with[i].append(entry);
        others[i] << named(other);
    };
    for (const core::LandingFiles::Clash &clash : clashes) {
        add(clash.a, clash.b, clash.path);
        add(clash.b, clash.a, clash.path);
    }
    QJsonArray out;
    for (qsizetype i : std::as_const(order)) {
        const core::LandingFiles::Landing &one = landings.at(i);
        const QString message = core::AnnounceMask::maskText(
            QStringLiteral("%1 would land on %2, where %3 would land too")
                .arg(named(one), pathOf.value(i), others.value(i).join(QStringLiteral(", "))));
        QJsonObject entry{{QStringLiteral("hash"), one.hash},
                          {QStringLiteral("name"), one.name},
                          {QStringLiteral("code"), QStringLiteral("lands-on-same-file")},
                          {QStringLiteral("message"), message},
                          {QStringLiteral("to"), one.to},
                          {QStringLiteral("path"), pathOf.value(i)},
                          {QStringLiteral("with"), with.value(i)}};
        if (one.line >= 0)
            entry.insert(QStringLiteral("line"), one.line + 1);
        out.append(entry);
    }
    return out;
}

QString AgentDo::landsOnSameFile(const QList<core::LandingFiles::Landing> &landings,
                                 const QList<core::LandingFiles::Clash> &clashes,
                                 const QString &to) const
{
    const QJsonArray refused = sameFileRefused(landings, clashes);
    QStringList words;
    for (const QJsonValue &value : refused)
        words << value.toObject().value(QStringLiteral("message")).toString();
    QJsonObject answer =
        QJsonDocument::fromJson(AgentService::failure(kCommand,
                                                      QStringLiteral("lands-on-same-file"),
                                                      sameFileMessage(words))
                                    .toUtf8())
            .object();
    answer.insert(QStringLiteral("to"), to);
    answer.insert(QStringLiteral("done"), QJsonArray());
    answer.insert(QStringLiteral("failed"), refused);
    answer.insert(QStringLiteral("refused"), refused);
    return QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact));
}

void AgentDo::whenPlanned(const std::function<QVariantMap()> &make,
                          const std::function<void(const QVariantMap &)> &done)
{
    // The sheet's plan fills in as the file lists, the listings and the server's room come in
    // (planChanged); an agent's move is checked on the whole of it, as a start waits for it.
    const QVariantMap first = make();
    if (!first.value(QStringLiteral("pending")).toBool()) {
        done(first);
        return;
    }
    struct Wait
    {
        QMetaObject::Connection changed;
        bool over = false;
    };
    auto wait = std::make_shared<Wait>();
    const auto finish = [wait, make, done](bool timedOut) {
        if (wait->over)
            return;
        const QVariantMap words = make();
        if (!timedOut && words.value(QStringLiteral("pending")).toBool())
            return;
        wait->over = true;
        QObject::disconnect(wait->changed);
        done(words);
    };
    wait->changed =
        connect(m_app->move(), &MoveController::planChanged, this, [finish]() { finish(false); });
    QTimer::singleShot(kPlanWaitMs, this, [finish]() { finish(true); });
}

void AgentDo::proceedMove(const QString &json,
                          const Caller &caller,
                          const Reply &reply,
                          bool asked,
                          bool dryRun,
                          const QString &action,
                          const QStringList &hashes,
                          const QString &to,
                          const QString &moveQuery,
                          int tries)
{
    if (switched(caller, reply))
        return;
    MoveController *move = m_app->move();
    const QString serverName = m_service->currentServer().name;
    const bool back = action == QLatin1String("move-back");
    const auto fail = [reply](const QString &code, const QString &message) {
        reply(AgentService::failure(kCommand, code, message));
    };
    if (move == nullptr || move->job() == nullptr) {
        fail(QStringLiteral("failed"),
             QStringLiteral("omaseed can't move on %1 now: it has no move job there.")
                 .arg(serverName));
        return;
    }

    // move-back: MOVE is a landed move's id as `omaseed moves --json` gives it, or 8 or more of
    // its first characters (as a hash is). PLAN Q7: one it doesn't know is refused.
    QString id;
    if (back) {
        QStringList found;
        for (const core::MoveRecord &record : move->history().records()) {
            if (record.id == moveQuery) {
                found = {record.id};
                break;
            }
            if (moveQuery.size() >= 8 && record.id.startsWith(moveQuery, Qt::CaseInsensitive))
                found << record.id;
        }
        if (found.size() > 1) {
            fail(QStringLiteral("ambiguous"),
                 QStringLiteral("%1 starts %2 of %3's landed moves: give more of its id.")
                     .arg(moveQuery)
                     .arg(found.size())
                     .arg(serverName));
            return;
        }
        if (found.isEmpty()) {
            fail(QStringLiteral("refused"),
                 QStringLiteral("Not moved back: %1 keeps no landed move %2. omaseed moves --json "
                                "gives the ids of the last moves.")
                     .arg(serverName, moveQuery));
            return;
        }
        id = found.constFirst();
    }

    // C55 SF1 (#320), board 26: a torrent whose files another torrent outside the move uses would
    // take them from under it (the window asks to move both, SharedMoveConfirm). An agent's move is
    // refused instead, before anything is asked: the sharers go in the same move, so to one folder.
    // In a plan the check is per line, as a delete's (C53 DF3). A move back is refused
    // for them too (#417, C96 MB1): those of it that still go back are the move's.
    // C56 RF5 (#341): torrents of the move that would land on one file (one torrent's copy would
    // leave the other out at its turn) are refused together, as sharers are; a plan checks
    // across its lines too (AgentDoPlan).
    QVariantList sharing;
    if (const QStringList going = back ? move->goingBack(id) : hashes; !going.isEmpty()) {
        const QVariantMap shared = m_app->sharedData(going, tries == 0);
        // #376: a list the server didn't give answers nothing: failed, not "shares nothing".
        const bool unread = !shared.value(QStringLiteral("unread")).toStringList().isEmpty();
        bool pending = unread || shared.value(QStringLiteral("pending")).toBool();
        const QList<core::LandingFiles::Landing> landings =
            back ? QList<core::LandingFiles::Landing>() : landingsOf(hashes, to, -1);
        core::LandingFiles::Result landing;
        if (!pending)
            landing = landingClashes(landings, &pending);
        if (pending) {
            if (unread || tries >= kSharedTries) {
                fail(QStringLiteral("failed"),
                     core::AnnounceMask::maskText(
                         QStringLiteral("omaseed couldn't read the file lists it needs from %1 "
                                        "to know whether another torrent uses these files: not "
                                        "moved%2.")
                             .arg(serverName, back ? QStringLiteral(" back") : QString())));
                return;
            }
            awaitSharedLists(
                [this, json, caller, reply, asked, dryRun, action, hashes, to, moveQuery, tries](
                    bool came) {
                    proceedMove(json,
                                caller,
                                reply,
                                asked,
                                dryRun,
                                action,
                                hashes,
                                to,
                                moveQuery,
                                came ? 1 : tries + 1);
                });
            return;
        }
        // Refused once the plan is in: a torrent that uses the copy already there splits
        // nothing (DECISIONS C61 FT6).
        sharing = shared.value(QStringLiteral("sharing")).toList();
        if (!landing.clashes.isEmpty()) {
            if (!dryRun)
                m_app->noteAgentRefusal(
                    action,
                    QStringLiteral("refused: torrents would land on the same file"),
                    originOf(caller, asked),
                    countOf(hashes.size(), QStringLiteral("torrent"), QStringLiteral("torrents")));
            reply(landsOnSameFile(landings, landing.clashes, to));
            return;
        }
    }

    QPointer<AgentDo> self(this);
    const auto make = [self, back, id, hashes, to]() -> QVariantMap {
        if (self.isNull() || self->m_app->move() == nullptr)
            return {};
        MoveController *controller = self->m_app->move();
        return back ? controller->planBackOf(id)
                    : controller->planSelection(hashes, to, QStringLiteral("oneFolder"));
    };
    whenPlanned(
        make,
        [self,
         json,
         caller,
         reply,
         asked,
         dryRun,
         action,
         back,
         id,
         hashes,
         to,
         serverName,
         fail,
         sharing](const QVariantMap &words) {
            if (self.isNull() || switched(caller, reply))
                return;
            if (words.isEmpty()) {
                fail(QStringLiteral("refused"),
                     QStringLiteral("Not moved back: nothing of that move is left to move back."));
                return;
            }
            if (words.value(QStringLiteral("pending")).toBool()) {
                fail(
                    QStringLiteral("failed"),
                    QStringLiteral("omaseed couldn't read what the move needs from %1 in time: not "
                                   "moved.")
                        .arg(serverName));
                return;
            }
            // DECISIONS C61 FT1, FT7: the torrents whose whole copy is already there, pointed at
            // it and rechecked, nothing copied; a plan's move line's too, said in the plan's
            // window as a group of their own (AgentDoPlan.cpp), so its check, probe and run agree.
            const QVariantList copies = words.value(QStringLiteral("copies")).toList();
            const QVariantList leftOutAll = words.value(QStringLiteral("leftOut")).toList();
            const bool canMove = words.value(QStringLiteral("canMove")).toBool();
            QSet<QString> copyHashes;
            for (const QVariant &copy : copies)
                copyHashes.insert(copy.toMap().value(QStringLiteral("hash")).toString());
            // C55 SF1 (#320): sharers outside the move refuse it, but not for a torrent that
            // uses the copy there: its source copy stays for them (C61 FT6).
            QVariantList splitting;
            for (const QVariant &one : sharing)
                if (!copyHashes.contains(one.toMap().value(QStringLiteral("hash")).toString()))
                    splitting << one;
            if (!splitting.isEmpty()) {
                const core::MoveRecord *record =
                    back ? self->m_app->move()->history().find(id) : nullptr;
                if (!dryRun)
                    self->m_app->noteAgentRefusal(
                        action,
                        QStringLiteral("refused: it would split torrents that share their files"),
                        originOf(caller, asked),
                        back ? words.value(QStringLiteral("title")).toString()
                        : hashes.size() == 1
                            ? self->m_app->engine()->torrents()->torrent(hashes.constFirst()).name
                            : countOf(hashes.size(),
                                      QStringLiteral("torrent"),
                                      QStringLiteral("torrents")));
                reply(self->splitsShared(splitting, to, record));
                return;
            }
            // C15, C16: a check that blocks the sheet's move refuses it here, in the sheet's words.
            if (!canMove) {
                QString why = words.value(QStringLiteral("blocker")).toString();
                for (const QVariant &value : words.value(QStringLiteral("checks")).toList()) {
                    const QVariantMap line = value.toMap();
                    const QString kind = line.value(QStringLiteral("kind")).toString();
                    if (why.isEmpty() &&
                        (kind == QLatin1String("bad") || kind == QLatin1String("warn")))
                        why = line.value(QStringLiteral("text")).toString();
                }
                if (why.isEmpty())
                    why = QStringLiteral("nothing to move.");
                if (!dryRun)
                    self->m_app->noteAgentRefusal(action,
                                                  QStringLiteral("refused: %1").arg(why),
                                                  originOf(caller, asked),
                                                  words.value(QStringLiteral("title")).toString());
                // #324: each torrent left out, with why, so a refusal names them all.
                QJsonArray failed;
                for (const QVariant &value : std::as_const(leftOutAll)) {
                    const QVariantMap torrent = value.toMap();
                    failed.append(QJsonObject{
                        {QStringLiteral("hash"), torrent.value(QStringLiteral("hash")).toString()},
                        {QStringLiteral("name"), torrent.value(QStringLiteral("name")).toString()},
                        {QStringLiteral("code"), torrent.value(QStringLiteral("why")).toString()},
                        {QStringLiteral("message"),
                         core::AnnounceMask::maskText(
                             torrent.value(QStringLiteral("message")).toString())}});
                }
                // One left out says why in the message too ("already at" already says it).
                if (failed.size() == 1 && failed.first().toObject().value(QStringLiteral("code")) !=
                                              QLatin1String("already-there")) {
                    const QString one =
                        failed.first().toObject().value(QStringLiteral("message")).toString();
                    why += QLatin1Char(' ') + one.left(1).toUpper() + one.mid(1) + QLatin1Char('.');
                }
                auto fields = envelope(action);
                if (!back)
                    fields.append({QStringLiteral("to"), to});
                fields.append({QStringLiteral("done"), QJsonArray()});
                fields.append({QStringLiteral("failed"), failed});
                fields.append({QStringLiteral("error"),
                               QJsonObject{{QStringLiteral("code"),
                                            words.value(QStringLiteral("noRoom")).toBool()
                                                ? QStringLiteral("no-room")
                                                : QStringLiteral("refused")},
                                           {QStringLiteral("message"),
                                            core::AnnounceMask::maskText(
                                                (back ? QStringLiteral("Not moved back: %1")
                                                      : QStringLiteral("Not moved: %1"))
                                                    .arg(why))}}});
                reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
                return;
            }

            // #325, C56 RF7: the room on each destination drive, an incomplete torrent at its full
            // size where the server pre-allocates, less what is promised there. One drive it
            // overfills refuses the move before anything is asked.
            const QJsonArray room = self->roomOf(words.value(QStringLiteral("landing")).toList());
            for (const QJsonValue &value : room) {
                const QJsonObject drive = value.toObject();
                if (!overfills(drive))
                    continue;
                const QString message = noRoomWords(drive);
                if (!dryRun)
                    self->m_app->noteAgentRefusal(action,
                                                  QStringLiteral("refused: %1").arg(message),
                                                  originOf(caller, asked),
                                                  words.value(QStringLiteral("title")).toString());
                const core::TorrentModel *library = self->m_app->engine()->torrents();
                QJsonArray failed;
                for (const QJsonValue &hash : drive.value(QStringLiteral("hashes")).toArray()) {
                    const int row = library->indexOfHash(hash.toString());
                    failed.append(QJsonObject{
                        {QStringLiteral("hash"), hash.toString()},
                        {QStringLiteral("name"),
                         row >= 0 ? library->torrentAt(row).name : QString()},
                        {QStringLiteral("code"), QStringLiteral("no-room")},
                        {QStringLiteral("message"), core::AnnounceMask::maskText(message)}});
                }
                auto fields = envelope(action);
                if (!back)
                    fields.append({QStringLiteral("to"), to});
                fields.append({QStringLiteral("room"), room});
                fields.append({QStringLiteral("done"), QJsonArray()});
                fields.append({QStringLiteral("failed"), failed});
                fields.append({QStringLiteral("error"),
                               QJsonObject{{QStringLiteral("code"), QStringLiteral("no-room")},
                                           {QStringLiteral("message"),
                                            core::AnnounceMask::maskText(
                                                (back ? QStringLiteral("Not moved back: %1.")
                                                      : QStringLiteral("Not moved: %1."))
                                                    .arg(message))}}});
                reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
                return;
            }
            // #324: what the plan leaves out, each with why: never dropped silently.
            QJsonArray skipped;
            for (const QVariant &value : std::as_const(leftOutAll)) {
                const QVariantMap torrent = value.toMap();
                skipped.append(QJsonObject{
                    {QStringLiteral("hash"), torrent.value(QStringLiteral("hash")).toString()},
                    {QStringLiteral("name"), torrent.value(QStringLiteral("name")).toString()},
                    {QStringLiteral("why"), torrent.value(QStringLiteral("why")).toString()},
                    {QStringLiteral("message"),
                     core::AnnounceMask::maskText(
                         torrent.value(QStringLiteral("message")).toString())}});
            }
            const QString leftOut = leftOutWords(skipped);

            // What it moves: the plan's torrents (some may be left out, the ask shows why).
            const QStringList moving = words.value(QStringLiteral("moveHashes")).toStringList();
            const core::TorrentModel *model = self->m_app->engine()->torrents();
            QJsonArray done;
            QStringList names;
            // #401: a move back has no one `to`: each torrent says its own, for the plan's lines
            // that would take the files there (AgentDoPlan.cpp).
            const core::MoveRecord *record =
                back ? self->m_app->move()->history().find(id) : nullptr;
            const auto entryOf = [record](const QString &hash, const QString &name) {
                QJsonObject entry{{QStringLiteral("hash"), hash}, {QStringLiteral("name"), name}};
                if (record != nullptr)
                    entry.insert(QStringLiteral("to"), record->from.value(hash));
                return entry;
            };
            for (const QString &hash : moving) {
                const int row = model->indexOfHash(hash);
                const QString name = row >= 0 ? model->torrentAt(row).name : QString();
                names << name;
                done.append(entryOf(hash, name));
            }
            // C61 FT7: the copies are the move's too, each marked.
            // C85 RC1: a saved server that may use the source copies starts FT4's tick off, and an
            // agent has no tick to turn: they stay.
            const QString unsure = words.value(QStringLiteral("unsure")).toString();
            const bool keepSource = parseOptions(json).keepSource || !unsure.isEmpty();
            for (const QVariant &value : copies) {
                const QVariantMap copy = value.toMap();
                names << copy.value(QStringLiteral("name")).toString();
                QJsonObject entry =
                    entryOf(copy.value(QStringLiteral("hash")).toString(), names.constLast());
                entry.insert(QStringLiteral("copy"), true);
                done.append(entry);
            }
            const qsizetype total = moving.size() + copies.size();
            const QString many =
                skipped.isEmpty() || back
                    ? countOf(total, QStringLiteral("torrent"), QStringLiteral("torrents"))
                    : QStringLiteral("%1 of %2 torrents").arg(total).arg(total + skipped.size());
            const QString subject =
                total == 1 ? names.constFirst()
                           : countOf(total, QStringLiteral("torrent"), QStringLiteral("torrents"));
            const auto withLeftOut = [&leftOut, &copies, keepSource, &unsure](const QString &said,
                                                                              bool would) {
                QString out = said;
                if (const QString tail = copiesTail(copies, keepSource, would); !tail.isEmpty())
                    out += QStringLiteral(" · ") + tail;
                if (!unsure.isEmpty())
                    out += QStringLiteral(" · ") +
                           (unsure.endsWith(QLatin1Char('.')) ? unsure.chopped(1) : unsure);
                return leftOut.isEmpty() ? out : out + QStringLiteral(" · ") + leftOut;
            };
            const QString where = back ? QStringLiteral("back, each to where it was")
                                       : QStringLiteral("to %1").arg(to);

            if (dryRun || !asked) {
                // C61 FT3, FT7: what stays at each copy's source (files no torrent owns) is read
                // before the dry run answers or the ask opens (App::checkDelete, off the main
                // thread).
                const QString wouldSay =
                    withLeftOut(QStringLiteral("%1 would ask in omaseed's window · %2 %3")
                                    .arg(action, many, where),
                                true);
                QVariantMap request;
                if (!dryRun)
                    request = self->moveRequest(action, words, to, id, caller);
                const auto answer = [self,
                                     json,
                                     caller,
                                     reply,
                                     action,
                                     dryRun,
                                     back,
                                     to,
                                     done,
                                     skipped,
                                     room,
                                     copies,
                                     keepSource,
                                     subject,
                                     wouldSay,
                                     request,
                                     alone = moving.isEmpty() &&
                                             copies.size() == 1](const KeptAtSource &kept) {
                    if (self.isNull())
                        return;
                    if (dryRun) {
                        // GT5: every check made, nothing asked; moves always ask.
                        auto fields = envelope(action);
                        fields.append({QStringLiteral("dryRun"), true});
                        fields.append({QStringLiteral("would"), QStringLiteral("ask")});
                        if (!back)
                            fields.append({QStringLiteral("to"), to});
                        fields.append({QStringLiteral("torrents"), done});
                        fields.append(
                            {QStringLiteral("copies"), copiesJson(copies, keepSource, kept)});
                        fields.append({QStringLiteral("keepSource"), keepSource});
                        fields.append({QStringLiteral("skipped"), skipped});
                        fields.append({QStringLiteral("room"), room});
                        fields.append(
                            {QStringLiteral("outcome"), core::AnnounceMask::maskText(wouldSay)});
                        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
                        return;
                    }
                    // C45 V14, C50 GT3: a move always asks, whatever its line says (never
                    // allow). C61 FT7: the copies are said first, with what the move deletes.
                    QVariantMap asking = request;
                    if (parseOptions(json).probe) {
                        // A plan's line: its window says the copies in a group of their own,
                        // summed with the other lines' (FT7, AgentDoPlan.cpp).
                        asking.insert(QStringLiteral("copies"),
                                      copiesJson(copies, keepSource, kept).toVariantList());
                    } else if (const QString said = copiesSentence(copies,
                                                                   to,
                                                                   keepSource,
                                                                   parseOptions(json).keepSource,
                                                                   alone,
                                                                   kept);
                               !said.isEmpty())
                        asking.insert(QStringLiteral("checks"),
                                      QStringList{said} +
                                          asking.value(QStringLiteral("checks")).toStringList());
                    self->askFirst(json, caller, reply, action, subject, asking);
                };
                QStringList copyList;
                for (const QVariant &copy : copies)
                    if (deletesSource(copy.toMap(), keepSource))
                        copyList << copy.toMap().value(QStringLiteral("hash")).toString();
                if (copyList.isEmpty()) {
                    answer({});
                    return;
                }
                self->m_app->checkDelete(
                    copyList, self.data(), [answer](const core::DeleteKeeps &check) {
                        KeptAtSource kept;
                        for (const core::DeleteKeeps::Torrent &torrent : check.torrents)
                            kept.insert(torrent.hash, torrent.kept);
                        answer(kept);
                    });
                return;
            }

            // Allowed in the window, checked again just now: the job starts, or waits behind the
            // running one (L12, PLAN Q6).
            MoveController *controller = self->m_app->move();
            const core::MoveJob *job = controller->job();
            const qsizetype queuedBefore = job->queuedTitles().size();
            const QDateTime startedBefore = job->startedAt();
            controller->startNextBy(QStringLiteral("agent")); // C45 V18
            // C61 FT2, FT4: the copies the ask named are pointed at and rechecked, their
            // source copies deleted as each checks unless --keep-source.
            if (!copies.isEmpty())
                controller->useCopiesNext(keepSource);
            const bool started =
                back ? controller->startBackOf(id)
                     : controller->startSelection(hashes, to, QStringLiteral("oneFolder"));
            if (!started) {
                fail(QStringLiteral("failed"),
                     QStringLiteral("omaseed couldn't start the move on %1: not moved.")
                         .arg(serverName));
                return;
            }
            const qsizetype queued = job->queuedTitles().size();
            QJsonValue jobId; // null: queued, or still reading what it needs
            if (queued <= queuedBefore && job->isActive() && job->startedAt().isValid() &&
                job->startedAt() != startedBefore)
                jobId = Answers::runningMoveId(job->startedAt());

            App::AgentAct act;
            act.word = action;
            act.origin = originOf(caller, true);
            act.plan = parseOptions(json).planId;
            core::ActionOutcome outcome;
            outcome.action = back ? QStringLiteral("moveBack") : QStringLiteral("move");
            outcome.hashes = moving;
            for (const QVariant &copy : copies)
                outcome.hashes << copy.toMap().value(QStringLiteral("hash")).toString();
            if (!back)
                outcome.target = to;
            self->m_app->noteAgentAct(act, subject, outcome);

            auto fields = envelope(action);
            fields.append({QStringLiteral("asked"), true});
            fields.append({QStringLiteral("answer"), QStringLiteral("allowed")});
            if (!back)
                fields.append({QStringLiteral("to"), to});
            fields.append({QStringLiteral("job"), jobId});
            if (queued > queuedBefore)
                fields.append({QStringLiteral("queued"), int(queued)});
            fields.append({QStringLiteral("done"), done});
            fields.append({QStringLiteral("failed"), QJsonArray()});
            fields.append({QStringLiteral("skipped"), skipped});
            if (!copies.isEmpty())
                fields.append({QStringLiteral("keepSource"), keepSource});
            const QString said =
                queued > queuedBefore
                    ? QStringLiteral(
                          "Queued behind the move of %1: %2 %3, omaseed moves follows it")
                          .arg(job->title(), many, where)
                    : QStringLiteral("Moving %1 %2: omaseed moves follows it").arg(many, where);
            fields.append({QStringLiteral("outcome"),
                           core::AnnounceMask::maskText(withLeftOut(said, false))});
            reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        });
}

QVariantMap AgentDo::moveRequest(const QString &action,
                                 const QVariantMap &words,
                                 const QString &to,
                                 const QString &moveId,
                                 const Caller &caller) const
{
    // docs/62 §5's move ask: the torrents by name, then where to, how much and the room there
    // ("to /data/music-new · 48.0 GB · 512 GB free there"), and that the move's own checks run.
    constexpr qsizetype kShown = 4;
    const bool back = action == QLatin1String("move-back");
    QStringList moving = words.value(QStringLiteral("moveHashes")).toStringList();
    // C61 FT7: the copies already there are the move's too, each line saying so.
    QSet<QString> copies;
    for (const QVariant &copy : words.value(QStringLiteral("copies")).toList()) {
        const QString hash = copy.toMap().value(QStringLiteral("hash")).toString();
        copies.insert(hash);
        moving << hash;
    }
    const core::TorrentModel *model = m_app->engine()->torrents();
    const core::MoveRecord *record = back ? m_app->move()->history().find(moveId) : nullptr;
    QVariantMap request;
    request.insert(QStringLiteral("action"), action);
    const QString count = moving.size() == 1 ? QStringLiteral("a torrent")
                                             : QStringLiteral("%1 torrents").arg(moving.size());
    request.insert(QStringLiteral("head"),
                   back ? QStringLiteral("An agent asks to move %1 back").arg(count)
                        : QStringLiteral("An agent asks to move %1").arg(count));
    QVariantList torrents;
    for (const QString &hash : moving) {
        if (torrents.size() == kShown)
            break;
        const int row = model->indexOfHash(hash);
        if (row < 0)
            continue;
        // A move back sends each to its own place: the line says which.
        const QString line = copies.contains(hash)
                                 ? QStringLiteral("its copy already there, rechecked")
                             : record != nullptr && record->from.contains(hash)
                                 ? QStringLiteral("back to %1").arg(record->from.value(hash))
                                 : QString();
        torrents.append(QVariantMap{{QStringLiteral("name"), model->torrentAt(row).name},
                                    {QStringLiteral("line"), line}});
    }
    request.insert(QStringLiteral("torrents"), torrents);
    request.insert(QStringLiteral("more"),
                   moving.size() > kShown
                       ? QStringLiteral("and %1 more").arg(moving.size() - kShown)
                       : QString());
    // "to FOLDER · SIZE · ROOM": the size on disk the sheet's header counts.
    QStringList where{back ? QStringLiteral("each back to where it was")
                           : QStringLiteral("to %1").arg(to)};
    where << core::Format::size(words.value(QStringLiteral("bytes")).toLongLong());
    if (const QString room = words.value(QStringLiteral("roomText")).toString(); !room.isEmpty())
        where << room;
    request.insert(QStringLiteral("where"), where.join(QStringLiteral(" · ")));
    // The sheet's lines that say something (names there, left out, room it can't tell, a move
    // running first), in its words; its green "all fine" line is the room above.
    QStringList checks;
    for (const QVariant &value : words.value(QStringLiteral("checks")).toList()) {
        const QVariantMap line = value.toMap();
        // A plain fact ("Order: … goes alone") says nothing to allow or refuse on; one the
        // sheet always shows (a move running first) does.
        // The copies' line (C61 FT7) is said by copiesSentence(), with what the move deletes.
        const QString kind = line.value(QStringLiteral("kind")).toString();
        if (kind == QLatin1String("ok") || kind == QLatin1String("copies") ||
            (kind == QLatin1String("fact") && !line.value(QStringLiteral("always")).toBool()))
            continue;
        // A line whose note matters says both in one sentence for the ask (C85 RC10).
        checks
            << line.value(QStringLiteral("asked"), line.value(QStringLiteral("text"))).toString();
    }
    request.insert(QStringLiteral("checks"), checks);
    // C85 RC1: which of those lines is about the copies, for a plan's group of them.
    request.insert(QStringLiteral("unsure"), words.value(QStringLiteral("unsure")));
    request.insert(QStringLiteral("note"),
                   QStringLiteral("The move's own checks still run: room on the drive, names "
                                  "already there. Moves always ask, whatever Settings says."));
    addCaller(&request, caller);
    request.insert(QStringLiteral("allowText"),
                   back ? QStringLiteral("allow the move back") : QStringLiteral("allow the move"));
    return request;
}

// ---- a move paused for room (#325, C56 RF7) --------------------------------------------------

void AgentDo::proceedRoomChoice(const QString &json,
                                const Caller &caller,
                                const Reply &reply,
                                bool asked,
                                bool dryRun,
                                const QString &action,
                                const QString &moveQuery)
{
    MoveController *controller = m_app->move();
    const QString serverName = m_service->currentServer().name;
    const bool end = action == QLatin1String("move-end");
    const auto fail = [reply](const QString &code, const QString &message) {
        reply(AgentService::failure(kCommand, code, message));
    };
    // MOVE is the running move's id as `omaseed moves` gives it (only one runs at a time).
    const core::MoveJob *job = controller == nullptr ? nullptr : controller->job();
    if (job == nullptr || !job->isActive() ||
        moveQuery.compare(Answers::runningMoveId(job->startedAt()), Qt::CaseInsensitive) != 0) {
        fail(QStringLiteral("refused"),
             QStringLiteral("Not done: %1 has no running move %2. omaseed moves gives the "
                            "running move's id.")
                 .arg(serverName, moveQuery));
        return;
    }
    // Only the band T3 draws (nearly full, or the engine found the drive full) offers these
    // choices to an agent; any other pause stays the window's (docs/62 §7).
    const Answers::RunningMove running =
        Answers::runningOf(*job,
                           controller->band().value(QStringLiteral("headline")).toString(),
                           controller->band().value(QStringLiteral("line")).toString());
    if (!running.room) {
        fail(QStringLiteral("refused"),
             QStringLiteral("Not done: the move of %1 isn't paused for room, and only that pause "
                            "is an agent's to resume or end. The window has the rest.")
                 .arg(job->title()));
        return;
    }
    const Answers::RoomPause &room = *running.room;
    QJsonObject roomJson{
        {QStringLiteral("drive"), room.drive},
        {QStringLiteral("free"), room.free >= 0 ? QJsonValue(room.free) : QJsonValue()},
        {QStringLiteral("keep"), room.keep}};
    if (!room.hash.isEmpty())
        roomJson.insert(QStringLiteral("waiting"),
                        QJsonObject{{QStringLiteral("hash"), room.hash},
                                    {QStringLiteral("name"), room.name},
                                    {QStringLiteral("needs"), room.needs}});
    const QString what = end ? QStringLiteral("end the move of %1").arg(job->title())
                             : QStringLiteral("resume the move of %1").arg(job->title());

    if (dryRun) {
        // GT5: every check made, nothing asked; moves always ask.
        auto fields = envelope(action);
        fields.append({QStringLiteral("dryRun"), true});
        fields.append({QStringLiteral("would"), QStringLiteral("ask")});
        fields.append({QStringLiteral("move"), running.id});
        fields.append({QStringLiteral("room"), roomJson});
        fields.append(
            {QStringLiteral("outcome"),
             core::AnnounceMask::maskText(
                 QStringLiteral("%1 would ask in omaseed's window · %2").arg(action, what))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }
    if (!asked) {
        // C50 GT3: a move's words always ask, whatever the Moves line says.
        QVariantMap request;
        request.insert(QStringLiteral("action"), action);
        request.insert(QStringLiteral("head"),
                       end ? QStringLiteral("An agent asks to end a move paused for room")
                           : QStringLiteral("An agent asks to resume a move paused for room"));
        QVariantList torrents;
        if (!room.hash.isEmpty())
            torrents.append(QVariantMap{
                {QStringLiteral("name"), room.name},
                {QStringLiteral("line"),
                 QStringLiteral("waits · needs %1").arg(core::Format::size(room.needs))}});
        request.insert(QStringLiteral("torrents"), torrents);
        request.insert(QStringLiteral("more"), QString());
        QStringList where{QStringLiteral("the move of %1 to %2").arg(job->title(), room.drive)};
        where << (room.free >= 0
                      ? QStringLiteral("%1 free there").arg(core::Format::size(room.free))
                      : QStringLiteral("room there unknown"))
              << QStringLiteral("keeps %1 free").arg(core::Format::size(room.keep));
        request.insert(QStringLiteral("where"), where.join(QStringLiteral(" · ")));
        request.insert(QStringLiteral("checks"), QStringList{running.line});
        request.insert(
            QStringLiteral("note"),
            end ? QStringLiteral("The window's end the move: nothing more is sent; what the "
                                 "server is moving now finishes. Moves always ask.")
                : QStringLiteral("The window's resume: the move goes on, and pauses again if "
                                 "the drive still lacks room. Moves always ask."));
        addCaller(&request, caller);
        request.insert(QStringLiteral("allowText"),
                       end ? QStringLiteral("end the move") : QStringLiteral("resume the move"));
        askFirst(json, caller, reply, action, job->title(), request);
        return;
    }

    // Allowed in the window, checked again just now: the band's own button (MainView's
    // "resume" and "end" call these).
    if (end)
        controller->end();
    else
        controller->resume();
    App::AgentAct act;
    act.word = action;
    act.origin = originOf(caller, true);
    core::ActionOutcome outcome;
    outcome.action = end ? QStringLiteral("moveEnd") : QStringLiteral("moveResume");
    outcome.target = running.id;
    m_app->noteAgentAct(act, job->title(), outcome);

    auto fields = envelope(action);
    fields.append({QStringLiteral("asked"), true});
    fields.append({QStringLiteral("answer"), QStringLiteral("allowed")});
    fields.append({QStringLiteral("move"), running.id});
    fields.append({QStringLiteral("state"), Answers::moveStateName(job->state())});
    fields.append({QStringLiteral("done"), QJsonArray()});
    fields.append({QStringLiteral("failed"), QJsonArray()});
    const QString said =
        end ? (job->isActive() ? QStringLiteral("Ending the move of %1: nothing more is sent, "
                                                "omaseed moves follows it")
                                     .arg(job->title())
                               : QStringLiteral("Ended the move of %1").arg(job->title()))
        : job->state() == core::MoveJob::State::Paused
            ? QStringLiteral("Resumed the move of %1, and it paused again: %2")
                  .arg(job->title(), controller->band().value(QStringLiteral("line")).toString())
            : QStringLiteral("Resumed the move of %1: omaseed moves follows it").arg(job->title());
    fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
    reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
}

// ---- locate (#294, C50 GT2) ------------------------------------------------------------------

namespace {

/// What the torrent's own state says of its files: gone from where it is (qBittorrent's
/// missing files, Transmission's "No data found", a file that vanished), or a failed move
/// Deluge forced into Error (K24, which a recheck clears).
bool saysMissing(const core::Torrent &torrent, const core::TorrentProblem &problem)
{
    return torrent.status.phase == core::TorrentPhase::Missing || problem.missingFiles ||
           problem.causeKey == QLatin1String("missingFiles") ||
           problem.causeKey == QLatin1String("missing") || problem.failedMove;
}

/// DECISIONS C61 (amending GT2's words): what a move to the folder would find there, by FT1's
/// find (MovePlan's compareCopy): a finished torrent's every wanted file at its size, some at
/// another size, or some of them; anything else (unfinished, nothing there) is today's line.
struct MoveWouldFind
{
    enum Kind { Nothing, Copy, Differs, Partly } kind = Nothing;
    int found = 0; ///< Differs: files at their sizes; Partly: files there
    int files = 0; ///< wanted files
};

MoveWouldFind moveWouldFind(const core::Torrent &torrent,
                            const QList<core::ContentFile> &files,
                            const QString &localTo)
{
    MoveWouldFind out;
    if (torrent.progress < 1.0 || localTo.isEmpty())
        return out;
    QList<core::ContentFile> wanted;
    for (const core::ContentFile &file : files) {
        if (file.priority && *file.priority == 0)
            continue; // skipped: not required (GT2)
        if (file.progress < 1.0)
            return out;
        wanted << file;
    }
    if (wanted.isEmpty())
        return out;
    const core::LocateCheck::Result there =
        core::LocateCheck::check(wanted, localTo, core::LocateCheck::statLocal);
    out.files = there.files;
    if (there.all()) {
        out.kind = MoveWouldFind::Copy;
        return out;
    }
    int present = 0;
    for (const core::ContentFile &file : std::as_const(wanted))
        present += core::LocateCheck::statLocal(localTo + QLatin1Char('/') + file.path) ? 1 : 0;
    if (present == 0)
        return out;
    if (present == int(wanted.size())) {
        out.kind = MoveWouldFind::Differs;
        out.found = there.found;
    } else {
        out.kind = MoveWouldFind::Partly;
        out.found = present;
    }
    return out;
}

/// "Rain on Tin Roofs/" for a torrent in a folder of its own, else its one file's name: what
/// the folder to point at holds.
QString heldName(const QList<core::ContentFile> &files)
{
    if (files.isEmpty())
        return QString();
    const QString first = files.constFirst().path;
    const qsizetype slash = first.indexOf(QLatin1Char('/'));
    return slash > 0 ? first.left(slash + 1) : first;
}

/// The find as a failed line says it (docs/67 §2): "found 0 of 12 files in /data/shelf-b",
/// "found 7 of 12 files; 5 missing, the first "Lecture 08.mkv"".
QString findWords(const core::LocateCheck::Result &find,
                  const QList<core::ContentFile> &files,
                  const QString &to)
{
    // C41: the count's plural through Qt Linguist.
    const QString of = AgentDo::tr("found %1 of %n files", "", find.files).arg(find.found);
    if (find.found == 0)
        return QStringLiteral("%1 in %2").arg(of, to);
    return QStringLiteral("%1; %2 missing, the first “%3”")
        .arg(of)
        .arg(find.files - find.found)
        .arg(core::LocateCheck::shownName(files, find.firstMissing));
}

} // namespace

void AgentDo::proceedLocate(const QString &json,
                            const Caller &caller,
                            const Reply &reply,
                            bool asked,
                            bool dryRun,
                            bool asks,
                            const QStringList &hashes,
                            const QString &to)
{
    const Answers::Server current = m_service->currentServer();
    const auto refuse = [reply](const QString &message) {
        reply(AgentService::failure(
            kCommand, QStringLiteral("refused"), core::AnnounceMask::maskText(message)));
    };
    const core::TorrentModel *model = m_app->engine()->torrents();
    const core::ProblemLog *problems = m_app->engine()->problems();
    for (const QString &hash : hashes) {
        const core::Torrent &torrent = model->torrent(hash);
        const core::TorrentProblem problem =
            problems != nullptr ? problems->problem(hash) : core::TorrentProblem();
        // research/294-locate (5): a Deluge torrent whose check hit a file error sits in
        // Checking for good after a recheck, re-pointed or not. Its failed move (K24) is not
        // that: a recheck clears it.
        if (current.engine == QLatin1String("deluge") &&
            torrent.status.phase == core::TorrentPhase::Errored && !problem.failedMove) {
            refuse(QStringLiteral("Not located: Deluge can't recheck %1 in this error; remove it "
                                  "and add it again from the window.")
                       .arg(torrent.name));
            return;
        }
        // PLAN Q10: its files sit in qBittorrent's incomplete folder until it completes.
        if (current.engine == QLatin1String("qbittorrent") && !torrent.downloadPath.isEmpty() &&
            !torrent.isComplete()) {
            refuse(QStringLiteral("Not located: %1 keeps its files in qBittorrent's incomplete "
                                  "folder until it completes; locate it from the window.")
                       .arg(torrent.name));
            return;
        }
    }
    // C14 E11: the find reads this machine's disk, so FOLDER must be one it sees (the
    // calibration, then the path map when there is one).
    const QString localTo = m_app->freeSpaceProbe().localPathFor(to);
    if (localTo.isEmpty()) {
        refuse(QStringLiteral("Not located: omaseed can't see %1 from this machine (%2's disks "
                              "aren't this machine's, or no path map in its settings covers it), "
                              "so it can't check the files are there. Locate it from the window.")
                   .arg(to, current.name));
        return;
    }

    // Every torrent's file list, as the server has it.
    struct Gather
    {
        qsizetype left = 0;
        QHash<QString, QList<core::ContentFile>> files;
        QString error;
    };
    auto gather = std::make_shared<Gather>();
    gather->left = hashes.size();
    QPointer<AgentDo> self(this);
    const QString serverName = current.name;
    for (const QString &hash : hashes) {
        m_app->client()->files(hash)->then(
            this,
            [self,
             gather,
             hash,
             json,
             caller,
             reply,
             asked,
             dryRun,
             asks,
             hashes,
             to,
             localTo,
             serverName](const core::Result<QList<core::ContentFile>> &result) {
                if (result.isError()) {
                    if (gather->error.isEmpty())
                        gather->error = result.error().toString();
                } else {
                    gather->files.insert(hash, result.value());
                }
                if (--gather->left > 0 || self.isNull() || switched(caller, reply))
                    return;
                if (!gather->error.isEmpty()) {
                    reply(AgentService::failure(
                        kCommand,
                        QStringLiteral("failed"),
                        core::AnnounceMask::maskText(
                            QStringLiteral("omaseed couldn't read the torrents' files from %1: %2")
                                .arg(serverName, gather->error))));
                    return;
                }
                self->locateFound(
                    json, caller, reply, asked, dryRun, asks, hashes, to, localTo, gather->files);
            });
    }
}

void AgentDo::locateFound(const QString &json,
                          const Caller &caller,
                          const Reply &reply,
                          bool asked,
                          bool dryRun,
                          bool asks,
                          const QStringList &hashes,
                          const QString &to,
                          const QString &localTo,
                          const QHash<QString, QList<core::ContentFile>> &files)
{
    if (switched(caller, reply))
        return;
    namespace LocateCheck = core::LocateCheck;
    const Answers::Server current = m_service->currentServer();
    const auto refuse = [reply](const QString &message) {
        reply(AgentService::failure(
            kCommand, QStringLiteral("refused"), core::AnnounceMask::maskText(message)));
    };
    const core::TorrentModel *model = m_app->engine()->torrents();
    const core::ProblemLog *problems = m_app->engine()->problems();
    const core::FreeSpaceProbe &probe = m_app->freeSpaceProbe();
    // #389: the name a recheck finds an unfinished file by besides its own: Transmission looks for
    // NAME.part whatever its setting (C64), qBittorrent for NAME.!qB while it names them so.
    const QString unfinished =
        current.engine == QLatin1String("transmission") ? QStringLiteral(".part")
        : current.engine == QLatin1String("qbittorrent") &&
                m_app->serverPrefs()->value(QStringLiteral("incomplete_files_ext")).toBool()
            ? QStringLiteral(".!qB")
            : QString();

    struct Found
    {
        QString hash;
        QString name;
        LocateCheck::Result find;
        bool autoTmm = false;
    };
    QList<Found> found;
    QJsonArray short_;
    QString firstShort;
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("unknown-torrent"),
                QStringLiteral("%1 has no torrent %2 any more.").arg(current.name, hash)));
            return;
        }
        const core::Torrent &torrent = model->torrent(hash);
        // #404: Deluge lists a torrent's padding and never writes it.
        const QList<core::ContentFile> list = current.engine == QLatin1String("deluge")
                                                  ? LocateCheck::withoutPadding(files.value(hash))
                                                  : files.value(hash);
        const LocateCheck::Result find =
            LocateCheck::check(list, localTo, LocateCheck::statLocal, unfinished);
        if (find.files == 0) {
            refuse(
                QStringLiteral("Not located: %1 lists no file to look for yet.").arg(torrent.name));
            return;
        }
        // GT2: locate is for files that are missing; files all where the torrent is need no
        // locate (a recheck checks them; elsewhere, that's a move).
        const core::TorrentProblem problem =
            problems != nullptr ? problems->problem(hash) : core::TorrentProblem();
        if (!saysMissing(torrent, problem)) {
            const QString here = probe.localPathFor(torrent.savePath);
            if (here.isEmpty() ||
                LocateCheck::check(list, here, LocateCheck::statLocal, unfinished).all()) {
                const bool same = core::SharedData::normalize(torrent.savePath) ==
                                  core::SharedData::normalize(to);
                if (same) {
                    refuse(QStringLiteral("Not located: %1's files aren't missing: it is in %2 "
                                          "already. omaseed do recheck checks them.")
                               .arg(torrent.name, torrent.savePath));
                    return;
                }
                // DECISIONS C61 (amending GT2's words): what the move would find there.
                const QString head =
                    QStringLiteral("Not located: %1's files aren't missing: they are in %2. "
                                   "Putting them in %3 is a move")
                        .arg(torrent.name, torrent.savePath, to);
                const QString move =
                    QStringLiteral("omaseed do move %1 --to %2").arg(hash.left(8), to);
                switch (const MoveWouldFind there = moveWouldFind(torrent, list, localTo);
                        there.kind) {
                case MoveWouldFind::Copy:
                    refuse(QStringLiteral("%1, and its whole copy is there already: %2 points it "
                                          "there and rechecks it, nothing copied.")
                               .arg(head, move));
                    break;
                case MoveWouldFind::Differs:
                    refuse(QStringLiteral("%1, and its files there differ: %2 of %3 at their "
                                          "sizes.")
                               .arg(head)
                               .arg(there.found)
                               .arg(there.files));
                    break;
                case MoveWouldFind::Partly:
                    refuse(QStringLiteral("%1, and only %2 of its %3 files are there.")
                               .arg(head)
                               .arg(there.found)
                               .arg(there.files));
                    break;
                case MoveWouldFind::Nothing:
                    refuse(QStringLiteral("%1: %2.").arg(head, move));
                    break;
                }
                return;
            }
        }
        if (!find.all()) {
            const QString words = findWords(find, list, to);
            if (firstShort.isEmpty()) {
                firstShort = find.found == 0
                                 ? QStringLiteral("%1.\nPoint at the folder that holds “%2”.")
                                       .arg(words, heldName(list))
                                 : QStringLiteral("%1. A recheck there would download them again.")
                                       .arg(words);
                if (hashes.size() > 1)
                    firstShort = QStringLiteral("%1: %2").arg(torrent.name, firstShort);
            }
            short_.append(QJsonObject{{QStringLiteral("hash"), hash},
                                      {QStringLiteral("name"), torrent.name},
                                      {QStringLiteral("code"), QStringLiteral("not-found")},
                                      {QStringLiteral("found"), find.found},
                                      {QStringLiteral("files"), find.files},
                                      {QStringLiteral("message"), words}});
            continue;
        }
        // qBittorrent's set location turns automatic management off (research/294-locate (3)).
        found.append({hash,
                      torrent.name,
                      find,
                      current.engine == QLatin1String("qbittorrent") && torrent.autoTmm});
    }

    // docs/67 §2: a short find is refused, not run: re-pointing and downloading the rest is
    // the person's call, from the window. found and files on every line.
    if (!short_.isEmpty()) {
        const QString message =
            hashes.size() == 1 ? QStringLiteral("Not located: ") + firstShort
                               : QStringLiteral("Not located: %1 of %2 torrents aren't all in %3. ")
                                         .arg(short_.size())
                                         .arg(hashes.size())
                                         .arg(to) +
                                     firstShort;
        auto fields = envelope(QStringLiteral("locate"));
        fields.append({QStringLiteral("to"), to});
        fields.append({QStringLiteral("done"), QJsonArray()});
        fields.append({QStringLiteral("failed"), short_});
        fields.append(
            {QStringLiteral("error"),
             QJsonObject{{QStringLiteral("code"), QStringLiteral("not-found")},
                         {QStringLiteral("message"), core::AnnounceMask::maskText(message)}}});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    const qsizetype offCount =
        std::count_if(found.cbegin(), found.cend(), [](const Found &f) { return f.autoTmm; });
    const QString subject =
        found.size() == 1
            ? found.constFirst().name
            : countOf(found.size(), QStringLiteral("torrent"), QStringLiteral("torrents"));
    const auto line = [](const Found &f, bool rechecking) {
        QJsonObject out{{QStringLiteral("hash"), f.hash},
                        {QStringLiteral("name"), f.name},
                        {QStringLiteral("found"), f.find.found},
                        {QStringLiteral("files"), f.find.files},
                        {QStringLiteral("bytes"), f.find.bytes}};
        if (rechecking)
            out.insert(QStringLiteral("rechecking"), true);
        if (f.autoTmm)
            out.insert(QStringLiteral("managementOff"), true);
        return out;
    };

    if (dryRun) {
        // GT5: every check made, the find too; nothing asked, nothing done.
        QJsonArray torrents;
        for (const Found &f : std::as_const(found))
            torrents.append(line(f, false));
        auto fields = envelope(QStringLiteral("locate"));
        fields.append({QStringLiteral("dryRun"), true});
        fields.append(
            {QStringLiteral("would"), asks ? QStringLiteral("ask") : QStringLiteral("run")});
        fields.append({QStringLiteral("to"), to});
        fields.append({QStringLiteral("torrents"), torrents});
        const QString every =
            found.size() == 1
                ? AgentDo::tr("found %n of %n files", "", found.constFirst().find.files)
                : QStringLiteral("every file found");
        fields.append(
            {QStringLiteral("outcome"),
             core::AnnounceMask::maskText(
                 QStringLiteral("locate would %1 · %2 · %3 in %4")
                     .arg(asks ? QStringLiteral("ask in omaseed's window") : QStringLiteral("run"),
                          subject,
                          every,
                          to))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    if (asks && !asked) {
        // C45 V17: the ask shows the folder and the find, and what the re-point costs.
        constexpr qsizetype kShown = 4;
        QVariantMap request;
        request.insert(QStringLiteral("action"), QStringLiteral("locate"));
        request.insert(
            QStringLiteral("head"),
            found.size() == 1
                ? QStringLiteral("An agent asks to locate a torrent")
                : QStringLiteral("An agent asks to locate %1 torrents").arg(found.size()));
        QVariantList torrents;
        for (const Found &f : std::as_const(found)) {
            if (torrents.size() == kShown)
                break;
            const core::Torrent &torrent = model->torrent(f.hash);
            QStringList words{AgentDo::tr("found %n of %n files", "", f.find.files),
                              core::Format::size(f.find.bytes)};
            if (!torrent.savePath.isEmpty())
                words << QStringLiteral("was in %1").arg(torrent.savePath);
            torrents.append(
                QVariantMap{{QStringLiteral("name"), f.name},
                            {QStringLiteral("line"), words.join(QStringLiteral(" · "))}});
        }
        request.insert(QStringLiteral("torrents"), torrents);
        request.insert(QStringLiteral("more"),
                       found.size() > kShown
                           ? QStringLiteral("and %1 more").arg(found.size() - kShown)
                           : QString());
        request.insert(QStringLiteral("where"),
                       QStringLiteral("in %1 · nothing moves, then a recheck").arg(to));
        QStringList checks;
        if (offCount > 0)
            checks << (found.size() == 1
                           ? QStringLiteral("Automatic management goes off for it: qBittorrent's "
                                            "set location does that.")
                           : QStringLiteral("Automatic management goes off for %1 of them: "
                                            "qBittorrent's set location does that.")
                                 .arg(offCount));
        request.insert(QStringLiteral("checks"), checks);
        request.insert(QStringLiteral("note"),
                       QStringLiteral("omaseed points the torrent at this folder without moving a "
                                      "file, then rechecks it: the recheck says whether the files "
                                      "are whole."));
        addCaller(&request, caller);
        request.insert(QStringLiteral("allowText"), QStringLiteral("allow"));
        askFirst(json, caller, reply, QStringLiteral("locate"), subject, request);
        return;
    }

    if (probeRuns(parseOptions(json).probe, reply))
        return;

    // Allowed: re-point, recheck, and answer once the server has.
    App::AgentAct act;
    act.word = QStringLiteral("locate");
    act.origin = originOf(caller, asked);
    act.plan = parseOptions(json).planId;
    QPointer<AgentDo> self(this);
    const QString answered = asked ? QStringLiteral("allowed") : QStringLiteral("not-asked");
    const QString serverName = current.name;
    act.answered = [self, reply, found, line, to, asked, answered, serverName, subject, offCount](
                       const core::ActionOutcome &outcome) {
        if (self.isNull())
            return;
        QJsonArray done;
        QJsonArray failed;
        for (const Found &f : found) {
            if (!outcome.failedHashes.contains(f.hash)) {
                done.append(line(f, true));
                continue;
            }
            failed.append(QJsonObject{{QStringLiteral("hash"), f.hash},
                                      {QStringLiteral("name"), f.name},
                                      {QStringLiteral("code"), QStringLiteral("failed")},
                                      {QStringLiteral("message"),
                                       outcome.cause.isEmpty()
                                           ? QStringLiteral("%1 refused it").arg(serverName)
                                           : outcome.cause}});
        }
        QString said =
            failed.isEmpty()
                ? (found.size() == 1
                       ? QStringLiteral("Located · %1 · rechecking").arg(subject)
                       : QStringLiteral("Located %1 in %2 · rechecking").arg(subject, to))
                : QStringLiteral("Not located · %1: %2")
                      .arg(subject,
                           outcome.cause.isEmpty() ? QStringLiteral("%1 refused it").arg(serverName)
                                                   : outcome.cause);
        // C88 PE1: what ran is stopped for the check, and runs again only over whole files.
        if (failed.isEmpty()) {
            const auto start = std::count_if(found.cbegin(), found.cend(), [&self](const Found &f) {
                return self->m_app->startsOnceWhole(f.hash);
            });
            said += start == 0 ? QStringLiteral(" · stays stopped")
                    : start == found.size()
                        ? QStringLiteral(" · starts if complete")
                        : QStringLiteral(" · %1 of them start if complete").arg(start);
        }
        if (failed.isEmpty() && offCount > 0)
            said += found.size() == 1
                        ? QStringLiteral(". Automatic management went off for it.")
                        : QStringLiteral(". Automatic management went off for %1 of them.")
                              .arg(offCount);
        auto fields = envelope(QStringLiteral("locate"));
        fields.append({QStringLiteral("to"), to});
        fields.append({QStringLiteral("asked"), asked});
        fields.append({QStringLiteral("answer"), answered});
        fields.append({QStringLiteral("done"), done});
        fields.append({QStringLiteral("failed"), failed});
        fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
    };
    QStringList sending;
    for (const Found &f : std::as_const(found))
        sending << f.hash;
    if (!m_app->locate(sending, to, act))
        reply(AgentService::failure(
            kCommand,
            QStringLiteral("failed"),
            QStringLiteral("omaseed couldn't send locate to %1.").arg(current.name)));
}

// ---- remove (#295, C50 GT1, GT6) -------------------------------------------------------------

namespace {

/// GT1: the engine's own word that a torrent's files are gone (its missing state, a missing
/// files cause). A failed move is not that: its files are somewhere (assumed, S10).
bool goneByState(const core::Torrent &torrent, const core::TorrentProblem &problem)
{
    return torrent.status.phase == core::TorrentPhase::Missing || problem.missingFiles ||
           problem.causeKey == QLatin1String("missingFiles") ||
           problem.causeKey == QLatin1String("missing");
}

/// C56 RF3: the torrent outside `hashes` downloading the file at `serverPath` (the server's
/// own path), by its content path; "" when none. A torrent without a root folder isn't
/// matched: its content path is its whole save folder, and only its file list could tell.
QString downloadingSharer(const core::TorrentModel *model,
                          const QStringList &hashes,
                          const QString &serverPath)
{
    for (int row = 0; row < model->count(); ++row) {
        const core::Torrent &other = model->torrentAt(row);
        if (hashes.contains(other.hash) || other.isComplete() || other.contentPath.isEmpty())
            continue;
        const core::SharedDataRow shape{other.hash, other.savePath, other.contentPath, other.size};
        if (core::SharedData::hasNoRoot(shape))
            continue;
        if (core::SharedData::isUnder(serverPath, other.contentPath))
            return other.name;
    }
    return QString();
}

/// "its file is being downloaded by NAME: remove leaves that file alone" (C56 RF3).
QString downloadedByText(const QStringList &names)
{
    if (names.isEmpty())
        return QString();
    return QStringLiteral("its file is being downloaded by %1: remove leaves that file alone")
        .arg(names.join(QStringLiteral(", ")));
}

/// C56 RF4: the torrent of `sharers` (board 26's, App::sharedData) seeding the file at
/// `serverPath` (the server's own path): a rooted one whose content path holds it, a no-root
/// one whose file list names it; complete and not missing its files. "" when none.
QString seedingSharer(const core::TorrentModel *model,
                      const App *app,
                      const QStringList &sharers,
                      const QString &serverPath)
{
    const QString wanted = core::SharedData::normalize(serverPath);
    for (const QString &hash : sharers) {
        const int row = model->indexOfHash(hash);
        if (row < 0)
            continue;
        const core::Torrent &other = model->torrentAt(row);
        if (!other.isComplete() || other.status.phase == core::TorrentPhase::Missing)
            continue;
        const core::SharedDataRow shape{other.hash, other.savePath, other.contentPath, other.size};
        if (!core::SharedData::hasNoRoot(shape)) {
            if (core::SharedData::isUnder(wanted, other.contentPath))
                return hash;
            continue;
        }
        const QString base = core::SharedData::normalize(other.savePath);
        for (const QString &name : app->sharedFilesOf(hash))
            if (core::SharedData::normalize(base + QLatin1Char('/') + name) == wanted)
                return hash;
    }
    return QString();
}

/// "its files stay: B seeds them" (C56 RF4), the sharers by name.
QString filesStayText(const QStringList &names)
{
    return QStringLiteral("its files stay: %1 %2 them")
        .arg(names.join(QStringLiteral(", ")),
             names.size() == 1 ? QStringLiteral("seeds") : QStringLiteral("seed"));
}

/// docs/67 §2's second line under a not-removable.
const QString kOnlyGone =
    QStringLiteral("\nomaseed do removes only a torrent whose files are gone. Try recheck.");

/// The day a kept torrent goes (GT6), as the answer's `kept` says it.
QString keptDay()
{
    return QDate::currentDate().addDays(core::RemovedKeep::kDays).toString(Qt::ISODate);
}

} // namespace

void AgentDo::proceedRemove(const QString &json,
                            const Caller &caller,
                            const Reply &reply,
                            bool asked,
                            bool dryRun,
                            const QStringList &hashes,
                            int tries)
{
    if (switched(caller, reply))
        return;
    const Answers::Server current = m_service->currentServer();
    const core::TorrentModel *model = m_app->engine()->torrents();
    const core::ProblemLog *problems = m_app->engine()->problems();

    // C56 RF4: what leaves with this remove: its torrents and, in a plan, every torrent a
    // remove or delete line names. A sharer outside that stays, and keeps the files.
    QStringList leaving = hashes;
    if (const QStringList going = parseOptions(json).planGoing; !going.isEmpty()) {
        const Answers::TorrentIndex library(m_service->logLibrary());
        for (const QString &query : going) {
            const Answers::TorrentMatch match = library.match(query, current.name);
            if (match.code.isEmpty() && !leaving.contains(match.torrent.hash))
                leaving << match.torrent.hash;
        }
    }
    // Board 26's guard, delete's own (App::sharedData): who else uses each torrent's files.
    const QVariantMap shared = m_app->sharedData(leaving, tries == 0);
    // #376: a list the server didn't give answers nothing: failed, not "shares nothing".
    const bool unread = !shared.value(QStringLiteral("unread")).toStringList().isEmpty();
    if (unread || shared.value(QStringLiteral("pending")).toBool()) {
        if (unread || tries >= kSharedTries) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("failed"),
                core::AnnounceMask::maskText(
                    QStringLiteral("omaseed couldn't read the file lists it needs from %1 to "
                                   "know whether another torrent uses these files: not removed.")
                        .arg(current.name))));
            return;
        }
        awaitSharedLists([this, json, caller, reply, asked, dryRun, hashes, tries](bool came) {
            proceedRemove(json, caller, reply, asked, dryRun, hashes, came ? 1 : tries + 1);
        });
        return;
    }
    QHash<QString, QStringList> sharers; ///< hash → the torrents that stay on its files
    for (const QVariant &entry : shared.value(QStringLiteral("sharing")).toList()) {
        const QVariantMap one = entry.toMap();
        const QString hash = one.value(QStringLiteral("hash")).toString();
        if (!hashes.contains(hash))
            continue;
        for (const QVariant &sharer : one.value(QStringLiteral("sharers")).toList())
            sharers[hash] << sharer.toMap().value(QStringLiteral("hash")).toString();
    }

    for (const QString &hash : hashes) {
        const core::Torrent &torrent = model->torrent(hash);
        const core::TorrentProblem problem =
            problems != nullptr ? problems->problem(hash) : core::TorrentProblem();
        // C56 RF4: a torrent with its files is looked at too when another torrent that stays
        // uses them; its files on disk (or their paths) then say whether all of them are.
        if (!goneByState(torrent, problem) && !sharers.contains(hash)) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("not-removable"),
                core::AnnounceMask::maskText(
                    QStringLiteral("Not removed: %1 doesn't say %2's files are gone (it is %3).")
                        .arg(current.name, torrent.name, torrent.stateText().toLower()) +
                    kOnlyGone)));
            return;
        }
    }

    // Every torrent's file list, as the server has it, to look for them on the disk.
    struct Gather
    {
        qsizetype left = 0;
        QHash<QString, QList<core::ContentFile>> files;
        QString error;
    };
    auto gather = std::make_shared<Gather>();
    gather->left = hashes.size();
    QPointer<AgentDo> self(this);
    const QString serverName = current.name;
    for (const QString &hash : hashes) {
        m_app->client()->files(hash)->then(
            this,
            [self,
             gather,
             hash,
             json,
             caller,
             reply,
             asked,
             dryRun,
             hashes,
             serverName,
             leaving,
             sharers](const core::Result<QList<core::ContentFile>> &result) {
                if (result.isError()) {
                    if (gather->error.isEmpty())
                        gather->error = result.error().toString();
                } else {
                    gather->files.insert(hash, result.value());
                }
                if (--gather->left > 0 || self.isNull() || switched(caller, reply))
                    return;
                if (!gather->error.isEmpty()) {
                    reply(AgentService::failure(
                        kCommand,
                        QStringLiteral("failed"),
                        core::AnnounceMask::maskText(
                            QStringLiteral("omaseed couldn't read the torrents' files from %1: %2")
                                .arg(serverName, gather->error))));
                    return;
                }
                self->removeChecked(
                    json, caller, reply, asked, dryRun, hashes, gather->files, leaving, sharers);
            });
    }
}

void AgentDo::removeChecked(const QString &json,
                            const Caller &caller,
                            const Reply &reply,
                            bool asked,
                            bool dryRun,
                            const QStringList &hashes,
                            const QHash<QString, QList<core::ContentFile>> &files,
                            const QStringList &leaving,
                            const QHash<QString, QStringList> &sharers)
{
    if (switched(caller, reply))
        return;
    const Answers::Server current = m_service->currentServer();
    const core::TorrentModel *model = m_app->engine()->torrents();
    const core::FreeSpaceProbe &probe = m_app->freeSpaceProbe();
    const core::ProblemLog *problems = m_app->engine()->problems();

    struct Look
    {
        QString hash;
        QString name;
        bool seen = false;        ///< omaseed looked on the disk (else the server's word alone)
        QStringList downloadedBy; ///< C56 RF3: torrents downloading a file at its path
        QStringList keptFor;      ///< C56 RF4: torrents that stay, seeding its files
    };
    QList<Look> looks;
    const core::LocateCheck::Mounts mounts = core::LocateCheck::readMounts();
    const QString user = qEnvironmentVariable("USER");
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("unknown-torrent"),
                QStringLiteral("%1 has no torrent %2 any more.").arg(current.name, hash)));
            return;
        }
        const core::Torrent &torrent = model->torrent(hash);
        const QList<core::ContentFile> list = files.value(hash);
        // GT1: none of its files at its save path (nor in qBittorrent's incomplete folder,
        // while it isn't complete), wherever this machine sees them (C14 E11).
        QStringList folders{torrent.savePath};
        if (!torrent.downloadPath.isEmpty() && !torrent.isComplete())
            folders << torrent.downloadPath;
        Look look{hash, torrent.name, false, {}, {}};
        for (const QString &folder : std::as_const(folders)) {
            const QString local = probe.localPathFor(folder);
            if (local.isEmpty())
                continue;
            look.seen = true;
            // GT1: files gone means gone, not a drive unplugged (assumed in the build): a
            // missing folder whose drive isn't mounted refuses, whatever the server says.
            const QString drive = core::LocateCheck::unmountedDrive(
                local, mounts, core::LocateCheck::existsLocal, user);
            if (!drive.isEmpty()) {
                reply(AgentService::failure(
                    kCommand,
                    QStringLiteral("not-removable"),
                    core::AnnounceMask::maskText(
                        QStringLiteral("Not removed: %1's folder is on a drive that isn't mounted "
                                       "(%2): plug it in and recheck.\nomaseed do removes only "
                                       "a torrent whose files are gone.")
                            .arg(torrent.name, drive))));
                return;
            }
            // C56 RF3: a file counts by the bytes it holds, so a placeholder doesn't; and a
            // file another torrent is downloading is that download's, not this torrent's.
            const core::LocateCheck::Result there =
                core::LocateCheck::present(list, local, core::LocateCheck::statSpaceLocal);
            int own = there.found;
            QString base = folder;
            while (base.size() > 1 && base.endsWith(QLatin1Char('/')))
                base.chop(1);
            const auto sharedBy = [&](const QString &path) {
                const QString by =
                    downloadingSharer(model, leaving, base + QLatin1Char('/') + path);
                if (!by.isEmpty() && !look.downloadedBy.contains(by))
                    look.downloadedBy << by;
                return !by.isEmpty();
            };
            // C56 RF4: a present file a torrent that stays seeds is that torrent's to keep.
            const auto seededBy = [&](const QString &path) {
                const QString by = seedingSharer(
                    model, m_app, sharers.value(hash), base + QLatin1Char('/') + path);
                if (!by.isEmpty() && !look.keptFor.contains(by))
                    look.keptFor << by;
                return !by.isEmpty();
            };
            for (const QString &path : there.held)
                if (sharedBy(path) || seededBy(path))
                    --own;
            for (const QString &path : there.placeholders)
                sharedBy(path);
            if (own > 0) {
                const QString by = downloadedByText(look.downloadedBy);
                reply(AgentService::failure(
                    kCommand,
                    QStringLiteral("not-removable"),
                    core::AnnounceMask::maskText(
                        QStringLiteral("Not removed: %1 has its files (%2 of %3 at %4).")
                            .arg(torrent.name)
                            .arg(own)
                            .arg(there.files)
                            .arg(folder) +
                        (by.isEmpty() ? QString()
                                      : QLatin1Char('\n') + by.at(0).toUpper() + by.mid(1) +
                                            QLatin1Char('.')) +
                        kOnlyGone)));
                return;
            }
        }
        // C56 RF4: a torrent the server doesn't say lost its files goes only when torrents
        // that stay seed them: those on disk where omaseed sees it, else every one by its
        // path. Without that it is refused as before.
        const core::TorrentProblem problem =
            problems != nullptr ? problems->problem(hash) : core::TorrentProblem();
        if (!goneByState(torrent, problem)) {
            if (!look.seen) {
                QString base = torrent.savePath;
                while (base.size() > 1 && base.endsWith(QLatin1Char('/')))
                    base.chop(1);
                for (const core::ContentFile &file : list) {
                    const QString by = seedingSharer(
                        model, m_app, sharers.value(hash), base + QLatin1Char('/') + file.path);
                    if (by.isEmpty()) {
                        look.keptFor.clear();
                        break;
                    }
                    if (!look.keptFor.contains(by))
                        look.keptFor << by;
                }
            }
            if (look.keptFor.isEmpty()) {
                reply(AgentService::failure(
                    kCommand,
                    QStringLiteral("not-removable"),
                    core::AnnounceMask::maskText(
                        QStringLiteral("Not removed: %1 doesn't say %2's files are gone (it is "
                                       "%3).")
                            .arg(current.name, torrent.name, torrent.stateText().toLower()) +
                        kOnlyGone)));
                return;
            }
        }
        looks.append(look);
    }

    // C56 RF4: the sharers by name (the ask, the outcome) and as the answer's keptFor.
    const auto namesOf = [model](const QStringList &sharerHashes) {
        QStringList names;
        for (const QString &other : sharerHashes)
            names << model->torrent(other).name;
        return names;
    };
    const auto keptForJson = [model](const QStringList &sharerHashes) {
        QJsonArray out;
        for (const QString &other : sharerHashes) {
            const core::Torrent &torrent = model->torrent(other);
            const QString host = QUrl(torrent.tracker).host();
            out.append(
                QJsonObject{{QStringLiteral("hash"), other},
                            {QStringLiteral("name"), torrent.name},
                            {QStringLiteral("tracker"), host.isEmpty() ? torrent.tracker : host}});
        }
        return out;
    };
    const qsizetype stays = std::count_if(
        looks.cbegin(), looks.cend(), [](const Look &l) { return !l.keptFor.isEmpty(); });

    const qsizetype unseen =
        std::count_if(looks.cbegin(), looks.cend(), [](const Look &l) { return !l.seen; });
    const QString subject =
        looks.size() == 1
            ? looks.constFirst().name
            : countOf(looks.size(), QStringLiteral("torrent"), QStringLiteral("torrents"));
    // The ask's and the dry run's word on how omaseed knows (GT1).
    QString how =
        unseen == 0
            ? (looks.size() == 1 ? QStringLiteral("none of its files is on disk (checked)")
                                 : QStringLiteral("none of their files is on disk (checked)"))
        : unseen == looks.size()
            ? QStringLiteral("omaseed can't see %1's disks: the server's word alone")
                  .arg(current.name)
            : QStringLiteral("none on disk where omaseed sees it; the server's word alone for "
                             "%1")
                  .arg(unseen);
    if (stays > 0) {
        // C56 RF4: "its files stay: B seeds them (checked)"; by the paths where omaseed
        // can't see the disk.
        const QString checked =
            unseen == 0 ? QStringLiteral(" (checked)") : QStringLiteral(" (by the files' paths)");
        how = looks.size() == 1
                  ? filesStayText(namesOf(looks.constFirst().keptFor)) + checked
                  : QStringLiteral("files gone, or seeded by a torrent that stays") + checked;
    }

    if (dryRun) {
        // GT5: every check made, the disk's too; nothing asked, kept or removed. A remove
        // always asks (GT1).
        QJsonArray torrents;
        QStringList downloading;
        for (const Look &l : std::as_const(looks)) {
            QJsonObject one{{QStringLiteral("hash"), l.hash},
                            {QStringLiteral("name"), l.name},
                            {QStringLiteral("checked"), l.seen}};
            if (!l.downloadedBy.isEmpty())
                one.insert(QStringLiteral("downloadedBy"),
                           QJsonArray::fromStringList(l.downloadedBy));
            if (!l.keptFor.isEmpty())
                one.insert(QStringLiteral("keptFor"), keptForJson(l.keptFor));
            torrents.append(one);
            for (const QString &by : l.downloadedBy)
                if (!downloading.contains(by))
                    downloading << by;
        }
        QString said =
            QStringLiteral("remove would ask in omaseed's window · %1 · %2").arg(subject, how);
        if (!downloading.isEmpty())
            said += QStringLiteral(" · ") + downloadedByText(downloading);
        auto fields = envelope(QStringLiteral("remove"));
        fields.append({QStringLiteral("dryRun"), true});
        fields.append({QStringLiteral("would"), QStringLiteral("ask")});
        fields.append({QStringLiteral("torrents"), torrents});
        fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    if (!asked) {
        // C45 V17, C50 GT1: a remove always asks, whatever the line says.
        constexpr qsizetype kShown = 4;
        QVariantMap request;
        request.insert(QStringLiteral("action"), QStringLiteral("remove"));
        request.insert(
            QStringLiteral("head"),
            looks.size() == 1
                ? QStringLiteral("An agent asks to remove a torrent")
                : QStringLiteral("An agent asks to remove %1 torrents").arg(looks.size()));
        QVariantList torrents;
        for (const Look &l : std::as_const(looks)) {
            if (torrents.size() == kShown)
                break;
            const core::Torrent &torrent = model->torrent(l.hash);
            QStringList line;
            if (!torrent.savePath.isEmpty())
                line << QStringLiteral("was in %1").arg(torrent.savePath);
            line << core::Format::size(torrent.size)
                 << (!l.keptFor.isEmpty() ? filesStayText(namesOf(l.keptFor))
                     : l.seen             ? QStringLiteral("files gone")
                                          : QStringLiteral("files gone, the server says"));
            if (!l.downloadedBy.isEmpty())
                line << downloadedByText(l.downloadedBy);
            torrents.append(
                QVariantMap{{QStringLiteral("name"), l.name},
                            {QStringLiteral("line"), line.join(QStringLiteral(" · "))}});
        }
        request.insert(QStringLiteral("torrents"), torrents);
        request.insert(QStringLiteral("more"),
                       looks.size() > kShown
                           ? QStringLiteral("and %1 more").arg(looks.size() - kShown)
                           : QString());
        request.insert(
            QStringLiteral("where"),
            QStringLiteral("%1 · %2 30 days to add back")
                .arg(how,
                     looks.size() == 1 ? QStringLiteral("kept") : QStringLiteral("each kept")));
        request.insert(QStringLiteral("note"),
                       QStringLiteral("omaseed takes the torrent off %1's list, never a file. Add "
                                      "it back, paused where it was, from the outcome strip or "
                                      "Settings › General › Agents.")
                           .arg(current.name));
        addCaller(&request, caller);
        request.insert(QStringLiteral("allowText"), QStringLiteral("allow the remove"));
        askFirst(json, caller, reply, QStringLiteral("remove"), subject, request);
        return;
    }

    QStringList sending;
    QHash<QString, QJsonArray> keptFor;
    for (const Look &l : std::as_const(looks)) {
        sending << l.hash;
        if (!l.keptFor.isEmpty())
            keptFor.insert(l.hash, keptForJson(l.keptFor));
    }
    keepThenRemove(caller, reply, asked, sending, parseOptions(json).planId, keptFor);
}

/// One `do remove` on its way: what is left to keep, and what was kept (GT6).
struct AgentDo::KeepRun
{
    Caller caller;
    Reply reply;
    bool asked = false;
    QStringList hashes;
    QString serverName;
    qsizetype next = 0;
    QHash<QString, QString> kept;       ///< hash → RemovedKeep id
    int plan = 0;                       ///< the plan it is a line of (#304)
    QHash<QString, QJsonArray> keptFor; ///< C56 RF4: hash → the torrents that keep its files
};

void AgentDo::keepThenRemove(const Caller &caller,
                             const Reply &reply,
                             bool asked,
                             const QStringList &hashes,
                             int plan,
                             const QHash<QString, QJsonArray> &keptFor)
{
    auto run = std::make_shared<KeepRun>();
    run->plan = plan;
    run->keptFor = keptFor;
    run->caller = caller;
    run->reply = reply;
    run->asked = asked;
    run->hashes = hashes;
    run->serverName = m_service->currentServer().name;
    keepNext(run);
}

void AgentDo::keepNext(const std::shared_ptr<KeepRun> &run)
{
    const auto dropKept = [run](AgentDo *self) {
        for (const QString &kept : std::as_const(run->kept))
            core::RemovedKeep::forget(kept);
        if (self != nullptr)
            self->m_app->refreshRemovedKept();
    };
    if (switched(run->caller, run->reply)) {
        dropKept(this);
        return;
    }
    // GT6: the way back first, one torrent at a time (each its own export); then the remove.
    if (run->next < run->hashes.size()) {
        const QString hash = run->hashes.at(run->next++);
        QPointer<AgentDo> self(this);
        m_app->keepRemoved(
            hash, [self, run, hash, dropKept](const QString &id, const QString &error) {
                if (id.isEmpty()) {
                    // Q11: no way back, no remove; what was kept for it goes.
                    dropKept(self.data());
                    if (switched(run->caller, run->reply))
                        return;
                    run->reply(AgentService::failure(
                        kCommand,
                        QStringLiteral("not-removable"),
                        core::AnnounceMask::maskText(
                            QStringLiteral("Not removed: %1%2 omaseed keeps a way back before "
                                           "every remove.")
                                .arg(error,
                                     error.endsWith(QLatin1Char('.')) ? QString()
                                                                      : QStringLiteral(".")))));
                    return;
                }
                run->kept.insert(hash, id);
                if (self.isNull()) {
                    core::RemovedKeep::forget(id);
                    return;
                }
                // Out of the keep's own callback before the next export starts.
                QTimer::singleShot(0, self, [self, run]() {
                    if (!self.isNull())
                        self->keepNext(run);
                });
            });
        return;
    }

    App::AgentAct act;
    act.word = QStringLiteral("remove");
    act.origin = originOf(run->caller, run->asked);
    act.kept = run->kept;
    act.plan = run->plan;
    const QString day = keptDay();
    QHash<QString, QString> names;
    const core::TorrentModel *model = m_app->engine()->torrents();
    for (const QString &hash : std::as_const(run->hashes))
        names.insert(hash, model->torrent(hash).name);
    const QString answered = run->asked ? QStringLiteral("allowed") : QStringLiteral("not-asked");
    QPointer<AgentDo> self(this);
    act.answered = [self, run, names, answered, day](const core::ActionOutcome &outcome) {
        if (self.isNull())
            return;
        const QString &serverName = run->serverName;
        const QString refusedBy = outcome.cause.isEmpty()
                                      ? QStringLiteral("%1 refused it").arg(serverName)
                                      : outcome.cause;
        QJsonArray done;
        QJsonArray failed;
        for (const QString &hash : std::as_const(run->hashes)) {
            if (!outcome.failedHashes.contains(hash)) {
                QJsonObject one{{QStringLiteral("hash"), hash},
                                {QStringLiteral("name"), names.value(hash)},
                                {QStringLiteral("kept"), day}};
                if (run->keptFor.contains(hash))
                    one.insert(QStringLiteral("keptFor"), run->keptFor.value(hash));
                done.append(one);
                continue;
            }
            failed.append(QJsonObject{{QStringLiteral("hash"), hash},
                                      {QStringLiteral("name"), names.value(hash)},
                                      {QStringLiteral("code"), QStringLiteral("failed")},
                                      {QStringLiteral("message"), refusedBy}});
        }
        // docs/67 §2: "Removed from attic · Night Market Field Recordings · its files were
        // already gone".
        // C56 RF4: "its files stay: B seeds them" where torrents that stay keep the files.
        const auto staysText = [](const QJsonObject &one) {
            QStringList by;
            for (const QJsonValue &other : one.value(QLatin1String("keptFor")).toArray())
                by << other.toObject().value(QLatin1String("name")).toString();
            return by.isEmpty() ? QString() : filesStayText(by);
        };
        const bool anyStays = std::any_of(done.cbegin(), done.cend(), [](const QJsonValue &one) {
            return one.toObject().contains(QLatin1String("keptFor"));
        });
        QString said;
        if (done.isEmpty())
            said = QStringLiteral("Not removed: %1").arg(refusedBy);
        else if (done.size() == 1) {
            const QJsonObject one = done.first().toObject();
            const QString stays = staysText(one);
            said = QStringLiteral("Removed from %1 · %2 · %3. Kept until %4 to add back in "
                                  "omaseed's window.")
                       .arg(serverName,
                            one.value(QLatin1String("name")).toString(),
                            stays.isEmpty() ? QStringLiteral("its files were already gone") : stays,
                            day);
        } else
            said = QStringLiteral("Removed %1 torrents from %2 · %3. Each kept until %4 to add "
                                  "back in omaseed's window.")
                       .arg(done.size())
                       .arg(serverName,
                            anyStays ? QStringLiteral("their files gone, or kept for the "
                                                      "torrents that seed them")
                                     : QStringLiteral("their files were already gone"),
                            day);
        auto fields = envelope(QStringLiteral("remove"));
        fields.append({QStringLiteral("asked"), run->asked});
        fields.append({QStringLiteral("answer"), answered});
        fields.append({QStringLiteral("done"), done});
        fields.append({QStringLiteral("failed"), failed});
        fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
        run->reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
    };
    if (!m_app->removeForAgent(run->hashes, act)) {
        dropKept(this);
        run->reply(AgentService::failure(
            kCommand,
            QStringLiteral("failed"),
            QStringLiteral("omaseed couldn't send remove to %1.").arg(run->serverName)));
    }
}

// ---- delete (C53) ----------------------------------------------------------------------------

void AgentDo::proceedDelete(const QString &json,
                            const Caller &caller,
                            const Reply &reply,
                            bool asked,
                            bool dryRun,
                            const QStringList &hashes,
                            int tries)
{
    if (switched(caller, reply))
        return;
    const Answers::Server current = m_service->currentServer();
    const core::TorrentModel *model = m_app->engine()->torrents();
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("unknown-torrent"),
                QStringLiteral("%1 has no torrent %2 any more.").arg(current.name, hash)));
            return;
        }
    }

    // C53 DF3: board 26's guard, the window's own (App::sharedData): another torrent on the
    // same files refuses, unless it is in the same delete.
    const QVariantMap shared = m_app->sharedData(hashes, tries == 0);
    // C85 RC1: and one on another saved server, as omaseed last saw it.
    const QVariantMap elsewhere = m_app->sharedElsewhere(hashes);
    // #376: a list the server didn't give answers nothing: failed, not "shares nothing".
    const bool unread = !shared.value(QStringLiteral("unread")).toStringList().isEmpty() ||
                        !elsewhere.value(QStringLiteral("unread")).toStringList().isEmpty();
    if (unread || shared.value(QStringLiteral("pending")).toBool() ||
        elsewhere.value(QStringLiteral("pending")).toBool()) {
        if (unread || tries >= kSharedTries) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("failed"),
                core::AnnounceMask::maskText(
                    QStringLiteral("omaseed couldn't read the file lists it needs from %1 to "
                                   "know whether another torrent uses these files: not deleted.")
                        .arg(current.name))));
            return;
        }
        awaitSharedLists([this, json, caller, reply, asked, dryRun, hashes, tries](bool came) {
            proceedDelete(json, caller, reply, asked, dryRun, hashes, came ? 1 : tries + 1);
        });
        return;
    }

    QVariantList sharing = shared.value(QStringLiteral("sharing")).toList();
    const bool here = !sharing.isEmpty();
    QHash<QString, QStringList> servers; // hash → the other servers with a torrent on its files
    for (const QVariant &entry : elsewhere.value(QStringLiteral("torrents")).toList()) {
        const QVariantMap one = entry.toMap();
        const QString hash = one.value(QStringLiteral("hash")).toString();
        servers.insert(hash, one.value(QStringLiteral("servers")).toStringList());
        if (std::none_of(sharing.cbegin(), sharing.cend(), [&hash](const QVariant &known) {
                return known.toMap().value(QStringLiteral("hash")).toString() == hash;
            }))
            sharing << one;
    }
    if (!sharing.isEmpty()) {
        QJsonArray refused;
        QStringList lines;
        for (const QVariant &entry : std::as_const(sharing)) {
            const QVariantMap one = entry.toMap();
            QJsonArray with;
            QStringList names;
            for (const QVariant &sharer : one.value(QStringLiteral("sharers")).toList()) {
                const QVariantMap other = sharer.toMap();
                with.append(QJsonObject{
                    {QStringLiteral("hash"), other.value(QStringLiteral("hash")).toString()},
                    {QStringLiteral("name"), other.value(QStringLiteral("name")).toString()},
                    {QStringLiteral("tracker"),
                     other.value(QStringLiteral("tracker")).toString()}});
                names << other.value(QStringLiteral("name")).toString();
            }
            for (const QString &server :
                 servers.value(one.value(QStringLiteral("hash")).toString())) {
                names << core::OtherLibraries::torrentOn(server);
                with.append(QJsonObject{{QStringLiteral("name"), names.constLast()},
                                        {QStringLiteral("server"), server}});
            }
            const QString name = one.value(QStringLiteral("name")).toString();
            refused.append(
                QJsonObject{{QStringLiteral("hash"), one.value(QStringLiteral("hash")).toString()},
                            {QStringLiteral("name"), name},
                            {QStringLiteral("code"), QStringLiteral("shares-files")},
                            {QStringLiteral("with"), with}});
            lines << QStringLiteral("%1 shares its files with %2")
                         .arg(name, names.join(QStringLiteral(", ")));
        }
        // The failure as every word gives it, with each refused torrent and who shares it.
        QJsonObject answer =
            QJsonDocument::fromJson(
                AgentService::failure(
                    kCommand,
                    QStringLiteral("shares-files"),
                    core::AnnounceMask::maskText(
                        (servers.isEmpty()
                             ? QStringLiteral("Not deleted: %1.\nDeleting the files would take "
                                              "them from under the other torrent: delete both in "
                                              "one go, or neither.")
                         : here
                             ? QStringLiteral("Not deleted: %1.\nDeleting the files would take "
                                              "them from under the other torrents, and the one on "
                                              "another server can't go in the same delete.")
                             : QStringLiteral(
                                   "Not deleted: %1.\nDeleting the files would take "
                                   "them from under the torrent there, which can't go in "
                                   "the same delete."))
                            .arg(lines.join(QStringLiteral("; ")))))
                    .toUtf8())
                .object();
        answer.insert(QStringLiteral("refused"), refused);
        reply(QString::fromUtf8(QJsonDocument(answer).toJson(QJsonDocument::Compact)));
        return;
    }

    const qint64 bytes = shared.value(QStringLiteral("diskSize")).toLongLong();

    // C56 RF2 (#346): what else is in their folders, kept, before the ask (App::checkDelete).
    QPointer<AgentDo> self(this);
    m_app->checkDelete(
        hashes,
        this,
        [self, json, caller, reply, asked, dryRun, hashes, bytes](const core::DeleteKeeps &check) {
            if (!self.isNull())
                self->deleteChecked(json, caller, reply, asked, dryRun, hashes, bytes, check);
        });
}

void AgentDo::deleteChecked(const QString &json,
                            const Caller &caller,
                            const Reply &reply,
                            bool asked,
                            bool dryRun,
                            const QStringList &hashes,
                            qint64 bytes,
                            const core::DeleteKeeps &check)
{
    if (switched(caller, reply))
        return;
    if (!check.failure.isEmpty()) {
        // #346: the lists weren't read, so nothing is asked or deleted.
        reply(AgentService::failure(kCommand,
                                    QStringLiteral("failed"),
                                    QStringLiteral("Not deleted: %1.").arg(check.failure)));
        return;
    }
    const core::TorrentModel *model = m_app->engine()->torrents();
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0) {
            reply(AgentService::failure(kCommand,
                                        QStringLiteral("unknown-torrent"),
                                        QStringLiteral("%1 has no torrent %2 any more.")
                                            .arg(m_service->currentServer().name, hash)));
            return;
        }
    }
    // C56 RF3: what the delete frees is measured on the disk, from each torrent's file list;
    // where omaseed doesn't see a torrent's folder, the files' size stays the word.
    const core::FreeSpaceProbe &probe = m_app->freeSpaceProbe();
    const bool seen = std::all_of(hashes.cbegin(), hashes.cend(), [&](const QString &hash) {
        return !probe.localPathFor(model->torrent(hash).savePath).isEmpty();
    });
    if (!seen) {
        deleteMeasured(json, caller, reply, asked, dryRun, hashes, bytes, {}, check);
        return;
    }
    struct Gather
    {
        qsizetype left = 0;
        QHash<QString, QList<core::ContentFile>> files;
        bool failed = false;
    };
    auto gather = std::make_shared<Gather>();
    gather->left = hashes.size();
    QPointer<AgentDo> self(this);
    for (const QString &hash : hashes) {
        m_app->client()->files(hash)->then(
            this,
            [self, gather, hash, json, caller, reply, asked, dryRun, hashes, bytes, check](
                const core::Result<QList<core::ContentFile>> &result) {
                if (result.isError())
                    gather->failed = true;
                else
                    gather->files.insert(hash, result.value());
                if (--gather->left > 0 || self.isNull())
                    return;
                // A list the server didn't give: the files' size, as before.
                self->deleteMeasured(json,
                                     caller,
                                     reply,
                                     asked,
                                     dryRun,
                                     hashes,
                                     bytes,
                                     gather->failed ? QHash<QString, QList<core::ContentFile>>()
                                                    : gather->files,
                                     check);
            });
    }
}

void AgentDo::deleteMeasured(const QString &json,
                             const Caller &caller,
                             const Reply &reply,
                             bool asked,
                             bool dryRun,
                             const QStringList &hashes,
                             qint64 bytes,
                             const QHash<QString, QList<core::ContentFile>> &files,
                             const core::DeleteKeeps &check)
{
    if (switched(caller, reply))
        return;
    const Answers::Server current = m_service->currentServer();
    const core::TorrentModel *model = m_app->engine()->torrents();
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("unknown-torrent"),
                QStringLiteral("%1 has no torrent %2 any more.").arg(current.name, hash)));
            return;
        }
    }

    // Each file once, wherever this machine sees it: a file two torrents of this delete share
    // is freed once.
    const core::FreeSpaceProbe &probe = m_app->freeSpaceProbe();
    const bool measured = !files.isEmpty();
    QHash<QString, qint64> allocated;    // local path → its allocated bytes
    QHash<QString, QStringList> pathsOf; // hash → its files' local paths found
    for (const QString &hash : std::as_const(hashes)) {
        const core::Torrent &torrent = model->torrent(hash);
        QStringList folders{torrent.savePath};
        if (!torrent.downloadPath.isEmpty() && !torrent.isComplete())
            folders << torrent.downloadPath;
        for (const QString &folder : std::as_const(folders)) {
            const QString local = probe.localPathFor(folder);
            if (local.isEmpty())
                continue;
            for (const core::ContentFile &file : files.value(hash)) {
                // #401: an unfinished file is there by the name its engine gives it until it is
                // done, on every engine as `do remove` looks for it (C68 FP11).
                for (const char *suffix : {"", ".!qB", ".part"}) {
                    const QString path =
                        local + QLatin1Char('/') + file.path + QLatin1String(suffix);
                    if (!allocated.contains(path)) {
                        const std::optional<core::LocateCheck::Space> space =
                            core::LocateCheck::statSpaceLocal(path);
                        if (!space)
                            continue;
                        allocated.insert(path, space->allocated);
                    }
                    pathsOf[hash] << path;
                    break;
                }
            }
        }
    }
    const auto freedOf = [allocated, pathsOf](const QStringList &of) {
        QSet<QString> counted;
        qint64 freed = 0;
        for (const QString &hash : of)
            for (const QString &path : pathsOf.value(hash))
                if (!counted.contains(path)) {
                    counted.insert(path);
                    freed += allocated.value(path);
                }
        return freed;
    };
    const std::optional<qint64> freed =
        measured ? std::optional<qint64>(freedOf(hashes)) : std::nullopt;
    // Whether the disk holds less than the files' size says (a placeholder, files gone): a
    // file's last block rounding it up is not worth a second figure.
    const auto differs = [](qint64 size, std::optional<qint64> held) {
        return held && *held < size && core::Format::size(*held) != core::Format::size(size);
    };
    const QString goneText =
        !differs(bytes, freed)
            ? QStringLiteral("%1 of files deleted for good").arg(core::Format::size(bytes))
        : *freed == 0 ? QStringLiteral("no file on disk to delete (%1 by their size)")
                            .arg(core::Format::size(bytes))
                      : QStringLiteral("%1 of files deleted for good (%2 by their size)")
                            .arg(core::Format::size(*freed), core::Format::size(bytes));

    // C56 RF2 (#346): what else is in their folders is named and kept; a folder this machine
    // can't check is said, and the engine deletes it as before.
    QHash<QString, QList<core::FileOwnership::File>> keptOf;
    int unchecked = 0;
    for (const core::DeleteKeeps::Torrent &torrent : check.torrents) {
        keptOf.insert(torrent.hash, torrent.kept);
        if (torrent.unchecked())
            ++unchecked;
    }
    const auto keptJson = [](const QList<core::FileOwnership::File> &kept) {
        QJsonArray out;
        for (const core::FileOwnership::File &file : kept)
            out.append(QJsonObject{{QStringLiteral("path"), file.path},
                                   {QStringLiteral("size"), file.size}});
        return out;
    };
    QStringList foldersSaid;
    if (const QString kept = core::DeleteKeeps::keptText(check.kept()); !kept.isEmpty())
        foldersSaid << QStringLiteral("also in %1: %2: kept")
                           .arg(hashes.size() == 1 ? QStringLiteral("its folder")
                                                   : QStringLiteral("their folders"),
                                kept);
    QStringList leftWhy; // each reason once, with how many it leaves
    QHash<QString, int> leftCount;
    for (const core::DeleteKeeps::Torrent &torrent : check.torrents)
        if (torrent.left() && ++leftCount[torrent.leftReason()] == 1)
            leftWhy << torrent.leftReason();
    for (const QString &why : std::as_const(leftWhy))
        foldersSaid << QStringLiteral("%1 left alone: %2")
                           .arg(countOf(leftCount.value(why),
                                        QStringLiteral("torrent"),
                                        QStringLiteral("torrents")),
                                why);
    if (unchecked > 0)
        foldersSaid << (hashes.size() == 1
                            ? QStringLiteral("its folder isn't checked for other files: "
                                             "anything else in it goes too")
                            : QStringLiteral("%1 of their folders aren't checked for other "
                                             "files: anything else in them goes too")
                                  .arg(unchecked));
    // C85 RC1: a saved server nothing rules out; the ask says it in a line of its own.
    QStringList contents;
    for (const QString &hash : hashes)
        contents << model->torrent(hash).contentPath;
    const QString unsure = m_app->unsureText(contents);
    if (!unsure.isEmpty())
        foldersSaid << (unsure.endsWith(QLatin1Char('.')) ? unsure.chopped(1) : unsure);
    const QString foldersText =
        foldersSaid.isEmpty() ? QString()
                              : QStringLiteral(" · ") + foldersSaid.join(QStringLiteral(" · "));

    QJsonArray torrents;
    for (const QString &hash : hashes) {
        const core::Torrent &torrent = model->torrent(hash);
        torrents.append(QJsonObject{{QStringLiteral("hash"), hash},
                                    {QStringLiteral("name"), torrent.name},
                                    {QStringLiteral("folder"), torrent.savePath},
                                    {QStringLiteral("size"), torrent.size},
                                    {QStringLiteral("kept"), keptJson(keptOf.value(hash))}});
    }
    const QString subject =
        hashes.size() == 1
            ? model->torrent(hashes.constFirst()).name
            : countOf(hashes.size(), QStringLiteral("torrent"), QStringLiteral("torrents"));

    if (dryRun) {
        // GT5: every check made; nothing asked or deleted. A delete always asks (C53 DF2).
        auto fields = envelope(QStringLiteral("delete"));
        fields.append({QStringLiteral("dryRun"), true});
        fields.append({QStringLiteral("would"), QStringLiteral("ask")});
        fields.append({QStringLiteral("bytes"), bytes});
        if (freed)
            fields.append({QStringLiteral("freed"), *freed});
        if (unchecked > 0)
            fields.append({QStringLiteral("foldersUnchecked"), true});
        if (!unsure.isEmpty())
            fields.append({QStringLiteral("unsure"), unsure});
        fields.append({QStringLiteral("torrents"), torrents});
        fields.append({QStringLiteral("outcome"),
                       core::AnnounceMask::maskText(
                           QStringLiteral("delete would ask in omaseed's window · %1 · %2%3")
                               .arg(subject, goneText, foldersText))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    if (!asked) {
        // C53 DF2, DF4: always asks, and says what goes for good.
        constexpr qsizetype kShown = 4;
        QVariantMap request;
        request.insert(QStringLiteral("action"), QStringLiteral("delete"));
        request.insert(QStringLiteral("head"),
                       hashes.size() == 1
                           ? QStringLiteral("An agent asks to delete a torrent and its files")
                           : QStringLiteral("An agent asks to delete %1 torrents and their files")
                                 .arg(hashes.size()));
        QVariantList shown;
        for (const QString &hash : hashes) {
            if (shown.size() == kShown)
                break;
            const core::Torrent &torrent = model->torrent(hash);
            QStringList line;
            if (!torrent.savePath.isEmpty())
                line << QStringLiteral("in %1").arg(torrent.savePath);
            line << core::Format::size(torrent.size);
            // C56 RF2: "also in its folder: 1 file not in any torrent (x.srt, 112 KB): kept".
            if (const QString kept = core::DeleteKeeps::keptText(keptOf.value(hash));
                !kept.isEmpty())
                line << QStringLiteral("also in its folder: %1: kept").arg(kept);
            shown.append(QVariantMap{{QStringLiteral("name"), torrent.name},
                                     {QStringLiteral("line"), line.join(QStringLiteral(" · "))}});
        }
        request.insert(QStringLiteral("torrents"), shown);
        request.insert(QStringLiteral("more"),
                       hashes.size() > kShown
                           ? QStringLiteral("and %1 more").arg(hashes.size() - kShown)
                           : QString());
        request.insert(
            QStringLiteral("where"),
            unsure.isEmpty()
                ? QStringLiteral("%1 · no torrent outside this delete uses them").arg(goneText)
                : QStringLiteral("%1 · no other torrent on %2 uses them")
                      .arg(goneText, current.name));
        if (!unsure.isEmpty())
            request.insert(QStringLiteral("checks"), QStringList{unsure});
        QString note = QStringLiteral("omaseed takes the torrents off %1's list and deletes their "
                                      "files. Nothing is kept to add back.")
                           .arg(current.name);
        // C56 RF2: what the lines above may not show: a kept file of a torrent past the ones
        // shown, a folder this machine can't check.
        if (!check.kept().isEmpty())
            note += QStringLiteral(" Files in their folders that no torrent has stay.");
        if (unchecked > 0)
            note +=
                QLatin1Char(' ') + core::DeleteKeeps::uncheckedText(unchecked, int(hashes.size()));
        request.insert(QStringLiteral("note"), note);
        // #390: both again for a plan's window, which has rows of its own and one note.
        request.insert(QStringLiteral("unchecked"), unchecked);
        QVariantMap keptSaid;
        for (const QString &hash : hashes)
            if (const QString kept = core::DeleteKeeps::keptText(keptOf.value(hash));
                !kept.isEmpty())
                keptSaid.insert(hash, QStringLiteral("also in its folder: %1: kept").arg(kept));
        request.insert(QStringLiteral("kept"), keptSaid);
        addCaller(&request, caller);
        request.insert(QStringLiteral("allowText"), QStringLiteral("delete them for good"));
        askFirst(json, caller, reply, QStringLiteral("delete"), subject, request);
        return;
    }

    App::AgentAct act;
    act.word = QStringLiteral("delete");
    act.origin = originOf(caller, asked);
    act.plan = parseOptions(json).planId;
    QHash<QString, QString> names;
    // #319: the bytes the outcome says are those of what was deleted, so the rows are kept to
    // count again a part the server refused.
    QList<core::SharedDataRow> rows;
    for (const QString &hash : hashes) {
        const core::Torrent &torrent = model->torrent(hash);
        names.insert(hash, torrent.name);
        rows.append({hash, torrent.savePath, torrent.contentPath, torrent.size});
    }
    const QString serverName = current.name;
    const QStringList sent = hashes;
    // C56 RF2: what omaseed deleted itself, for the torrents whose folders held other files
    // (App::deleteWithFiles checks them again and says it before the answer).
    struct Own
    {
        bool ran = false;
        QStringList hashes;
        core::DeleteKeeps check;
        core::DeleteKeeps::Deleted deleted;
    };
    auto own = std::make_shared<Own>();
    QPointer<AgentDo> self(this);
    act.answered = [self,
                    reply,
                    sent,
                    names,
                    rows,
                    serverName,
                    bytes,
                    freed,
                    pathsOf,
                    allocated,
                    differs,
                    asked,
                    unchecked,
                    keptJson,
                    own](const core::ActionOutcome &outcome) {
        if (self.isNull())
            return;
        const QString refusedBy = outcome.cause.isEmpty()
                                      ? QStringLiteral("%1 refused it").arg(serverName)
                                      : outcome.cause;
        QJsonArray done;
        QJsonArray failed;
        QStringList deleted;
        // #346, #376: a torrent left alone (App::deleteWithFiles), and why.
        QHash<QString, QString> left;
        for (const core::DeleteKeeps::Torrent &torrent : own->check.torrents)
            if (torrent.left())
                left.insert(torrent.hash, torrent.leftReason());
        for (const QString &hash : sent) {
            if (left.contains(hash)) {
                failed.append(QJsonObject{{QStringLiteral("hash"), hash},
                                          {QStringLiteral("name"), names.value(hash)},
                                          {QStringLiteral("code"), QStringLiteral("failed")},
                                          {QStringLiteral("message"), left.value(hash)}});
                continue;
            }
            if (!outcome.failedHashes.contains(hash)) {
                deleted << hash;
                done.append(QJsonObject{{QStringLiteral("hash"), hash},
                                        {QStringLiteral("name"), names.value(hash)}});
                continue;
            }
            failed.append(QJsonObject{{QStringLiteral("hash"), hash},
                                      {QStringLiteral("name"), names.value(hash)},
                                      {QStringLiteral("code"), QStringLiteral("failed")},
                                      {QStringLiteral("message"), refusedBy}});
        }
        // #319: what was deleted, a part the server refused left out; C56 RF3: freed by the
        // bytes the disk held.
        const qint64 size =
            deleted.size() == sent.size() ? bytes : core::SharedData::find(deleted, rows).diskSize;
        // C56 RF3: freed by the bytes the disk held; RF2: what omaseed deleted itself
        // counted as it went, each file once.
        std::optional<qint64> held;
        if (freed) {
            QSet<QString> counted = own->deleted.paths;
            qint64 sum = own->deleted.freed;
            for (const QString &hash : std::as_const(deleted))
                if (!own->hashes.contains(hash))
                    for (const QString &path : pathsOf.value(hash))
                        if (!counted.contains(path)) {
                            counted.insert(path);
                            sum += allocated.value(path);
                        }
            held = sum;
        }
        for (const auto &[path, why] : std::as_const(own->deleted.failed))
            failed.append(
                QJsonObject{{QStringLiteral("path"), path},
                            {QStringLiteral("name"), path},
                            {QStringLiteral("code"), QStringLiteral("failed")},
                            {QStringLiteral("message"),
                             why.startsWith(QLatin1String("not deleted"))
                                 ? why
                                 : QStringLiteral("omaseed couldn't delete it: %1").arg(why)}});
        const QString heldText =
            !differs(size, held) ? core::Format::size(size)
            : *held == 0
                ? QStringLiteral("nothing freed (%1 by their size)").arg(core::Format::size(size))
                : QStringLiteral("%1 freed (%2 by their size)")
                      .arg(core::Format::size(*held), core::Format::size(size));
        QString said;
        if (done.isEmpty())
            said = QStringLiteral("Not deleted: %1").arg(refusedBy);
        else if (done.size() == 1)
            said = QStringLiteral("Deleted from %1 · %2 · with its files%3")
                       .arg(serverName,
                            done.first().toObject().value(QLatin1String("name")).toString(),
                            differs(size, held) ? QStringLiteral(", ") + heldText : QString());
        else
            said = QStringLiteral("Deleted %1 torrents from %2 · with their files, %3")
                       .arg(done.size())
                       .arg(serverName, heldText);
        auto fields = envelope(QStringLiteral("delete"));
        fields.append({QStringLiteral("asked"), asked});
        fields.append({QStringLiteral("answer"),
                       asked ? QStringLiteral("allowed") : QStringLiteral("not-asked")});
        fields.append({QStringLiteral("done"), done});
        fields.append({QStringLiteral("failed"), failed});
        if (held && !done.isEmpty()) {
            fields.append({QStringLiteral("bytes"), size});
            fields.append({QStringLiteral("freed"), *held});
        }
        if (own->ran) {
            QJsonArray kept;
            for (const core::DeleteKeeps::Torrent &torrent : own->check.torrents)
                if (!torrent.kept.isEmpty())
                    kept.append(QJsonObject{{QStringLiteral("hash"), torrent.hash},
                                            {QStringLiteral("name"), torrent.name},
                                            {QStringLiteral("kept"), keptJson(torrent.kept)}});
            fields.append({QStringLiteral("kept"), kept});
            if (const QString text = core::DeleteKeeps::keptText(own->check.kept());
                !text.isEmpty() && !done.isEmpty())
                said += QStringLiteral(" · kept %1").arg(text);
        }
        if (unchecked > 0)
            fields.append({QStringLiteral("foldersUnchecked"), true});
        fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
    };
    const auto ownDone = [own](const core::DeleteKeeps &again,
                               const core::DeleteKeeps::Deleted &deleted) {
        own->ran = true;
        own->hashes = again.keeping();
        own->check = again;
        own->deleted = deleted;
    };
    if (!m_app->deleteForAgent(hashes, act, ownDone))
        reply(AgentService::failure(
            kCommand,
            QStringLiteral("failed"),
            QStringLiteral("omaseed couldn't send delete to %1.").arg(serverName)));
}

// ---- stop, start and the queue's order (C54 QD1, QD2) -----------------------------------------

namespace {

bool isOrderWord(const QString &action)
{
    return action == QLatin1String("top") || action == QLatin1String("bottom") ||
           action == QLatin1String("up") || action == QLatin1String("down");
}

/// "left 2 checking and 1 moving alone", "1 already stopped", "3 not queued": what a stop,
/// start or order left alone, by why, as the outcome says it.
QString leftAlone(const QString &action, const QHash<QString, int> &why)
{
    QStringList parts;
    QStringList busy;
    if (const int n = why.value(QStringLiteral("checking")); n > 0)
        busy << QStringLiteral("%1 checking").arg(n);
    if (const int n = why.value(QStringLiteral("moving")); n > 0)
        busy << QStringLiteral("%1 moving").arg(n);
    if (!busy.isEmpty())
        parts << QStringLiteral("left %1 alone").arg(busy.join(QStringLiteral(" and ")));
    if (const int n = why.value(QStringLiteral("already")); n > 0)
        parts << (action == QLatin1String("stop") ? QStringLiteral("%1 already stopped").arg(n)
                                                  : QStringLiteral("%1 already running").arg(n));
    if (const int n = why.value(QStringLiteral("not-queued")); n > 0)
        parts << QStringLiteral("%1 not queued").arg(n);
    return parts.join(QStringLiteral(" · "));
}

/// "Stopped 3 on attic", "Moved 2 to the top of the queue on attic".
QString didText(const QString &action, const QString &count, const QString &server)
{
    if (action == QLatin1String("stop"))
        return QStringLiteral("Stopped %1 on %2").arg(count, server);
    if (action == QLatin1String("start"))
        return QStringLiteral("Started %1 on %2").arg(count, server);
    if (action == QLatin1String("top"))
        return QStringLiteral("Moved %1 to the top of the queue on %2").arg(count, server);
    if (action == QLatin1String("bottom"))
        return QStringLiteral("Moved %1 to the end of the queue on %2").arg(count, server);
    if (action == QLatin1String("up"))
        return QStringLiteral("Moved %1 up the queue on %2").arg(count, server);
    return QStringLiteral("Moved %1 down the queue on %2").arg(count, server);
}

/// The ask's head: "An agent asks to move 3 torrents to the top of the queue".
QString askHead(const QString &action, qsizetype n)
{
    const QString what =
        n == 1 ? QStringLiteral("a torrent") : QStringLiteral("%1 torrents").arg(n);
    if (action == QLatin1String("stop") || action == QLatin1String("start"))
        return QStringLiteral("An agent asks to %1 %2").arg(action, what);
    const QString where = action == QLatin1String("top")      ? QStringLiteral("to the top of")
                          : action == QLatin1String("bottom") ? QStringLiteral("to the end of")
                          : action == QLatin1String("up")     ? QStringLiteral("up")
                                                              : QStringLiteral("down");
    return QStringLiteral("An agent asks to move %1 %2 the queue").arg(what, where);
}

} // namespace

void AgentDo::proceedQueue(const QString &json,
                           const Caller &caller,
                           const Reply &reply,
                           bool asked,
                           bool dryRun,
                           bool asks,
                           const QString &action,
                           const QStringList &hashes)
{
    if (switched(caller, reply))
        return;
    const auto fail = [&reply](const QString &code, const QString &message) {
        reply(AgentService::failure(kCommand, code, message));
    };
    const Answers::Server current = m_service->currentServer();
    const bool order = isOrderWord(action);
    if (order && !m_app->features().queue) {
        fail(QStringLiteral("refused"),
             QStringLiteral("Not moved: %1 has no queue to order.").arg(current.name));
        return;
    }
    if (order && !m_app->engine()->globalState()->queueing()) {
        // C54 QD2: while queueing is off the queue has no order to change (the dry run too).
        // C56 RF8: the words name the way, as the Agents row's Queueing line stands.
        const bool mayAsk =
            m_app->agentGate().level(AgentGate::Kind::Queueing) != QLatin1String("off");
        fail(QStringLiteral("queueing-off"),
             mayAsk ? QStringLiteral("Not moved: queueing is off on %1, so its queue has no "
                                     "order: `omaseed do queueing on` asks for it.")
                          .arg(current.name)
                    : QStringLiteral("Not moved: queueing is off on %1, so its queue has no "
                                     "order. Queueing is not allowed for agents (Settings › "
                                     "General › Agents); the person can allow it, or turn "
                                     "queueing on in the window.")
                          .arg(current.name));
        return;
    }

    // QD1, QD2: what each leaves alone, and why; the rest acts, in the order given.
    const core::TorrentModel *model = m_app->engine()->torrents();
    const MoveController *move = m_app->move();
    const core::MoveJob *job = move != nullptr && move->active() ? move->job() : nullptr;
    QJsonArray skipped;
    QHash<QString, int> why;
    QStringList acting;
    QJsonArray torrents;
    QHash<QString, QString> names;
    for (const QString &hash : hashes) {
        const core::Torrent &torrent = model->torrent(hash);
        names.insert(hash, torrent.name);
        QString reason;
        const core::TorrentPhase phase = torrent.status.phase;
        const bool stopped = m_app->stoppedNow(hash);
        if (action == QLatin1String("stop")) {
            const core::MoveJob::Entry *entry = job != nullptr ? job->entry(hash) : nullptr;
            const bool jobMoving =
                entry != nullptr && (entry->step == core::MoveJob::Step::Waiting ||
                                     entry->step == core::MoveJob::Step::Queued ||
                                     entry->step == core::MoveJob::Step::Moving);
            if (phase == core::TorrentPhase::Checking || phase == core::TorrentPhase::Loading)
                reason = QStringLiteral("checking"); // a recheck is never cut short
            else if (jobMoving || phase == core::TorrentPhase::Moving)
                reason = QStringLiteral("moving");
            else if (stopped)
                reason = QStringLiteral("already");
        } else if (action == QLatin1String("start")) {
            if (!stopped)
                reason = QStringLiteral("already");
        } else if (torrent.priority <= 0) {
            reason = QStringLiteral("not-queued"); // finished, or started past the queue
        }
        if (!reason.isEmpty()) {
            skipped.append(QJsonObject{{QStringLiteral("hash"), hash},
                                       {QStringLiteral("name"), torrent.name},
                                       {QStringLiteral("why"), reason}});
            ++why[reason];
            continue;
        }
        acting << hash;
        torrents.append(
            QJsonObject{{QStringLiteral("hash"), hash}, {QStringLiteral("name"), torrent.name}});
    }
    const QString alone = leftAlone(action, why);
    const auto withAlone = [&alone](const QString &said) {
        return alone.isEmpty() ? said : said + QStringLiteral(" · ") + alone;
    };

    if (acting.isEmpty()) {
        // Nothing left to act on is no error: the answer says what was left alone and why.
        auto fields = envelope(action);
        if (dryRun) {
            fields.append({QStringLiteral("dryRun"), true});
            fields.append({QStringLiteral("would"), QStringLiteral("nothing")});
            fields.append({QStringLiteral("torrents"), QJsonArray()});
        } else {
            fields.append({QStringLiteral("asked"), asked});
            fields.append({QStringLiteral("answer"), QStringLiteral("nothing")});
            fields.append({QStringLiteral("done"), QJsonArray()});
            fields.append({QStringLiteral("failed"), QJsonArray()});
        }
        fields.append({QStringLiteral("skipped"), skipped});
        fields.append({QStringLiteral("outcome"),
                       core::AnnounceMask::maskText(withAlone(
                           QStringLiteral("Nothing to %1 on %2").arg(action, current.name)))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    const QString count =
        countOf(acting.size(), QStringLiteral("torrent"), QStringLiteral("torrents"));
    if (dryRun) {
        // GT5: every check made, nothing asked, nothing done; the torrents in the order they'd go.
        auto fields = envelope(action);
        fields.append({QStringLiteral("dryRun"), true});
        fields.append(
            {QStringLiteral("would"), asks ? QStringLiteral("ask") : QStringLiteral("run")});
        fields.append({QStringLiteral("torrents"), torrents});
        fields.append({QStringLiteral("skipped"), skipped});
        fields.append(
            {QStringLiteral("outcome"),
             core::AnnounceMask::maskText(withAlone(
                 QStringLiteral("%1 would %2 · %3")
                     .arg(action,
                          asks ? QStringLiteral("ask in omaseed's window") : QStringLiteral("run"),
                          count)))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }

    const DoOptions options = parseOptions(json);
    if (asks && !asked) {
        QVariantMap request = askRequest(action, acting, current.name, caller);
        request.insert(QStringLiteral("head"), askHead(action, acting.size()));
        if (!alone.isEmpty())
            request.insert(QStringLiteral("where"), alone);
        askFirst(json,
                 caller,
                 reply,
                 action,
                 acting.size() == 1 ? names.value(acting.constFirst()) : count,
                 request);
        return;
    }
    if (probeRuns(options.probe, reply))
        return;

    App::AgentAct act;
    act.word = action;
    act.origin = originOf(caller, asked);
    act.plan = options.planId;
    const QString serverName = current.name;
    const bool queued =
        action == QLatin1String("start") && m_app->engine()->globalState()->queueing();
    QPointer<AgentDo> self(this);
    act.answered = [self, reply, action, acting, names, skipped, alone, serverName, asked, queued](
                       const core::ActionOutcome &outcome) {
        if (self.isNull())
            return;
        const QString refusedBy = outcome.cause.isEmpty()
                                      ? QStringLiteral("%1 refused it").arg(serverName)
                                      : outcome.cause;
        QJsonArray done;
        QJsonArray failed;
        for (const QString &hash : acting) {
            if (!outcome.failedHashes.contains(hash)) {
                done.append(QJsonObject{{QStringLiteral("hash"), hash},
                                        {QStringLiteral("name"), names.value(hash)}});
                continue;
            }
            failed.append(QJsonObject{{QStringLiteral("hash"), hash},
                                      {QStringLiteral("name"), names.value(hash)},
                                      {QStringLiteral("code"), QStringLiteral("failed")},
                                      {QStringLiteral("message"), refusedBy}});
        }
        QString said;
        if (done.isEmpty()) {
            said = QStringLiteral("Not done: %1").arg(refusedBy);
        } else {
            said = didText(
                action,
                done.size() == 1
                    ? done.first().toObject().value(QLatin1String("name")).toString()
                    : countOf(done.size(), QStringLiteral("torrent"), QStringLiteral("torrents")),
                serverName);
            if (queued)
                said += QStringLiteral(" · the queue starts them in turn");
            if (!failed.isEmpty())
                said += QStringLiteral(" · %1 didn't: %2").arg(failed.size()).arg(refusedBy);
        }
        if (!alone.isEmpty())
            said += QStringLiteral(" · ") + alone;
        auto fields = envelope(action);
        fields.append({QStringLiteral("asked"), asked});
        fields.append({QStringLiteral("answer"),
                       asked ? QStringLiteral("allowed") : QStringLiteral("not-asked")});
        fields.append({QStringLiteral("done"), done});
        fields.append({QStringLiteral("failed"), failed});
        fields.append({QStringLiteral("skipped"), skipped});
        fields.append({QStringLiteral("outcome"), core::AnnounceMask::maskText(said)});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
    };
    bool sent = false;
    if (action == QLatin1String("stop"))
        sent = m_app->stopTorrents(acting, act);
    else if (action == QLatin1String("start"))
        sent = m_app->startTorrents(acting, act);
    else
        sent = m_app->queueMove(action, acting, act);
    if (!sent)
        fail(QStringLiteral("failed"),
             QStringLiteral("omaseed couldn't send %1 to %2.").arg(action, serverName));
}

// ---- queueing (C54 QD3) ----------------------------------------------------------------------

namespace {

/// do queueing's names and qBittorrent's app/preferences keys, in the order the ask lists them.
struct QueueingKey
{
    const char *name;
    const char *key;
    const char *title;
};
constexpr QueueingKey kQueueingKeys[] = {
    {"on", "queueing_enabled", "Queueing"},
    {"downloads", "max_active_downloads", "Downloads at a time"},
    {"uploads", "max_active_uploads", "Uploads at a time"},
    {"torrents", "max_active_torrents", "Torrents at a time"},
    {"ignoreSlow", "dont_count_slow_torrents", "Slow torrents"},
};

bool isQueueingFlag(const QString &name)
{
    return name == QLatin1String("on") || name == QLatin1String("ignoreSlow");
}

/// One value as the ask says it: on/off, a limit or "no limit", counted or not.
QString queueingValueText(const QString &name, const QJsonValue &value)
{
    if (value.isNull() || value.isUndefined())
        return QStringLiteral("unknown");
    if (name == QLatin1String("on"))
        return value.toBool() ? QStringLiteral("on") : QStringLiteral("off");
    if (name == QLatin1String("ignoreSlow"))
        return value.toBool() ? QStringLiteral("not counted") : QStringLiteral("counted");
    return value.toInt() < 0 ? QStringLiteral("no limit") : QString::number(value.toInt());
}

/// The preferences as do queueing names them: {on, downloads, uploads, torrents, ignoreSlow},
/// null for a key this qBittorrent didn't send.
QJsonObject queueingNow(const QVariantMap &values)
{
    QJsonObject now;
    for (const QueueingKey &entry : kQueueingKeys) {
        const QString key = QLatin1String(entry.key);
        const QString name = QLatin1String(entry.name);
        if (!values.contains(key))
            now.insert(name, QJsonValue::Null);
        else if (isQueueingFlag(name))
            now.insert(name, values.value(key).toBool());
        else
            now.insert(name, values.value(key).toInt());
    }
    return now;
}

/// "Queueing on, 15 downloads at a time, on home": the values given, after.
QString queueingSaid(const QJsonObject &wanted, const QString &serverName, bool already)
{
    QStringList parts{QStringLiteral("Queueing %1%2")
                          .arg(already ? QStringLiteral("already ") : QString(),
                               wanted.value(QLatin1String("on")).toBool() ? QStringLiteral("on")
                                                                          : QStringLiteral("off"))};
    for (const char *name : {"downloads", "uploads", "torrents"}) {
        const QJsonValue value = wanted.value(QLatin1String(name));
        if (!value.isDouble())
            continue;
        const int n = value.toInt();
        const QString plural = QLatin1String(name);
        if (n < 0)
            parts << QStringLiteral("no limit on %1").arg(plural);
        else
            parts << QStringLiteral("%1 %2 at a time")
                         .arg(n)
                         .arg(n == 1 ? plural.chopped(1) : plural);
    }
    if (wanted.value(QLatin1String("ignoreSlow")).isBool())
        parts << (wanted.value(QLatin1String("ignoreSlow")).toBool()
                      ? QStringLiteral("slow torrents not counted")
                      : QStringLiteral("slow torrents counted"));
    return QStringLiteral("%1, on %2").arg(parts.join(QStringLiteral(", ")), serverName);
}

} // namespace

void AgentDo::proceedQueueing(const QString &json,
                              const Caller &caller,
                              const Reply &reply,
                              bool asked,
                              bool dryRun,
                              const QJsonObject &wanted)
{
    // The values as qBittorrent has them now, read again: a change made in its Web UI since
    // omaseed last read them counts (the ask's "now" is the server's).
    core::ServerPreferences *prefs = m_app->serverPrefs();
    if (m_app->qbtEngine() == nullptr || prefs->isSession()) {
        reply(AgentService::failure(kCommand,
                                    QStringLiteral("not-offered"),
                                    queueingNotOffered(m_service->currentServer())));
        return;
    }
    prefs->reload();
    if (!prefs->isLoading()) {
        queueingRead(json, caller, reply, asked, dryRun, wanted, prefs->loadError());
        return;
    }
    struct Wait
    {
        QMetaObject::Connection changed;
        bool over = false;
    };
    auto wait = std::make_shared<Wait>();
    QPointer<AgentDo> self(this);
    QPointer<core::ServerPreferences> watched(prefs);
    const auto finish =
        [self, watched, wait, json, caller, reply, asked, dryRun, wanted](bool timedOut) {
            if (wait->over || (!timedOut && !watched.isNull() && watched->isLoading()))
                return;
            wait->over = true;
            QObject::disconnect(wait->changed);
            if (self.isNull())
                return;
            const QString error = watched.isNull() ? QStringLiteral("omaseed lost the server")
                                  : timedOut       ? QStringLiteral("no answer in 20 s")
                                                   : watched->loadError();
            self->queueingRead(json, caller, reply, asked, dryRun, wanted, error);
        };
    wait->changed =
        connect(prefs, &core::ServerPreferences::stateChanged, this, [finish]() { finish(false); });
    QTimer::singleShot(kPlanWaitMs, this, [finish]() { finish(true); });
}

void AgentDo::queueingRead(const QString &json,
                           const Caller &caller,
                           const Reply &reply,
                           bool asked,
                           bool dryRun,
                           const QJsonObject &wanted,
                           const QString &error)
{
    if (switched(caller, reply))
        return;
    const Answers::Server current = m_service->currentServer();
    const core::ServerPreferences *prefs = m_app->serverPrefs();
    if (!error.isEmpty() || !prefs->isLoaded() || !prefs->has(QStringLiteral("queueing_enabled"))) {
        reply(AgentService::failure(
            kCommand,
            QStringLiteral("failed"),
            core::AnnounceMask::maskText(
                QStringLiteral("omaseed couldn't read %1's queueing settings%2: nothing changed.")
                    .arg(current.name,
                         error.isEmpty() ? QString() : QStringLiteral(": ") + error))));
        return;
    }
    const QJsonObject now = queueingNow(prefs->values());
    // What is written: the values given and queueing_enabled, and only those (QD3: a value not
    // given stays as it is). What changes: the ones whose value is not the server's.
    QVariantMap changes;
    QJsonObject after = now;
    QVariantList rows;
    QJsonArray changed;
    for (const QueueingKey &entry : kQueueingKeys) {
        const QString name = QLatin1String(entry.name);
        if (!wanted.contains(name))
            continue;
        const QJsonValue value = wanted.value(name);
        after.insert(name, value);
        changes.insert(QLatin1String(entry.key), value.toVariant());
        if (now.value(name) == value)
            continue;
        changed.append(QJsonObject{{QStringLiteral("name"), name},
                                   {QStringLiteral("now"), now.value(name)},
                                   {QStringLiteral("after"), value}});
        rows.append(
            QVariantMap{{QStringLiteral("name"), QLatin1String(entry.title)},
                        {QStringLiteral("line"),
                         QStringLiteral("%1 → %2").arg(queueingValueText(name, now.value(name)),
                                                       queueingValueText(name, value))}});
    }
    const bool already = changed.isEmpty();
    const QString said = queueingSaid(wanted, current.name, already);
    const auto answer = [&](bool dry, const QString &would) {
        auto fields = envelope(QStringLiteral("queueing"));
        if (dry) {
            fields.append({QStringLiteral("dryRun"), true});
            fields.append({QStringLiteral("would"), would});
        } else {
            fields.append({QStringLiteral("asked"), asked});
            fields.append({QStringLiteral("answer"),
                           asked ? QStringLiteral("allowed") : QStringLiteral("not-asked")});
            fields.append({QStringLiteral("already"), already});
            fields.append({QStringLiteral("done"), QJsonArray()});
            fields.append({QStringLiteral("failed"), QJsonArray()});
        }
        fields.append({QStringLiteral("now"), now});
        fields.append({QStringLiteral("after"), after});
        fields.append({QStringLiteral("changes"), changed});
        return fields;
    };

    if (already) {
        // Nothing to change: done, nothing asked or written (C54 QD3).
        auto fields = answer(dryRun, QStringLiteral("already"));
        fields.append({QStringLiteral("outcome"), said});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }
    if (dryRun) {
        QStringList lines;
        for (const QVariant &row : std::as_const(rows))
            lines << QStringLiteral("%1 %2").arg(
                row.toMap().value(QStringLiteral("name")).toString(),
                row.toMap().value(QStringLiteral("line")).toString());
        auto fields = answer(true, QStringLiteral("ask"));
        fields.append({QStringLiteral("outcome"),
                       QStringLiteral("queueing would ask in omaseed's window · on %1: %2")
                           .arg(current.name, lines.join(QStringLiteral(", ")))});
        reply(QString::fromUtf8(AgentWords::orderedJson(fields)));
        return;
    }
    if (!asked) {
        // QD3: always asks, each value that changes now → after.
        QVariantMap request;
        request.insert(QStringLiteral("action"), QStringLiteral("queueing"));
        request.insert(QStringLiteral("head"),
                       QStringLiteral("An agent asks to change queueing on %1").arg(current.name));
        request.insert(QStringLiteral("torrents"), rows);
        QStringList lines;
        for (const QVariant &row : std::as_const(rows))
            lines << QStringLiteral("%1 %2").arg(
                row.toMap().value(QStringLiteral("name")).toString(),
                row.toMap().value(QStringLiteral("line")).toString());
        // A plan's box for this line says them in one line (AgentDoPlan.cpp).
        request.insert(QStringLiteral("changes"), lines.join(QStringLiteral(" · ")));
        request.insert(QStringLiteral("note"),
                       QStringLiteral("qBittorrent runs that many at once and queues the rest, "
                                      "starting them in the queue's order. Nothing else in its "
                                      "settings changes."));
        addCaller(&request, caller);
        request.insert(QStringLiteral("allowText"), QStringLiteral("change it"));
        askFirst(json, caller, reply, QStringLiteral("queueing"), current.name, request);
        return;
    }

    App::AgentAct act;
    act.word = QStringLiteral("queueing");
    act.origin = originOf(caller, asked);
    act.plan = parseOptions(json).planId;
    QPointer<AgentDo> self(this);
    const auto fields = answer(false, QString());
    act.answered = [self, reply, fields, said, current](const core::ActionOutcome &outcome) {
        if (self.isNull())
            return;
        if (!outcome.cause.isEmpty()) {
            reply(AgentService::failure(
                kCommand,
                QStringLiteral("failed"),
                core::AnnounceMask::maskText(QStringLiteral("%1 didn't change queueing: %2")
                                                 .arg(current.name, outcome.cause))));
            return;
        }
        auto out = fields;
        out.append({QStringLiteral("outcome"), said});
        reply(QString::fromUtf8(AgentWords::orderedJson(out)));
    };
    if (!m_app->queueingForAgent(changes, said, act))
        reply(AgentService::failure(
            kCommand,
            QStringLiteral("failed"),
            QStringLiteral("omaseed couldn't send queueing to %1.").arg(current.name)));
}

} // namespace omaseed::app
