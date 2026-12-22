// The add sheet's batch when the server takes some of it (#380, #387), against fake servers.

#include "FakeHttp.hpp"
#include "core/SyncEngine.hpp"
#include "ui/app/App.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace omaseed::core;
using omaseed::app::App;

namespace {

const QString kFixtureHash = QStringLiteral("857ddb9df19f876e5a5e3f5b9c4f3991cbce1b04");

} // namespace

class TestAppAddBatch : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void aBatchAddedInPartSaysSo();

private:
    /// An empty config directory: App only ever finds the server a test puts in the environment.
    QTemporaryDir m_config;
};

void TestAppAddBatch::init()
{
    QVERIFY(m_config.isValid());
    qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    for (const char *name : {"OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD"})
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

QTEST_MAIN(TestAppAddBatch)
#include "tst_app_addbatch.moc"
