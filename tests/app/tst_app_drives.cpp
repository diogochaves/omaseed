// DECISIONS C60 BZ1 wiring (#328, step A3): App reads the drives under the active torrents'
// folders every 5 s through DriveRead and shows them as `drives` and `slowDrive`, on the three
// engines' fakes. The disks are A1's fixture sysfs (tests/fixtures/drives/sys: dm-0 on a hard
// disk, sda; nvme0n1p2 an SSD) under a mountinfo of the test's own (/srv on dm-0, / on the SSD,
// /srv/share an nfs mount) and a diskstats the test rewrites between reads, on a fake clock.
// A server whose disks omaseed doesn't see lists nothing.

#include "FakeDeluge.hpp"
#include "FakeTransmission.hpp"
#include "SeesDisks.hpp"

#include "core/AgentAnswers.hpp"
#include "core/AgentText.hpp"
#include "core/GlobalState.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/EngineClient.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/DriveRead.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using omaseed::app::AgentService;
using omaseed::app::App;
using omaseed::app::DriveRead;
namespace Answers = omaseed::core::AgentAnswers;
namespace Text = omaseed::core::AgentText;
using omaseed::core::DriveKind;

namespace {

constexpr qint64 kGiB = 1024LL * 1024 * 1024;

/// The pretend machine's disks and the clock DriveRead reads them on.
class Disks
{
public:
    QTemporaryDir dir;
    qint64 now = 1000000;
    quint64 ticks = 0;   ///< sda's io_ticks
    quint64 writes = 0;  ///< sda's writes completed
    quint64 sectors = 0; ///< sda's sectors written

    Disks()
    {
        QFile mounts(dir.filePath(QStringLiteral("mountinfo")));
        if (mounts.open(QIODevice::WriteOnly))
            mounts.write("22 1 0:21 / / rw,relatime shared:1 - btrfs /dev/nvme0n1p2 rw,ssd\n"
                         "40 22 254:0 / /srv rw,relatime shared:20 - ext4 /dev/mapper/archive rw\n"
                         "42 40 0:50 / /srv/share rw,relatime shared:22 - nfs4 server:/export "
                         "rw\n");
        write();
    }

    void write()
    {
        QFile stats(dir.filePath(QStringLiteral("diskstats")));
        if (!stats.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return;
        stats.write(QStringLiteral("   8       0 sda 1200 5 96000 4000 %1 300 %2 98000 3 %3 "
                                   "102000 0 0 0 0 0 0\n"
                                   " 259       2 nvme0n1p2 4900 10 390000 880 7900 20 630000 "
                                   "1480 0 %4 2360 0 0 0 0 0 0\n")
                        .arg(writes)
                        .arg(sectors)
                        .arg(ticks)
                        .arg(ticks / 50)
                        .toUtf8());
    }

    /// Points `app`'s DriveRead at these disks and this clock, reading only when asked.
    void attach(App &app)
    {
        DriveKind::Sources sources;
        sources.sysRoot = QStringLiteral(OMASEED_FIXTURES_DIR "/drives/sys");
        sources.mountinfo = dir.filePath(QStringLiteral("mountinfo"));
        sources.diskstats = dir.filePath(QStringLiteral("diskstats"));
        sources.deviceOf = [](const QString &) { return QString(); }; // the mount line says
        sources.testRotational.clear();
        DriveRead *read = app.driveRead();
        read->setSources(sources);
        read->setClock([this]() { return now; });
        read->setInterval(std::chrono::hours(1));
    }

    /// Five seconds of `busy` % on the hard disk, writing `bytesPerSecond`, then one read.
    bool step(App &app, double busy, qint64 bytesPerSecond = 0)
    {
        now += 5000;
        ticks += quint64(5000 * busy / 100.0);
        writes += 100;
        sectors += quint64(bytesPerSecond * 5 / 512);
        write();
        return readOnce(app);
    }

    static bool readOnce(App &app)
    {
        DriveRead *read = app.driveRead();
        if (!QTest::qWaitFor([read]() { return !read->isReading(); }, 5000))
            return false;
        QSignalSpy done(read, &DriveRead::readDone);
        read->readNow();
        return done.size() > 0 || done.wait(5000);
    }
};

QVariantMap driveAt(const App &app, const QString &folder)
{
    for (const QVariant &drive : app.drives())
        if (drive.toMap().value(QStringLiteral("folder")).toString() == folder)
            return drive.toMap();
    return {};
}

QStringList foldersOf(const App &app)
{
    QStringList folders;
    for (const QVariant &drive : app.drives())
        folders.append(drive.toMap().value(QStringLiteral("folder")).toString());
    return folders;
}

QString hashOf(int i)
{
    return QStringLiteral("%1").arg(i, 40, 16, QLatin1Char('0'));
}

/// qBittorrent with a library chosen for the drives: 16 downloading on /srv (one of them saving
/// to the SSD with its incomplete folder on /srv), one queued, one checking, one moving there,
/// one seeding quietly there; one uploading on the SSD; one downloading on the nfs share; one
/// stopped. Queueing is off.
class Qbt
{
public:
    fakehttp::FakeServer server;
    QJsonObject prefs{{QStringLiteral("save_path"), QStringLiteral("/srv/torrents")},
                      {QStringLiteral("queueing_enabled"), false},
                      {QStringLiteral("max_active_downloads"), 3}};
    QStringList downloading;

    Qbt()
    {
        server.setHandler([this](const fakehttp::Recorded &request, int) {
            QByteArray body = "Ok.";
            if (request.target.startsWith("/api/v2/app/version"))
                body = "v5.1.0";
            else if (request.target.startsWith("/api/v2/app/webapiVersion"))
                body = "2.11.4";
            else if (request.target.startsWith("/api/v2/app/preferences"))
                body = QJsonDocument(prefs).toJson(QJsonDocument::Compact);
            else if (request.target.startsWith("/api/v2/sync/maindata"))
                body = QJsonDocument(maindata()).toJson(QJsonDocument::Compact);
            return fakehttp::httpResponse(200, "OK", body);
        });
    }

    QJsonObject maindata()
    {
        QJsonObject torrents;
        int n = 0;
        const auto add = [&](const QString &state,
                             const QString &savePath,
                             const QString &downloadPath = QString(),
                             qint64 dl = 0,
                             qint64 up = 0) {
            const QString hash = hashOf(++n);
            torrents.insert(hash,
                            QJsonObject{{QStringLiteral("name"), QStringLiteral("t%1").arg(n)},
                                        {QStringLiteral("state"), state},
                                        {QStringLiteral("save_path"), savePath},
                                        {QStringLiteral("download_path"), downloadPath},
                                        {QStringLiteral("dlspeed"), dl},
                                        {QStringLiteral("upspeed"), up},
                                        {QStringLiteral("size"), 1000 * n},
                                        {QStringLiteral("amount_left"), 10}});
            return hash;
        };
        downloading.clear();
        for (int i = 0; i < 15; ++i)
            downloading << add(
                QStringLiteral("downloading"), QStringLiteral("/srv/torrents"), QString(), 1000);
        downloading << add(QStringLiteral("downloading"),
                           QStringLiteral("/home/d"),
                           QStringLiteral("/srv/incoming"),
                           1000);
        downloading << add(QStringLiteral("queuedDL"), QStringLiteral("/srv/torrents"));
        add(QStringLiteral("checkingUP"), QStringLiteral("/srv/torrents")); // t18: size 18000
        add(QStringLiteral("moving"), QStringLiteral("/srv/torrents"));
        add(QStringLiteral("stalledUP"), QStringLiteral("/srv/torrents"));
        add(QStringLiteral("uploading"), QStringLiteral("/home/d"), QString(), 0, 500);
        add(QStringLiteral("downloading"), QStringLiteral("/srv/share/x"), QString(), 1000);
        add(QStringLiteral("stoppedDL"), QStringLiteral("/srv/torrents"));
        downloading.sort();
        return {
            {QStringLiteral("rid"), 1},
            {QStringLiteral("full_update"), true},
            {QStringLiteral("server_state"),
             QJsonObject{{QStringLiteral("free_space_on_disk"), 1500 * kGiB},
                         {QStringLiteral("connection_status"), QStringLiteral("connected")},
                         {QStringLiteral("queueing"), false}}},
            {QStringLiteral("torrents"), torrents},
        };
    }
};

/// Transmission's recorded library, moved under /srv: one downloading, a magnet fetching its
/// metadata, one seeding with an upload going, one checking. Its download queue: on, 5 at once (the
/// recording's session).
class Transmission
{
public:
    fakehttp::FakeServer server;
    faketransmission::FakeTransmission wire;
    faketransmission::PollAnswers library;

    Transmission()
    {
        for (QJsonObject &t : library.torrents) {
            QString dir = t.value(QStringLiteral("download_dir")).toString();
            dir.replace(QStringLiteral("/srv/transmission"), QStringLiteral("/srv"));
            t.insert(QStringLiteral("download_dir"), dir);
        }
        library.sessionGet.insert(QStringLiteral("download_dir"), QStringLiteral("/srv/downloads"));
        library.byHash(QStringLiteral("69d539c673763be3e41ba688df820be7657f1c91"))
            .insert(QStringLiteral("rate_upload"), 2000);
        QJsonObject &empty =
            library.byHash(QStringLiteral("2b86112ae20c6ca831cbfb3e4333c8acc6d21088"));
        empty.insert(QStringLiteral("status"), 4);
        empty.insert(QStringLiteral("rate_download"), 3000);
        QJsonObject &checking =
            library.byHash(QStringLiteral("475ad2787551903b6374cb9358f285cbe6fd8c21"));
        checking.insert(QStringLiteral("status"), 2);
        checking.insert(QStringLiteral("error"), 0);
        checking.insert(QStringLiteral("error_string"), QString());
        server.setHandler(wire.handler());
        wire.answer = [this](const QString &method, const QJsonObject &params) {
            return library.answer(method, params);
        };
    }

    QUrl url() const
    {
        QUrl url = server.url();
        url.setPath(QStringLiteral("/transmission/web/"));
        return url;
    }
};

/// Deluge's recorded library, under /srv already as the recording has it: one downloading, one
/// queued, a magnet fetching its metadata; its active downloading limit is 3.
class Deluge
{
public:
    fakehttp::FakeServer server;
    fakedeluge::FakeDeluge web;
    fakedeluge::RecordedDeluge recorded;

    Deluge()
    {
        server.setHandler(web.handler());
        web.answer = [this](const QString &method, const QJsonArray &params) {
            return recorded.answer(method, params);
        };
    }

    QUrl url() const
    {
        QUrl url = server.url();
        url.setPath(QStringLiteral("/"));
        return url;
    }
};

} // namespace

class TestAppDrives : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void qbittorrentsHardDiskIsSaturated();
    void transmissionsDrivesInItsQueueWords();
    void delugesDrivesInItsQueueWords();
    void aServerWhoseDisksArentSeenListsNothing();
    void statusSaysTheDrivesAndWhySlow();
    void aSilentServerOnASaturatedDriveSaysIt();

private:
    std::unique_ptr<QTemporaryDir> m_home;
};

void TestAppDrives::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->path().toUtf8());
}

void TestAppDrives::cleanup()
{
    qunsetenv("OMASEED_SERVER_URL");
    qunsetenv("OMASEED_SERVER_ENGINE");
    qunsetenv("OMASEED_PASSWORD");
    m_home.reset();
}

// BZ1: each drive under an active torrent, by its mount point; downloading at the incomplete
// folder while it is used, queued ones too; the nfs share never; BZ2 saturated at 96 % with
// downloads there; the card's words in qBittorrent's (queueing off) and "show the N"'s hashes.
void TestAppDrives::qbittorrentsHardDiskIsSaturated()
{
    Qbt qbt;
    Disks disks;
    App app;
    disks.attach(app);
    qputenv("OMASEED_SERVER_URL", qbt.server.url().toString().toUtf8());
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 23; }, 5000));
    QVERIFY(QTest::qWaitFor([&app]() { return app.queueingNow().has_value(); }, 5000));
    QVERIFY(seesdisks::seeTheDisks(app));
    QVERIFY(app.driveRead()->isRunning());

    QSignalSpy changed(&app, &App::drivesChanged);
    for (int i = 0; i < 7; ++i)
        QVERIFY(disks.step(app, 96, 40000));
    QVERIFY(changed.size() > 0);

    QCOMPARE(foldersOf(app), (QStringList{QStringLiteral("/"), QStringLiteral("/srv")}));
    const QVariantMap hdd = driveAt(app, QStringLiteral("/srv"));
    QCOMPARE(hdd.value(QStringLiteral("kind")).toString(), QStringLiteral("hdd"));
    QCOMPARE(hdd.value(QStringLiteral("busy")).toInt(), 96);
    QCOMPARE(hdd.value(QStringLiteral("saturated")).toBool(), true);
    QCOMPARE(hdd.value(QStringLiteral("downloading")).toInt(), 17);
    QCOMPARE(hdd.value(QStringLiteral("checking")).toInt(), 1);
    QCOMPARE(hdd.value(QStringLiteral("checkingBytes")).toLongLong(), 18000);
    QCOMPARE(hdd.value(QStringLiteral("moving")).toInt(), 1);
    QCOMPARE(hdd.value(QStringLiteral("uploading")).toInt(), 0);
    QCOMPARE(hdd.value(QStringLiteral("writesPerSecond")).toInt(), 20);
    const QVariantMap ssd = driveAt(app, QStringLiteral("/"));
    QCOMPARE(ssd.value(QStringLiteral("kind")).toString(), QStringLiteral("ssd"));
    QCOMPARE(ssd.value(QStringLiteral("saturated")).toBool(), false);
    QCOMPARE(ssd.value(QStringLiteral("uploading")).toInt(), 1);
    QCOMPARE(ssd.value(QStringLiteral("downloading")).toInt(), 0);

    const QVariantMap slow = app.slowDrive();
    QCOMPARE(slow.value(QStringLiteral("folder")).toString(), QStringLiteral("/srv"));
    QCOMPARE(slow.value(QStringLiteral("busy")).toInt(), 96);
    QCOMPARE(slow.value(QStringLiteral("hashes")).toStringList(), qbt.downloading);
    QCOMPARE(slow.value(QStringLiteral("queueWords")).toString(),
             QStringLiteral("queueing is off: every torrent downloads at once"));
    const QString sentence = slow.value(QStringLiteral("sentence")).toString();
    QVERIFY2(sentence.startsWith(QStringLiteral("/srv is 96 % busy: 17 downloading at once")),
             qPrintable(sentence));
    QVERIFY2(sentence.endsWith(QStringLiteral("; queueing is off.")), qPrintable(sentence));
    QVERIFY(!slow.value(QStringLiteral("wayOut")).toString().isEmpty());
    QVERIFY(
        slow.value(QStringLiteral("figures")).toString().startsWith(QStringLiteral("20 writes/s")));
    QCOMPARE(slow.value(QStringLiteral("somethingElse")).toBool(), false);
    const QVariantList ways = slow.value(QStringLiteral("ways")).toList();
    QCOMPARE(ways.size(), 2);
    QCOMPARE(ways.at(0).toMap().value(QStringLiteral("way")).toString(),
             QStringLiteral("queueing"));
    QCOMPARE(ways.at(0).toMap().value(QStringLiteral("count")).toInt(), 15);
    QCOMPARE(ways.at(1).toMap().value(QStringLiteral("way")).toString(),
             QStringLiteral("stop-downloads"));
    QCOMPARE(ways.at(1).toMap().value(QStringLiteral("count")).toInt(), 17);
    QVERIFY(app.driveRead()->whySlow().has_value());
    QCOMPARE(app.driveRead()->driveOf(QStringLiteral("/srv/incoming")), QStringLiteral("/srv"));

    // BZ2: a minute under 70 % clears it; the drive stays listed while torrents are active.
    for (int i = 0; i < 14; ++i)
        QVERIFY(disks.step(app, 20, 40000));
    QVERIFY(app.slowDrive().isEmpty());
    QCOMPARE(driveAt(app, QStringLiteral("/srv")).value(QStringLiteral("saturated")).toBool(),
             false);
    app.engine()->stop();
}

// Transmission: its torrents' download_dir under /srv, its download queue's words (C54 QD4,
// A2's handoff: filled from its session's download_queue_size).
void TestAppDrives::transmissionsDrivesInItsQueueWords()
{
    Transmission daemon;
    Disks disks;
    App app;
    disks.attach(app);
    qputenv("OMASEED_SERVER_URL", daemon.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_ENGINE", "transmission");
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 4; }, 5000));
    QVERIFY(seesdisks::seeTheDisks(app));
    QVERIFY(QTest::qWaitFor(
        [&app]() {
            const auto queueing = app.queueingNow();
            return queueing && queueing->downloads.has_value();
        },
        5000));
    QCOMPARE(app.queueingNow()->on, true);
    QCOMPARE(*app.queueingNow()->downloads, 5);

    for (int i = 0; i < 7; ++i)
        QVERIFY(disks.step(app, 95, 20000));
    QCOMPARE(foldersOf(app), QStringList{QStringLiteral("/srv")});
    const QVariantMap hdd = driveAt(app, QStringLiteral("/srv"));
    // The magnet still fetching its metadata writes nothing there yet: not counted.
    QCOMPARE(hdd.value(QStringLiteral("downloading")).toInt(), 1);
    QCOMPARE(hdd.value(QStringLiteral("checking")).toInt(), 1);
    QCOMPARE(hdd.value(QStringLiteral("checkingBytes")).toLongLong(), 24576);
    QCOMPARE(hdd.value(QStringLiteral("uploading")).toInt(), 1);
    QCOMPARE(hdd.value(QStringLiteral("saturated")).toBool(), true);
    const QVariantMap slow = app.slowDrive();
    QCOMPARE(slow.value(QStringLiteral("queueWords")).toString(),
             QStringLiteral("Transmission's download queue lets 5 download at once"));
    QCOMPARE(slow.value(QStringLiteral("hashes")).toStringList(),
             QStringList{QStringLiteral("2b86112ae20c6ca831cbfb3e4333c8acc6d21088")});
    app.engine()->stop();
}

// Deluge: its save_path under /srv, its active downloading limit as the queue.
void TestAppDrives::delugesDrivesInItsQueueWords()
{
    Deluge deluge;
    // The recording's folders are under /srv/deluge already.
    Disks disks;
    App app;
    disks.attach(app);
    qputenv("OMASEED_SERVER_URL", deluge.url().toString().toUtf8());
    qputenv("OMASEED_SERVER_ENGINE", "deluge");
    qputenv("OMASEED_PASSWORD", deluge.web.password.toUtf8());
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 6; }, 5000));
    QVERIFY(seesdisks::seeTheDisks(app));
    QVERIFY(QTest::qWaitFor(
        [&app]() {
            const auto queueing = app.queueingNow();
            return queueing && queueing->downloads.has_value();
        },
        5000));
    QCOMPARE(*app.queueingNow()->downloads, 3);

    for (int i = 0; i < 7; ++i)
        QVERIFY(disks.step(app, 99, 20000));
    QCOMPARE(foldersOf(app), QStringList{QStringLiteral("/srv")});
    const QVariantMap hdd = driveAt(app, QStringLiteral("/srv"));
    // One downloading and one queued; the magnet fetching its metadata isn't counted.
    QCOMPARE(hdd.value(QStringLiteral("downloading")).toInt(), 2);
    QVERIFY(!app.slowDrive()
                 .value(QStringLiteral("hashes"))
                 .toStringList()
                 .contains(QStringLiteral("a4f76fd25afb6b9952fa7709154af943f91a793f")));
    QCOMPARE(hdd.value(QStringLiteral("saturated")).toBool(), true);
    QCOMPARE(app.slowDrive().value(QStringLiteral("queueWords")).toString(),
             QStringLiteral("Deluge lets 3 download at once (active downloading)"));
    app.engine()->stop();
}

// BZ1: never a server whose disks omaseed can't see (tests/SeesDisks.hpp's calibration fails:
// this machine reads another free space at the default folder). Nothing runs, nothing listed.
void TestAppDrives::aServerWhoseDisksArentSeenListsNothing()
{
    Qbt qbt;
    Disks disks;
    App app;
    disks.attach(app);
    app.setStorageReaderForTests([](const QString &) {
        omaseed::core::StorageReading reading;
        reading.valid = true;
        reading.exists = true;
        reading.bytesFree = 3 * kGiB; // the server says 1500 GiB
        reading.bytesTotal = 10 * kGiB;
        reading.rootPath = QStringLiteral("/");
        return reading;
    });
    qputenv("OMASEED_SERVER_URL", qbt.server.url().toString().toUtf8());
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 23; }, 5000));
    QVERIFY(QTest::qWaitFor([&app]() { return app.engine()->globalState()->freeSpaceOnDisk() > 0; },
                            5000));
    QVERIFY(!app.freeSpaceProbe().seesServerDisks());
    QVERIFY(!app.driveRead()->isRunning());
    for (int i = 0; i < 3; ++i)
        QVERIFY(disks.step(app, 99, 40000));
    QVERIFY(app.drives().isEmpty());
    QVERIFY(app.slowDrive().isEmpty());
    app.engine()->stop();
}

// C60 BZ8: status --json gains drives[] (what the window reads) and whySlow (its card's
// words, the counts, the queueing, the ways); plain status a yellow "Slow:" and "Way out:".
void TestAppDrives::statusSaysTheDrivesAndWhySlow()
{
    Qbt qbt;
    Disks disks;
    App app;
    disks.attach(app);
    qputenv("OMASEED_SERVER_URL", qbt.server.url().toString().toUtf8());
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 23; }, 5000));
    QVERIFY(QTest::qWaitFor([&app]() { return app.queueingNow().has_value(); }, 5000));
    QVERIFY(seesdisks::seeTheDisks(app));
    AgentService service(&app);

    // Under 30 s of readings: listed, nothing slow yet.
    QVERIFY(disks.step(app, 96, 40000));
    QJsonObject status = QJsonDocument::fromJson(Answers::status(service.statusInput())).object();
    QJsonArray drives = status.value(QLatin1String("drives")).toArray();
    QCOMPARE(drives.size(), 2);
    QVERIFY(status.value(QLatin1String("whySlow")).isNull());
    QVERIFY(!Text::lines(status, {}).contains(QStringLiteral("Slow:")));

    for (int i = 0; i < 6; ++i)
        QVERIFY(disks.step(app, 96, 40000));
    status = QJsonDocument::fromJson(Answers::status(service.statusInput())).object();
    drives = status.value(QLatin1String("drives")).toArray();
    QCOMPARE(drives.size(), 2);
    const QJsonObject ssd = drives.at(0).toObject();
    QCOMPARE(ssd.value(QLatin1String("folder")).toString(), QStringLiteral("/"));
    QCOMPARE(ssd.value(QLatin1String("kind")).toString(), QStringLiteral("ssd"));
    QCOMPARE(ssd.value(QLatin1String("saturated")).toBool(), false);
    const QJsonObject hdd = drives.at(1).toObject();
    QCOMPARE(hdd.value(QLatin1String("folder")).toString(), QStringLiteral("/srv"));
    QCOMPARE(hdd.value(QLatin1String("kind")).toString(), QStringLiteral("hdd"));
    QCOMPARE(hdd.value(QLatin1String("busy")).toInt(), 96);
    QCOMPARE(hdd.value(QLatin1String("writesPerSecond")).toInt(), 20);
    QVERIFY(hdd.value(QLatin1String("mbPerSecond")).isDouble());
    QCOMPARE(hdd.value(QLatin1String("saturated")).toBool(), true);
    QCOMPARE(hdd.value(QLatin1String("torrents")).toObject(),
             (QJsonObject{{QStringLiteral("downloading"), 17},
                          {QStringLiteral("checking"), 1},
                          {QStringLiteral("moving"), 1},
                          {QStringLiteral("uploading"), 0}}));

    const QJsonObject why = status.value(QLatin1String("whySlow")).toObject();
    QCOMPARE(why.value(QLatin1String("folder")).toString(), QStringLiteral("/srv"));
    QCOMPARE(why.value(QLatin1String("busy")).toInt(), 96);
    QCOMPARE(why.value(QLatin1String("sentence")).toString(),
             app.slowDrive().value(QStringLiteral("sentence")).toString());
    QCOMPARE(why.value(QLatin1String("torrents")).toObject(),
             hdd.value(QLatin1String("torrents")).toObject());
    QCOMPARE(why.value(QLatin1String("queueing")).toObject().value(QLatin1String("on")).toBool(),
             false);
    QCOMPARE(why.value(QLatin1String("ways")).toArray(),
             (QJsonArray{QJsonObject{{QStringLiteral("way"), QStringLiteral("queueing")},
                                     {QStringLiteral("downloads"), 15}},
                         QJsonObject{{QStringLiteral("way"), QStringLiteral("stop-downloads")},
                                     {QStringLiteral("torrents"), 17},
                                     // BZ8 b.: the torrents "show the N" lists, for do stop.
                                     {QStringLiteral("hashes"),
                                      QJsonArray::fromStringList(qbt.downloading)},
                                     {QStringLiteral("more"), false}}}));
    QCOMPARE(app.slowDrive().value(QStringLiteral("hashes")).toStringList(), qbt.downloading);

    const QString text = Text::lines(status, {});
    QVERIFY2(text.contains(QStringLiteral("  Slow: /srv is 96 % busy: 17 downloading at once")),
             qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("  Way out: queueing on with a few active (do queueing "
                                          "on --downloads 15), or\n    stop the downloads there "
                                          "until the recheck ends (do stop).\n")),
             qPrintable(text));
    app.engine()->stop();
}

// C60 BZ7: a server that stops answering (a timeout, D11's waiting) while its default save
// folder's drive is saturated says "busy writing to FOLDER" once (the hero's headline, not
// again in its body, BZ7 b.; in status's problem line, read alone) and the dim line adds
// "FOLDER N % busy"; once the
// drive is quiet, D11's words exactly; refused, never.
void TestAppDrives::aSilentServerOnASaturatedDriveSaysIt()
{
    Qbt qbt;
    Disks disks;
    App app;
    disks.attach(app);
    qputenv("OMASEED_SERVER_URL", qbt.server.url().toString().toUtf8());
    using namespace std::chrono_literals;
    app.client()->setTimeout(300ms);
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 23; }, 5000));
    QVERIFY(seesdisks::seeTheDisks(app));
    for (int i = 0; i < 7; ++i)
        QVERIFY(disks.step(app, 96, 40000));
    QCOMPARE(app.driveRead()->defaultDrive()->folder, QStringLiteral("/srv"));
    QVERIFY(app.driveRead()->defaultDrive()->saturated);

    const auto problem = [&app]() {
        return app.serverProblem(app.globalState()->lastError(),
                                 app.globalState()->retryInSeconds(),
                                 app.globalState()->silentSeconds());
    };
    qbt.server.hold = true; // takes the connection, never answers: a timeout
    QVERIFY(QTest::qWaitFor([&app]() { return app.property("serverWaiting").toBool(); }, 8000));
    // The reads go on, the torrents as the last poll left them.
    QVERIFY(app.driveRead()->isRunning());
    QVERIFY(disks.step(app, 96, 40000));
    QVariantMap words = problem();
    QCOMPARE(words.value(QStringLiteral("kind")).toString(), QStringLiteral("waiting"));
    QCOMPARE(words.value(QStringLiteral("headline")).toString(),
             QStringLiteral("%1 isn't answering · busy writing to /srv").arg(app.serverName()));
    // BZ7 b.: the body under that headline doesn't repeat the drive, nor D11's guess.
    for (const char *key : {"line", "lineBase"}) {
        const QString line = words.value(QLatin1String(key)).toString();
        QVERIFY2(line.endsWith(QStringLiteral(" s. omaseed keeps asking.")), qPrintable(line));
        QVERIFY2(!line.contains(QStringLiteral("busy")), qPrintable(line));
    }
    // Read alone (status's problem), the line names it.
    QVERIFY2(words.value(QStringLiteral("lineAlone"))
                 .toString()
                 .contains(QStringLiteral(". It is busy writing to /srv. omaseed keeps asking.")),
             qPrintable(words.value(QStringLiteral("lineAlone")).toString()));
    QVERIFY2(
        words.value(QStringLiteral("retry")).toString().startsWith(QStringLiteral("waiting · ")),
        qPrintable(words.value(QStringLiteral("retry")).toString()));
    QVERIFY2(words.value(QStringLiteral("retry"))
                 .toString()
                 .endsWith(QStringLiteral(" s · /srv 96 % busy")),
             qPrintable(words.value(QStringLiteral("retry")).toString()));
    QCOMPARE(words.value(QStringLiteral("busyFolder")).toString(), QStringLiteral("/srv"));
    AgentService service(&app);
    const Answers::Server server = service.currentServer();
    QVERIFY(server.problem.has_value());
    QVERIFY(server.problem->headline.endsWith(QStringLiteral(" · busy writing to /srv")));
    QVERIFY2(server.problem->line.contains(
                 QStringLiteral(". It is busy writing to /srv. omaseed keeps asking.")),
             qPrintable(server.problem->line));

    // Quiet again (BZ2's minute under 70 %): D11's words exactly.
    for (int i = 0; i < 14; ++i)
        QVERIFY(disks.step(app, 20, 40000));
    QVERIFY(!app.driveRead()->defaultDrive()->saturated);
    words = problem();
    QCOMPARE(words.value(QStringLiteral("kind")).toString(), QStringLiteral("waiting"));
    QCOMPARE(words.value(QStringLiteral("headline")).toString(),
             QStringLiteral("%1 isn't answering").arg(app.serverName()));
    QVERIFY(words.value(QStringLiteral("line"))
                .toString()
                .contains(QStringLiteral("It may be busy writing to its disk.")));
    QVERIFY(!words.value(QStringLiteral("retry")).toString().contains(QStringLiteral("busy")));

    // Saturated again, but nothing listens any more: refused is unreachable, never busy.
    for (int i = 0; i < 7; ++i)
        QVERIFY(disks.step(app, 96, 40000));
    QVERIFY(app.driveRead()->defaultDrive()->saturated);
    qbt.server.close();
    QVERIFY(QTest::qWaitFor(
        [&problem]() {
            return problem().value(QStringLiteral("kind")).toString() ==
                   QLatin1String("unreachable");
        },
        8000));
    words = problem();
    QVERIFY(!words.value(QStringLiteral("headline")).toString().contains(QStringLiteral("busy")));
    QVERIFY(!words.value(QStringLiteral("line")).toString().contains(QStringLiteral("busy")));
    QVERIFY(words.value(QStringLiteral("busyFolder")).toString().isEmpty());
    app.engine()->stop();
}

QTEST_MAIN(TestAppDrives)
#include "tst_app_drives.moc"
