#include "core/DriveKind.hpp"

#include "core/MountInfo.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <sys/stat.h>
#include <sys/sysmacros.h>

namespace omaseed::core {

namespace {

/// Deeper than any real stack (partition, crypt, LVM, md): a loop in a broken tree stops here.
constexpr int kMaxDepth = 16;

bool atOrUnder(const QString &path, const QString &folder)
{
    return path == folder || folder == QLatin1String("/") ||
           path.startsWith(folder + QLatin1Char('/'));
}

QString readLine(const QString &file)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    return QString::fromUtf8(in.readLine()).trimmed();
}

QString canonical(const QString &path)
{
    return QFileInfo(path).canonicalFilePath();
}

struct Leaf
{
    QString name;
    bool rotational = false;
};

/// Down from a block device to the disks it is made of (DECISIONS C44 P2, C60 BZ1): a
/// partition goes to its parent disk; dm-crypt, LVM and md list what they sit on in `slaves/`.
void walk(const QString &node, const QSet<QString> &testRotational, int depth, QList<Leaf> &leaves)
{
    if (node.isEmpty() || depth > kMaxDepth)
        return;
    const QString name = QFileInfo(node).fileName();
    if (testRotational.contains(name)) {
        leaves << Leaf{name, true};
        return;
    }
    if (QFileInfo::exists(node + QStringLiteral("/partition"))) {
        walk(canonical(QFileInfo(node).path()), testRotational, depth + 1, leaves);
        return;
    }
    const QFileInfoList slaves = QDir(node + QStringLiteral("/slaves"))
                                     .entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    if (!slaves.isEmpty()) {
        for (const QFileInfo &slave : slaves)
            walk(slave.canonicalFilePath(), testRotational, depth + 1, leaves);
        return;
    }
    const bool rotational = readLine(node + QStringLiteral("/queue/rotational")) == u"1";
    leaves << Leaf{name, rotational};
}

QSet<QString> namesOf(const QString &list)
{
    QSet<QString> out;
    for (QString name : list.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        name = name.trimmed();
        if (name.startsWith(QLatin1String("/dev/")))
            name = name.mid(5);
        if (!name.isEmpty())
            out.insert(name);
    }
    return out;
}

} // namespace

DriveKind::DriveKind(Sources sources)
    : m_sources(std::move(sources))
{}

QString DriveKind::kindName(Kind kind)
{
    switch (kind) {
    case Kind::Hdd:
        return QStringLiteral("hdd");
    case Kind::Ssd:
        return QStringLiteral("ssd");
    case Kind::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

bool DriveKind::isNetworkOrFuse(const QString &fileSystem)
{
    // DECISIONS C60 BZ1: never a network share. FUSE has no block device of its own; `fuseblk`
    // (ntfs-3g and the like) does, and is followed to it like any other.
    static const QSet<QString> kinds = {
        QStringLiteral("nfs"),
        QStringLiteral("nfs4"),
        QStringLiteral("cifs"),
        QStringLiteral("smb3"),
        QStringLiteral("smbfs"),
        QStringLiteral("9p"),
        QStringLiteral("virtiofs"),
        QStringLiteral("ceph"),
        QStringLiteral("glusterfs"),
        QStringLiteral("afs"),
        QStringLiteral("davfs"),
        QStringLiteral("ncpfs"),
        QStringLiteral("lustre"),
        QStringLiteral("fuse"),
        QStringLiteral("sshfs"),
    };
    const QString type = fileSystem.toLower();
    return kinds.contains(type) || type.startsWith(QLatin1String("fuse."));
}

QString DriveKind::deviceOfLocal(const QString &localPath)
{
    QString probe = QDir::cleanPath(localPath);
    while (!QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).path();
        if (parent == probe)
            return QString();
        probe = parent;
    }
    struct stat st{};
    if (::stat(QFile::encodeName(probe).constData(), &st) != 0)
        return QString();
    return QStringLiteral("%1:%2").arg(major(st.st_dev)).arg(minor(st.st_dev));
}

QString DriveKind::blockNode(const QString &majMin, const QString &source) const
{
    const QString sys = m_sources.sysRoot;
    if (!majMin.isEmpty()) {
        const QString node = canonical(sys + QStringLiteral("/dev/block/") + majMin);
        if (!node.isEmpty())
            return node;
    }
    // btrfs gives every mount an anonymous 0:NN device, so its source names the block device.
    if (source.startsWith(QLatin1String("/dev/mapper/"))) {
        const QString wanted = source.mid(12);
        const QFileInfoList blocks =
            QDir(sys + QStringLiteral("/block"))
                .entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &block : blocks)
            if (readLine(block.filePath() + QStringLiteral("/dm/name")) == wanted)
                return block.canonicalFilePath();
        return QString();
    }
    if (source.startsWith(QLatin1String("/dev/"))) {
        const QString name = source.mid(5);
        if (!name.contains(QLatin1Char('/')))
            return canonical(sys + QStringLiteral("/class/block/") + name);
    }
    return QString();
}

DriveKind::Drive DriveKind::driveFor(const QString &localFolder) const
{
    Drive drive;
    if (localFolder.isEmpty() || !QDir::isAbsolutePath(localFolder))
        return drive;
    const QString path = QDir::cleanPath(localFolder);

    // The mount the folder is under: the longest mount point above it, the later of two on
    // the same point (the one on top).
    MountInfo::Entry mount;
    bool found = false;
    for (const MountInfo::Entry &entry : MountInfo::read(m_sources.mountinfo)) {
        if (!atOrUnder(path, entry.mountPoint))
            continue;
        if (!found || entry.mountPoint.size() >= mount.mountPoint.size()) {
            mount = entry;
            found = true;
        }
    }
    drive.mountPoint = mount.mountPoint;
    drive.fileSystem = mount.fsType;
    if (isNetworkOrFuse(mount.fsType))
        return drive;

    QString node;
    if (m_sources.deviceOf)
        node = blockNode(m_sources.deviceOf(path), QString());
    if (node.isEmpty() && found)
        node = blockNode(mount.majMin, mount.source);
    if (node.isEmpty())
        return drive;
    drive.device = QFileInfo(node).fileName();

    QList<Leaf> leaves;
    walk(node, namesOf(m_sources.testRotational), 0, leaves);
    if (leaves.isEmpty())
        return drive;
    for (const Leaf &leaf : std::as_const(leaves)) {
        if (!drive.disks.contains(leaf.name))
            drive.disks << leaf.name;
        if (leaf.rotational && drive.kind != Kind::Hdd) {
            drive.kind = Kind::Hdd;
            drive.statsDevice = leaf.name;
        }
    }
    if (drive.kind != Kind::Hdd) {
        drive.kind = Kind::Ssd;
        drive.statsDevice = drive.device;
    }
    return drive;
}

DiskCounters DriveKind::counters(const QString &device) const
{
    DiskCounters out;
    if (device.isEmpty())
        return out;
    QFile in(m_sources.diskstats);
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const QStringList lines = QString::fromUtf8(in.readAll()).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        // major minor name reads rmerged rsectors rms writes wmerged wsectors wms inflight
        // io_ticks …
        const QStringList fields = raw.trimmed().split(space, Qt::SkipEmptyParts);
        if (fields.size() < 13 || fields.at(2) != device)
            continue;
        out.writesCompleted = fields.at(7).toULongLong();
        out.sectorsWritten = fields.at(9).toULongLong();
        out.ioTicksMs = fields.at(12).toULongLong();
        out.valid = true;
        return out;
    }
    return out;
}

} // namespace omaseed::core
