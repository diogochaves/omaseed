#pragma once

#include <QString>
#include <QStringList>

#include <functional>

namespace omaseed::core {

/// One `/proc/diskstats` line's counters (DECISIONS C60 BZ1): busy is `io_ticks`, writes per
/// second and MB/s come from the same line. Cumulative since boot: a reader takes differences.
struct DiskCounters
{
    bool valid = false;          ///< the device has a line
    quint64 ioTicksMs = 0;       ///< field 13: milliseconds the device had I/O in flight
    quint64 writesCompleted = 0; ///< field 8
    quint64 sectorsWritten = 0;  ///< field 10, 512-byte sectors whatever the disk's own size
};

/// C44 P2's drive reader, built first for C60 BZ1: which block device holds a local folder,
/// whether it is a hard disk, and its diskstats counters. Pure Qt and files; the sysfs root,
/// mountinfo, diskstats and the folder's `st_dev` are all injectable so tests read a fixture
/// tree, never this machine's disks.
class DriveKind
{
public:
    enum class Kind {
        Unknown, ///< a network share, FUSE, tmpfs, or nothing found below: never measured
        Ssd,     ///< every disk below reads `queue/rotational` 0
        Hdd,     ///< at least one disk below reads `queue/rotational` 1
    };

    struct Drive
    {
        Kind kind = Kind::Unknown;
        /// The mount point the folder is under, as this machine sees it (as
        /// StorageReading::rootPath): the drive's name in the window (BZ5), never the model.
        QString mountPoint;
        QString fileSystem; ///< mountinfo's type ("ext4", "nfs4")
        /// The block device the filesystem sits on, as diskstats names it ("dm-0", "md0",
        /// "nvme0n1p2"); empty when there is none.
        QString device;
        /// The whole disks found at the bottom ("sda", "nvme0n1"), each once.
        QStringList disks;
        /// The device whose diskstats line measures the drive: for a hard disk the (first)
        /// rotational disk below, whose busy is the limit (BZ1); otherwise `device`. Empty for
        /// Unknown.
        QString statsDevice;
    };

    /// `st_dev` of a folder (or its nearest existing parent) as "MAJ:MIN", "" if unreadable.
    using DeviceOf = std::function<QString(const QString &localPath)>;

    /// `OMASEED_TEST_DISKSTATS` when set, else `fallback`.
    static QString testDiskstatsOr(const QString &fallback)
    {
        const QString fake = qEnvironmentVariable("OMASEED_TEST_DISKSTATS");
        return fake.isEmpty() ? fallback : fake;
    }

    struct Sources
    {
        QString sysRoot = QStringLiteral("/sys");
        QString mountinfo = QStringLiteral("/proc/self/mountinfo");
        /// `OMASEED_TEST_DISKSTATS` names a stand-in for `/proc/diskstats` (DECISIONS C63): a
        /// walk plays a saturated disk by rewriting that file's counters in RAM, so nothing is
        /// written to a real drive to make it busy.
        QString diskstats = testDiskstatsOr(QStringLiteral("/proc/diskstats"));
        DeviceOf deviceOf = deviceOfLocal;
        /// Device names read as a hard disk whatever sysfs says (comma-separated, "/dev/"
        /// optional): `OMASEED_TEST_ROTATIONAL`, so a walk's loop image stands in for one
        /// (BZ1). Read from the environment by default.
        QString testRotational = qEnvironmentVariable("OMASEED_TEST_ROTATIONAL");
    };

    DriveKind()
        : DriveKind(Sources{})
    {}
    explicit DriveKind(Sources sources);

    /// The drive under a local folder (this machine's path, after the path map). A folder
    /// that does not exist yet is read on its nearest existing parent.
    Drive driveFor(const QString &localFolder) const;

    /// The diskstats line of `device` ("sda", "dm-0"); invalid when there is none.
    DiskCounters counters(const QString &device) const;

    /// "hdd", "ssd" or "unknown": the word `status --json` uses (BZ8).
    static QString kindName(Kind kind);
    /// stat(2) on the folder or its nearest existing parent.
    static QString deviceOfLocal(const QString &localPath);
    /// Filesystems with no block device of their own on this machine: never measured (BZ1).
    static bool isNetworkOrFuse(const QString &fileSystem);

private:
    QString blockNode(const QString &majMin, const QString &source) const;

    Sources m_sources;
};

} // namespace omaseed::core
