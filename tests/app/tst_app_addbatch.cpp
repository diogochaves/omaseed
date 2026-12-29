// The add sheet's batch when the server takes some of it (#380, #387), against fake servers.

#include "FakeHttp.hpp"
#include "FakeTransmission.hpp"
#include "core/SyncEngine.hpp"
#include "ui/app/App.hpp"
#include "ui/app/StatusService.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace omaseed::core;
using omaseed::app::App;
using omaseed::app::StatusService;

namespace {

const QString kFixtureHash = QStringLiteral("857ddb9df19f876e5a5e3f5b9c4f3991cbce1b04");

} // namespace

class TestAppAddBatch : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void aBatchAddedInPartSaysSo();
    void aRefusalAmongSeveralComesInTheEnginesWords();
    void theLinksThatWentInAreNamed();
    void limitsRefusedAfterAnAddLeaveItAdded();
    void theWidgetsAddTellsARefusalFromADuplicate();
    void theWidgetsAddFailsInWordsOnQbittorrent();

private:
    /// An empty config directory: App only ever finds the server a test puts in the environment.
    QTemporaryDir m_config;
};

void TestAppAddBatch::init()
{
    QVERIFY(m_config.isValid());
    qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    for (const char *name :
         {"OMASEED_SERVER_ENGINE", "OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD"})
        qunsetenv(name);
}

// #380: some of a batch in, some not: the sheet stays, says which or how many, and keeps what
// it read. The ones that went in reach the library, which the sheet leaves out by itself.
void TestAppAddBatch::aBatchAddedInPartSaysSo()
{
    const QString magnetHash = QString(40, QLatin1Char('a'));
    const QString otherHash(40, QLatin1Char('b'));
    QStringList added{magnetHash};
    fakehttp::FakeServer server;
    server.setHandler([&added](const fakehttp::Recorded &request, int) -> QByteArray {
        QByteArray body = "{}";
        if (request.target.startsWith("/api/v2/app/version"))
            body = "v5.3.1";
        else if (request.target.startsWith("/api/v2/app/webapiVersion"))
            body = "2.16.2";
        else if (request.target.startsWith("/api/v2/sync/maindata"))
            body = R"({"rid":1,"full_update":true})";
        else if (request.target.startsWith("/api/v2/torrents/add"))
            body = QJsonDocument(QJsonObject{{QStringLiteral("added_torrent_ids"),
                                              QJsonArray::fromStringList(added)},
                                             {QStringLiteral("failure_count"), 0},
                                             {QStringLiteral("pending_count"), 0},
                                             {QStringLiteral("success_count"), int(added.size())}})
                       .toJson();
        return fakehttp::httpResponse(200, "OK", body);
    });
    qputenv("OMASEED_SERVER_URL", server.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("home"));
    App app;
    app.start();
    QSignalSpy parsed(&app, &App::addableParsed);
    app.parseAddable(QStringLiteral(OMASEED_FIXTURES_DIR "/single_file_v1.torrent"));
    QVERIFY(parsed.wait(10000));
    const QVariantMap file = parsed.first().first().toMap();
    const auto magnet = [&app](const QString &hash) {
        return app.parseAddable(QStringLiteral("magnet:?xt=urn:btih:%1&dn=m").arg(hash));
    };
    QSignalSpy finished(&app, &App::addFinished);
    const auto add = [&](const QVariantList &items) {
        finished.clear();
        app.addTorrent({{QStringLiteral("items"), items}, {QStringLiteral("stopped"), true}});
        return finished.wait(10000);
    };

    QVERIFY(add({file, magnet(magnetHash)}));
    QCOMPARE(finished.first().at(0).toBool(), false);
    QCOMPARE(app.addFailure().value(QStringLiteral("headline")).toString(),
             file.value(QStringLiteral("name")).toString() + QStringLiteral(" wasn't added"));
    QCOMPARE(app.addFailure().value(QStringLiteral("line")).toString(),
             QStringLiteral("qBittorrent doesn't say why. The rest are on home."));
    QCOMPARE(finished.first().at(1), app.addFailure().value(QStringLiteral("sentence")));
    QCOMPARE(app.pendingTorrentFileCount(), 1);

    QVERIFY(add({file, magnet(magnetHash), magnet(otherHash)}));
    QCOMPARE(finished.first().at(0).toBool(), false);
    QCOMPARE(app.addFailure().value(QStringLiteral("headline")).toString(),
             QStringLiteral("Not added: 2 of 3 torrents"));

    added = QStringList{kFixtureHash, magnetHash};
    QVERIFY(add({file, magnet(magnetHash)}));
    QCOMPARE(finished.first().at(0).toBool(), true);
    QCOMPARE(app.pendingTorrentFileCount(), 0);
    app.engine()->stop();
}

// #387: Transmission answers one by one, so the notice has its reason too.
void TestAppAddBatch::aRefusalAmongSeveralComesInTheEnginesWords()
{
    const QString good(40, QLatin1Char('a'));
    const QString bad(40, QLatin1Char('b'));
    const faketransmission::PollAnswers poll;
    faketransmission::FakeTransmission daemon;
    fakehttp::FakeServer server;
    server.setHandler(daemon.handler());
    daemon.answer = [&](const QString &method, const QJsonObject &params) -> QJsonObject {
        if (method != QLatin1String("torrent_add"))
            return poll.answer(method, params);
        if (params.value(QStringLiteral("filename")).toString().contains(bad))
            return {
                {QStringLiteral("__error"),
                 QJsonObject{{QStringLiteral("code"), 7},
                             {QStringLiteral("message"), QStringLiteral("unrecognized info")}}}};
        return {
            {QStringLiteral("torrent_added"), QJsonObject{{QStringLiteral("hash_string"), good}}}};
    };
    qputenv("OMASEED_SERVER_URL", server.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("home"));
    qputenv("OMASEED_SERVER_ENGINE", QByteArrayLiteral("transmission"));
    App app;
    app.start();
    const auto magnet = [&app](const QString &hash, const QString &name) {
        return app.parseAddable(QStringLiteral("magnet:?xt=urn:btih:%1&dn=%2").arg(hash, name));
    };
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(
        {{QStringLiteral("items"),
          QVariantList{magnet(good, QStringLiteral("One")), magnet(bad, QStringLiteral("Two"))}},
         {QStringLiteral("dlLimitKb"), 500}});
    QVERIFY(finished.wait(10000));
    QCOMPARE(finished.first().at(0).toBool(), false);
    QCOMPARE(app.addFailure().value(QStringLiteral("headline")).toString(),
             QStringLiteral("Two wasn't added"));
    QCOMPARE(app.addFailure().value(QStringLiteral("line")).toString(),
             QStringLiteral("home refused: unrecognized info. The rest are on home."));
    QCOMPARE(finished.first().at(1).toString(),
             QStringLiteral("Two wasn't added: home refused: unrecognized info"));
    app.engine()->stop();
}

// #405: a link has no hash for the sheet to know it by in the library, so a batch taken in part
// names the links that went in; and the one left out has its name, a link or not.
void TestAppAddBatch::theLinksThatWentInAreNamed()
{
    const faketransmission::PollAnswers poll;
    faketransmission::FakeTransmission daemon;
    fakehttp::FakeServer server;
    server.setHandler(daemon.handler());
    daemon.answer = [&](const QString &method, const QJsonObject &params) -> QJsonObject {
        if (method != QLatin1String("torrent_add"))
            return poll.answer(method, params);
        const QString link = params.value(QStringLiteral("filename")).toString();
        if (link.contains(QLatin1String("bad")))
            return {{QStringLiteral("__error"),
                     QJsonObject{{QStringLiteral("code"), 7},
                                 {QStringLiteral("message"), QStringLiteral("gotNotFound")}}}};
        return {{link.contains(QLatin1String("here")) ? QStringLiteral("torrent_duplicate")
                                                      : QStringLiteral("torrent_added"),
                 QJsonObject{{QStringLiteral("hash_string"), QString(40, QLatin1Char('a'))}}}};
    };
    qputenv("OMASEED_SERVER_URL", server.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("home"));
    qputenv("OMASEED_SERVER_ENGINE", QByteArrayLiteral("transmission"));
    App app;
    app.start();
    QVariantList items;
    for (const char *name : {"one", "bad", "here"})
        items.append(app.parseAddable(
            QStringLiteral("https://tracker.example/%1.torrent").arg(QLatin1String(name))));
    // A .torrent goes before the links, whatever its place in the list.
    QSignalSpy parsed(&app, &App::addableParsed);
    app.parseAddable(QStringLiteral(OMASEED_FIXTURES_DIR "/single_file_v1.torrent"));
    QVERIFY(parsed.wait(10000));
    items.append(parsed.first().first());
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent({{QStringLiteral("items"), items}});
    QVERIFY(finished.wait(10000));
    QCOMPARE(finished.first().at(0).toBool(), false);
    QCOMPARE(app.addFailure().value(QStringLiteral("linksIn")).toStringList(),
             QStringList({QStringLiteral("https://tracker.example/one.torrent"),
                          QStringLiteral("https://tracker.example/here.torrent")}));
    QCOMPARE(app.addFailure().value(QStringLiteral("headline")).toString(),
             items.at(1).toMap().value(QStringLiteral("name")).toString() +
                 QStringLiteral(" wasn't added"));
    app.engine()->stop();
}

// #405: Transmission takes the limits in a call of their own, after the add. Refused, the torrents
// are in all the same: the sheet is done with them, and the footer says what wasn't set.
void TestAppAddBatch::limitsRefusedAfterAnAddLeaveItAdded()
{
    const faketransmission::PollAnswers poll;
    faketransmission::FakeTransmission daemon;
    fakehttp::FakeServer server;
    server.setHandler(daemon.handler());
    daemon.answer = [&](const QString &method, const QJsonObject &params) -> QJsonObject {
        if (method == QLatin1String("torrent_set"))
            return {{QStringLiteral("__error"),
                     QJsonObject{{QStringLiteral("code"), 7},
                                 {QStringLiteral("message"), QStringLiteral("invalid argument")}}}};
        if (method != QLatin1String("torrent_add"))
            return poll.answer(method, params);
        const QString link = params.value(QStringLiteral("filename")).toString();
        return {{QStringLiteral("torrent_added"),
                 QJsonObject{{QStringLiteral("hash_string"),
                              QString(40, link.contains(QLatin1String("One")) ? u'a' : u'b')}}}};
    };
    qputenv("OMASEED_SERVER_URL", server.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("home"));
    qputenv("OMASEED_SERVER_ENGINE", QByteArrayLiteral("transmission"));
    App app;
    app.start();
    const QVariantMap one = app.parseAddable(
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=One").arg(QString(40, QLatin1Char('a'))));
    const QVariantMap two = app.parseAddable(
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=Two").arg(QString(40, QLatin1Char('b'))));
    QSignalSpy finished(&app, &App::addFinished);
    QSignalSpy failed(&app, &App::actionFailed);

    QVariantMap single = one;
    single[QStringLiteral("dlLimitKb")] = 500;
    app.addTorrent(single);
    QVERIFY(finished.wait(10000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(finished.first().at(2).toString(), QString(40, QLatin1Char('a')));
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.first().at(1).toString(),
             QStringLiteral("One was added, but its speed limits were not set: home refused: "
                            "invalid argument"));
    QCOMPARE(app.actionFailure().value(QStringLiteral("sentence")), failed.first().at(1));

    finished.clear();
    failed.clear();
    app.addTorrent(
        {{QStringLiteral("items"), QVariantList{one, two}}, {QStringLiteral("dlLimitKb"), 500}});
    QVERIFY(finished.wait(10000));
    QVERIFY(finished.first().at(0).toBool());
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.first().at(1).toString(),
             QStringLiteral("2 torrents were added, but their speed limits were not set: home "
                            "refused: invalid argument"));
    app.engine()->stop();
}

// #419: the bar widget's add, on an engine that answers one by one: a torrent the server has
// already is a duplicate, one it refused a failure, in the sheet's words. Links, which no hash
// tells beforehand.
void TestAppAddBatch::theWidgetsAddTellsARefusalFromADuplicate()
{
    const faketransmission::PollAnswers poll;
    faketransmission::FakeTransmission daemon;
    fakehttp::FakeServer server;
    server.setHandler(daemon.handler());
    daemon.answer = [&](const QString &method, const QJsonObject &params) -> QJsonObject {
        if (method != QLatin1String("torrent_add"))
            return poll.answer(method, params);
        const QString link = params.value(QStringLiteral("filename")).toString();
        if (link.contains(QLatin1String("bad")))
            return {{QStringLiteral("__error"),
                     QJsonObject{{QStringLiteral("code"), 7},
                                 {QStringLiteral("message"), QStringLiteral("gotNotFound")}}}};
        return {{link.contains(QLatin1String("here")) ? QStringLiteral("torrent_duplicate")
                                                      : QStringLiteral("torrent_added"),
                 QJsonObject{{QStringLiteral("hash_string"), QString(40, QLatin1Char('a'))}}}};
    };
    qputenv("OMASEED_SERVER_URL", server.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("home"));
    qputenv("OMASEED_SERVER_ENGINE", QByteArrayLiteral("transmission"));
    App app;
    app.start();
    StatusService service(&app);
    const auto link = [](const char *name) {
        return QStringLiteral("https://tracker.example/%1.torrent").arg(QLatin1String(name));
    };
    QString json;
    service.addSources({link("one"), link("bad"), link("here")},
                       QString(),
                       false,
                       [&json](const QString &answer) { json = answer; });
    QTRY_VERIFY_WITH_TIMEOUT(!json.isEmpty(), 10000);
    const QJsonObject told = QJsonDocument::fromJson(json.toUtf8()).object();
    const auto only = [&told](const char *list) {
        const QJsonArray rows = told.value(QLatin1String(list)).toArray();
        return rows.size() == 1 ? rows.first().toObject() : QJsonObject();
    };
    QVERIFY2(only("added").value(QStringLiteral("source")) == link("one"), qPrintable(json));
    QVERIFY2(only("duplicates").value(QStringLiteral("source")) == link("here"), qPrintable(json));
    QVERIFY2(only("failed").value(QStringLiteral("source")) == link("bad"), qPrintable(json));
    QCOMPARE(only("failed").value(QStringLiteral("error")).toString(),
             QStringLiteral("home refused: gotNotFound"));
    app.engine()->stop();
}

// #419: its other failures come in words, never as "POST torrents/add: …"; and qBittorrent's 409 is
// still a torrent it has.
void TestAppAddBatch::theWidgetsAddFailsInWordsOnQbittorrent()
{
    fakehttp::FakeServer server;
    server.setHandler([](const fakehttp::Recorded &request, int) -> QByteArray {
        if (request.target.startsWith("/api/v2/torrents/add"))
            return request.body.contains("here") ? fakehttp::httpResponse(409, "Conflict", "")
                                                 : fakehttp::httpResponse(415, "Unsupported", "");
        QByteArray body = "{}";
        if (request.target.startsWith("/api/v2/app/version"))
            body = "v5.3.1";
        else if (request.target.startsWith("/api/v2/app/webapiVersion"))
            body = "2.16.2";
        else if (request.target.startsWith("/api/v2/sync/maindata"))
            body = R"({"rid":1,"full_update":true})";
        return fakehttp::httpResponse(200, "OK", body);
    });
    qputenv("OMASEED_SERVER_URL", server.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("home"));
    App app;
    app.start();
    StatusService service(&app);
    QString json;
    service.addSources({QStringLiteral("https://tracker.example/here.torrent"),
                        QStringLiteral("https://tracker.example/bad.torrent")},
                       QString(),
                       false,
                       [&json](const QString &answer) { json = answer; });
    QTRY_VERIFY_WITH_TIMEOUT(!json.isEmpty(), 10000);
    const QJsonObject told = QJsonDocument::fromJson(json.toUtf8()).object();
    QCOMPARE(told.value(QStringLiteral("duplicates")).toArray().size(), 1);
    const QJsonArray failed = told.value(QStringLiteral("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QStringLiteral("error")).toString(),
             QStringLiteral("qBittorrent couldn't read the .torrent of bad.torrent"));
    app.engine()->stop();
}

QTEST_MAIN(TestAppAddBatch)
#include "tst_app_addbatch.moc"
