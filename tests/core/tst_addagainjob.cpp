// AddAgainJob against a small stand-in qBittorrent: what "add it again" checks and keeps before it
// removes the torrent, and what it leaves when something goes wrong halfway (#389; DECISIONS C17
// D3, C29).

#include "../FakeHttp.hpp"

#include "core/TorrentFile.hpp"
#include "core/engines/qbt/AddAgainJob.hpp"
#include "core/engines/qbt/QbtClient.hpp"
#include "core/engines/qbt/QbtEngine.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <memory>

using namespace omaseed::core;
using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;

namespace {

QByteArray fixture(const QString &name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// One torrent, there or not; every call but the reads is recorded in `calls`.
class StandIn : public FakeServer
{
public:
    explicit StandIn(const QByteArray &torrent)
        : bytes(torrent)
        , hash(TorrentFile::parse(torrent).torrentId())
        , exported(httpResponse(200, "OK", torrent))
    {
        setHandler([this](const Recorded &request, int) { return answer(request); });
    }

    QByteArray bytes;
    QString hash;
    bool present = true;
    QByteArray exported; ///< torrents/export's whole answer
    QList<int> priorities;
    QStringList calls;
    QByteArray added; ///< the add's body

private:
    static QByteArray json(const QJsonArray &array)
    {
        return httpResponse(200, "OK", QJsonDocument(array).toJson(QJsonDocument::Compact));
    }

    QByteArray answer(const Recorded &request)
    {
        const QString path = QUrl(QString::fromLatin1(request.target)).path().section(u'/', -2);
        if (path == u"app/webapiVersion")
            return httpResponse(200, "OK", "2.15.1");
        if (path == u"torrents/info") {
            if (!present)
                return json(QJsonArray());
            return json(
                QJsonArray{QJsonObject{{QStringLiteral("hash"), hash},
                                       {QStringLiteral("name"), QStringLiteral("Single.bin")},
                                       {QStringLiteral("save_path"), QStringLiteral("/data")},
                                       {QStringLiteral("state"), QStringLiteral("stoppedUP")}}});
        }
        if (path == u"torrents/files") {
            QJsonArray files;
            for (int i = 0; i < priorities.size(); ++i)
                files.append(QJsonObject{{QStringLiteral("index"), i},
                                         {QStringLiteral("name"), QString::number(i)},
                                         {QStringLiteral("priority"), priorities.at(i)}});
            return json(files);
        }
        if (path == u"torrents/trackers")
            return json(QJsonArray());
        if (path == u"torrents/export")
            return exported;
        calls << path;
        if (path == u"torrents/delete")
            present = false;
        if (path == u"torrents/add") {
            present = true;
            added = request.body;
        }
        return httpResponse(200, "OK", "Ok.");
    }
};

} // namespace

class TestAddAgainJob : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void aDamagedExportRemovesNothing_data();
    void aDamagedExportRemovesNothing();

private:
    AddAgainJob::Input input() const;
    AddAgainJob::Outcome run(const AddAgainJob::Input &input);

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<StandIn> m_server;
    std::unique_ptr<QbtEngine> m_engine;
    QStringList m_deleted; ///< the leftovers the job deleted
};

void TestAddAgainJob::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_DATA_HOME", m_home->path().toUtf8());
    m_server = std::make_unique<StandIn>(fixture(QStringLiteral("single_file_v1.torrent")));
    m_engine = std::make_unique<QbtEngine>();
    m_engine->setBaseUrl(m_server->url());
    m_engine->setMaxRetries(0);
    m_deleted.clear();
}

void TestAddAgainJob::cleanup()
{
    m_engine.reset();
    m_server.reset();
    m_home.reset();
}

AddAgainJob::Input TestAddAgainJob::input() const
{
    AddAgainJob::Input input;
    input.hash = m_server->hash;
    input.pollMs = 10;
    input.waitMs = 100;
    return input;
}

AddAgainJob::Outcome TestAddAgainJob::run(const AddAgainJob::Input &input)
{
    AddAgainJob job(m_engine.get());
    QSignalSpy finished(&job, &AddAgainJob::finished);
    AddAgainJob::Input own = input;
    own.remove = [this](const QString &path) {
        m_deleted << path;
        return true;
    };
    job.start(own);
    if (finished.isEmpty())
        finished.wait(10000);
    return finished.value(0).value(0).value<AddAgainJob::Outcome>();
}

void TestAddAgainJob::aDamagedExportRemovesNothing_data()
{
    QTest::addColumn<QByteArray>("answer");
    const QByteArray whole =
        httpResponse(200, "OK", fixture(QStringLiteral("single_file_v1.torrent")));
    // The connection went halfway through the body.
    QTest::newRow("cut") << whole.chopped(20);
    // The same behind a proxy that gives no length, so nothing on the wire says it is short.
    QTest::newRow("cut, no length")
        << "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" +
               fixture(QStringLiteral("single_file_v1.torrent")).chopped(20);
    QTest::newRow("another torrent's")
        << httpResponse(200, "OK", fixture(QStringLiteral("open_movies_v1.torrent")));
}

void TestAddAgainJob::aDamagedExportRemovesNothing()
{
    QFETCH(QByteArray, answer);
    m_server->exported = answer;
    AddAgainJob::Input in = input();
    in.deletePaths = {QStringLiteral("/data/leftover.bin")};
    const AddAgainJob::Outcome outcome = run(in);
    QVERIFY(!outcome.ok);
    QVERIFY(!outcome.error.isEmpty());
    QCOMPARE(m_server->calls, QStringList());
    QVERIFY(m_server->present);
    QCOMPARE(m_deleted, QStringList());
}

QTEST_GUILESS_MAIN(TestAddAgainJob)
#include "tst_addagainjob.moc"
