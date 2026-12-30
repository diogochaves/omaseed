// DECISIONS C60 BZ1 (C44 P2's rule): a folder followed to the disks under it through
// partitions, dm-crypt, LVM and md, read hard or not, and its diskstats line, all over the
// fixture tree tests/fixtures/drives/ (generic devices: sda…sdc, nvme0n1, dm-0, dm-1, md0, loop0).

#include "core/DriveKind.hpp"
#include "core/MountInfo.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using omaseed::core::DiskCounters;
using omaseed::core::DriveKind;
namespace MountInfo = omaseed::core::MountInfo;

namespace {

QString fixture(const QString &name)
{
    return QStringLiteral(OMASEED_FIXTURES_DIR "/drives/") + name;
}

/// The fixture's st_dev for a path: what stat(2) would say on that machine. btrfs's anonymous
/// device and the network mounts' are in no sysfs, as on a real one.
QString fixtureDevice(const QString &path)
{
    const QList<QPair<QString, QString>> mounts = {
        {QStringLiteral("/mnt/archive"), QStringLiteral("254:0")},
        {QStringLiteral("/mnt/media library"), QStringLiteral("254:1")},
        {QStringLiteral("/mnt/share"), QStringLiteral("0:50")},
        {QStringLiteral("/mnt/loop"), QStringLiteral("7:0")},
        {QStringLiteral("/mnt/remote"), QStringLiteral("0:60")},
        {QStringLiteral("/mnt/ram"), QStringLiteral("0:70")},
    };
    for (const auto &[point, device] : mounts)
        if (path == point || path.startsWith(point + QLatin1Char('/')))
            return device;
    return QStringLiteral("0:21");
}

DriveKind::Sources sources(DriveKind::DeviceOf deviceOf = fixtureDevice)
{
    DriveKind::Sources out;
    out.sysRoot = fixture(QStringLiteral("sys"));
    out.mountinfo = fixture(QStringLiteral("mountinfo"));
    out.diskstats = fixture(QStringLiteral("diskstats"));
    out.deviceOf = std::move(deviceOf);
    out.testRotational.clear();
    return out;
}

} // namespace

class TestDriveKind : public QObject
{
    Q_OBJECT

private slots:
    void hardDiskUnderCryptOnPartition()
    {
        const DriveKind kinds(sources());
        const DriveKind::Drive drive =
            kinds.driveFor(QStringLiteral("/mnt/archive/Torrents/not-there-yet"));
        QCOMPARE(drive.kind, DriveKind::Kind::Hdd);
        QCOMPARE(drive.mountPoint, QStringLiteral("/mnt/archive"));
        QCOMPARE(drive.fileSystem, QStringLiteral("ext4"));
        QCOMPARE(drive.device, QStringLiteral("dm-0"));
        QCOMPARE(drive.disks, QStringList{QStringLiteral("sda")});
        QCOMPARE(drive.statsDevice, QStringLiteral("sda"));
    }

    void mountLineWhenStatSaysNothing()
    {
        // No st_dev: the mount's own MAJ:MIN finds the same device.
        const DriveKind kinds(sources([](const QString &) { return QString(); }));
        const DriveKind::Drive drive = kinds.driveFor(QStringLiteral("/mnt/archive/x"));
        QCOMPARE(drive.kind, DriveKind::Kind::Hdd);
        QCOMPARE(drive.device, QStringLiteral("dm-0"));
    }

    void lvmOnMdWithOneHardDisk()
    {
        // Any rotational disk below makes the whole a hard disk (C44 P2).
        const DriveKind kinds(sources());
        const DriveKind::Drive drive = kinds.driveFor(QStringLiteral("/mnt/media library/Films/"));
        QCOMPARE(drive.kind, DriveKind::Kind::Hdd);
        QCOMPARE(drive.mountPoint, QStringLiteral("/mnt/media library"));
        QCOMPARE(drive.device, QStringLiteral("dm-1"));
        QCOMPARE(drive.disks, QStringList({QStringLiteral("sdb"), QStringLiteral("sdc")}));
        QCOMPARE(drive.statsDevice, QStringLiteral("sdb"));
    }

    void nvmeUnderBtrfs()
    {
        // btrfs's st_dev is anonymous: the mount's source names the partition.
        const DriveKind kinds(sources());
        const DriveKind::Drive drive = kinds.driveFor(QStringLiteral("/home/user/Downloads"));
        QCOMPARE(drive.kind, DriveKind::Kind::Ssd);
        QCOMPARE(drive.mountPoint, QStringLiteral("/"));
        QCOMPARE(drive.fileSystem, QStringLiteral("btrfs"));
        QCOMPARE(drive.device, QStringLiteral("nvme0n1p2"));
        QCOMPARE(drive.disks, QStringList{QStringLiteral("nvme0n1")});
        QCOMPARE(drive.statsDevice, QStringLiteral("nvme0n1p2"));
    }

    void mapperSourceFound()
    {
        // btrfs on dm-crypt: an anonymous MAJ:MIN, the source /dev/mapper/NAME.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile info(dir.filePath(QStringLiteral("mountinfo")));
        QVERIFY(info.open(QIODevice::WriteOnly));
        info.write("22 1 0:99 / /data rw - btrfs /dev/mapper/archive rw\n");
        info.close();
        DriveKind::Sources src = sources([](const QString &) { return QStringLiteral("0:99"); });
        src.mountinfo = info.fileName();
        const DriveKind::Drive drive = DriveKind(src).driveFor(QStringLiteral("/data/a"));
        QCOMPARE(drive.kind, DriveKind::Kind::Hdd);
        QCOMPARE(drive.device, QStringLiteral("dm-0"));
        QCOMPARE(drive.statsDevice, QStringLiteral("sda"));
    }

    void networkAndFuseNeverMeasured_data()
    {
        QTest::addColumn<QString>("folder");
        QTest::addColumn<QString>("mountPoint");
        QTest::addColumn<QString>("fileSystem");
        QTest::newRow("nfs") << QStringLiteral("/mnt/share/a") << QStringLiteral("/mnt/share")
                             << QStringLiteral("nfs4");
        QTest::newRow("sshfs") << QStringLiteral("/mnt/remote/a") << QStringLiteral("/mnt/remote")
                               << QStringLiteral("fuse.sshfs");
    }

    void networkAndFuseNeverMeasured()
    {
        QFETCH(QString, folder);
        QFETCH(QString, mountPoint);
        QFETCH(QString, fileSystem);
        // Even a stat that names a real disk can't make a share measured.
        const DriveKind kinds(sources([](const QString &) { return QStringLiteral("254:0"); }));
        const DriveKind::Drive drive = kinds.driveFor(folder);
        QCOMPARE(drive.kind, DriveKind::Kind::Unknown);
        QCOMPARE(drive.mountPoint, mountPoint);
        QCOMPARE(drive.fileSystem, fileSystem);
        QVERIFY(drive.device.isEmpty());
        QVERIFY(drive.statsDevice.isEmpty());
        QVERIFY(DriveKind::isNetworkOrFuse(fileSystem));
    }

    void noBlockDevice()
    {
        // tmpfs isn't a share; its device is in no sysfs, so it stays unknown.
        const DriveKind kinds(sources());
        const DriveKind::Drive drive = kinds.driveFor(QStringLiteral("/mnt/ram/a"));
        QCOMPARE(drive.kind, DriveKind::Kind::Unknown);
        QCOMPARE(drive.mountPoint, QStringLiteral("/mnt/ram"));
        QVERIFY(drive.statsDevice.isEmpty());
    }

    void fuseblkFollowed()
    {
        QVERIFY(!DriveKind::isNetworkOrFuse(QStringLiteral("fuseblk")));
        QVERIFY(DriveKind::isNetworkOrFuse(QStringLiteral("fuse")));
        QVERIFY(DriveKind::isNetworkOrFuse(QStringLiteral("cifs")));
        QVERIFY(!DriveKind::isNetworkOrFuse(QStringLiteral("ext4")));
    }

    void testRotationalNamesALoopImage()
    {
        // OMASEED_TEST_ROTATIONAL (BZ1): a walk's loop image read as a hard disk.
        DriveKind::Sources src = sources();
        QCOMPARE(DriveKind(src).driveFor(QStringLiteral("/mnt/loop/a")).kind, DriveKind::Kind::Ssd);
        src.testRotational = QStringLiteral("/dev/loop0");
        const DriveKind::Drive drive = DriveKind(src).driveFor(QStringLiteral("/mnt/loop/a"));
        QCOMPARE(drive.kind, DriveKind::Kind::Hdd);
        QCOMPARE(drive.statsDevice, QStringLiteral("loop0"));
        // Another device named leaves the NVMe alone.
        QCOMPARE(DriveKind(src).driveFor(QStringLiteral("/home/a")).kind, DriveKind::Kind::Ssd);
    }

    void testRotationalFromEnvironment()
    {
        qputenv("OMASEED_TEST_ROTATIONAL", "loop0");
        const DriveKind::Sources fromEnv;
        qunsetenv("OMASEED_TEST_ROTATIONAL");
        QCOMPARE(fromEnv.testRotational, QStringLiteral("loop0"));
    }

    void testDiskstatsFromEnvironment()
    {
        // OMASEED_TEST_DISKSTATS (C63): a walk's fake counters instead of the kernel's.
        qunsetenv("OMASEED_TEST_DISKSTATS");
        QCOMPARE(DriveKind::Sources{}.diskstats, QStringLiteral("/proc/diskstats"));
        qputenv("OMASEED_TEST_DISKSTATS", "/run/fake/diskstats");
        const DriveKind::Sources fromEnv;
        qunsetenv("OMASEED_TEST_DISKSTATS");
        QCOMPARE(fromEnv.diskstats, QStringLiteral("/run/fake/diskstats"));
    }

    void notAFolder()
    {
        const DriveKind kinds(sources());
        QCOMPARE(kinds.driveFor(QString()).kind, DriveKind::Kind::Unknown);
        QCOMPARE(kinds.driveFor(QStringLiteral("relative/path")).kind, DriveKind::Kind::Unknown);
    }

    void counters()
    {
        const DriveKind kinds(sources());
        const DiskCounters sda = kinds.counters(QStringLiteral("sda"));
        QVERIFY(sda.valid);
        QCOMPARE(sda.ioTicksMs, quint64(512345));
        QCOMPARE(sda.writesCompleted, quint64(34000));
        QCOMPARE(sda.sectorsWritten, quint64(2720000));
        // A short line, as kernels before 4.18 write it.
        const DiskCounters sdb = kinds.counters(QStringLiteral("sdb"));
        QVERIFY(sdb.valid);
        QCOMPARE(sdb.ioTicksMs, quint64(14));
        QVERIFY(!kinds.counters(QStringLiteral("sdz")).valid);
        QVERIFY(!kinds.counters(QString()).valid);
        // "sda" doesn't match "sda1"'s line, nor the other way.
        QCOMPARE(kinds.counters(QStringLiteral("sda1")).ioTicksMs, quint64(512300));

        DriveKind::Sources missing = sources();
        missing.diskstats = fixture(QStringLiteral("no-such-file"));
        QVERIFY(!DriveKind(missing).counters(QStringLiteral("sda")).valid);
    }

    void kindNames()
    {
        QCOMPARE(DriveKind::kindName(DriveKind::Kind::Hdd), QStringLiteral("hdd"));
        QCOMPARE(DriveKind::kindName(DriveKind::Kind::Ssd), QStringLiteral("ssd"));
        QCOMPARE(DriveKind::kindName(DriveKind::Kind::Unknown), QStringLiteral("unknown"));
    }

    void deviceOfLocal()
    {
        const QString root = DriveKind::deviceOfLocal(QStringLiteral("/"));
        QVERIFY(root.contains(QLatin1Char(':')));
        // A folder not there yet reads its nearest existing parent.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QCOMPARE(DriveKind::deviceOfLocal(dir.filePath(QStringLiteral("a/b/c"))),
                 DriveKind::deviceOfLocal(dir.path()));
    }

    void mountInfoLines()
    {
        const QList<MountInfo::Entry> entries =
            MountInfo::read(fixture(QStringLiteral("mountinfo")));
        QCOMPARE(entries.size(), 9);
        QCOMPARE(entries.at(1).majMin, QStringLiteral("254:0"));
        QCOMPARE(entries.at(1).source, QStringLiteral("/dev/mapper/archive"));
        QCOMPARE(entries.at(2).mountPoint, QStringLiteral("/mnt/media library"));
        QCOMPARE(entries.at(3).fsType, QStringLiteral("nfs4"));
        for (int i = 0; i < entries.size(); ++i)
            QCOMPARE(entries.at(i).indirect, i == 8); // not /mnt/nas, an automount of one share
        QVERIFY(MountInfo::read(fixture(QStringLiteral("no-such-file"))).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDriveKind)
#include "tst_drivekind.moc"
