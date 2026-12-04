// DriveWatch (DECISIONS C60 BZ2, BZ5's words, BZ8's ways): busy over 30 s, the 90/70 edges and
// the minute's wait, hard disks only, and the words in each engine's queue terms.

#include "core/DriveWatch.hpp"
#include "ui/i18n/Translations.hpp"

#include <QCoreApplication>
#include <QTest>

using omaseed::core::DriveKind;
using omaseed::core::DriveLoad;
using omaseed::core::DriveReading;
using omaseed::core::DriveSample;
using omaseed::core::DriveWatch;
using omaseed::core::EngineKind;
using omaseed::core::SlowWay;
using omaseed::core::AgentAnswers::QueueingNow;

namespace {

const QString kFolder = QStringLiteral("/data/archive");

/// Feeds one drive readings every 5 s, each interval at a given busy %.
class Feeder
{
public:
    explicit Feeder(DriveWatch &watch, DriveKind::Kind kind = DriveKind::Kind::Hdd)
        : m_watch(watch)
        , m_kind(kind)
    {
        m_watch.observe(kFolder, m_kind, m_sample, m_load);
    }

    /// `count` readings of 5 s at `busy` %, `writes` writes and `bytes` written per second.
    void run(double busy, int count = 1, quint64 writes = 200, quint64 bytes = 3'500'000)
    {
        for (int i = 0; i < count; ++i) {
            m_sample.atMs += 5000;
            m_sample.ioTicksMs += quint64(busy * 50.0);
            m_sample.writes += writes * 5;
            m_sample.sectorsWritten += bytes * 5 / 512;
            m_watch.observe(kFolder, m_kind, m_sample, m_load);
        }
    }

    DriveReading reading() const { return *m_watch.drive(kFolder); }
    bool saturated() const { return reading().saturated; }

    DriveLoad m_load{.downloading = 312, .checking = 1, .checkingBytes = 0};
    DriveSample m_sample{.atMs = 1'000'000, .ioTicksMs = 0, .writes = 0, .sectorsWritten = 0};

private:
    DriveWatch &m_watch;
    DriveKind::Kind m_kind;
};

QueueingNow queueing(bool on, std::optional<int> downloads = std::nullopt)
{
    QueueingNow q;
    q.on = on;
    q.downloads = downloads;
    return q;
}

DriveReading saturatedReading(DriveLoad load, qint64 bytesPerSecond = 3'500'000)
{
    DriveReading reading;
    reading.folder = kFolder;
    reading.kind = DriveKind::Kind::Hdd;
    reading.busy = 98.4;
    reading.writesPerSecond = 214;
    reading.bytesPerSecond = bytesPerSecond;
    reading.saturated = true;
    reading.load = load;
    return reading;
}

} // namespace

class TestDriveWatch : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The %n words read as people read them (C41).
        QVERIFY(omaseed::i18n::installTranslations(QCoreApplication::instance()));
    }

    void busyAndFiguresOverThirtySeconds()
    {
        DriveWatch watch;
        Feeder feed(watch);
        QVERIFY(!feed.reading().busy); // one reading: nothing to compare
        feed.run(50, 2);
        QCOMPARE(*feed.reading().busy, 50.0);
        feed.run(50, 4);
        feed.run(100, 6); // the whole window now at 100: the older half has left it
        QCOMPARE(*feed.reading().busy, 100.0);
        QCOMPARE(feed.reading().writesPerSecond, 200.0);
        QVERIFY(qAbs(feed.reading().bytesPerSecond - 3'500'000) < 1000);
        QCOMPARE(feed.reading().mbPerSecond(), 3.3);
    }

    /// 89 % for as long as it lasts never saturates; 90 % does, after a whole 30 s.
    void onAtNinetyAfterThirtySeconds()
    {
        DriveWatch watch;
        Feeder low(watch);
        low.run(89, 40);
        QVERIFY(!low.saturated());
        QCOMPARE(low.reading().busyPercent(), 89);

        DriveWatch watch2;
        Feeder feed(watch2);
        feed.run(90, 5); // 25 s: not yet six readings
        QVERIFY(!feed.saturated());
        feed.run(90);
        QVERIFY(feed.saturated());
        QCOMPARE(feed.reading().saturatedSinceMs, feed.m_sample.atMs);
    }

    /// Dips that stay at 70 % or more ride it out; under 70 % it waits a full minute.
    void offAfterAMinuteUnderSeventy()
    {
        DriveWatch watch;
        Feeder feed(watch);
        feed.run(98, 6);
        QVERIFY(feed.saturated());
        feed.run(70, 20); // exactly 70 is not under it
        QVERIFY(feed.saturated());
        feed.run(69, 11); // 55 s under
        QVERIFY(feed.saturated());
        feed.run(75); // back over 70: the minute starts again
        feed.run(69, 11);
        QVERIFY(feed.saturated());
        feed.run(69); // 60 s
        QVERIFY(!feed.saturated());
        QCOMPARE(feed.reading().saturatedSinceMs, qint64(-1));
    }

    void offAtOnceWhenNothingDownloadsOrChecks()
    {
        DriveWatch watch;
        Feeder feed(watch);
        feed.run(98, 6);
        QVERIFY(feed.saturated());
        feed.m_load = DriveLoad{.uploading = 41};
        feed.run(98);
        QVERIFY(!feed.saturated());
    }

    /// A drive busy only with seeding stays quiet; agents still read its busy (BZ2).
    void seedingOnlyStaysQuiet()
    {
        DriveWatch watch;
        Feeder feed(watch);
        feed.m_load = DriveLoad{.uploading = 96};
        feed.run(100, 30);
        QVERIFY(!feed.saturated());
        QCOMPARE(feed.reading().busyPercent(), 100);
        QVERIFY(!watch.slowest());
    }

    /// On an SSD 100 % only means something was queued (BZ1): never saturated.
    void ssdNeverSaturated()
    {
        DriveWatch watch;
        Feeder feed(watch, DriveKind::Kind::Ssd);
        feed.run(100, 30);
        QVERIFY(!feed.saturated());
        QCOMPARE(feed.reading().busyPercent(), 100);
        QVERIFY(!watch.slowest());
    }

    void longSilenceStartsOver()
    {
        DriveWatch watch;
        Feeder feed(watch);
        feed.run(98, 5);
        feed.m_sample.atMs += 60'000; // the app slept
        feed.run(98);
        QVERIFY(!feed.saturated()); // the history began again from this reading
        feed.run(98, 5);
        QVERIFY(!feed.saturated());
        feed.run(98);
        QVERIFY(feed.saturated());
    }

    void slowestAndKeepOnly()
    {
        DriveWatch watch;
        const DriveLoad load{.downloading = 5};
        DriveSample a{.atMs = 0};
        DriveSample b{.atMs = 0};
        watch.observe(QStringLiteral("/data/a"), DriveKind::Kind::Hdd, a, load);
        watch.observe(QStringLiteral("/data/b"), DriveKind::Kind::Hdd, b, load);
        for (int i = 0; i < 6; ++i) {
            a.atMs += 5000;
            a.ioTicksMs += 4600;
            b.atMs += 5000;
            b.ioTicksMs += 4900;
            watch.observe(QStringLiteral("/data/a"), DriveKind::Kind::Hdd, a, load);
            watch.observe(QStringLiteral("/data/b"), DriveKind::Kind::Hdd, b, load);
        }
        QCOMPARE(watch.drives().size(), 2);
        QCOMPARE(watch.slowest()->folder, QStringLiteral("/data/b"));
        watch.keepOnly({QStringLiteral("/data/a")});
        QCOMPARE(watch.drives().size(), 1);
        QCOMPARE(watch.slowest()->folder, QStringLiteral("/data/a"));
    }

    /// The fixture library of the board's case: 312 downloads with queueing off, a recheck.
    void manyDownloadsQueueingOff()
    {
        DriveLoad load{.downloading = 312,
                       .checking = 1,
                       .checkingBytes = 412LL * 1024 * 1024 * 1024,
                       .uploading = 41,
                       .writingBytesPerSecond = 3'200'000};
        const auto why =
            DriveWatch::whySlow(saturatedReading(load), EngineKind::Qbittorrent, queueing(false));
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 312 downloading at "
                                "once, 1 rechecking (412 GB); queueing is off."));
        QCOMPARE(why.queueWords,
                 QStringLiteral("queueing is off: every torrent downloads at once"));
        QCOMPARE(why.wayOut,
                 QStringLiteral("Turn queueing on with a few active: 15 at a time keeps a hard "
                                "drive writing in long runs. Or stop the downloads there until "
                                "the recheck ends."));
        QCOMPARE(why.figures, QStringLiteral("214 writes/s · 3.34 MB/s"));
        QVERIFY(!why.somethingElse);
        QCOMPARE(why.ways,
                 (QList<SlowWay>{{QStringLiteral("queueing"), 15},
                                 {QStringLiteral("stop-downloads"), 312}}));
    }

    void qbittorrentQueueingOnHigh()
    {
        const DriveLoad load{
            .downloading = 120, .uploading = 9, .writingBytesPerSecond = 4'000'000};
        const auto why = DriveWatch::whySlow(
            saturatedReading(load, 4'300'000), EngineKind::Qbittorrent, queueing(true, 120));
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 120 downloading at "
                                "once; queueing is on, 120 downloads at once."));
        QCOMPARE(why.wayOut,
                 QStringLiteral("Lower Active at once: 15 at a time keeps a hard "
                                "drive writing in long runs."));
        QCOMPARE(why.ways.first(), (SlowWay{QStringLiteral("queueing"), 15}));
    }

    /// Queueing already at a few: the queue is not the way; stopping is.
    void queueingAlreadyLow()
    {
        const DriveLoad load{.downloading = 3, .checking = 1, .writingBytesPerSecond = 3'000'000};
        const auto why =
            DriveWatch::whySlow(saturatedReading(load), EngineKind::Qbittorrent, queueing(true, 3));
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 3 downloading, "
                                "1 rechecking; queueing is on, 3 downloads at "
                                "once."));
        QCOMPARE(why.wayOut, QStringLiteral("Stop the downloads there until the recheck ends."));
        QCOMPARE(why.ways, (QList<SlowWay>{{QStringLiteral("stop-downloads"), 3}}));
    }

    void engineQueueWords_data()
    {
        QTest::addColumn<int>("engine");
        QTest::addColumn<bool>("on");
        QTest::addColumn<int>("downloads"); // -2: not sent
        QTest::addColumn<QString>("words");

        const int tr = int(EngineKind::Transmission);
        const int de = int(EngineKind::Deluge);
        const int qb = int(EngineKind::Qbittorrent);
        QTest::newRow("qbt off") << qb << false << -2 << "queueing is off";
        QTest::newRow("qbt on") << qb << true << -2 << "queueing is on";
        QTest::newRow("qbt no limit")
            << qb << true << -1 << "queueing is on, with no limit on downloads";
        QTest::newRow("qbt one") << qb << true << 1 << "queueing is on, 1 download at once";
        QTest::newRow("tr off") << tr << false << -2 << "Transmission's download queue is off";
        QTest::newRow("tr on") << tr << true << -2 << "Transmission's download queue is on";
        QTest::newRow("tr size") << tr << true << 260
                                 << "Transmission's download queue lets 260 download at once";
        QTest::newRow("de limit") << de << true << 200
                                  << "Deluge lets 200 download at once (active downloading)";
        QTest::newRow("de one") << de << false << 1
                                << "Deluge lets 1 download at once (active downloading)";
        QTest::newRow("de none") << de << true << -1 << "Deluge has no limit on active downloading";
        QTest::newRow("de unsent")
            << de << true << -2 << "Deluge queues by its active downloading limit";
    }

    void engineQueueWords()
    {
        QFETCH(int, engine);
        QFETCH(bool, on);
        QFETCH(int, downloads);
        QFETCH(QString, words);
        const auto q = queueing(on, downloads == -2 ? std::nullopt : std::optional<int>(downloads));
        QCOMPARE(DriveWatch::queueWords(EngineKind(engine), q), words);
        QVERIFY(DriveWatch::queueWords(EngineKind(engine), std::nullopt).isEmpty());
    }

    void transmissionWords()
    {
        const DriveLoad load{.downloading = 260,
                             .checking = 1,
                             .checkingBytes = 96LL * 1024 * 1024 * 1024,
                             .writingBytesPerSecond = 3'000'000};
        const auto why =
            DriveWatch::whySlow(saturatedReading(load), EngineKind::Transmission, queueing(false));
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 260 downloading at "
                                "once, 1 verifying (96.0 GB); Transmission's "
                                "download queue is off."));
        QCOMPARE(why.wayOut,
                 QStringLiteral("Turn the download queue on with a few at once: 15 "
                                "at a time keeps a hard drive writing in long runs. "
                                "Or stop the downloads there until the verify ends."));
    }

    void delugeWords()
    {
        const DriveLoad load{.downloading = 200,
                             .checking = 1,
                             .checkingBytes = 40LL * 1024 * 1024 * 1024,
                             .writingBytesPerSecond = 2'500'000};
        // Deluge always queues: `on` says nothing there.
        const auto why =
            DriveWatch::whySlow(saturatedReading(load), EngineKind::Deluge, queueing(false, 200));
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 200 downloading at once, 1 checking "
                                "(40.0 GB); Deluge lets 200 download at once (active "
                                "downloading)."));
        QCOMPARE(why.wayOut,
                 QStringLiteral("Lower active downloading to a few: 15 at a time "
                                "keeps a hard drive writing in long runs. Or stop "
                                "the downloads there until the check ends."));
        QCOMPARE(why.ways.first(), (SlowWay{QStringLiteral("queueing"), 15}));
    }

    /// #349: omaseed's torrents write under a quarter of the drive's writes.
    void somethingElseOnThisMachine()
    {
        const DriveLoad load{.downloading = 3, .uploading = 2, .writingBytesPerSecond = 1'200'000};
        const auto why = DriveWatch::whySlow(
            saturatedReading(load, 41'000'000), EngineKind::Qbittorrent, queueing(true, 5));
        QVERIFY(why.somethingElse);
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 3 downloading; "
                                "queueing is on, 5 downloads at once."));
        QCOMPARE(why.wayOut,
                 QStringLiteral("omaseed's torrents use little of it; something "
                                "else on this machine is busy there (a copy, a "
                                "backup, an indexer)."));
        QCOMPARE(why.ways, (QList<SlowWay>{{QStringLiteral("stop-downloads"), 3}}));

        // A quarter or more is omaseed's own load; a check or a move there is too.
        QVERIFY(!DriveWatch::somethingElse(saturatedReading(
            DriveLoad{.downloading = 3, .writingBytesPerSecond = 10'250'000}, 41'000'000)));
        QVERIFY(!DriveWatch::somethingElse(saturatedReading(
            DriveLoad{.downloading = 3, .moving = 1, .writingBytesPerSecond = 0}, 41'000'000)));
        QVERIFY(!DriveWatch::somethingElse(
            saturatedReading(DriveLoad{.checking = 1, .writingBytesPerSecond = 0}, 41'000'000)));
    }

    void movingCounted()
    {
        const DriveLoad load{.downloading = 2, .moving = 4, .writingBytesPerSecond = 100};
        const auto why =
            DriveWatch::whySlow(saturatedReading(load), EngineKind::Qbittorrent, std::nullopt);
        QCOMPARE(why.sentence,
                 QStringLiteral("/data/archive is 98 % busy: 2 downloading, 4 "
                                "moving to or from it."));
        QVERIFY(why.queueWords.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDriveWatch)
#include "tst_drivewatch.moc"
