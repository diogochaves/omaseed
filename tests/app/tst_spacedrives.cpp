// DECISIONS C58 SB8 (#315): SpaceDrives reads the drive under each save folder on a worker, at
// most once a minute, after the path map; a folder that isn't here is elsewhere (C52 S2). The
// storage reader is a fake: no test touches a disk (C63).

#include "ui/app/SpaceDrives.hpp"

#include <QAtomicInt>
#include <QCoreApplication>
#include <QMutex>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include <chrono>
#include <memory>

using omaseed::app::SpaceDrives;
using omaseed::app::SpaceDrivesInput;
using omaseed::core::SpaceTorrent;
using omaseed::core::StorageReading;

namespace {

constexpr qint64 kGiB = 1024LL * 1024 * 1024;

/// A fake machine: two drives, /mnt/media (8 GiB, 2 free) and / (4 GiB, 1 free); a folder
/// under /mnt/media/films exists, /srv/gone does not (only its parent /srv, on /).
struct FakeDisks
{
    QAtomicInt reads;
    QAtomicInt onMain; ///< reads made on the UI thread: never
    QMutex mutex;
    QStringList asked;

    StorageReading read(const QString &local)
    {
        reads.fetchAndAddOrdered(1);
        if (QThread::currentThread() == QCoreApplication::instance()->thread())
            onMain.fetchAndAddOrdered(1);
        {
            const QMutexLocker lock(&mutex);
            asked.append(local);
        }
        StorageReading reading;
        reading.valid = true;
        if (local.startsWith(QLatin1String("/mnt/media"))) {
            reading.exists = true;
            reading.rootPath = QStringLiteral("/mnt/media");
            reading.fileSystem = QStringLiteral("ext4");
            reading.bytesTotal = 8 * kGiB;
            reading.bytesFree = 2 * kGiB;
        } else {
            reading.exists = !local.startsWith(QLatin1String("/srv/gone"));
            reading.rootPath = QStringLiteral("/");
            reading.fileSystem = QStringLiteral("btrfs");
            reading.bytesTotal = 4 * kGiB;
            reading.bytesFree = 1 * kGiB;
        }
        return reading;
    }
};

SpaceTorrent torrent(const char *hash, const char *folder, qint64 completed)
{
    SpaceTorrent t;
    t.hash = QLatin1String(hash);
    t.name = QLatin1String(hash);
    t.folder = QLatin1String(folder);
    t.completed = completed;
    t.size = completed;
    return t;
}

} // namespace

class TestSpaceDrives : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void readsOncePerMinute();
    void missingFolderIsElsewhere();
    void pathMapApplied();
    void staleGenerationDropped();
    void aReadingOutlivesAStop();
    void hungReadingsNeverPileUp();
    void aHungReadingLeavesTheNextServerItsOwn();
    void whenFreshGivesUpOnAHungReading();
    void newFolderIsReadAlone();
    void whenFreshAnswersFromTheReading();
    void whenFreshOutlivesAStop();

private:
    std::unique_ptr<SpaceDrives> make();

    std::shared_ptr<FakeDisks> m_disks;
    qint64 m_now = 0;
    SpaceDrivesInput m_input;
};

void TestSpaceDrives::init()
{
    m_disks = std::make_shared<FakeDisks>();
    m_now = 1000;
    m_input = SpaceDrivesInput();
    m_input.on = true;
    m_input.localOf = {{QStringLiteral("/mnt/media/films"), QStringLiteral("/mnt/media/films")},
                       {QStringLiteral("/home/me/Torrents"), QStringLiteral("/home/me/Torrents")}};
    m_input.torrents = {torrent("aa", "/mnt/media/films", 3 * kGiB),
                        torrent("bb", "/home/me/Torrents", kGiB)};
}

std::unique_ptr<SpaceDrives> TestSpaceDrives::make()
{
    auto drives = std::make_unique<SpaceDrives>(
        [this]() { return m_input; },
        [this]() {
            QSet<QString> folders;
            for (auto it = m_input.localOf.constBegin(); it != m_input.localOf.constEnd(); ++it)
                folders.insert(it.key());
            return folders;
        },
        [disks = m_disks](const QString &local) { return disks->read(local); });
    drives->setClock([this]() { return m_now; });
    return drives;
}

// SB8: one reading at the start, none again before a minute has passed, however often Space is
// left and opened; then the next.
void TestSpaceDrives::readsOncePerMinute()
{
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    QVERIFY(!drives->hasRead());
    drives->setRunning(true);
    QVERIFY(drives->isReading());
    QVERIFY(done.wait());
    QVERIFY(drives->hasRead());
    QCOMPARE(m_disks->reads.loadAcquire(), 2);
    QCOMPARE(drives->driveOf().value(QStringLiteral("/mnt/media/films")),
             QStringLiteral("/mnt/media"));
    QCOMPARE(drives->driveOf().value(QStringLiteral("/home/me/Torrents")), QStringLiteral("/"));

    // The drives, the most torrent bytes first, with C52 S2's sums.
    const QVariantList list = drives->drives();
    QCOMPARE(list.size(), 2);
    const QVariantMap media = list.at(0).toMap();
    QCOMPARE(media.value(QStringLiteral("root")).toString(), QStringLiteral("/mnt/media"));
    QCOMPARE(media.value(QStringLiteral("fileSystem")).toString(), QStringLiteral("ext4"));
    QCOMPARE(media.value(QStringLiteral("total")).toLongLong(), 8 * kGiB);
    QCOMPARE(media.value(QStringLiteral("free")).toLongLong(), 2 * kGiB);
    QCOMPARE(media.value(QStringLiteral("torrentBytes")).toLongLong(), 3 * kGiB);
    QCOMPARE(media.value(QStringLiteral("notTorrents")).toLongLong(), 3 * kGiB);

    drives->setRunning(false);
    m_now += 30000;
    drives->setRunning(true);
    drives->readNow();
    QVERIFY(!drives->isReading());
    QCOMPARE(m_disks->reads.loadAcquire(), 2);

    m_now += 30000;
    drives->readNow();
    QVERIFY(drives->isReading());
    QVERIFY(done.wait());
    QCOMPARE(m_disks->reads.loadAcquire(), 4);
}

// C52 S2: a folder that isn't here (only a parent is) is read as no drive: elsewhere, never the
// drive of the parent.
void TestSpaceDrives::missingFolderIsElsewhere()
{
    m_input.localOf.insert(QStringLiteral("/srv/gone"), QStringLiteral("/srv/gone"));
    m_input.torrents.append(torrent("cc", "/srv/gone", kGiB));
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    drives->setRunning(true);
    QVERIFY(done.wait());
    QVERIFY(!drives->driveOf().contains(QStringLiteral("/srv/gone")));
    // Its bytes count on no drive: / holds bb's alone.
    for (const QVariant &value : drives->drives()) {
        const QVariantMap drive = value.toMap();
        if (drive.value(QStringLiteral("root")).toString() == QLatin1String("/"))
            QCOMPARE(drive.value(QStringLiteral("torrentBytes")).toLongLong(), kGiB);
    }
}

// The server's folder is read where the path map puts it here; one the map leaves out ("") is
// never read at all.
void TestSpaceDrives::pathMapApplied()
{
    m_input.localOf = {{QStringLiteral("/downloads/films"), QStringLiteral("/mnt/media/films")},
                       {QStringLiteral("/data"), QString()}};
    m_input.torrents = {torrent("aa", "/downloads/films", kGiB), torrent("bb", "/data", kGiB)};
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    drives->setRunning(true);
    QVERIFY(done.wait());
    QCOMPARE(m_disks->asked, QStringList{QStringLiteral("/mnt/media/films")});
    QCOMPARE(drives->driveOf().value(QStringLiteral("/downloads/films")),
             QStringLiteral("/mnt/media"));
    QVERIFY(!drives->driveOf().contains(QStringLiteral("/data")));
}

// Another server while a reading was on its way: the answer lands nowhere.
void TestSpaceDrives::staleGenerationDropped()
{
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    QSignalSpy changed(drives.get(), &SpaceDrives::changed);
    drives->setRunning(true);
    QVERIFY(drives->isReading());
    drives->setRunning(false);
    drives->forget();
    QVERIFY(!drives->isReading());
    QVERIFY(!done.wait(300));
    QVERIFY(!drives->hasRead());
    QCOMPARE(changed.count(), 0);
    QVERIFY(drives->driveOf().isEmpty());
}

// #396: Space left before its reading came in: opened again it has that one, and the older one it
// had isn't fresh meanwhile.
void TestSpaceDrives::aReadingOutlivesAStop()
{
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    drives->setRunning(true);
    drives->setRunning(false);
    drives->setRunning(true);
    QVERIFY(drives->isReading());
    QVERIFY(done.wait());
    QVERIFY(drives->hasRead());

    drives->setRunning(false);
    m_now += 10 * 60000;
    drives->setRunning(true);
    QVERIFY(drives->isReading());
    drives->setRunning(false);
    QVERIFY(!drives->isFresh());
    int answered = 0;
    drives->whenFresh([&answered](bool) { ++answered; });
    QCOMPARE(answered, 0);
    QVERIFY(done.wait());
    QCOMPARE(answered, 1);
    QVERIFY(drives->isFresh());
}

// #396: a mount that hangs keeps its reading for good. Space left and opened again adds none
// beside it; another server's may start, and no more than two are ever on the pool.
void TestSpaceDrives::hungReadingsNeverPileUp()
{
    auto drives = make();
    auto gate = std::make_shared<QSemaphore>();
    auto inside = std::make_shared<QAtomicInt>();
    drives->setReader([disks = m_disks, gate, inside](const QString &local) {
        inside->fetchAndAddOrdered(1);
        gate->acquire();
        inside->fetchAndAddOrdered(-1);
        return disks->read(local);
    });
    const auto letGo = qScopeGuard([gate]() { gate->release(1000); });
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    drives->setRunning(true);
    QTRY_COMPARE(inside->loadAcquire(), 1);
    for (int i = 0; i < 3; ++i) {
        drives->setRunning(false);
        drives->setRunning(true);
    }
    QTest::qWait(100);
    QCOMPARE(inside->loadAcquire(), 1);
    for (int i = 0; i < 3; ++i) {
        drives->forget();
        drives->readNow();
        QVERIFY(drives->isReading());
        QTRY_COMPARE(inside->loadAcquire(), 2);
    }
    QTest::qWait(100);
    QCOMPARE(inside->loadAcquire(), 2);

    // They come back: their answers were other servers', so this one is read, once.
    gate->release(1000);
    QVERIFY(done.wait());
    QVERIFY(drives->hasRead());
    QVERIFY(!drives->isReading());
    QTest::qWait(100);
    QCOMPARE(done.count(), 1);
    QCOMPARE(m_disks->reads.loadAcquire(), 6);
}

// #396: the drives of the next server are read beside a dropped reading that hangs, its new
// folders at a poll too, and `omaseed space` there has its answer.
void TestSpaceDrives::aHungReadingLeavesTheNextServerItsOwn()
{
    auto drives = make();
    auto gate = std::make_shared<QSemaphore>();
    auto hung = std::make_shared<QAtomicInt>();
    drives->setReader([disks = m_disks, gate, hung](const QString &local) {
        if (local.startsWith(QLatin1String("/mnt/media"))) {
            hung->fetchAndAddOrdered(1);
            gate->acquire();
        }
        return disks->read(local);
    });
    const auto letGo = qScopeGuard([gate]() { gate->release(1000); });
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    drives->setRunning(true);
    QTRY_COMPARE(hung->loadAcquire(), 1);

    m_input.localOf = {{QStringLiteral("/home/me/Torrents"), QStringLiteral("/home/me/Torrents")}};
    drives->forget();
    int answered = 0;
    drives->whenFresh([&answered](bool) { ++answered; });
    QTRY_COMPARE_WITH_TIMEOUT(answered, 1, 2000);
    QCOMPARE(drives->driveOf().value(QStringLiteral("/home/me/Torrents")), QStringLiteral("/"));
    m_input.localOf.insert(QStringLiteral("/home/me/More"), QStringLiteral("/home/me/More"));
    done.clear();
    drives->poll();
    QVERIFY(done.wait(2000));
    QCOMPARE(drives->driveOf().size(), 2);

    // The hung one comes back: nothing of it lands here.
    gate->release(1000);
    QTest::qWait(100);
    QCOMPARE(drives->driveOf().size(), 2);
    QVERIFY(!drives->isReading());
}

// #396: a drive that doesn't answer: whenFresh()'s callers get what there is, and are told so.
void TestSpaceDrives::whenFreshGivesUpOnAHungReading()
{
    auto drives = make();
    drives->setWaitLimit(std::chrono::milliseconds(50));
    auto gate = std::make_shared<QSemaphore>();
    drives->setReader([disks = m_disks, gate](const QString &local) {
        gate->acquire();
        return disks->read(local);
    });
    const auto letGo = qScopeGuard([gate]() { gate->release(1000); });
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    QList<bool> answers;
    const auto answer = [&answers](bool fresh) { answers.append(fresh); };
    drives->whenFresh(answer);
    QTRY_COMPARE_WITH_TIMEOUT(answers, QList<bool>{false}, 2000);
    QVERIFY(!drives->hasRead());

    // In time, it is whole; and nobody is answered twice.
    drives->setWaitLimit(std::chrono::milliseconds(5000));
    drives->whenFresh(answer);
    gate->release(1000);
    QVERIFY(done.wait());
    QCOMPARE(answers, (QList<bool>{false, true}));
}

// A folder new since the reading (a torrent added there) is read at the next poll, alone.
void TestSpaceDrives::newFolderIsReadAlone()
{
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    drives->setRunning(true);
    QVERIFY(done.wait());
    drives->poll();
    QVERIFY(!drives->isReading());
    m_input.localOf.insert(QStringLiteral("/mnt/media/music"), QStringLiteral("/mnt/media/music"));
    m_disks->asked.clear();
    drives->poll();
    QVERIFY(done.wait());
    QCOMPARE(m_disks->asked, QStringList{QStringLiteral("/mnt/media/music")});
    QCOMPARE(drives->driveOf().size(), 3);
}

// C52 as built in #315 step 3: `omaseed space` takes the last reading when it is under a
// minute old and covers every folder, at once; else it waits for a reading on the worker, made
// even while Space doesn't show by drive. Never a read on the UI thread.
void TestSpaceDrives::whenFreshAnswersFromTheReading()
{
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    int answered = 0;
    const auto answer = [&answered](bool) { ++answered; };

    QVERIFY(!drives->isRunning());
    QVERIFY(!drives->isFresh());
    drives->whenFresh(answer);
    QCOMPARE(answered, 0); // not before the reading
    QVERIFY(drives->isReading());
    QVERIFY(done.wait());
    QCOMPARE(answered, 1);
    QCOMPARE(m_disks->reads.loadAcquire(), 2);
    QCOMPARE(drives->readings().value(QStringLiteral("/mnt/media")).bytesFree, 2 * kGiB);

    // Under a minute: at once, nothing read.
    m_now += 59000;
    QVERIFY(drives->isFresh());
    drives->whenFresh(answer);
    QCOMPARE(answered, 2);
    QCOMPARE(m_disks->reads.loadAcquire(), 2);

    // A minute old: read again first.
    m_now += 1000;
    drives->whenFresh(answer);
    QCOMPARE(answered, 2);
    QVERIFY(done.wait());
    QCOMPARE(answered, 3);
    QCOMPARE(m_disks->reads.loadAcquire(), 4);

    // A folder no reading has seen: read again first, then that folder has its drive.
    m_input.localOf.insert(QStringLiteral("/mnt/media/music"), QStringLiteral("/mnt/media/music"));
    QVERIFY(!drives->isFresh());
    drives->whenFresh(answer);
    QCOMPARE(answered, 3);
    QVERIFY(done.wait());
    QCOMPARE(answered, 4);
    QCOMPARE(drives->driveOf().value(QStringLiteral("/mnt/media/music")),
             QStringLiteral("/mnt/media"));
    QCOMPARE(m_disks->onMain.loadAcquire(), 0);

    // No server: answered at once, with no drive.
    m_input.on = false;
    m_now += 60000;
    drives->whenFresh(answer);
    QCOMPARE(answered, 5);
    QVERIFY(drives->driveOf().isEmpty());
}

// A reading dropped while an agent waits for it (Space left, another server) is made again for
// it: the answer still comes.
void TestSpaceDrives::whenFreshOutlivesAStop()
{
    auto drives = make();
    QSignalSpy done(drives.get(), &SpaceDrives::readDone);
    int answered = 0;
    drives->setRunning(true);
    QVERIFY(drives->isReading());
    drives->whenFresh([&answered](bool) { ++answered; });
    drives->setRunning(false);
    QVERIFY(drives->isReading());
    QVERIFY(done.wait());
    QCOMPARE(answered, 1);
    QVERIFY(drives->hasRead());

    m_now += 60000;
    drives->whenFresh([&answered](bool) { ++answered; });
    drives->forget();
    QVERIFY(drives->isReading());
    QVERIFY(done.wait());
    QCOMPARE(answered, 2);
}

QTEST_GUILESS_MAIN(TestSpaceDrives)
#include "tst_spacedrives.moc"
