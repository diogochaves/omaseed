#pragma once

#include <QList>
#include <QString>

/// /proc/self/mountinfo, read for whoever needs the mounts: LocateCheck's unplugged-drive
/// guard (C50 GT1) and DriveKind's walk to the block device (DECISIONS C60 BZ1).
namespace omaseed::core::MountInfo {

/// "\\040" and the other octal escapes mountinfo and fstab write in a path.
QString unescape(const QString &field);

/// One mountinfo line: `36 35 98:0 /root /mnt/point opts [optional…] - fstype source super`.
struct Entry
{
    int id = -1;        ///< the mount's own (statx's stx_mnt_id)
    QString root;       ///< the folder of its filesystem it shows ("/films" of a bind); unescaped
    QString majMin;     ///< "8:1"; for btrfs and network mounts an anonymous "0:NN"
    QString mountPoint; ///< unescaped
    QString fsType;     ///< "ext4", "nfs4", "fuse.sshfs"; empty if the line has no " - "
    QString source;     ///< "/dev/sda1", "/dev/mapper/NAME", "server:/share"; unescaped
    bool indirect = false; ///< an autofs map: each name in it is mounted on its own
};

/// Every line with at least a mount point, in the file's order (a later mount over the same
/// point hides the earlier one). An unreadable file reads as none.
QList<Entry> read(const QString &path = QStringLiteral("/proc/self/mountinfo"));

} // namespace omaseed::core::MountInfo
