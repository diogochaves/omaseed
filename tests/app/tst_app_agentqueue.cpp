// C54 QD1, QD2 (DECISIONS; #326, #329): `omaseed do stop|start|top|bottom|up|down`, the app's
// side, against a stand-in qBittorrent that keeps a queue: stop leaves a checking torrent alone
// (its check goes on) and one already stopped; start goes through the queue; top leaves the
// torrents at the head in the order given; the queue's words are refused while queueing is off;
// a plan's top line keeps its order; a dry run sends nothing; an ask says what it asks.

#include "core/GlobalState.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"

#include "FakeHttp.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <chrono>
#include <memory>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::AgentService;
using omaseed::app::App;

namespace {

QString hashOf(char c)
{
    return QString(40, QLatin1Char(c));
}

const QString kRunning = hashOf('a');  // downloading, queue 1
const QString kChecking = hashOf('b'); // checking, queue 2
const QString kStopped = hashOf('c');  // stopped, queue 3
const QString kFourth = hashOf('d');   // stopped, queue 4
const QString kSeeding = hashOf('e');  // finished: no place in the queue

struct Item
{
    QString name;
    QString state;
};

/// Just enough qBittorrent 5 for stop, start and the queue: maindata with each torrent's
/// state and place, and topPrio/bottomPrio/increasePrio/decreasePrio moving places as
/// qBittorrent does.
struct Qbt
{
    bool queueing = true;
    QHash<QString, Item> items;
    QStringList queue; ///< the queue, head first (kSeeding is never in it)
    QStringList stopSent;
    QStringList startSent;
    QList<QStringList> topSent; ///< each topPrio's hashes, in the order sent

    int priority(const QString &hash) const
    {
        if (!queueing)
            return -1;
        const qsizetype at = queue.indexOf(hash);
        return at < 0 ? 0 : int(at) + 1;
    }

    QJsonObject info(const QString &hash, const Item &item) const
    {
        return QJsonObject{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("infohash_v1"), hash},
            {QStringLiteral("name"), item.name},
            {QStringLiteral("state"), item.state},
            {QStringLiteral("progress"), 0.5},
            {QStringLiteral("size"), 1000},
            {QStringLiteral("total_size"), 1000},
            {QStringLiteral("priority"), priority(hash)},
            {QStringLiteral("save_path"), QStringLiteral("/data/lib")},
            {QStringLiteral("download_path"), QString()},
            {QStringLiteral("has_metadata"), true},
            {QStringLiteral("content_path"), QStringLiteral("/data/lib/") + item.name},
            {QStringLiteral("added_on"), 1700000000}};
    }

    static QStringList hashesIn(const Recorded &request)
    {
        const QUrlQuery form(QString::fromUtf8(request.body));
        return form.queryItemValue(QStringLiteral("hashes"))
            .split(QLatin1Char('|'), Qt::SkipEmptyParts);
    }

    QByteArray answer(const Recorded &request)
    {
        const QByteArray target = request.target;
        if (target.startsWith("/api/v2/app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (target.startsWith("/api/v2/app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (target.startsWith("/api/v2/app/preferences"))
            return httpResponse(200, "OK", "{}");
        if (target.startsWith("/api/v2/sync/maindata")) {
            QJsonObject torrents;
            for (auto it = items.cbegin(); it != items.cend(); ++it)
                torrents.insert(it.key(), info(it.key(), it.value()));
            const QJsonObject body{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), true},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("queueing"), queueing}}},
                {QStringLiteral("torrents"), torrents}};
            return httpResponse(200, "OK", QJsonDocument(body).toJson(QJsonDocument::Compact));
        }
        const QStringList hashes = hashesIn(request);
        if (target.startsWith("/api/v2/torrents/stop")) {
            stopSent << hashes;
            for (const QString &hash : hashes)
                items[hash].state = QStringLiteral("stoppedDL");
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/start")) {
            startSent << hashes;
            for (const QString &hash : hashes)
                items[hash].state = QStringLiteral("queuedDL");
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/topPrio") ||
            target.startsWith("/api/v2/torrents/bottomPrio")) {
            if (!queueing)
                return httpResponse(409, "Conflict", "Torrent queueing must be enabled");
            const bool top = target.startsWith("/api/v2/torrents/topPrio");
            if (top)
                topSent << hashes;
            for (const QString &hash : hashes) {
                if (!queue.removeOne(hash))
                    continue;
                if (top)
                    queue.prepend(hash);
                else
                    queue.append(hash);
            }
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/categories"))
            return httpResponse(200, "OK", "{}");
        if (target.startsWith("/api/v2/log/") || target.startsWith("/api/v2/torrents/tags") ||
            target.startsWith("/api/v2/torrents/trackers") ||
            target.startsWith("/api/v2/torrents/files") ||
            target.startsWith("/api/v2/torrents/info"))
            return httpResponse(200, "OK", "[]");
        return httpResponse(200, "OK", "Ok.");
    }
};

struct Pending
{
    QString json;
    int replies = 0;
};

std::shared_ptr<Pending> begin(AgentService &service, const QString &options)
{
    auto pending = std::make_shared<Pending>();
    service.doAction(options, 4242, [pending](const QString &reply) {
        pending->json = reply;
        ++pending->replies;
    });
    return pending;
}

QJsonObject finish(const std::shared_ptr<Pending> &pending)
{
    [&]() { QTRY_VERIFY_WITH_TIMEOUT(pending->replies > 0, 8000); }();
    QTest::qWait(20);
    [&]() { QCOMPARE(pending->replies, 1); }();
    return QJsonDocument::fromJson(pending->json.toUtf8()).object();
}

QJsonObject run(AgentService &service, const QString &options)
{
    return finish(begin(service, options));
}

QString codeOf(const QJsonObject &object)
{
    return object.value(QLatin1String("error")).toObject().value(QLatin1String("code")).toString();
}

QString messageOf(const QJsonObject &object)
{
    return object.value(QLatin1String("error"))
        .toObject()
        .value(QLatin1String("message"))
        .toString();
}

QString doJson(const QString &action, const QStringList &hashes, bool dryRun = false)
{
    QJsonArray torrents;
    for (const QString &hash : hashes)
        torrents.append(hash.left(8));
    QJsonObject object{{QStringLiteral("action"), action}, {QStringLiteral("torrents"), torrents}};
    if (dryRun)
        object.insert(QStringLiteral("dryRun"), true);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QStringList hashesOf(const QJsonArray &array)
{
    QStringList out;
    for (const QJsonValue &value : array)
        out << value.toObject().value(QLatin1String("hash")).toString();
    return out;
}

QString whyOf(const QJsonArray &skipped, const QString &hash)
{
    for (const QJsonValue &value : skipped)
        if (value.toObject().value(QLatin1String("hash")).toString() == hash)
            return value.toObject().value(QLatin1String("why")).toString();
    return QString();
}

} // namespace

class TestAppAgentQueue : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void stopLeavesACheckingTorrentAlone();
    void startGoesThroughTheQueue();
    void topKeepsTheOrderGiven();
    void bottomKeepsTheOrderGiven();
    void queueWordsRefusedWhileQueueingIsOff();
    void queueingOffNamesTheWay();
    void planTopLineKeepsItsOrder();
    void dryRunSendsNothing();
    void askSaysWhatItAsks();
    void aServerSwitchEndsTheOrder();

private:
    void start();
    int sent(const QByteArray &path) const;

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentQueue::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
}

void TestAppAgentQueue::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    QVERIFY(m_home->isValid());
    for (const char *name :
         {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
        qputenv(name, (m_home->path() + QLatin1Char('/') + QLatin1String(name)).toUtf8());
    for (const char *name : {"OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD"})
        qunsetenv(name);
    m_qbt = Qbt();
    m_qbt.items.insert(kRunning, {QStringLiteral("Running"), QStringLiteral("downloading")});
    m_qbt.items.insert(kChecking, {QStringLiteral("Checking"), QStringLiteral("checkingDL")});
    m_qbt.items.insert(kStopped, {QStringLiteral("Stopped"), QStringLiteral("stoppedDL")});
    m_qbt.items.insert(kFourth, {QStringLiteral("Fourth"), QStringLiteral("stoppedDL")});
    m_qbt.items.insert(kSeeding, {QStringLiteral("Seeding"), QStringLiteral("uploading")});
    m_qbt.queue = {kRunning, kChecking, kStopped, kFourth};
    m_server = std::make_unique<FakeServer>();
    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
}

void TestAppAgentQueue::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

void TestAppAgentQueue::start()
{
    using namespace std::chrono_literals;
    qputenv("OMASEED_SERVER_URL", m_server->url().toString().toUtf8());
    m_app = std::make_unique<App>();
    m_service = std::make_unique<AgentService>(m_app.get());
    m_app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    m_proc = std::make_unique<QTemporaryDir>();
    m_service->agentDo()->setProcRoot(m_proc->path());
    m_app->start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                 m_app->engine()->torrents()->count() == 5,
                             5000);
    QCOMPARE(m_app->engine()->globalState()->queueing(), m_qbt.queueing);
}

int TestAppAgentQueue::sent(const QByteArray &prefix) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(prefix))
            ++count;
    return count;
}

// QD1: the checking torrent and the stopped one are skipped with why; only the running one is
// stopped, so the check goes on.
void TestAppAgentQueue::stopLeavesACheckingTorrentAlone()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object =
        run(*m_service, doJson(QStringLiteral("stop"), {kRunning, kChecking, kStopped}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(hashesOf(object.value(QLatin1String("done")).toArray()), QStringList{kRunning});
    const QJsonArray skipped = object.value(QLatin1String("skipped")).toArray();
    QCOMPARE(skipped.size(), 2);
    QCOMPARE(whyOf(skipped, kChecking), QStringLiteral("checking"));
    QCOMPARE(whyOf(skipped, kStopped), QStringLiteral("already"));
    QCOMPARE(m_qbt.stopSent, QStringList{kRunning});
    QCOMPARE(m_qbt.items.value(kChecking).state, QStringLiteral("checkingDL"));
    const QString outcome = object.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.startsWith(QStringLiteral("Stopped Running on ")), qPrintable(outcome));
    QVERIFY2(outcome.contains(QStringLiteral("left 1 checking alone")), qPrintable(outcome));
    QVERIFY2(outcome.contains(QStringLiteral("1 already stopped")), qPrintable(outcome));
}

// QD1: start is the window's start, through the queue (never a force start); a running torrent
// is skipped, already.
void TestAppAgentQueue::startGoesThroughTheQueue()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object =
        run(*m_service, doJson(QStringLiteral("start"), {kStopped, kRunning, kFourth}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(hashesOf(object.value(QLatin1String("done")).toArray()),
             (QStringList{kStopped, kFourth}));
    QCOMPARE(whyOf(object.value(QLatin1String("skipped")).toArray(), kRunning),
             QStringLiteral("already"));
    QCOMPARE(m_qbt.startSent, (QStringList{kStopped, kFourth}));
    QCOMPARE(sent("/api/v2/torrents/setForceStart"), 0);
    const QString outcome = object.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.contains(QStringLiteral("the queue starts them in turn")),
             qPrintable(outcome));
}

// QD2: top leaves the torrents at the head in the order given, the first first, one request
// each; a finished torrent has no place, not-queued.
void TestAppAgentQueue::topKeepsTheOrderGiven()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object =
        run(*m_service, doJson(QStringLiteral("top"), {kFourth, kSeeding, kStopped}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(hashesOf(object.value(QLatin1String("done")).toArray()),
             (QStringList{kFourth, kStopped}));
    QCOMPARE(whyOf(object.value(QLatin1String("skipped")).toArray(), kSeeding),
             QStringLiteral("not-queued"));
    QCOMPARE(m_qbt.topSent, (QList<QStringList>{{kStopped}, {kFourth}}));
    QCOMPARE(m_qbt.queue, (QStringList{kFourth, kStopped, kRunning, kChecking}));
    QVERIFY2(object.value(QLatin1String("outcome"))
                 .toString()
                 .startsWith(QStringLiteral("Moved 2 torrents to the top of the queue on ")),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
}

// QD2: bottom puts them at the end in the order given.
void TestAppAgentQueue::bottomKeepsTheOrderGiven()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object =
        run(*m_service, doJson(QStringLiteral("bottom"), {kChecking, kRunning}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(m_qbt.queue, (QStringList{kStopped, kFourth, kChecking, kRunning}));
}

// QD2: while queueing is off the whole call is refused, queueing-off, and the dry run says so.
void TestAppAgentQueue::queueWordsRefusedWhileQueueingIsOff()
{
    m_qbt.queueing = false;
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    for (const bool dryRun : {false, true}) {
        const QJsonObject object =
            run(*m_service, doJson(QStringLiteral("top"), {kStopped}, dryRun));
        QCOMPARE(codeOf(object), QStringLiteral("queueing-off"));
        QVERIFY2(messageOf(object).contains(QStringLiteral("queueing is off")),
                 qPrintable(messageOf(object)));
    }
    QCOMPARE(sent("/api/v2/torrents/topPrio"), 0);
    // Stop and start need no queue.
    const QJsonObject stop = run(*m_service, doJson(QStringLiteral("stop"), {kRunning}));
    QVERIFY2(codeOf(stop).isEmpty(), qPrintable(messageOf(stop)));
}

// C56 RF8: the refusal names the way, as the Agents row's Queueing line stands: allowed (ask),
// `omaseed do queueing on`; off, that the person can allow it. Every order word, a plan's line
// and the dry run alike.
void TestAppAgentQueue::queueingOffNamesTheWay()
{
    m_qbt.queueing = false;
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString planJson = QString::fromUtf8(
        QJsonDocument(QJsonObject{{QStringLiteral("plan"),
                                   QStringLiteral(R"({"v":1,"lines":[{"action":"top",)"
                                                  R"("torrents":["%1"]}]})")
                                       .arg(kStopped.left(8))}})
            .toJson(QJsonDocument::Compact));
    const auto check = [&](const QString &level, const QString &words, const QString &not_) {
        m_app->setAgentQueueing(level);
        for (const QString &action : {QStringLiteral("top"),
                                      QStringLiteral("bottom"),
                                      QStringLiteral("up"),
                                      QStringLiteral("down")}) {
            for (const bool dryRun : {false, true}) {
                const QJsonObject object = run(*m_service, doJson(action, {kStopped}, dryRun));
                QCOMPARE(codeOf(object), QStringLiteral("queueing-off"));
                QVERIFY2(messageOf(object).contains(words), qPrintable(messageOf(object)));
                QVERIFY2(!messageOf(object).contains(not_), qPrintable(messageOf(object)));
            }
        }
        const QJsonObject plan = run(*m_service, planJson);
        QCOMPARE(codeOf(plan), QStringLiteral("queueing-off"));
        QVERIFY2(messageOf(plan).contains(words), qPrintable(messageOf(plan)));
    };
    check(QStringLiteral("off"),
          QStringLiteral("Queueing is not allowed for agents (Settings › General › Agents); "
                         "the person can allow it, or turn queueing on in the window."),
          QStringLiteral("do queueing on"));
    check(QStringLiteral("ask"),
          QStringLiteral("queueing is off on "),
          QStringLiteral("not allowed"));
    QVERIFY(messageOf(run(*m_service, doJson(QStringLiteral("top"), {kStopped})))
                .contains(QStringLiteral(": `omaseed do queueing on` asks for it.")));
    QCOMPARE(sent("/api/v2/torrents/topPrio"), 0);
    QVERIFY(!m_app->agentAsk()->isOpen());
}

// QD2: a plan's top line keeps its own order, and its start line runs after it.
void TestAppAgentQueue::planTopLineKeepsItsOrder()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString plan =
        QStringLiteral(R"({"v":1,"lines":[{"action":"top","torrents":["%1","%2"]},)"
                       R"({"action":"start","torrents":["%1","%2"]}]})")
            .arg(kFourth.left(8), kStopped.left(8));
    const QJsonObject object =
        run(*m_service,
            QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("plan"), plan}})
                                  .toJson(QJsonDocument::Compact)));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(m_qbt.queue, (QStringList{kFourth, kStopped, kRunning, kChecking}));
    QCOMPARE(m_qbt.startSent, (QStringList{kFourth, kStopped}));
}

// GT5: every check, nothing asked or sent; the torrents that would go, and those left alone.
void TestAppAgentQueue::dryRunSendsNothing()
{
    start();
    m_app->setAgentFixes(QStringLiteral("ask"));
    QJsonObject object =
        run(*m_service, doJson(QStringLiteral("stop"), {kRunning, kChecking}, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(hashesOf(object.value(QLatin1String("torrents")).toArray()), QStringList{kRunning});
    QCOMPARE(whyOf(object.value(QLatin1String("skipped")).toArray(), kChecking),
             QStringLiteral("checking"));
    object = run(*m_service, doJson(QStringLiteral("top"), {kFourth, kStopped}, true));
    QCOMPARE(hashesOf(object.value(QLatin1String("torrents")).toArray()),
             (QStringList{kFourth, kStopped}));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/stop"), 0);
    QCOMPARE(sent("/api/v2/torrents/topPrio"), 0);
}

// Fixes on ask: the window says where they go; allowed, they go.
void TestAppAgentQueue::askSaysWhatItAsks()
{
    start();
    m_app->setAgentFixes(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, doJson(QStringLiteral("top"), {kFourth, kStopped}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(ask->request().value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to move 2 torrents to the top of the queue"));
    QCOMPARE(sent("/api/v2/torrents/topPrio"), 0);
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QCOMPARE(m_qbt.queue, (QStringList{kFourth, kStopped, kRunning, kChecking}));
}

// #385: top sends one torrent at a time, each after the last one's answer; a switch halfway sends
// none of the rest to the other server.
void TestAppAgentQueue::aServerSwitchEndsTheOrder()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    Qbt others = m_qbt;
    FakeServer other;
    other.setHandler([&others](const Recorded &request, int) { return others.answer(request); });
    const QString id = m_app->addServer({{QStringLiteral("name"), QStringLiteral("other")},
                                         {QStringLiteral("url"), other.url().toString()},
                                         {QStringLiteral("authMode"), QStringLiteral("none")}});
    m_server->setHandler([this](const Recorded &request, int) {
        m_server->hold = m_server->hold || request.target.startsWith("/api/v2/torrents/topPrio");
        return m_qbt.answer(request);
    });
    const auto pending =
        begin(*m_service, doJson(QStringLiteral("top"), {kFourth, kStopped, kChecking, kRunning}));
    QTRY_VERIFY_WITH_TIMEOUT(sent("/api/v2/torrents/topPrio") > 0, 5000);
    QVERIFY(m_app->setDefaultServer(id));
    const QJsonObject object = finish(pending);
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected(), 5000);
    QTest::qWait(200);
    QCOMPARE(others.topSent, QList<QStringList>());
    QCOMPARE(object.value(QLatin1String("done")).toArray().size(), 0);
}

QTEST_MAIN(TestAppAgentQueue)
#include "tst_app_agentqueue.moc"
