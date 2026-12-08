#include "QbtFeed.hpp"
#include "core/AltPresets.hpp"
#include "core/AltSpeed.hpp"
#include "core/GlobalState.hpp"
#include "core/PauseHold.hpp"
#include "core/Server.hpp"
#include "core/StateFile.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentFilterModel.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "integration/BarMenu.hpp"
#include "integration/SkinReader.hpp"
#include "integration/StatusWriter.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <thread>

#ifndef OMASEED_FIXTURES_DIR
#error "OMASEED_FIXTURES_DIR must be defined by CMake"
#endif

using omaseed::core::EngineKind;
using omaseed::core::GlobalState;
using omaseed::core::QbtEngine;
using omaseed::core::Server;
using omaseed::core::StateFile;
using omaseed::core::SyncEngine;
using omaseed::core::TorrentFilterModel;
using omaseed::integration::StatusWriter;

namespace {

const QString kFakeKey = QStringLiteral("qbt_fake-key-6f1d0c3a9e8b7d2c");
const QString kFakePassword = QStringLiteral("hunter2-not-real");

QJsonObject torrentJson(const QString &name, double progress, const QString &state, double ratio)
{
    return QJsonObject{
        {QStringLiteral("name"), name},
        {QStringLiteral("size"), 1000},
        {QStringLiteral("progress"), progress},
        {QStringLiteral("state"), state},
        {QStringLiteral("dlspeed"), progress < 1 ? 4415221 : 0},
        {QStringLiteral("upspeed"), 0},
        {QStringLiteral("eta"), 160},
        {QStringLiteral("num_complete"), 1},
        {QStringLiteral("num_incomplete"), 2},
        {QStringLiteral("ratio"), ratio},
        {QStringLiteral("uploaded_session"), 4096},
        {QStringLiteral("category"), QStringLiteral("linux")},
        {QStringLiteral("content_path"), QStringLiteral("/srv/data/") + name},
    };
}

QJsonObject fullUpdate(qint64 upData = 1000)
{
    return QJsonObject{
        {QStringLiteral("rid"), 1},
        {QStringLiteral("full_update"), true},
        {QStringLiteral("server_state"),
         QJsonObject{
             {QStringLiteral("dl_info_speed"), 4415221},
             {QStringLiteral("up_info_speed"), 831488},
             {QStringLiteral("dl_info_data"), 500},
             {QStringLiteral("up_info_data"), upData},
             {QStringLiteral("free_space_on_disk"), qint64(1978765344768)},
             {QStringLiteral("use_alt_speed_limits"), true},
             {QStringLiteral("dl_rate_limit"), 1048576},
             {QStringLiteral("up_rate_limit"), 524288},
             {QStringLiteral("connection_status"), QStringLiteral("firewalled")},
             {QStringLiteral("alltime_ul"), qint64(9876543210)},
             {QStringLiteral("alltime_dl"), qint64(4567890123)},
             {QStringLiteral("global_ratio"), QStringLiteral("2.16")},
         }},
        {QStringLiteral("torrents"),
         QJsonObject{
             {QStringLiteral("aaaa"),
              torrentJson(QStringLiteral("arch.iso"), 0.4891, QStringLiteral("downloading"), 0.1)},
             {QStringLiteral("bbbb"),
              torrentJson(QStringLiteral("debian.iso"), 1.0, QStringLiteral("stalledUP"), 0.8)},
         }},
        {QStringLiteral("categories"),
         QJsonObject{
             {QStringLiteral("linux"),
              QJsonObject{{QStringLiteral("name"), QStringLiteral("linux")},
                          {QStringLiteral("savePath"), QStringLiteral("/srv/data/linux")}}},
         }},
    };
}

QJsonObject partial(const QJsonObject &serverState, const QJsonObject &torrents = {})
{
    return QJsonObject{
        {QStringLiteral("rid"), 2},
        {QStringLiteral("server_state"), serverState},
        {QStringLiteral("torrents"), torrents},
    };
}

QJsonObject readStatus(const QString &path, bool *ok = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (ok)
            *ok = false;
        return {};
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (ok)
        *ok = error.error == QJsonParseError::NoError && doc.isObject();
    return doc.object();
}

} // namespace

class TestStatusWriter : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void writesSchemaThree();
    void isPrivateToTheUser();
    void neverWritesASecret();
    void readerNeverSeesAPartialFile();
    void changesAreRateLimited();
    void idleWritesAHeartbeat();
    void unreachableServer();
    void anEngineThisBuildDoesntKnowKeepsItsSpelling();
    void recentSurvivesARestart();
    void milestonesFromTheSync();
    void idlePollsLeaveTheLibraryAlone();
    void needsYouArrivingAndLanded();
    void jobsAskAndSkin();
    void todaysDownloads();
    void addCategoryFromState();
    void removedOnQuit();
    void neverStartedRemovesNothing();
    void altNamesTheSet();
    void altNamesThePick();
    void altCarriesThePresets();
    void serversAndTheSharedMenu();
    void pausedCountsTheHold();

private:
    void startWriter(StatusWriter &writer, SyncEngine &engine);
    QString statusPath() const { return m_runtime.filePath(QStringLiteral("omaseed/status.json")); }

    QTemporaryDir m_runtime;
    QTemporaryDir m_config;
    QByteArray m_previousConfigHome;
};

void TestStatusWriter::init()
{
    QVERIFY(m_runtime.isValid());
    QVERIFY(m_config.isValid());
    QDir(m_runtime.path()).removeRecursively();
    QDir().mkpath(m_runtime.path());
    QFile::remove(m_config.filePath(QStringLiteral("omaseed/state.json")));
    m_previousConfigHome = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
}

void TestStatusWriter::cleanup()
{
    if (m_previousConfigHome.isNull())
        qunsetenv("XDG_CONFIG_HOME");
    else
        qputenv("XDG_CONFIG_HOME", m_previousConfigHome);
}

void TestStatusWriter::startWriter(StatusWriter &writer, SyncEngine &engine)
{
    writer.setPath(statusPath());
    writer.setEngine(&engine);
    writer.setServer(QStringLiteral("srv-1"),
                     QStringLiteral("home"),
                     QUrl(QStringLiteral("http://admin:%1@127.0.0.1:8081/").arg(kFakePassword)));
    writer.setServerEngine(QStringLiteral("qbittorrent"));
    writer.setWindowShown(true);
    QSignalSpy written(&writer, &StatusWriter::written);
    writer.start();
    QVERIFY(written.wait(2000));
}

void TestStatusWriter::writesSchemaThree()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    engine.globalState()->setServerVersions(QStringLiteral("v5.2.3"), QStringLiteral("2.15.1"));
    qbtfeed::demo(engine, fullUpdate());
    TorrentFilterModel filtered;
    filtered.setSourceModel(engine.torrents());
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    writer.setFilterModel(&filtered);
    startWriter(writer, engine);

    bool ok = false;
    const QJsonObject status = readStatus(statusPath(), &ok);
    QVERIFY(ok);
    QCOMPARE(status.value(QStringLiteral("v")).toInt(), 3);
    QVERIFY(status.value(QStringLiteral("t")).isDouble());
    QVERIFY(qAbs(status.value(QStringLiteral("t")).toInteger() -
                 QDateTime::currentSecsSinceEpoch()) < 5);
    QCOMPARE(status.value(QStringLiteral("pid")).toInteger(), QCoreApplication::applicationPid());
    QCOMPARE(status.value(QStringLiteral("app")).toObject().value(QStringLiteral("window")),
             QJsonValue(QStringLiteral("shown")));

    const QJsonObject server = status.value(QStringLiteral("server")).toObject();
    QCOMPARE(server.value(QStringLiteral("name")).toString(), QStringLiteral("home"));
    QCOMPARE(server.value(QStringLiteral("url")).toString(), QStringLiteral("127.0.0.1:8081"));
    QCOMPARE(server.value(QStringLiteral("version")).toString(), QStringLiteral("5.2.3"));
    QCOMPARE(server.value(QStringLiteral("engine")).toString(),
             QStringLiteral("qbittorrent")); // #84
    QCOMPARE(server.value(QStringLiteral("reachable")).toBool(), true);
    QCOMPARE(server.value(QStringLiteral("error")).toString(), QString());
    QVERIFY(server.value(QStringLiteral("retryIn")).isDouble());
    QCOMPARE(status.value(QStringLiteral("reachable")).toString(), QStringLiteral("firewalled"));

    const QJsonObject speed = status.value(QStringLiteral("speed")).toObject();
    QCOMPARE(speed.value(QStringLiteral("dl")).toInteger(), qint64(4420000));
    QCOMPARE(speed.value(QStringLiteral("up")).toInteger(), qint64(831000));
    const QJsonObject alt = status.value(QStringLiteral("alt")).toObject();
    QCOMPARE(alt.value(QStringLiteral("on")).toBool(), true);
    QCOMPARE(alt.value(QStringLiteral("dlLimit")).toInteger(), qint64(1048576));
    QCOMPARE(alt.value(QStringLiteral("upLimit")).toInteger(), qint64(524288));
    // docs/31 D12: with no AltSpeed, today's word and no end.
    QCOMPARE(alt.value(QStringLiteral("kind")).toString(), QStringLiteral("alt"));
    QCOMPARE(alt.value(QStringLiteral("until")).toString(), QString());
    QCOMPARE(alt.value(QStringLiteral("byHand")).toBool(), false);

    const QJsonObject counts = status.value(QStringLiteral("counts")).toObject();
    for (const char *key : {"all",
                            "downloading",
                            "seeding",
                            "completed",
                            "stopped",
                            "stalled",
                            "checking",
                            "errored"})
        QVERIFY2(counts.value(QLatin1String(key)).isDouble(), key);
    QCOMPARE(counts.value(QStringLiteral("all")).toInt(), 2);
    QCOMPARE(counts.value(QStringLiteral("downloading")).toInt(), 1);
    QCOMPARE(counts.value(QStringLiteral("seeding")).toInt(), 1);
    QCOMPARE(
        status.value(QStringLiteral("disk")).toObject().value(QStringLiteral("free")).toInteger(),
        qint64(1978765344768));

    // DECISIONS C67 WT10: v3 drops these; the figures behind them stay in the app.
    for (const char *key :
         {"share", "uploadHour", "week", "alive", "topSeeders", "active", "recent"})
        QVERIFY2(!status.contains(QLatin1String(key)), key);
    // ...and says what is below the widget's rows in the app's own words.
    QVERIFY(!status.value(QStringLiteral("sentence")).toString().isEmpty());
    const QJsonObject needsYou = status.value(QStringLiteral("needsYou")).toObject();
    QCOMPARE(needsYou.value(QStringLiteral("count")).toInt(), 0);
    QCOMPARE(needsYou.value(QStringLiteral("rows")).toArray().size(), 0);
    const QJsonArray arriving = status.value(QStringLiteral("arriving")).toArray();
    QCOMPARE(arriving.size(), 1);
    const QJsonObject download = arriving.first().toObject();
    QCOMPARE(download.value(QStringLiteral("kind")).toString(), QStringLiteral("download"));
    QCOMPARE(download.value(QStringLiteral("hash")).toString(), QStringLiteral("aaaa"));
    QCOMPARE(download.value(QStringLiteral("name")).toString(), QStringLiteral("arch.iso"));
    QCOMPARE(download.value(QStringLiteral("progress")).toDouble(), 0.4891);
    for (const char *key : {"meta", "fact", "caption", "sentence"})
        QVERIFY2(download.value(QLatin1String(key)).isString(), key);
    QVERIFY(!download.value(QStringLiteral("fact")).toString().isEmpty());
    QVERIFY(!download.value(QStringLiteral("sentence")).toString().isEmpty());
    QCOMPARE(status.value(QStringLiteral("landed")).toArray().size(), 0);
    const QJsonObject ask = status.value(QStringLiteral("ask")).toObject();
    QCOMPARE(ask.value(QStringLiteral("open")).toBool(), false);
    QCOMPARE(ask.value(QStringLiteral("words")).toString(), QString());
    QCOMPARE(ask.value(QStringLiteral("since")).toInteger(), qint64(0));
    const QJsonObject skin = status.value(QStringLiteral("skin")).toObject();
    QCOMPARE(skin.value(QStringLiteral("name")).toString(), QStringLiteral("omarchy"));
    QCOMPARE(skin.value(QStringLiteral("path")).toString(), QString());
    const QJsonArray categories = status.value(QStringLiteral("categories")).toArray();
    QCOMPARE(categories.size(), 1);
    QCOMPARE(categories.first().toObject().value(QStringLiteral("savePath")).toString(),
             QStringLiteral("/srv/data/linux"));
    const QJsonObject add = status.value(QStringLiteral("add")).toObject();
    QVERIFY(add.value(QStringLiteral("savePath")).isString());
    QVERIFY(add.value(QStringLiteral("autoTmm")).isBool());
    QVERIFY(add.value(QStringLiteral("category")).isString());
    QVERIFY(status.value(QStringLiteral("downloads")).isArray());
}

void TestStatusWriter::isPrivateToTheUser()
{
    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);

    const QFileInfo file(statusPath());
    QCOMPARE(file.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther |
                                   QFileDevice::WriteGroup | QFileDevice::WriteOther),
             QFileDevice::Permissions());
    QVERIFY(file.permissions().testFlag(QFileDevice::ReadOwner));
    const QFileInfo dir(file.absolutePath());
    QCOMPARE(dir.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther |
                                  QFileDevice::ExeGroup | QFileDevice::ExeOther),
             QFileDevice::Permissions());
    QVERIFY(!QFile::exists(statusPath() + QStringLiteral(".tmp")));
}

void TestStatusWriter::neverWritesASecret()
{
    // A client signed in with a key, as the app's is; the writer never sees the client, but
    // nothing reachable from the engine may leak into the file either.
    const QString strictKey = qEnvironmentVariable("QBT_STRICT_API_KEY");
    const QString key = strictKey.isEmpty() ? kFakeKey : strictKey;
    QbtEngine client;
    client.setBaseUrl(QUrl(QStringLiteral("http://127.0.0.1:9")));
    client.setApiKey(key);
    SyncEngine engine;
    engine.setClient(&client);
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate());

    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);
    writer.setServerError(QStringLiteral("401 unauthorised"));

    QFile file(statusPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    QVERIFY(!bytes.isEmpty());
    QVERIFY(!bytes.contains(key.toUtf8()));
    QVERIFY(!bytes.contains(kFakePassword.toUtf8()));
    QVERIFY(!bytes.contains("admin"));
    QVERIFY(!bytes.contains("Bearer"));
}

void TestStatusWriter::readerNeverSeesAPartialFile()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    // A large document, so a torn write would be easy to catch.
    QJsonObject data = fullUpdate();
    QJsonObject categories;
    for (int i = 0; i < 400; ++i) {
        const QString name = QStringLiteral("category-with-a-long-name-%1").arg(i);
        categories.insert(name,
                          QJsonObject{{QStringLiteral("name"), name},
                                      {QStringLiteral("savePath"),
                                       QStringLiteral("/srv/a/rather/long/path/") + name}});
    }
    data.insert(QStringLiteral("categories"), categories);
    qbtfeed::demo(engine, data);

    StatusWriter writer;
    // No heartbeat during the test: every write is one this test asked for.
    writer.setIntervals(0, 3600000);
    startWriter(writer, engine);
    const int writesBefore = writer.writeCount();

    // A reader thread reads the file nonstop while the writer replaces it a fixed number of
    // times. Counts, not a time budget (#99): each write waits for its `written`, and the next
    // starts only once the reader has read the file again, so on any machine, however slow,
    // every write lands between two of the reader's reads.
    std::atomic<bool> stop{false};
    std::atomic<int> reads{0};
    std::atomic<int> torn{0};
    const QString path = statusPath();
    std::thread reader([&]() {
        while (!stop.load()) {
            bool ok = false;
            readStatus(path, &ok);
            if (!ok)
                ++torn;
            ++reads;
            std::this_thread::yield();
        }
    });
    // A failed check returns early: the reader still stops and is joined.
    const auto joinReader = qScopeGuard([&]() {
        stop = true;
        reader.join();
    });

    constexpr int kWrites = 100;
    QSignalSpy written(&writer, &StatusWriter::written);
    bool shown = true;
    for (int i = 0; i < kWrites; ++i) {
        // The mechanism, checked without racing anything: a reader that opened the file
        // before a write still reads the whole previous document after it. Only a file
        // written aside and renamed into place does that; one rewritten in place would hand
        // the held reader the new bytes, or a truncated file.
        QFile before(path);
        QVERIFY(before.open(QIODevice::ReadOnly));
        const QByteArray previous = before.readAll();
        QFile held(path);
        QVERIFY(held.open(QIODevice::ReadOnly));

        const int readsAtWrite = reads.load();
        shown = !shown;
        writer.setWindowShown(shown);
        QVERIFY(written.count() > i || written.wait(5000));
        QCOMPARE(written.count(), i + 1);

        QCOMPARE(held.readAll(), previous);
        bool ok = false;
        const QJsonObject now = readStatus(path, &ok);
        QVERIFY(ok);
        QCOMPARE(now.value(QStringLiteral("app")).toObject().value(QStringLiteral("window")),
                 QJsonValue(shown ? QStringLiteral("shown") : QStringLiteral("hidden")));
        QTRY_VERIFY_WITH_TIMEOUT(reads.load() > readsAtWrite, 5000);
    }
    QCOMPARE(writer.writeCount() - writesBefore, kWrites);
    QVERIFY2(reads.load() >= kWrites, qPrintable(QString::number(reads.load())));
    QCOMPARE(torn.load(), 0);
}

void TestStatusWriter::changesAreRateLimited()
{
    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(200, 100000);
    startWriter(writer, engine);
    const int before = writer.writeCount();

    QElapsedTimer clock;
    clock.start();
    int round = 0;
    while (clock.elapsed() < 1000) {
        writer.setServerError(QStringLiteral("refused %1").arg(++round));
        QTest::qWait(10);
    }
    QTest::qWait(250);
    const int writes = writer.writeCount() - before;
    QVERIFY2(writes >= 4 && writes <= 7, qPrintable(QString::number(writes)));
    // The last change still landed.
    QCOMPARE(readStatus(statusPath())
                 .value(QStringLiteral("server"))
                 .toObject()
                 .value(QStringLiteral("error"))
                 .toString(),
             QStringLiteral("refused %1").arg(round));
}

void TestStatusWriter::idleWritesAHeartbeat()
{
    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 200);
    startWriter(writer, engine);
    const qint64 firstT = readStatus(statusPath()).value(QStringLiteral("t")).toInteger();
    const int before = writer.writeCount();
    // Counted against the time that passed, not a fixed window: a starved CI runner skips
    // timer fires (Qt does not catch them up), and once wrote 3 where 1.1 s promised 4.
    QElapsedTimer clock;
    clock.start();
    QTRY_VERIFY_WITH_TIMEOUT(writer.writeCount() - before >= 4, 5000);
    const qint64 elapsed = clock.elapsed();
    const int writes = writer.writeCount() - before;
    // Never faster than one write per 200 ms heartbeat, give or take the one in flight.
    QVERIFY2(writes <= elapsed / 200 + 2,
             qPrintable(QStringLiteral("%1 writes in %2 ms").arg(writes).arg(elapsed)));
    QVERIFY(readStatus(statusPath()).value(QStringLiteral("t")).toInteger() >= firstT);

    // Without a change and with a long heartbeat, nothing is written.
    writer.setIntervals(0, 100000);
    QTest::qWait(300);
    const int quiet = writer.writeCount();
    QTest::qWait(1200);
    QCOMPARE(writer.writeCount(), quiet);
}

void TestStatusWriter::unreachableServer()
{
    SyncEngine engine;
    qbtfeed::demo(engine, fullUpdate());
    engine.globalState()->setConnected(false);
    engine.globalState()->setRetryInSeconds(7);
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);
    QSignalSpy written(&writer, &StatusWriter::written);
    writer.setServerError(QStringLiteral("connection refused"));
    QVERIFY(written.wait(2000));

    const QJsonObject status = readStatus(statusPath());
    const QJsonObject server = status.value(QStringLiteral("server")).toObject();
    QCOMPARE(server.value(QStringLiteral("reachable")).toBool(), false);
    QCOMPARE(server.value(QStringLiteral("error")).toString(),
             QStringLiteral("connection refused"));
    QCOMPARE(server.value(QStringLiteral("retryIn")).toInt(), 7);
    QCOMPARE(status.value(QStringLiteral("reachable")).toString(), QStringLiteral("disconnected"));
    QCOMPARE(
        status.value(QStringLiteral("speed")).toObject().value(QStringLiteral("dl")).toInteger(),
        qint64(0));
    // The last known lists stay.
    QCOMPARE(status.value(QStringLiteral("arriving")).toArray().size(), 1);
}

// #239: a newer build's engine is named in `server.engine` as servers.json spells it, so the
// widget can name it; Server::engineSpelling is what App hands the writer.
void TestStatusWriter::anEngineThisBuildDoesntKnowKeepsItsSpelling()
{
    bool parsed = false;
    const Server invented =
        Server::fromJson({{QStringLiteral("id"), QStringLiteral("srv-2")},
                          {QStringLiteral("name"), QStringLiteral("attic")},
                          {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:9091/")},
                          {QStringLiteral("engine"), QStringLiteral("Tixati")}},
                         &parsed);
    QVERIFY(parsed);
    QCOMPARE(invented.engine, EngineKind::Unknown);
    QCOMPARE(invented.engineSpelling(), QStringLiteral("Tixati"));
    const Server known =
        Server::fromJson({{QStringLiteral("id"), QStringLiteral("srv-3")},
                          {QStringLiteral("engine"), QStringLiteral("transmission")}});
    QCOMPARE(known.engineSpelling(), QStringLiteral("transmission"));
    QCOMPARE(Server::fromJson({{QStringLiteral("id"), QStringLiteral("srv-4")}}).engineSpelling(),
             QStringLiteral("qbittorrent")); // a v1 entry

    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);
    QSignalSpy written(&writer, &StatusWriter::written);
    writer.setServerEngine(invented.engineSpelling());
    QVERIFY(written.wait(2000));
    const QJsonObject server = readStatus(statusPath()).value(QStringLiteral("server")).toObject();
    QCOMPARE(server.value(QStringLiteral("engine")).toString(), QStringLiteral("Tixati"));
}

void TestStatusWriter::recentSurvivesARestart()
{
    {
        SyncEngine engine;
        StatusWriter writer;
        writer.setIntervals(0, 10000);
        writer.setPathMapper([](const QString &path) {
            return QString(path).replace(QStringLiteral("/srv/data"), QStringLiteral("/mnt/nas"));
        });
        startWriter(writer, engine);
        writer.addCompletion(QStringLiteral("cccc"),
                             QStringLiteral("fedora.iso"),
                             2048,
                             QStringLiteral("linux"),
                             QStringLiteral("/srv/data/fedora.iso"));
        // The seed console's list (C67 WT10: no longer in the status file).
        QVERIFY(!writer.snapshot().contains(QStringLiteral("recent")));
        const QJsonArray recent = writer.recent();
        QCOMPARE(recent.size(), 1);
        const QJsonObject entry = recent.first().toObject();
        QCOMPARE(entry.value(QStringLiteral("kind")).toString(), QStringLiteral("completed"));
        QCOMPARE(entry.value(QStringLiteral("path")).toString(),
                 QStringLiteral("/mnt/nas/fedora.iso"));
        QCOMPARE(entry.value(QStringLiteral("size")).toInteger(), qint64(2048));
        QCOMPARE(entry.value(QStringLiteral("category")).toString(), QStringLiteral("linux"));
        QVERIFY(entry.value(QStringLiteral("at")).isDouble());
        writer.removeFile();
    }
    const QJsonObject section = StateFile::readSection(QStringLiteral("status"));
    QCOMPARE(section.value(QStringLiteral("recent"))
                 .toObject()
                 .value(QStringLiteral("srv-1"))
                 .toArray()
                 .size(),
             1);

    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);
    QCOMPARE(writer.recent().size(), 1);
    // Another server has its own list.
    writer.setServer(QStringLiteral("srv-2"), QStringLiteral("nas"), QUrl());
    QCOMPARE(writer.recent().size(), 0);
}

void TestStatusWriter::milestonesFromTheSync()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);

    // The first full update sets the starting point: debian is at 0.8.
    qbtfeed::demo(engine, fullUpdate());
    QCOMPARE(writer.recent().size(), 0);

    qbtfeed::demo(engine,
                  partial({},
                          QJsonObject{{QStringLiteral("bbbb"),
                                       QJsonObject{{QStringLiteral("ratio"), 2.05}}}}));
    const QJsonArray recent = writer.recent();
    QCOMPARE(recent.size(), 2);
    const QJsonObject newest = recent.first().toObject();
    QCOMPARE(newest.value(QStringLiteral("kind")).toString(), QStringLiteral("milestone"));
    QCOMPARE(newest.value(QStringLiteral("ratio")).toInt(), 2);
    QCOMPARE(newest.value(QStringLiteral("name")).toString(), QStringLiteral("debian.iso"));
    QCOMPARE(newest.value(QStringLiteral("path")).toString(),
             QStringLiteral("/srv/data/debian.iso"));
    QCOMPARE(recent.at(1).toObject().value(QStringLiteral("ratio")).toInt(), 1);
}

// #36: the parts worked out from every torrent are kept while the torrents hold still, so
// an idle poll never walks the library; a change, a problem the log found or a new day works
// them out again.
void TestStatusWriter::idlePollsLeaveTheLibraryAlone()
{
    QDateTime current = QDateTime::fromSecsSinceEpoch(1'790'000'000);
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    writer.setClock([&current]() { return current; });
    startWriter(writer, engine);

    qbtfeed::demo(engine, fullUpdate());
    const QJsonObject first = writer.snapshot();
    const int builds = writer.torrentPartsBuilds();

    // Idle polls (the server's counters move, no torrent does) and a minute of writes.
    for (int i = 0; i < 20; ++i) {
        qbtfeed::demo(engine, partial(QJsonObject{{QStringLiteral("up_info_data"), 2000 + i}}));
        current = current.addSecs(3);
        writer.snapshot();
    }
    QCOMPARE(writer.torrentPartsBuilds(), builds);
    const QJsonObject idle = writer.snapshot();
    for (const char *key : {"sentence", "needsYou", "arriving", "landed"})
        QCOMPARE(idle.value(QLatin1String(key)), first.value(QLatin1String(key)));

    // A torrent moves: worked out once more, and the file shows it.
    qbtfeed::demo(engine,
                  partial({},
                          QJsonObject{{QStringLiteral("bbbb"),
                                       QJsonObject{{QStringLiteral("dlspeed"), 1'000'000}}}}));
    writer.snapshot();
    QCOMPARE(writer.torrentPartsBuilds(), builds + 1);
    writer.snapshot();
    QCOMPARE(writer.torrentPartsBuilds(), builds + 1);

    // The log finds a problem: arch.iso needs you now (C24 H2).
    engine.torrents()->setProblem(QStringLiteral("aaaa"),
                                  QVariantMap{{QStringLiteral("headline"), QStringLiteral("x")}});
    const QJsonObject troubled = writer.snapshot();
    QCOMPARE(writer.torrentPartsBuilds(), builds + 2);
    QCOMPARE(troubled.value(QStringLiteral("needsYou"))
                 .toObject()
                 .value(QStringLiteral("count"))
                 .toInt(),
             1);
    QCOMPARE(troubled.value(QStringLiteral("arriving")).toArray().size(), 0);

    // A new day starts landed today over.
    current = current.addDays(1);
    writer.snapshot();
    QCOMPARE(writer.torrentPartsBuilds(), builds + 3);
}

// DECISIONS C67 WT10: needs you (the count, three rows by name, with their fix), arriving (the
// three fastest downloads) and landed today (the three newest), each in the row's words.
void TestStatusWriter::needsYouArrivingAndLanded()
{
    const qint64 at = QDateTime::currentSecsSinceEpoch();
    QJsonObject torrents;
    const auto add = [&torrents](const QString &hash, QJsonObject t) { torrents.insert(hash, t); };
    for (const QString &name : {QStringLiteral("delta"),
                                QStringLiteral("alpha"),
                                QStringLiteral("Charlie"),
                                QStringLiteral("bravo")}) {
        QJsonObject t = torrentJson(name, 0.5, QStringLiteral("error"), 0);
        t.insert(QStringLiteral("dlspeed"), 0);
        add(QStringLiteral("e-") + name, t);
    }
    int speed = 1;
    for (const QString &name : {QStringLiteral("slow"),
                                QStringLiteral("fast"),
                                QStringLiteral("faster"),
                                QStringLiteral("fastest")}) {
        QJsonObject t = torrentJson(name, 0.25, QStringLiteral("downloading"), 0);
        t.insert(QStringLiteral("dlspeed"), speed * 1000);
        speed *= 10;
        add(QStringLiteral("d-") + name, t);
    }
    int ago = 4;
    for (const QString &name : {QStringLiteral("first"),
                                QStringLiteral("second"),
                                QStringLiteral("third"),
                                QStringLiteral("fourth")}) {
        QJsonObject t = torrentJson(name, 1.0, QStringLiteral("stalledUP"), 0.1);
        t.insert(QStringLiteral("completion_on"), at - ago--);
        add(QStringLiteral("l-") + name, t);
    }
    QJsonObject yesterday = torrentJson(QStringLiteral("old"), 1.0, QStringLiteral("stalledUP"), 1);
    yesterday.insert(QStringLiteral("completion_on"), at - 3 * 24 * 3600);
    add(QStringLiteral("l-old"), yesterday);

    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine,
                  QJsonObject{{QStringLiteral("rid"), 1},
                              {QStringLiteral("full_update"), true},
                              {QStringLiteral("server_state"), QJsonObject()},
                              {QStringLiteral("torrents"), torrents}});
    TorrentFilterModel filtered;
    filtered.setSourceModel(engine.torrents());
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    writer.setFilterModel(&filtered);
    writer.setPathMapper([](const QString &path) {
        return QString(path).replace(QStringLiteral("/srv/data"), QStringLiteral("/mnt/nas"));
    });
    startWriter(writer, engine);
    const QJsonObject status = writer.snapshot();

    const auto names = [](const QJsonArray &rows) {
        QStringList out;
        for (const QJsonValue &row : rows)
            out << row.toObject().value(QStringLiteral("name")).toString();
        return out;
    };
    const QJsonObject needsYou = status.value(QStringLiteral("needsYou")).toObject();
    QCOMPARE(needsYou.value(QStringLiteral("count")).toInt(), 4);
    const QJsonArray needRows = needsYou.value(QStringLiteral("rows")).toArray();
    QCOMPARE(names(needRows), QStringList({"alpha", "bravo", "Charlie"}));
    const QJsonObject need = needRows.first().toObject();
    QCOMPARE(need.value(QStringLiteral("hash")).toString(), QStringLiteral("e-alpha"));
    QCOMPARE(need.value(QStringLiteral("caption")).toString(), QStringLiteral("needs you"));
    for (const char *key : {"meta", "fact", "sentence", "fix", "fixWords"})
        QVERIFY2(need.value(QLatin1String(key)).isString(), key);
    QCOMPARE(need.value(QStringLiteral("fix")).toString().isEmpty(),
             need.value(QStringLiteral("fixWords")).toString().isEmpty());

    const QJsonArray arriving = status.value(QStringLiteral("arriving")).toArray();
    QCOMPARE(names(arriving), QStringList({"fastest", "faster", "fast"}));
    QCOMPARE(arriving.first().toObject().value(QStringLiteral("progress")).toDouble(), 0.25);

    const QJsonArray landed = status.value(QStringLiteral("landed")).toArray();
    QCOMPARE(names(landed), QStringList({"fourth", "third", "second"}));
    const QJsonObject newest = landed.first().toObject();
    QCOMPARE(newest.value(QStringLiteral("hash")).toString(), QStringLiteral("l-fourth"));
    QCOMPARE(newest.value(QStringLiteral("at")).toInteger(), at - 1);
    QCOMPARE(newest.value(QStringLiteral("path")).toString(), QStringLiteral("/mnt/nas/fourth"));
    QVERIFY(newest.value(QStringLiteral("meta")).isString());

    // The library's sentence says them, as the title bar does.
    const QString sentence = status.value(QStringLiteral("sentence")).toString();
    QVERIFY2(sentence.contains(QStringLiteral("4 need you")), qPrintable(sentence));
}

// DECISIONS C67 WT10: the jobs follow the downloads in `arriving`; `ask` and `skin` are what
// the App says.
void TestStatusWriter::jobsAskAndSkin()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate());
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);

    const QJsonObject move{{QStringLiteral("kind"), QStringLiteral("move")},
                           {QStringLiteral("job"), QStringLiteral("folder")},
                           {QStringLiteral("name"), QStringLiteral("films")},
                           {QStringLiteral("progress"), 0.52}};
    writer.setJobs(QJsonArray{move});
    writer.setAsk(true, QStringLiteral("An agent asks to recheck a torrent"), 1'789'346'580);
    const QJsonObject warm{{QStringLiteral("skin"), QStringLiteral("warm")},
                           {QStringLiteral("version"), 1},
                           {QStringLiteral("radius"), 3}};
    writer.setSkin(QStringLiteral("warm"), warm);
    QSignalSpy written(&writer, &StatusWriter::written);
    QVERIFY(written.wait(2000));

    const QJsonObject status = readStatus(statusPath());
    const QJsonArray arriving = status.value(QStringLiteral("arriving")).toArray();
    QCOMPARE(arriving.size(), 2);
    QCOMPARE(arriving.at(0).toObject().value(QStringLiteral("kind")).toString(),
             QStringLiteral("download"));
    QCOMPARE(arriving.at(1).toObject(), move);
    const QJsonObject ask = status.value(QStringLiteral("ask")).toObject();
    QCOMPARE(ask.value(QStringLiteral("open")).toBool(), true);
    QCOMPARE(ask.value(QStringLiteral("words")).toString(),
             QStringLiteral("An agent asks to recheck a torrent"));
    QCOMPARE(ask.value(QStringLiteral("since")).toInteger(), qint64(1'789'346'580));
    const QJsonObject skin = status.value(QStringLiteral("skin")).toObject();
    QCOMPARE(skin.value(QStringLiteral("name")).toString(), QStringLiteral("warm"));
    // C67 WT9 as built: the resolved skin.json beside the status file, 0600.
    const QString skinFile = m_runtime.filePath(QStringLiteral("omaseed/skin.json"));
    QCOMPARE(skin.value(QStringLiteral("path")).toString(), skinFile);
    QCOMPARE(writer.skinPath(), skinFile);
    QCOMPARE(readStatus(skinFile), warm);
    QCOMPARE(QFileInfo(skinFile).permissions() &
                 (QFileDevice::ReadGroup | QFileDevice::ReadOther | QFileDevice::WriteGroup |
                  QFileDevice::WriteOther),
             QFileDevice::Permissions());
    QVERIFY(!QFile::exists(skinFile + QStringLiteral(".tmp")));

    // Rewritten only when the skin changes: a status write alone leaves it be.
    QFile::remove(skinFile);
    writer.setSkin(QStringLiteral("warm"), warm);
    writer.setAsk(true, QStringLiteral("Another ask"), 1'789'346'581);
    QVERIFY(written.wait(2000));
    QVERIFY(!QFile::exists(skinFile));
    const QJsonObject console = omaseed::integration::SkinReader::resolvedJson(
        omaseed::integration::SkinReader::builtIn(QStringLiteral("console")));
    writer.setSkin(QStringLiteral("console"), console);
    QVERIFY(written.wait(2000));
    QCOMPARE(readStatus(skinFile), console);
    QCOMPARE(console.value(QStringLiteral("radius")).toInt(), 0);
    QCOMPARE(console.value(QStringLiteral("labels")).toObject().value(QStringLiteral("needsYou")),
             QJsonValue(QStringLiteral("要対応")));
    // A clean quit takes it away with the status file.
    writer.removeFile();
    QVERIFY(!QFile::exists(skinFile));

    // A closed ask says nothing more.
    writer.setAsk(false, QStringLiteral("stale"), 5);
    QCOMPARE(writer.snapshot().value(QStringLiteral("ask")).toObject(),
             QJsonObject({{QStringLiteral("open"), false},
                          {QStringLiteral("words"), QString()},
                          {QStringLiteral("since"), 0}}));
}

void TestStatusWriter::todaysDownloads()
{
    QTemporaryDir downloads;
    QVERIFY(downloads.isValid());
    QFile fixture(QStringLiteral(OMASEED_FIXTURES_DIR "/single_file_v1.torrent"));
    QVERIFY(fixture.open(QIODevice::ReadOnly));
    const QByteArray bytes = fixture.readAll();
    const auto put = [&](const QString &name, const QDateTime &when) {
        QFile file(downloads.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
        file.close();
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(when, QFileDevice::FileModificationTime));
    };
    put(QStringLiteral("today.torrent"), QDateTime::currentDateTime());
    put(QStringLiteral("old.torrent"), QDateTime::currentDateTime().addDays(-2));

    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    QStringList checked;
    writer.setLibraryCheck([&checked](const QString &v1, const QString &) {
        checked << v1;
        return true;
    });
    writer.setDownloadsFolder(downloads.path());
    startWriter(writer, engine);
    QTRY_COMPARE_WITH_TIMEOUT(
        writer.snapshot().value(QStringLiteral("downloads")).toArray().size(), 1, 3000);
    const QJsonObject file =
        writer.snapshot().value(QStringLiteral("downloads")).toArray().first().toObject();
    QCOMPARE(file.value(QStringLiteral("path")).toString(),
             downloads.filePath(QStringLiteral("today.torrent")));
    QVERIFY(!file.value(QStringLiteral("name")).toString().isEmpty());
    QVERIFY(file.value(QStringLiteral("size")).toInteger() > 0);
    QVERIFY(file.value(QStringLiteral("at")).isDouble());
    QCOMPARE(file.value(QStringLiteral("inLibrary")).toBool(), true);
    QVERIFY(!checked.isEmpty());
    QVERIFY(!file.contains(QStringLiteral("infoHashV1")));

    // A file the browser saves now shows up through the folder watch.
    put(QStringLiteral("another.torrent"), QDateTime::currentDateTime());
    QTRY_COMPARE_WITH_TIMEOUT(
        writer.snapshot().value(QStringLiteral("downloads")).toArray().size(), 2, 5000);
}

void TestStatusWriter::addCategoryFromState()
{
    StateFile::writeSection(QStringLiteral("widgetAdd"),
                            QJsonObject{{QStringLiteral("category"), QStringLiteral("films")}});
    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);
    QCOMPARE(writer.snapshot()
                 .value(QStringLiteral("add"))
                 .toObject()
                 .value(QStringLiteral("category"))
                 .toString(),
             QStringLiteral("films"));
    StateFile::writeSection(QStringLiteral("widgetAdd"),
                            QJsonObject{{QStringLiteral("category"), QStringLiteral("linux")}});
    writer.reloadAddCategory();
    QCOMPARE(writer.snapshot()
                 .value(QStringLiteral("add"))
                 .toObject()
                 .value(QStringLiteral("category"))
                 .toString(),
             QStringLiteral("linux"));
}

void TestStatusWriter::removedOnQuit()
{
    SyncEngine engine;
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);
    QVERIFY(QFile::exists(statusPath()));
    writer.removeFile();
    QVERIFY(!QFile::exists(statusPath()));
    // Nothing writes it back afterwards.
    writer.markDirty();
    QTest::qWait(100);
    QVERIFY(!QFile::exists(statusPath()));
}

void TestStatusWriter::neverStartedRemovesNothing()
{
    // Another omaseed's file (a demo quitting beside a real app) is left alone.
    QDir().mkpath(QFileInfo(statusPath()).absolutePath());
    QFile other(statusPath());
    QVERIFY(other.open(QIODevice::WriteOnly));
    other.write("{\"v\":2}");
    other.close();
    StatusWriter writer;
    writer.setPath(statusPath());
    writer.removeFile();
    QVERIFY(QFile::exists(statusPath()));
}

// docs/31 D12: the widget never asks qBittorrent, so the app writes the word, the end and
// whether a hand toggle set it: alt.kind, alt.until, alt.byHand.
void TestStatusWriter::altNamesTheSet()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate()); // alternative limits on
    omaseed::core::ServerPreferences preferences(nullptr);
    omaseed::core::AltSpeed alt;
    const QDate today = QDate::currentDate();
    alt.setClock([today]() { return QDateTime(today, QTime(15, 0)); });
    alt.setGlobalState(engine.globalState());
    alt.setPreferences(&preferences);
    preferences.setOffline({
        {QStringLiteral("dl_limit"), 0},
        {QStringLiteral("up_limit"), 1228800},
        {QStringLiteral("alt_dl_limit"), 0},
        {QStringLiteral("alt_up_limit"), 0},
        {QStringLiteral("scheduler_enabled"), true},
        {QStringLiteral("schedule_from_hour"), 23},
        {QStringLiteral("schedule_from_min"), 0},
        {QStringLiteral("schedule_to_hour"), 7},
        {QStringLiteral("schedule_to_min"), 0},
        {QStringLiteral("scheduler_days"), 0},
    });
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    writer.setAltSpeed(&alt);
    startWriter(writer, engine);

    bool ok = false;
    QJsonObject status = readStatus(statusPath(), &ok);
    QVERIFY(ok);
    QCOMPARE(status.value(QStringLiteral("v")).toInt(), 3);
    QJsonObject altJson = status.value(QStringLiteral("alt")).toObject();
    QCOMPARE(altJson.value(QStringLiteral("on")).toBool(), true);
    QCOMPARE(altJson.value(QStringLiteral("kind")).toString(), QStringLiteral("burst"));
    // On at 15:00 against a 23:00–07:00 schedule: a hand toggle, ended tomorrow at 07:00.
    QCOMPARE(altJson.value(QStringLiteral("until")).toString(), QStringLiteral("07:00"));
    QCOMPARE(altJson.value(QStringLiteral("byHand")).toBool(), true);

    // The set changes: the file follows.
    QSignalSpy written(&writer, &StatusWriter::written);
    preferences.apply({{QStringLiteral("alt_up_limit"), 10240}});
    QVERIFY(written.wait(2000));
    status = readStatus(statusPath(), &ok);
    altJson = status.value(QStringLiteral("alt")).toObject();
    QCOMPARE(altJson.value(QStringLiteral("kind")).toString(), QStringLiteral("turtle"));
}

// DECISIONS C36 M8: alt.pick, the preset in force (added within v2), beside alt.kind, which
// stays the set's comparison: off, turtle while the limits are on, burst while omaseed's
// burst is written over them; rewritten when the pick changes.
void TestStatusWriter::altNamesThePick()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate()); // alternative limits on
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);

    bool ok = false;
    const auto pick = [this, &ok]() {
        return readStatus(statusPath(), &ok)
            .value(QStringLiteral("alt"))
            .toObject()
            .value(QStringLiteral("pick"))
            .toString();
    };
    // Without the presets: the limits' state alone.
    QCOMPARE(pick(), QStringLiteral("turtle"));
    QVERIFY(ok);

    omaseed::core::ServerPreferences preferences(nullptr);
    preferences.setOffline(
        {{QStringLiteral("alt_dl_limit"), 0}, {QStringLiteral("alt_up_limit"), 2 * 1024 * 1024}});
    omaseed::core::AltPresets presets;
    presets.setPreferences(&preferences);
    presets.setGlobalState(engine.globalState());
    QSignalSpy written(&writer, &StatusWriter::written);
    writer.setAltPresets(&presets);
    // Nothing the file says changed: no write is owed, the next one says the same.
    QCOMPARE(writer.snapshot()
                 .value(QStringLiteral("alt"))
                 .toObject()
                 .value(QStringLiteral("pick"))
                 .toString(),
             QStringLiteral("turtle"));
    QCOMPARE(pick(), QStringLiteral("turtle"));

    // A burst found running on the server: the pick follows the presets.
    presets.setStore(QJsonObject{
        {QStringLiteral("public"),
         QJsonObject{
             {QStringLiteral("running"),
              QJsonObject{{QStringLiteral("turtleDl"), 300 * 1024},
                          {QStringLiteral("turtleUp"), 50 * 1024},
                          {QStringLiteral("dl"), 0},
                          {QStringLiteral("up"), 2 * 1024 * 1024},
                          // Ends in an hour: kept, not ended on the spot.
                          {QStringLiteral("until"),
                           QDateTime::currentDateTime().addSecs(3600).toString(Qt::ISODate)}}}}}});
    written.clear();
    presets.setServer(QStringLiteral("public"));
    QVERIFY(presets.burstOn());
    QVERIFY(written.wait(2000));
    QCOMPARE(pick(), QStringLiteral("burst"));
    // alt.kind is still the set against the normal one.
    QCOMPARE(readStatus(statusPath())
                 .value(QStringLiteral("alt"))
                 .toObject()
                 .value(QStringLiteral("kind"))
                 .toString(),
             QStringLiteral("alt"));

    // The limits go off: off.
    written.clear();
    qbtfeed::demo(engine, partial(QJsonObject{{QStringLiteral("use_alt_speed_limits"), false}}));
    QVERIFY(written.wait(2000));
    QCOMPARE(pick(), QStringLiteral("off"));
}

// DECISIONS C67 WT1, WT2 (added within v2): alt.limits (each preset's, all 0 until the
// server's preferences are read), alt.burstMinutes (the server's length) and alt.then (what a
// burst hands back to, from the schedule at its end).
void TestStatusWriter::altCarriesThePresets()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate());
    omaseed::core::ServerPreferences preferences(nullptr);
    omaseed::core::AltPresets presets;
    const QDateTime at(QDate(2026, 12, 8), QTime(22, 40));
    presets.setClock([at]() { return at; });
    presets.setPreferences(&preferences);
    presets.setGlobalState(engine.globalState());
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    writer.setAltPresets(&presets);
    startWriter(writer, engine);

    bool ok = false;
    const auto alt = [this, &ok]() {
        return readStatus(statusPath(), &ok).value(QStringLiteral("alt")).toObject();
    };
    const auto pair = [](qint64 dl, qint64 up) {
        return QJsonObject{{QStringLiteral("dl"), dl}, {QStringLiteral("up"), up}};
    };
    QJsonObject json = alt();
    QVERIFY(ok);
    QCOMPARE(json.value(QStringLiteral("limits")).toObject(),
             (QJsonObject{{QStringLiteral("off"), pair(0, 0)},
                          {QStringLiteral("turtle"), pair(0, 0)},
                          {QStringLiteral("burst"), pair(0, 0)}}));
    QCOMPARE(json.value(QStringLiteral("burstMinutes")).toInt(), 60);
    QCOMPARE(json.value(QStringLiteral("then")).toString(), QStringLiteral("normal"));

    QSignalSpy written(&writer, &StatusWriter::written);
    presets.setServer(QStringLiteral("public"));
    preferences.setOffline({
        {QStringLiteral("dl_limit"), 20 * 1024 * 1024},
        {QStringLiteral("up_limit"), -1},
        {QStringLiteral("alt_dl_limit"), 2 * 1024 * 1024},
        {QStringLiteral("alt_up_limit"), 500 * 1024},
        {QStringLiteral("scheduler_enabled"), true},
        {QStringLiteral("schedule_from_hour"), 23},
        {QStringLiteral("schedule_from_min"), 0},
        {QStringLiteral("schedule_to_hour"), 7},
        {QStringLiteral("schedule_to_min"), 0},
        {QStringLiteral("scheduler_days"), 0},
    });
    QVERIFY(written.wait(2000));
    json = alt();
    QCOMPARE(json.value(QStringLiteral("limits")).toObject(),
             (QJsonObject{
                 {QStringLiteral("off"), pair(20 * 1024 * 1024, 0)},
                 {QStringLiteral("turtle"), pair(2 * 1024 * 1024, 500 * 1024)},
                 {QStringLiteral("burst"), pair(0, omaseed::core::AltPresets::kDefaultBurstUp)}}));
    // An hour from 22:40 ends inside the 23:00–07:00 schedule.
    QCOMPARE(json.value(QStringLiteral("then")).toString(), QStringLiteral("turtle"));

    written.clear();
    presets.setBurstMinutes(0);
    QVERIFY(written.wait(2000));
    json = alt();
    QCOMPARE(json.value(QStringLiteral("burstMinutes")).toInt(), 0);
    QCOMPARE(json.value(QStringLiteral("then")).toString(), QStringLiteral("normal"));
}

// docs/33 §11 change 5 (D24, DECISIONS C13): `servers` and `menu`, added within v2. Without a
// menu both lists are present and empty (lists are always present); with one they follow it.
void TestStatusWriter::serversAndTheSharedMenu()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate());
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);

    bool ok = false;
    QJsonObject status = readStatus(statusPath(), &ok);
    QVERIFY(ok);
    QCOMPARE(status.value(QStringLiteral("v")).toInt(), 3);
    QVERIFY(status.value(QStringLiteral("servers")).isArray());
    QVERIFY(status.value(QStringLiteral("menu")).isArray());
    QVERIFY(status.value(QStringLiteral("menu")).toArray().isEmpty());

    omaseed::integration::BarMenu menu;
    menu.setServerAnswering(true);
    menu.setServers({{QStringLiteral("a"),
                      QStringLiteral("public"),
                      false,
                      QStringLiteral("ok"),
                      0,
                      1789346000,
                      QString()},
                     {QStringLiteral("b"),
                      QStringLiteral("private"),
                      true,
                      QStringLiteral("ok"),
                      4,
                      1789346600,
                      QString()}});
    QSignalSpy written(&writer, &StatusWriter::written);
    writer.setMenu(&menu);
    QVERIFY(written.wait(2000));
    status = readStatus(statusPath(), &ok);
    const QJsonArray servers = status.value(QStringLiteral("servers")).toArray();
    QCOMPARE(servers.size(), 2);
    const QJsonObject priv = servers.at(1).toObject();
    QCOMPARE(priv.value(QStringLiteral("id")).toString(), QStringLiteral("b"));
    QCOMPARE(priv.value(QStringLiteral("name")).toString(), QStringLiteral("private"));
    QCOMPARE(priv.value(QStringLiteral("current")).toBool(), true);
    QCOMPARE(priv.value(QStringLiteral("state")).toString(), QStringLiteral("ok"));
    QCOMPARE(priv.value(QStringLiteral("count")).toInt(), 4);
    QCOMPARE(priv.value(QStringLiteral("seen")).toInteger(), 1789346600);
    QCOMPARE(priv.value(QStringLiteral("reason")).toString(), QString());

    const QJsonArray rows = status.value(QStringLiteral("menu")).toArray();
    QStringList ids;
    for (const QJsonValue &row : rows)
        ids << row.toObject().value(QStringLiteral("id")).toString();
    QCOMPARE(ids,
             QStringList({QStringLiteral("servers"),
                          QStringLiteral("server:a"),
                          QStringLiteral("server:b"),
                          QStringLiteral("separator:servers"),
                          QStringLiteral("alt-speed"),
                          QStringLiteral("pause"),
                          QStringLiteral("separator:actions"),
                          QStringLiteral("add"),
                          QStringLiteral("settings"),
                          QStringLiteral("separator:quit"),
                          QStringLiteral("quit")}));
    const QJsonObject current = rows.at(2).toObject();
    QCOMPARE(current.value(QStringLiteral("kind")).toString(), QStringLiteral("radio"));
    QCOMPARE(current.value(QStringLiteral("checked")).toBool(), true);
    QCOMPARE(current.value(QStringLiteral("detail")).toString(), QStringLiteral("4 torrents"));
    // The widget's words: the shell's card style (docs/20 N2).
    QCOMPARE(rows.last().toObject().value(QStringLiteral("label")).toString(),
             QStringLiteral("Quit omaseed"));

    // A change in the menu is a change in the file.
    menu.setAltSpeed(true, QStringLiteral("alternative speed limits"), QStringLiteral("Alt"));
    QVERIFY(written.wait(2000));
    status = readStatus(statusPath(), &ok);
    const QJsonObject alt = status.value(QStringLiteral("menu")).toArray().at(4).toObject();
    QCOMPARE(alt.value(QStringLiteral("kind")).toString(), QStringLiteral("check"));
    QCOMPARE(alt.value(QStringLiteral("checked")).toBool(), true);
}

// DECISIONS C36 M10: `paused.count`, added within v2, is what Pause Torrents holds on the
// current server (0 when none, and without a hold at all), for Omarchy's menu's `when`.
void TestStatusWriter::pausedCountsTheHold()
{
    SyncEngine engine;
    engine.globalState()->setConnected(true);
    qbtfeed::demo(engine, fullUpdate());
    StatusWriter writer;
    writer.setIntervals(0, 10000);
    startWriter(writer, engine);

    bool ok = false;
    QJsonObject status = readStatus(statusPath(), &ok);
    QVERIFY(ok);
    QCOMPARE(
        status.value(QStringLiteral("paused")).toObject().value(QStringLiteral("count")).toInt(-1),
        0);

    omaseed::core::PauseHold hold;
    hold.setServer(QStringLiteral("a"));
    QSignalSpy written(&writer, &StatusWriter::written);
    writer.setPauseHold(&hold);
    // Nothing held: the same document, so no write.
    QCOMPARE(writer.snapshot()
                 .value(QStringLiteral("paused"))
                 .toObject()
                 .value(QStringLiteral("count"))
                 .toInt(-1),
             0);

    // A hold on another server is not this one's.
    hold.setStore(QJsonObject{
        {QStringLiteral("a"),
         QJsonObject{
             {QStringLiteral("hashes"), QJsonArray{QStringLiteral("aaa"), QStringLiteral("bbb")}}}},
        {QStringLiteral("b"),
         QJsonObject{{QStringLiteral("hashes"), QJsonArray{QStringLiteral("ccc")}}}},
    });
    QVERIFY(written.wait(2000));
    status = readStatus(statusPath(), &ok);
    QCOMPARE(
        status.value(QStringLiteral("paused")).toObject().value(QStringLiteral("count")).toInt(),
        2);
    hold.setServer(QStringLiteral("b"));
    QVERIFY(written.wait(2000));
    status = readStatus(statusPath(), &ok);
    QCOMPARE(
        status.value(QStringLiteral("paused")).toObject().value(QStringLiteral("count")).toInt(),
        1);
}

QTEST_GUILESS_MAIN(TestStatusWriter)
#include "tst_statuswriter.moc"
