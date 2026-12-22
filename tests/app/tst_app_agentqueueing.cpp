// C54 QD3, QD4 (DECISIONS): `omaseed do queueing on|off [limits]`, the app's side, against a
// stand-in qBittorrent: off by default; it always asks (a hand-edited allow reads as ask), each
// value now → after; allowed, app/setPreferences carries only the keys given and
// queueing_enabled, `none` as -1; nothing to change is done, already; a dry run sends nothing; a
// plan takes a queueing line; on Transmission it is not-offered; status --json carries the
// values.

#include "core/GlobalState.hpp"
#include "core/SyncEngine.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"

#include "FakeHttp.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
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

/// Just enough qBittorrent 5: an empty list, and preferences that app/setPreferences changes.
struct Qbt
{
    QJsonObject preferences{{QStringLiteral("save_path"), QStringLiteral("/data")},
                            {QStringLiteral("queueing_enabled"), false},
                            {QStringLiteral("max_active_downloads"), 3},
                            {QStringLiteral("max_active_uploads"), 3},
                            {QStringLiteral("max_active_torrents"), 5},
                            {QStringLiteral("dont_count_slow_torrents"), true}};
    QList<QJsonObject> written; ///< each app/setPreferences' json

    QByteArray answer(const Recorded &request)
    {
        const QByteArray target = request.target;
        if (target.startsWith("/api/v2/app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (target.startsWith("/api/v2/app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (target.startsWith("/api/v2/app/setPreferences")) {
            const QUrlQuery form(QString::fromUtf8(request.body));
            const QJsonObject json =
                QJsonDocument::fromJson(
                    form.queryItemValue(QStringLiteral("json"), QUrl::FullyDecoded).toUtf8())
                    .object();
            written << json;
            for (auto it = json.constBegin(); it != json.constEnd(); ++it)
                preferences.insert(it.key(), it.value());
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/app/preferences"))
            return httpResponse(200, "OK", QJsonDocument(preferences).toJson());
        if (target.startsWith("/api/v2/sync/maindata")) {
            const QJsonObject body{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), true},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("queueing"),
                              preferences.value(QLatin1String("queueing_enabled"))}}},
                {QStringLiteral("torrents"), QJsonObject()}};
            return httpResponse(200, "OK", QJsonDocument(body).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/categories"))
            return httpResponse(200, "OK", "{}");
        if (target.startsWith("/api/v2/log/") || target.startsWith("/api/v2/torrents/tags") ||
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

QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QString queueingJson(const QJsonObject &queueing, bool dryRun = false)
{
    QJsonObject object{{QStringLiteral("action"), QStringLiteral("queueing")},
                       {QStringLiteral("queueing"), queueing}};
    if (dryRun)
        object.insert(QStringLiteral("dryRun"), true);
    return compact(object);
}

} // namespace

class TestAppAgentQueueing : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void queueingOffIsNotAllowed();
    void alwaysAsksThenWritesOnlyTheKeysGiven();
    void nothingToChangeIsAlready();
    void dryRunSendsNothing();
    void planTakesAQueueingLine();
    void statusCarriesTheValues();
    void transmissionIsNotOffered();
    void anAskEndsWithItsServer();

private:
    void start(bool waitForPrefs = true);
    int sent(const QByteArray &path) const;

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentQueueing::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
}

void TestAppAgentQueueing::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    QVERIFY(m_home->isValid());
    for (const char *name :
         {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
        qputenv(name, (m_home->path() + QLatin1Char('/') + QLatin1String(name)).toUtf8());
    for (const char *name :
         {"OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD", "OMASEED_SERVER_ENGINE"})
        qunsetenv(name);
    m_qbt = Qbt();
    m_server = std::make_unique<FakeServer>();
    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
}

void TestAppAgentQueueing::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    qunsetenv("OMASEED_SERVER_ENGINE");
    m_home.reset();
}

void TestAppAgentQueueing::start(bool waitForPrefs)
{
    using namespace std::chrono_literals;
    qputenv("OMASEED_SERVER_URL", m_server->url().toString().toUtf8());
    m_app = std::make_unique<App>();
    m_service = std::make_unique<AgentService>(m_app.get());
    m_app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    m_proc = std::make_unique<QTemporaryDir>();
    m_service->agentDo()->setProcRoot(m_proc->path());
    m_app->start();
    if (!waitForPrefs)
        return;
    QTRY_VERIFY_WITH_TIMEOUT(
        m_app->engine()->globalState()->connected() && m_app->serverPrefs()->isLoaded(), 5000);
}

int TestAppAgentQueueing::sent(const QByteArray &prefix) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(prefix))
            ++count;
    return count;
}

// QD3: the Queueing line is off by default.
void TestAppAgentQueueing::queueingOffIsNotAllowed()
{
    start();
    QCOMPARE(m_app->agentQueueing(), QStringLiteral("off"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: queueing")));
    const QJsonObject object = run(*m_service, queueingJson({{QStringLiteral("on"), true}}));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("Queueing is off")),
             qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/app/setPreferences"), 0);
}

// QD3: a hand-edited allow reads as ask; the ask says each value that changes, now → after;
// allowed, only queueing_enabled and the limits given go to the server, `none` as -1.
void TestAppAgentQueueing::alwaysAsksThenWritesOnlyTheKeysGiven()
{
    start();
    m_app->setAgentQueueing(QStringLiteral("allow"));
    QCOMPARE(m_app->agentQueueing(), QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service,
                               queueingJson({{QStringLiteral("on"), true},
                                             {QStringLiteral("downloads"), 15},
                                             {QStringLiteral("uploads"), 3},
                                             {QStringLiteral("torrents"), -1}}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantMap request = ask->request();
    const QString server = m_app->serverName();
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to change queueing on %1").arg(server));
    QStringList rows;
    for (const QVariant &row : request.value(QStringLiteral("torrents")).toList())
        rows << row.toMap().value(QStringLiteral("name")).toString() + QLatin1Char(' ') +
                    row.toMap().value(QStringLiteral("line")).toString();
    // Uploads stays 3: given, but not a change, so not asked about.
    QCOMPARE(rows,
             (QStringList{QStringLiteral("Queueing off → on"),
                          QStringLiteral("Downloads at a time 3 → 15"),
                          QStringLiteral("Torrents at a time 5 → no limit")}));
    QCOMPARE(sent("/api/v2/app/setPreferences"), 0);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: queueing on")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    const QString said = QStringLiteral("Queueing on, 15 downloads at a time, 3 uploads at a "
                                        "time, no limit on torrents, on %1")
                             .arg(server);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(), said);
    QCOMPARE(m_qbt.written.size(), 1);
    const QJsonObject written = m_qbt.written.constFirst();
    QStringList keys = written.keys();
    keys.sort();
    QCOMPARE(keys,
             (QStringList{QStringLiteral("max_active_downloads"),
                          QStringLiteral("max_active_torrents"),
                          QStringLiteral("max_active_uploads"),
                          QStringLiteral("queueing_enabled")}));
    QCOMPARE(written.value(QLatin1String("queueing_enabled")).toBool(), true);
    QCOMPARE(written.value(QLatin1String("max_active_downloads")).toInt(), 15);
    QCOMPARE(written.value(QLatin1String("max_active_torrents")).toInt(), -1);
    // C45 V18: the row's last line is the outcome.
    QVERIFY2(m_app->agentLast().value(QStringLiteral("text")).toString().contains(said),
             qPrintable(m_app->agentLast().value(QStringLiteral("text")).toString()));
}

// QD3: nothing to change is done, already: nothing asked, nothing written.
void TestAppAgentQueueing::nothingToChangeIsAlready()
{
    start();
    m_app->setAgentQueueing(QStringLiteral("ask"));
    const QJsonObject object =
        run(*m_service,
            queueingJson({{QStringLiteral("on"), false}, {QStringLiteral("downloads"), 3}}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("already")).toBool(), true);
    QVERIFY2(object.value(QLatin1String("outcome"))
                 .toString()
                 .startsWith(QStringLiteral("Queueing already off, 3 downloads at a time")),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/app/setPreferences"), 0);
}

// GT5: the dry run says it would ask, and now and after; nothing asked or written.
void TestAppAgentQueueing::dryRunSendsNothing()
{
    start();
    m_app->setAgentQueueing(QStringLiteral("ask"));
    const QJsonObject object =
        run(*m_service,
            queueingJson({{QStringLiteral("on"), true}, {QStringLiteral("downloads"), 15}}, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(
        object.value(QLatin1String("now")).toObject().value(QLatin1String("downloads")).toInt(), 3);
    QCOMPARE(
        object.value(QLatin1String("after")).toObject().value(QLatin1String("downloads")).toInt(),
        15);
    QCOMPARE(object.value(QLatin1String("changes")).toArray().size(), 2);
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/app/setPreferences"), 0);
}

// QD3: a plan's queueing line, one box in the plan's window; allowed, it is written.
void TestAppAgentQueueing::planTakesAQueueingLine()
{
    start();
    m_app->setAgentQueueing(QStringLiteral("ask"));
    const QString plan =
        QStringLiteral(R"({"v": 1, "lines": [{"action": "queueing", "queueing": {"on": true, )"
                       R"("downloads": 15}}]})");
    const QJsonObject dry = run(
        *m_service, compact({{QStringLiteral("plan"), plan}, {QStringLiteral("dryRun"), true}}));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QCOMPARE(dry.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Would ask once, for 1 queueing change."));
    QCOMPARE(sent("/api/v2/app/setPreferences"), 0);

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, compact({{QStringLiteral("plan"), plan}}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantList groups = ask->request().value(QStringLiteral("groups")).toList();
    QCOMPARE(groups.size(), 1);
    const QVariantMap group = groups.constFirst().toMap();
    QCOMPARE(group.value(QStringLiteral("head")).toString(),
             QStringLiteral("Queueing on %1").arg(m_app->serverName()));
    const QVariantList rows = group.value(QStringLiteral("rows")).toList();
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.constFirst().toMap().value(QStringLiteral("line")).toString(),
             QStringLiteral("Queueing off → on · Downloads at a time 3 → 15"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: plan")));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: queueing")));
    ask->allow({QStringLiteral("0")});
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(m_qbt.written.size(), 1);
    QCOMPARE(m_qbt.written.constFirst().value(QLatin1String("max_active_downloads")).toInt(), 15);
}

// QD4: status --json's queueing, from the preferences.
void TestAppAgentQueueing::statusCarriesTheValues()
{
    m_qbt.preferences.insert(QStringLiteral("queueing_enabled"), true);
    m_qbt.preferences.insert(QStringLiteral("max_active_downloads"), 15);
    m_qbt.preferences.insert(QStringLiteral("max_active_torrents"), -1);
    start();
    auto pending = std::make_shared<Pending>();
    m_service->status(QString(), [pending](const QString &reply) {
        pending->json = reply;
        ++pending->replies;
    });
    const QJsonObject object = finish(pending);
    const QJsonObject queueing = object.value(QLatin1String("queueing")).toObject();
    QCOMPARE(queueing.value(QLatin1String("on")).toBool(), true);
    QCOMPARE(queueing.value(QLatin1String("downloads")).toInt(), 15);
    QCOMPARE(queueing.value(QLatin1String("uploads")).toInt(), 3);
    QCOMPARE(queueing.value(QLatin1String("torrents")).toInt(), -1);
    QCOMPARE(queueing.value(QLatin1String("ignoreSlow")).toBool(), true);
}

// QD3: on Transmission, not-offered, and the words say what Transmission has instead.
void TestAppAgentQueueing::transmissionIsNotOffered()
{
    qputenv("OMASEED_SERVER_ENGINE", QByteArray("transmission"));
    start(false);
    m_app->setAgentQueueing(QStringLiteral("ask"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: queueing")));
    const QJsonObject object = run(*m_service, queueingJson({{QStringLiteral("on"), true}}));
    QCOMPARE(codeOf(object), QStringLiteral("not-offered"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("a download queue and a seed queue")),
             qPrintable(messageOf(object)));
    QVERIFY(!m_app->agentAsk()->isOpen());
}

// #385 (agents#0): asked about one server's settings, the other's are never written.
void TestAppAgentQueueing::anAskEndsWithItsServer()
{
    start();
    m_app->setAgentQueueing(QStringLiteral("ask"));
    Qbt others;
    FakeServer other;
    other.setHandler([&others](const Recorded &request, int) { return others.answer(request); });
    const QString id = m_app->addServer({{QStringLiteral("name"), QStringLiteral("other")},
                                         {QStringLiteral("url"), other.url().toString()},
                                         {QStringLiteral("authMode"), QStringLiteral("none")}});
    const auto pending = begin(*m_service, queueingJson({{QStringLiteral("on"), true}}));
    QTRY_VERIFY_WITH_TIMEOUT(m_app->agentAsk()->isOpen(), 5000);
    QVERIFY(m_app->setDefaultServer(id));
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected(), 5000);
    m_app->agentAsk()->allow(); // nothing once it is closed
    const QJsonObject object = finish(pending);
    QCOMPARE(others.written.size(), 0);
    QCOMPARE(m_qbt.written.size(), 0);
    QCOMPARE(codeOf(object), QStringLiteral("not-current"));
}

QTEST_MAIN(TestAppAgentQueueing)
#include "tst_app_agentqueueing.moc"
