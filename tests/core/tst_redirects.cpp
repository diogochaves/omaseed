// A redirect never carries a login on (DECISIONS C84): nothing omaseed sends (a header, a
// cookie, a session id, a body) reaches another origin than the saved server's, whatever the
// status, for each engine and for the recognizer. Two servers on loopback: the first
// redirects, the second must hear nothing at all. A redirect on the server's own origin is
// followed while the request stays as it was.

#include "FakeEngines.hpp"
#include "FakeHttp.hpp"
#include "QbtWire.hpp"
#include "core/SyncEngine.hpp"
#include "core/engines/EngineRecognizer.hpp"
#include "core/engines/deluge/DelugeRpc.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/transmission/TransmissionRpc.hpp"

#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>

using namespace omaseed::core;
using namespace fakeengines;
using fakehttp::await;

namespace {

/// The second server: counts who knocks, TLS or not, and answers any HTTP with 200.
class OtherServer : public FakeServer
{
public:
    int knocks = 0;

protected:
    void incomingConnection(qintptr descriptor) override
    {
        ++knocks;
        FakeServer::incomingConnection(descriptor);
    }
};

QByteArray redirect(int status, const QString &to)
{
    return httpResponse(status, "Moved", "", {"Location: " + to.toUtf8()});
}

/// Where the second server is, by the row's host: another port, or another name as well.
QString elsewhere(const OtherServer &server, const QString &host)
{
    return QStringLiteral("http://%1:%2").arg(host).arg(server.serverPort());
}

QString text(const ApiError &error)
{
    return error.toString();
}

Recognition recognise(const QUrl &url, EngineKind only, const QString &password = {})
{
    EngineRecognizer recognizer;
    recognizer.setTimeout(std::chrono::seconds(5));
    if (!password.isEmpty())
        recognizer.setCredentials(QStringLiteral("me"), password);
    QSignalSpy finished(&recognizer, &EngineRecognizer::finished);
    recognizer.start(url, only);
    if (!finished.wait(8000))
        return {};
    return finished.first().first().value<Recognition>();
}

} // namespace

class TestRedirects : public QObject
{
    Q_OBJECT

private:
    static void redirects()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QString>("host");
        for (const int status : {301, 302, 303, 307, 308}) {
            QTest::addRow("%d another port", status) << status << QStringLiteral("127.0.0.1");
            QTest::addRow("%d another host", status) << status << QStringLiteral("localhost");
        }
    }

private Q_SLOTS:
    void qbittorrentsKeyStaysHome_data() { redirects(); }
    void qbittorrentsKeyStaysHome();
    void qbittorrentsSignInStaysHome_data() { redirects(); }
    void qbittorrentsSignInStaysHome();
    void qbittorrentsCookieStaysHome_data() { redirects(); }
    void qbittorrentsCookieStaysHome();
    void transmissionsLoginStaysHome_data() { redirects(); }
    void transmissionsLoginStaysHome();
    void delugesPasswordStaysHome_data() { redirects(); }
    void delugesPasswordStaysHome();
    void delugesCookieStaysHome_data() { redirects(); }
    void delugesCookieStaysHome();
    void theRecognizerStaysHome_data();
    void theRecognizerStaysHome();
    void theRecognizersLoginStaysHome_data() { redirects(); }
    void theRecognizersLoginStaysHome();
    void aRedirectElsewhereDoesntHideTheEngine();

    void theSameHostOverHttpsNamesTheAddressToSave_data();
    void theSameHostOverHttpsNamesTheAddressToSave();
    void aSecondHopIsCheckedToo();
    void aPathOnlyRedirectIsFollowed_data();
    void aPathOnlyRedirectIsFollowed();
    void anActionKeepsItsBodyOrFails_data();
    void anActionKeepsItsBodyOrFails();
    void theRecognizerFollowsAPathOnlyRedirect();
    void aWebServersOwnRedirectsAreNoEngine();
    void aServerSentElsewhereIsLostAndSaysSo();
};

void TestRedirects::qbittorrentsKeyStaysHome()
{
    QFETCH(int, status);
    QFETCH(QString, host);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, host) + QStringLiteral("/login");
    server.setHandler([&](const Recorded &, int) { return redirect(status, to); });

    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    client.setApiKey(QStringLiteral("k3y"));

    const auto read = await(&client, client.get(QStringLiteral("app/version")));
    QCOMPARE(other.knocks, 0);
    QVERIFY(read.isError());
    QCOMPARE(text(read.error()),
             QStringLiteral("redirect: GET app/version: redirects to %1").arg(to));
    QVERIFY(!read.error().isTransient());

    const auto act = await(&client,
                           client.post(QStringLiteral("torrents/delete"),
                                       {{QStringLiteral("hashes"), QStringLiteral("abc")}}));
    QCOMPARE(other.knocks, 0);
    QVERIFY(act.isError());
    QCOMPARE(text(act.error()),
             QStringLiteral("redirect: POST torrents/delete: redirects to %1").arg(to));
    QVERIFY(!act.error().leavesUnknown());
}

void TestRedirects::qbittorrentsSignInStaysHome()
{
    QFETCH(int, status);
    QFETCH(QString, host);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, host) + QStringLiteral("/api/v2/auth/login");
    server.setHandler([&](const Recorded &request, int) {
        return request.target.endsWith("auth/login") ? redirect(status, to)
                                                     : httpResponse(403, "Forbidden", "Forbidden");
    });

    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    client.setCredentials(QStringLiteral("me"), QStringLiteral("s3cret"));
    const auto signedIn = await(&client, client.login());
    QCOMPARE(other.knocks, 0);
    QVERIFY(signedIn.isError());
    QCOMPARE(text(signedIn.error()),
             QStringLiteral("redirect: POST auth/login: redirects to %1").arg(to));
    // The sign-in a call makes by itself.
    const auto read = await(&client, client.get(QStringLiteral("app/version")));
    QCOMPARE(other.knocks, 0);
    QVERIFY(read.isError());
}

void TestRedirects::qbittorrentsCookieStaysHome()
{
    // A cookie jar knows hosts, not ports: the session would ride along to another port.
    QFETCH(int, status);
    QFETCH(QString, host);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, host) + QStringLiteral("/x");
    server.setHandler([&](const Recorded &request, int) {
        return request.target.endsWith("auth/login")
                   ? httpResponse(200, "OK", "Ok.", {"Set-Cookie: SID=s3ss10n; HttpOnly; path=/"})
                   : redirect(status, to);
    });

    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    client.setCredentials(QStringLiteral("me"), QStringLiteral("s3cret"));
    QVERIFY(!await(&client, client.login()).isError());
    const auto read = await(&client, client.get(QStringLiteral("app/version")));
    QCOMPARE(server.requests.last().header("Cookie"), QByteArray("SID=s3ss10n"));
    QCOMPARE(other.knocks, 0);
    QVERIFY(read.isError());
}

void TestRedirects::transmissionsLoginStaysHome()
{
    QFETCH(int, status);
    QFETCH(QString, host);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, host) + QStringLiteral("/transmission/rpc");
    // The 409 first, so the request that is redirected holds the login, the session id and
    // the body.
    server.setHandler([&](const Recorded &request, int) {
        return request.header("X-Transmission-Session-Id").isEmpty()
                   ? httpResponse(409, "Conflict", "", {"X-Transmission-Session-Id: s3ss10n"})
                   : redirect(status, to);
    });

    TransmissionRpc rpc;
    rpc.setMaxRetries(0);
    rpc.setBaseUrl(server.url());
    rpc.setCredentials(QStringLiteral("me"), QStringLiteral("s3cret"));
    const auto result = await(&rpc, rpc.call(QStringLiteral("session_get")));
    QCOMPARE(server.requests.last().header("X-Transmission-Session-Id"), QByteArray("s3ss10n"));
    QVERIFY(server.requests.last().header("Authorization").startsWith("Basic "));
    QCOMPARE(other.knocks, 0);
    QVERIFY(result.isError());
    QCOMPARE(text(result.error()),
             QStringLiteral("redirect: session_get: redirects to %1").arg(to));
}

void TestRedirects::delugesPasswordStaysHome()
{
    QFETCH(int, status);
    QFETCH(QString, host);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, host) + QStringLiteral("/json");
    server.setHandler([&](const Recorded &, int) { return redirect(status, to); });

    DelugeRpc rpc;
    rpc.setMaxRetries(0);
    rpc.setBaseUrl(server.url());
    rpc.setPassword(QStringLiteral("s3cret"));
    const auto result = await(&rpc, rpc.call(QStringLiteral("web.connected")));
    QVERIFY(server.requests.first().body.contains("s3cret"));
    QCOMPARE(other.knocks, 0);
    QVERIFY(result.isError());
    QVERIFY2(text(result.error()).endsWith(QStringLiteral(": redirects to %1").arg(to)),
             qPrintable(text(result.error())));
    QVERIFY(text(result.error()).startsWith(QStringLiteral("redirect: ")));
}

void TestRedirects::delugesCookieStaysHome()
{
    QFETCH(int, status);
    QFETCH(QString, host);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, host) + QStringLiteral("/json");
    const auto deluge = fakeengines::deluge();
    server.setHandler([&](const Recorded &request, int index) {
        return methodOf(request) == QLatin1String("auth.login") ? deluge(request, index)
                                                                : redirect(status, to);
    });

    DelugeRpc rpc;
    rpc.setMaxRetries(0);
    rpc.setBaseUrl(server.url());
    rpc.setPassword(QStringLiteral("deluge"));
    const auto result = await(&rpc, rpc.call(QStringLiteral("web.connected")));
    QVERIFY(!server.requests.last().header("Cookie").isEmpty());
    QCOMPARE(other.knocks, 0);
    QVERIFY(result.isError());
}

void TestRedirects::theRecognizerStaysHome_data()
{
    QTest::addColumn<int>("status");
    QTest::addColumn<EngineKind>("engine");
    for (const int status : {301, 302, 303, 307, 308}) {
        QTest::addRow("%d qbittorrent", status) << status << EngineKind::Qbittorrent;
        QTest::addRow("%d transmission", status) << status << EngineKind::Transmission;
        QTest::addRow("%d deluge", status) << status << EngineKind::Deluge;
        QTest::addRow("%d any", status) << status << EngineKind::Unknown;
    }
}

void TestRedirects::theRecognizerStaysHome()
{
    QFETCH(int, status);
    QFETCH(EngineKind, engine);
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, QStringLiteral("localhost")) + QStringLiteral("/portal");
    server.setHandler([&](const Recorded &, int) { return redirect(status, to); });
    const Recognition found = recognise(server.url(), engine, QStringLiteral("s3cret"));
    QCOMPARE(other.knocks, 0);
    QCOMPARE(found.outcome, Recognition::Outcome::Failed);
    QVERIFY2(text(found.error).endsWith(QStringLiteral(": redirects to %1").arg(to)),
             qPrintable(text(found.error)));
}

void TestRedirects::theRecognizersLoginStaysHome()
{
    QFETCH(int, status);
    QFETCH(QString, host);
    {
        OtherServer other;
        FakeServer server;
        const QString to = elsewhere(other, host) + QStringLiteral("/transmission/rpc");
        const auto daemon = transmission("me:s3cret");
        server.setHandler([&](const Recorded &request, int index) {
            return request.header("Authorization").isEmpty() ? daemon(request, index)
                                                             : redirect(status, to);
        });
        const Recognition found =
            recognise(server.url(), EngineKind::Transmission, QStringLiteral("s3cret"));
        QVERIFY(!server.requests.last().header("Authorization").isEmpty());
        QCOMPARE(other.knocks, 0);
        QCOMPARE(found.outcome, Recognition::Outcome::Failed);
        QVERIFY(text(found.error).endsWith(QStringLiteral(": redirects to %1").arg(to)));
    }
    {
        OtherServer other;
        FakeServer server;
        const QString to = elsewhere(other, host) + QStringLiteral("/json");
        const auto daemon = deluge();
        server.setHandler([&](const Recorded &request, int index) {
            return methodOf(request) == QLatin1String("auth.login") ? redirect(status, to)
                                                                    : daemon(request, index);
        });
        const Recognition found =
            recognise(server.url(), EngineKind::Deluge, QStringLiteral("s3cret"));
        QVERIFY(server.requests.last().body.contains("s3cret"));
        QCOMPARE(other.knocks, 0);
        QCOMPARE(found.outcome, Recognition::Outcome::Failed);
        QVERIFY(text(found.error).endsWith(QStringLiteral(": redirects to %1").arg(to)));
    }
}

void TestRedirects::aRedirectElsewhereDoesntHideTheEngine()
{
    // A proxy that sends what it doesn't serve to its portal: qBittorrent's question is
    // redirected, Transmission's is answered.
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, QStringLiteral("localhost")) + QStringLiteral("/portal");
    const auto daemon = transmission();
    server.setHandler([&](const Recorded &request, int index) {
        return request.target.startsWith("/transmission/") ? daemon(request, index)
                                                           : redirect(302, to);
    });
    const Recognition found = recognise(server.url(), EngineKind::Unknown);
    QCOMPARE(other.knocks, 0);
    QVERIFY(found.recognised());
    QCOMPARE(found.engine, EngineKind::Transmission);
    QVERIFY(!found.error.isError());
}

void TestRedirects::theSameHostOverHttpsNamesTheAddressToSave_data()
{
    QTest::addColumn<int>("status");
    for (const int status : {301, 302, 303, 307, 308})
        QTest::addRow("%d", status) << status;
}

void TestRedirects::theSameHostOverHttpsNamesTheAddressToSave()
{
    // The common proxy: http to https on the same host. Not followed (the port may be
    // anyone's, on a network that can answer for the server), and not a bare 405 either.
    QFETCH(int, status);
    OtherServer other;
    FakeServer server;
    const QString https = QStringLiteral("https://127.0.0.1:%1").arg(other.serverPort());
    server.setHandler([&](const Recorded &request, int) {
        return redirect(status, https + QString::fromLatin1(request.target));
    });
    QUrl base = server.url();
    base.setPath(QStringLiteral("/qbt"));
    const QString said = QStringLiteral("redirects to %1/qbt, the address to save").arg(https);

    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(base);
    client.setApiKey(QStringLiteral("k3y"));
    const auto read = await(&client, client.get(QStringLiteral("app/version")));
    QVERIFY(read.isError());
    QCOMPARE(text(read.error()), QStringLiteral("redirect: GET app/version: ") + said);
    const auto act = await(&client,
                           client.post(QStringLiteral("torrents/stop"),
                                       {{QStringLiteral("hashes"), QStringLiteral("abc")}}));
    QVERIFY(act.isError());
    QCOMPARE(text(act.error()), QStringLiteral("redirect: POST torrents/stop: ") + said);

    TransmissionRpc transmission;
    transmission.setMaxRetries(0);
    transmission.setBaseUrl(base);
    const auto rpc = await(&transmission, transmission.call(QStringLiteral("session_get")));
    QVERIFY(rpc.isError());
    QCOMPARE(text(rpc.error()), QStringLiteral("redirect: session_get: ") + said);

    DelugeRpc deluge;
    deluge.setMaxRetries(0);
    deluge.setBaseUrl(base);
    deluge.setPassword(QStringLiteral("s3cret"));
    const auto json = await(&deluge, deluge.call(QStringLiteral("web.connected")));
    QVERIFY(json.isError());
    QVERIFY(text(json.error()).endsWith(said));

    const Recognition found = recognise(base, EngineKind::Unknown);
    QCOMPARE(found.outcome, Recognition::Outcome::Failed);
    QVERIFY(text(found.error).endsWith(said));
    QCOMPARE(other.knocks, 0);
}

void TestRedirects::aSecondHopIsCheckedToo()
{
    OtherServer other;
    FakeServer server;
    const QString to = elsewhere(other, QStringLiteral("127.0.0.1")) + QStringLiteral("/x");
    server.setHandler([&](const Recorded &request, int) {
        return request.target == "/here" ? redirect(307, to)
                                         : redirect(307, QStringLiteral("/here"));
    });
    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    client.setApiKey(QStringLiteral("k3y"));
    const auto read = await(&client, client.get(QStringLiteral("app/version")));
    QCOMPARE(server.requests.size(), 2);
    QCOMPARE(other.knocks, 0);
    QVERIFY(read.isError());
    QCOMPARE(text(read.error()),
             QStringLiteral("redirect: GET app/version: redirects to %1").arg(to));
}

void TestRedirects::aPathOnlyRedirectIsFollowed_data()
{
    QTest::addColumn<int>("status");
    QTest::addColumn<bool>("absolute");
    for (const int status : {301, 302, 303, 307, 308}) {
        QTest::addRow("%d path", status) << status << false;
        QTest::addRow("%d whole address", status) << status << true;
    }
}

void TestRedirects::aPathOnlyRedirectIsFollowed()
{
    QFETCH(int, status);
    QFETCH(bool, absolute);
    FakeServer server;
    server.setHandler([&](const Recorded &request, int) {
        if (request.target.startsWith("/web/"))
            return httpResponse(200, "OK", "v5.3.0");
        const QString to = QStringLiteral("/web") + QString::fromLatin1(request.target);
        return redirect(status, absolute ? server.url().toString() + to : to);
    });
    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    client.setApiKey(QStringLiteral("k3y"));
    const auto read = await(&client, client.appVersion());
    QVERIFY2(!read.isError(), qPrintable(text(read.error())));
    QCOMPARE(read.value(), QStringLiteral("v5.3.0"));
    QCOMPARE(server.requests.last().header("Authorization"), QByteArray("Bearer k3y"));
}

void TestRedirects::anActionKeepsItsBodyOrFails_data()
{
    QTest::addColumn<int>("status");
    QTest::addColumn<bool>("kept");
    for (const int status : {301, 302, 303, 307, 308})
        QTest::addRow("%d", status) << status << (status >= 307);
}

void TestRedirects::anActionKeepsItsBodyOrFails()
{
    // On the server's own origin 307 and 308 repeat the action as it was; after a 301, 302 or
    // 303 it would arrive as a GET with no body, so it isn't sent at all.
    QFETCH(int, status);
    QFETCH(bool, kept);
    FakeServer server;
    server.setHandler([&](const Recorded &request, int) {
        return request.target.startsWith("/web/")
                   ? httpResponse(200, "OK", "")
                   : redirect(status, QStringLiteral("/web") + QString::fromLatin1(request.target));
    });
    QbtClient client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    const auto act = await(&client,
                           client.post(QStringLiteral("torrents/stop"),
                                       {{QStringLiteral("hashes"), QStringLiteral("abc")}}));
    if (kept) {
        QVERIFY2(!act.isError(), qPrintable(text(act.error())));
        QCOMPARE(server.requests.last().method, QByteArray("POST"));
        QCOMPARE(server.requests.last().body, QByteArray("hashes=abc"));
        return;
    }
    QCOMPARE(server.requests.size(), 1);
    QVERIFY(act.isError());
    QCOMPARE(text(act.error()),
             QStringLiteral("redirect: POST torrents/stop: redirects to "
                            "%1/web/api/v2/torrents/stop")
                 .arg(server.url().toString()));
}

void TestRedirects::theRecognizerFollowsAPathOnlyRedirect()
{
    FakeServer server;
    server.setHandler([&](const Recorded &request, int) {
        return request.target.startsWith("/web/")
                   ? httpResponse(200, "OK", "v5.3.0")
                   : redirect(301, QStringLiteral("/web") + QString::fromLatin1(request.target));
    });
    const Recognition found = recognise(server.url(), EngineKind::Unknown);
    QVERIFY(found.recognised());
    QCOMPARE(found.engine, EngineKind::Qbittorrent);
}

void TestRedirects::aWebServersOwnRedirectsAreNoEngine()
{
    // Another web server, everything sent to its own login page: it answered, as no engine.
    FakeServer server;
    server.setHandler([&](const Recorded &request, int) {
        return request.target == "/login" ? httpResponse(200, "OK", "<html>")
                                          : redirect(302, QStringLiteral("/login"));
    });
    const Recognition found = recognise(server.url(), EngineKind::Unknown);
    QCOMPARE(found.outcome, Recognition::Outcome::Unrecognised);
    QCOMPARE(found.asked.size(), 3);
}

void TestRedirects::aServerSentElsewhereIsLostAndSaysSo()
{
    // The list can't load any more: the window has to say why, not wait on it in silence.
    FakeServer server;
    server.setHandler([](const Recorded &request, int) {
        return redirect(301, QStringLiteral("https://127.0.0.1") + request.target);
    });
    QbtEngine client;
    client.setMaxRetries(0);
    client.setBaseUrl(server.url());
    SyncEngine engine;
    engine.setClient(&client);
    QSignalSpy lost(&engine, &SyncEngine::serverLost);
    engine.start();
    QVERIFY(lost.wait(5000));
    const auto error = lost.first().first().value<ApiError>();
    QCOMPARE(error.kind(), ApiError::Kind::Redirect);
    QVERIFY(error.message().endsWith(
        QStringLiteral(": redirects to https://127.0.0.1, the address to save")));
    engine.stop();
}

QTEST_GUILESS_MAIN(TestRedirects)

#include "tst_redirects.moc"
