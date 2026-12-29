#pragma once

// LocateCheck — whether a torrent's files are in a folder (DECISIONS C50 GT2, `do locate`):
// each wanted file's path, relative to the save path as the torrent lists it, looked for under
// the folder (as this machine sees it), and its size compared. Pure: the disk is read through
// a callback, so a test hands it a table.
//
// What counts as found (PLAN Q9): a file the torrent wants (priority above 0, or none given)
// exists there; a complete one (progress 1) is exactly the torrent's size, one not complete
// yet is at most that size. A skipped file (priority 0) is not required.

#include "core/engines/DetailsData.hpp"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace omaseed::core::LocateCheck {

/// The size of the regular file at a local path; nullopt when nothing (or a folder) is there.
using Stat = std::function<std::optional<qint64>(const QString &localPath)>;

struct Result
{
    int found = 0;        ///< wanted files there, at a size that fits
    int files = 0;        ///< wanted files
    QString firstMissing; ///< the first one not found, as the torrent lists it; "" when none
    qint64 bytes = 0;     ///< the found files' sizes on disk (`present`: their allocated bytes)
    /// `present` only, as the torrent lists them: the files in `found`, and the files there
    /// without their bytes (C56 RF3: placeholders), not in `found`.
    QStringList held;
    QStringList placeholders;

    bool all() const { return files > 0 && found == files; }
};

/// `files` without their BEP-47 padding (C73), which Deluge lists and never writes to disk: read as
/// a file, it is always missing (#404). Transmission writes it, and its check reads it.
QList<ContentFile> withoutPadding(const QList<ContentFile> &files);

/// `files` looked for under `localFolder` (no trailing '/' needed). `unfinished`: what the engine
/// adds to an unfinished file's name and looks for in a recheck (".!qB", ".part"; #389), "" for
/// nothing: a file not complete yet is found by that name too.
Result check(const QList<ContentFile> &files,
             const QString &localFolder,
             const Stat &stat,
             const QString &unfinished = {});

/// A file's length and the bytes the disk gives it (`st_blocks` × 512).
struct Space
{
    qint64 size = 0;
    qint64 allocated = 0;
};

/// The space of the regular file at a local path; nullopt when nothing (or a folder) is there.
using StatSpace = std::function<std::optional<Space>(const QString &localPath)>;

/// C56 RF3: a file holds its data when the disk gives it at least half its length. A file
/// pre-allocated at its full length (sparse: qBittorrent's placeholder) doesn't.
bool holdsData(const Space &space);

/// `do remove`'s guard (C50 GT1, C56 RF3): which of `files` are under `localFolder` holding
/// their data, whatever their size, skipped ones too (`found` of `files`; `firstMissing` stays
/// the first not found). A placeholder goes in `placeholders`, not in `found`. Any found
/// means the torrent still has files there. An unfinished file's own names count as the file
/// (NAME.!qB, NAME.part; #389), whatever the engine and its progress: `held` has NAME.
Result present(const QList<ContentFile> &files, const QString &localFolder, const StatSpace &stat);

/// The mount points this machine has now (/proc/self/mountinfo) and the ones /etc/fstab
/// names, for `unmountedDrive`.
struct Mounts
{
    QStringList mounted;
    QStringList listed;
};

/// Read from the two files (a test hands its own copies).
Mounts readMounts(const QString &mountinfo = QStringLiteral("/proc/self/mountinfo"),
                  const QString &fstab = QStringLiteral("/etc/fstab"));

/// Whether a local path exists (a file or a folder).
using Exists = std::function<bool(const QString &localPath)>;
bool existsLocal(const QString &localPath);

/// `do remove`'s guard (C50 GT1): "files gone" must mean gone, not a drive unplugged. When
/// `localFolder` is missing and the drive that should hold it isn't mounted, the drive's
/// folder ("/run/media/<user>/SHELF"); "" when the folder is there or its drive is mounted.
/// The rule (assumed in the build, C50 "Built for"):
/// - the folder is at or under an /etc/fstab target that isn't mounted; or
/// - it is under /run/media, /media or /mnt, and the nearest folder of it that exists is
///   not on a filesystem mounted under that root (an empty mount folder, or the top folder
///   gone entirely, as udisks leaves it). A drive mounted there with the folder missing on it
///   is files gone.
/// The drive's folder is the root's next component (two under /run/media, and under /media
/// when the first is `user`).
QString unmountedDrive(const QString &localFolder,
                       const Mounts &mounts,
                       const Exists &exists,
                       const QString &user);

/// QFileInfo on this machine's disk.
std::optional<qint64> statLocal(const QString &localPath);

/// stat(2) on this machine's disk: the length and the allocated bytes.
std::optional<Space> statSpaceLocal(const QString &localPath);

/// A file as the person reads it: its path without the torrent's own top folder, when every
/// file of it sits under that one folder ("Lecture 08.mkv" for "Lectures/Lecture 08.mkv").
QString shownName(const QList<ContentFile> &files, const QString &path);

} // namespace omaseed::core::LocateCheck
