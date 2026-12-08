// DECISIONS C45 V3 (#163): io.github.diogochaves.omaseed.Agent on a private bus
// (`dbus-daemon --session`, never the desktop's): beside org.freedesktop.Application and the
// widget's Status on the app's object path, Status's introspection unchanged by it, its read
// answering later (a delayed reply), and nothing exported without a connection.

#include "integration/AgentBus.hpp"
#include "integration/AgentClient.hpp"
#include "integration/AppIdentity.hpp"
#include "integration/SingleInstance.hpp"
#include "integration/StatusBus.hpp"
#include <ctime>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QProcess>
#include <QTest>
#include <QTimer>

namespace Identity = omaseed::integration::AppIdentity;
namespace AgentBus = omaseed::integration::AgentBus;
namespace StatusBus = omaseed::integration::StatusBus;
using omaseed::integration::AgentHandler;
using omaseed::integration::SingleInstance;
using omaseed::integration::StatusHandler;

namespace {

/// Answers Status a moment later with the options it was given, the others at once.
class FakeAgent : public AgentHandler
{
public:
    QStringList calls;

    void status(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("status ") + options;
        QTimer::singleShot(150, [reply, options]() {
            reply(QStringLiteral(R"({"v":1,"command":"status","options":%1})").arg(options));
        });
    }

    void errors(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("errors ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"errors"})"));
    }

    void log(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("log ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"log"})"));
    }

    void moves(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("moves ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"moves"})"));
    }

    void space(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("space ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"space"})"));
    }

    void files(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("files ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"files"})"));
    }

    void useSkin(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("useSkin ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"skin use"})"));
    }

    void useLayout(const QString &options, Reply reply) override
    {
        calls << QStringLiteral("useLayout ") + options;
        reply(QStringLiteral(R"({"v":1,"command":"layout use"})"));
    }

    uint doPid = 0;
    void doAction(const QString &options, uint callerPid, Reply reply) override
    {
        calls << QStringLiteral("do ") + options;
        doPid = callerPid;
        // A do that asks says so first (the Asking signal), then waits on the person.
        if (options.contains(QStringLiteral("move")))
            sayAsking(callerPid, QStringLiteral("Asking in omaseed's window… moves always ask."));
        // Answers later, as a do waits for the server (C45 V15).
        QTimer::singleShot(150, [reply]() { reply(QStringLiteral(R"({"v":1,"command":"do"})")); });
    }
};

/// The widget's handler, only so Status is there to compare.
class QuietStatus : public StatusHandler
{
public:
    bool toggleAltSpeed() override { return false; }
    bool setAltSpeed(bool) override { return false; }
    bool pickAltSpeed(const QString &) override { return false; }
    bool pickAltSpeedFor(const QString &, int) override { return false; }
    void describeSources(const QStringList &, Reply reply) override { reply(QStringLiteral("[]")); }
    void addSources(const QStringList &, const QString &, bool, Reply reply) override
    {
        reply(QStringLiteral("{}"));
    }
    void openAddSheet(const QStringList &) override {}
    void showTorrent(const QString &) override {}
    void openFolder(const QString &) override {}
    bool switchServer(const QString &) override { return false; }
    bool invoke(const QString &) override { return false; }
};

/// One interface's block of an introspection.
QString block(const QString &xml, const QString &interface)
{
    const QString from =
        xml.mid(xml.indexOf(QStringLiteral("interface name=\"%1\"").arg(interface)));
    return from.left(from.indexOf(QStringLiteral("</interface>")));
}

} // namespace

class TestAgentBus : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void agentBesideStatusAndApplication();
    void statusUnchanged();
    void delayedReplyArrives();
    void askingReachesTheCaller();
    void notExportedWithoutConnection();

private:
    QString introspect();
    QDBusMessage call(const QString &method, const QVariantList &arguments);

    QProcess m_dbusDaemon;
    SingleInstance *m_primary = nullptr;
    FakeAgent m_agent;
    QuietStatus m_status;
    QDBusConnection m_caller{QStringLiteral("unset")};
};

void TestAgentBus::initTestCase()
{
    m_dbusDaemon.setProgram(QStringLiteral("dbus-daemon"));
    m_dbusDaemon.setArguments({QStringLiteral("--session"),
                               QStringLiteral("--print-address"),
                               QStringLiteral("--nofork")});
    m_dbusDaemon.start();
    QVERIFY2(m_dbusDaemon.waitForStarted(5000), "dbus-daemon did not start");
    QVERIFY2(m_dbusDaemon.waitForReadyRead(5000), "dbus-daemon printed no address");
    const QByteArray address = m_dbusDaemon.readLine().trimmed();
    QVERIFY(!address.isEmpty());
    // SingleInstance reads the session address from the environment: our private bus.
    qputenv("DBUS_SESSION_BUS_ADDRESS", address);
    m_caller = QDBusConnection::connectToBus(QString::fromUtf8(address), QStringLiteral("agent"));
    QVERIFY(m_caller.isConnected());
}

void TestAgentBus::cleanupTestCase()
{
    QDBusConnection::disconnectFromBus(QStringLiteral("agent"));
    if (m_dbusDaemon.state() != QProcess::NotRunning) {
        m_dbusDaemon.terminate();
        if (!m_dbusDaemon.waitForFinished(2000))
            m_dbusDaemon.kill();
    }
}

void TestAgentBus::init()
{
    m_agent = FakeAgent();
    m_primary = new SingleInstance(this);
    QVERIFY(m_primary->start({}));
    QVERIFY(m_primary->connection().isConnected());
    // As main.cpp does: the widget's interface, then the agents' (each test adds it).
    QVERIFY(StatusBus::exportOn(m_primary, m_primary->connection(), &m_status));
}

void TestAgentBus::cleanup()
{
    delete m_primary;
    m_primary = nullptr;
    QTest::qWait(50); // the name is released asynchronously
}

QString TestAgentBus::introspect()
{
    const QDBusMessage message =
        QDBusMessage::createMethodCall(Identity::dbusServiceName(),
                                       Identity::dbusObjectPath(),
                                       QStringLiteral("org.freedesktop.DBus.Introspectable"),
                                       QStringLiteral("Introspect"));
    QDBusPendingCall pending = m_caller.asyncCall(message, 5000);
    QElapsedTimer timer;
    timer.start();
    while (!pending.isFinished() && timer.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return pending.reply().arguments().value(0).toString();
}

QDBusMessage TestAgentBus::call(const QString &method, const QVariantList &arguments)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        Identity::dbusServiceName(), Identity::dbusObjectPath(), AgentBus::interfaceName(), method);
    message.setArguments(arguments);
    // A blocking call would never let this process answer itself: wait in the event loop.
    QDBusPendingCall pending = m_caller.asyncCall(message, 5000);
    QElapsedTimer timer;
    timer.start();
    while (!pending.isFinished() && timer.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return pending.reply();
}

void TestAgentBus::agentBesideStatusAndApplication()
{
    QVERIFY(AgentBus::exportOn(m_primary, m_primary->connection(), &m_agent));
    QCOMPARE(AgentBus::interfaceName(), QStringLiteral("io.github.diogochaves.omaseed.Agent"));
    const QString xml = introspect();
    QVERIFY(xml.contains(QStringLiteral("interface name=\"org.freedesktop.Application\"")));
    QVERIFY(
        xml.contains(QStringLiteral("interface name=\"io.github.diogochaves.omaseed.Status\"")));
    const QString agent = block(xml, AgentBus::interfaceName());
    QVERIFY2(!agent.isEmpty(), qPrintable(xml));
    // Status, Errors, Log, Moves, Space, Files, UseSkin, UseLayout and Do, each (s) → s (C45 V3,
    // V15, C37 U6, C52, C56 RF1, C49 LY10 a).
    QCOMPARE(agent.count(QStringLiteral("<method ")), 9);
    for (const char *method :
         {"Status", "Errors", "Log", "Moves", "Space", "Files", "UseSkin", "UseLayout", "Do"})
        QVERIFY(agent.contains(QStringLiteral("method name=\"%1\"").arg(QLatin1String(method))));
    QCOMPARE(agent.count(QStringLiteral("direction=\"in\"")), 9);
    QCOMPARE(agent.count(QStringLiteral("direction=\"out\"")), 9);
    QCOMPARE(agent.count(QStringLiteral("type=\"s\"")), 18);
    QVERIFY(!agent.contains(QStringLiteral("<property")));
    QVERIFY(!agent.contains(QStringLiteral("<signal")));
}

void TestAgentBus::statusUnchanged()
{
    // C45 V3: the widget's interface is the same with the agents' beside it.
    const QString before = block(introspect(), StatusBus::interfaceName());
    QVERIFY(!before.isEmpty());
    QVERIFY(AgentBus::exportOn(m_primary, m_primary->connection(), &m_agent));
    const QString after = introspect();
    QVERIFY(after.contains(QStringLiteral("interface name=\"%1\"").arg(AgentBus::interfaceName())));
    QCOMPARE(block(after, StatusBus::interfaceName()), before);
}

void TestAgentBus::delayedReplyArrives()
{
    QVERIFY(AgentBus::exportOn(m_primary, m_primary->connection(), &m_agent));
    QElapsedTimer timer;
    timer.start();
    const QDBusMessage reply = call(QStringLiteral("Status"), {QStringLiteral("{}")});
    QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
    QCOMPARE(reply.signature(), QStringLiteral("s"));
    QCOMPARE(reply.arguments().value(0).toString(),
             QStringLiteral(R"({"v":1,"command":"status","options":{}})"));
    QVERIFY(timer.elapsed() >= 140); // the handler's answer, not an empty one at once
    QCOMPARE(m_agent.calls, QStringList{QStringLiteral("status {}")});

    // Errors goes to its own handler method (C45 V9).
    const QDBusMessage errors = call(QStringLiteral("Errors"), {QString()});
    QCOMPARE(errors.arguments().value(0).toString(),
             QStringLiteral(R"({"v":1,"command":"errors"})"));
    QCOMPARE(m_agent.calls.last(), QStringLiteral("errors "));

    // And Log and Moves to theirs (C45 V10, V11).
    QCOMPARE(call(QStringLiteral("Log"), {QStringLiteral(R"({"lines":3})")})
                 .arguments()
                 .value(0)
                 .toString(),
             QStringLiteral(R"({"v":1,"command":"log"})"));
    QCOMPARE(m_agent.calls.last(), QStringLiteral(R"(log {"lines":3})"));
    QCOMPARE(call(QStringLiteral("Moves"), {QStringLiteral("{}")}).arguments().value(0).toString(),
             QStringLiteral(R"({"v":1,"command":"moves"})"));
    QCOMPARE(m_agent.calls.last(), QStringLiteral("moves {}"));
    // And Space to its own (C52).
    QCOMPARE(call(QStringLiteral("Space"), {QStringLiteral("{}")}).arguments().value(0).toString(),
             QStringLiteral(R"({"v":1,"command":"space"})"));
    QCOMPARE(m_agent.calls.last(), QStringLiteral("space {}"));
    // And UseLayout to its own (C49 LY10 a).
    QCOMPARE(call(QStringLiteral("UseLayout"), {QStringLiteral(R"({"name":"mine"})")})
                 .arguments()
                 .value(0)
                 .toString(),
             QStringLiteral(R"({"v":1,"command":"layout use"})"));
    QCOMPARE(m_agent.calls.last(), QStringLiteral(R"(useLayout {"name":"mine"})"));

    // Do answers later too, and knows the caller's pid (C45 V15, V17): here, this process.
    timer.restart();
    const QDBusMessage done =
        call(QStringLiteral("Do"), {QStringLiteral(R"({"action":"recheck"})")});
    QCOMPARE(done.type(), QDBusMessage::ReplyMessage);
    QCOMPARE(done.arguments().value(0).toString(), QStringLiteral(R"({"v":1,"command":"do"})"));
    QVERIFY(timer.elapsed() >= 140);
    QCOMPARE(m_agent.calls.last(), QStringLiteral(R"(do {"action":"recheck"})"));
    QCOMPARE(m_agent.doPid, uint(QCoreApplication::applicationPid()));
}

void TestAgentBus::askingReachesTheCaller()
{
    // docs/62 §5: the CLI hears Asking before the answer, only for its own pid; others hear
    // nothing, and a do that doesn't ask says nothing.
    QVERIFY(AgentBus::exportOn(m_primary, m_primary->connection(), &m_agent));
    QStringList heard;
    const auto asking = [&heard](const QString &words) { heard << words; };
    omaseed::integration::AgentClient::Reply reply = omaseed::integration::AgentClient::call(
        QStringLiteral("Do"),
        QJsonObject{{QStringLiteral("action"), QStringLiteral("move")}},
        5000,
        asking);
    QVERIFY2(reply.code.isEmpty(), qPrintable(reply.message));
    QCOMPARE(QString::fromUtf8(reply.answer), QStringLiteral(R"({"v":1,"command":"do"})"));
    QCOMPARE(heard, QStringList{QStringLiteral("Asking in omaseed's window… moves always ask.")});

    // While it waits it sleeps: a do that asks waits up to two minutes, and the wait spun a
    // core (the agent walk, #293). The handler answers after 150 ms.
    std::clock_t cpu = std::clock();
    reply = omaseed::integration::AgentClient::call(
        QStringLiteral("Do"),
        QJsonObject{{QStringLiteral("action"), QStringLiteral("move")}},
        5000);
    const double spent = double(std::clock() - cpu) * 1000.0 / CLOCKS_PER_SEC;
    QVERIFY(reply.code.isEmpty());
    QVERIFY2(spent < 75, qPrintable(QStringLiteral("%1 ms of CPU for a 150 ms wait").arg(spent)));

    heard.clear();
    reply = omaseed::integration::AgentClient::call(
        QStringLiteral("Do"),
        QJsonObject{{QStringLiteral("action"), QStringLiteral("recheck")}},
        5000,
        asking);
    QVERIFY(reply.code.isEmpty());
    QVERIFY(heard.isEmpty());

    // Another process's ask: not this one's to say.
    m_agent.sayAsking(1, QStringLiteral("not mine"));
    reply = omaseed::integration::AgentClient::call(
        QStringLiteral("Do"),
        QJsonObject{{QStringLiteral("action"), QStringLiteral("recheck")}},
        5000,
        asking);
    QVERIFY(heard.isEmpty());
}

void TestAgentBus::notExportedWithoutConnection()
{
    QObject object;
    const QDBusConnection none(QStringLiteral("never-connected"));
    QVERIFY(!none.isConnected());
    QVERIFY(!AgentBus::exportOn(&object, none, &m_agent));
    QVERIFY(!AgentBus::exportOn(&object, m_primary->connection(), nullptr));
    QVERIFY(!AgentBus::exportOn(nullptr, m_primary->connection(), &m_agent));
    QVERIFY(object.findChildren<QObject *>().isEmpty());
    // Not exported on the app's path either: a call there finds no such interface.
    const QDBusMessage reply = call(QStringLiteral("Status"), {QStringLiteral("{}")});
    QCOMPARE(reply.type(), QDBusMessage::ErrorMessage);
}

QTEST_GUILESS_MAIN(TestAgentBus)
#include "tst_agentbus.moc"
