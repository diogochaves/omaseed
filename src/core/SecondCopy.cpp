#include "core/SecondCopy.hpp"

#include <QFile>
#include <QFileInfo>

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace omaseed::core::SecondCopy {

namespace {

bool sameInode(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

/// Two times equal to 100 ns, the finest a network share may keep of them.
bool sameTime(const struct timespec &a, const struct timespec &b)
{
    return a.tv_sec == b.tv_sec && a.tv_nsec / 100 == b.tv_nsec / 100;
}

/// Whether two files on different devices read as one: a pool (mergerfs, overlay) and the drive
/// under it give the same file two devices, but its size and times pass through. Two copies
/// never share the time of their last change, which nobody can set (`cp -p` keeps only the
/// other one); where a drive's clock is so coarse that they do, the source is kept.
bool readsAsOne(const struct stat &a, const struct stat &b)
{
    return a.st_dev != b.st_dev && a.st_size == b.st_size && sameTime(a.st_mtim, b.st_mtim) &&
           sameTime(a.st_ctim, b.st_ctim);
}

/// 0 when a plain file opens at `path` (`info` is its), else the errno. Opened, not only
/// stat'd: a network or FUSE mount may answer a stat from its cache for a file just gone.
int opens(const QByteArray &path, struct stat *info)
{
    const int fd = ::open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0)
        return errno;
    const int failed = ::fstat(fd, info) != 0 ? errno : S_ISREG(info->st_mode) ? 0 : EINVAL;
    ::close(fd);
    return failed;
}

/// A rename that never replaces, also where the filesystem has no RENAME_NOREPLACE.
int renameNoReplace(const QByteArray &from, const QByteArray &to)
{
    if (::renameat2(AT_FDCWD, from.constData(), AT_FDCWD, to.constData(), RENAME_NOREPLACE) == 0)
        return 0;
    if (errno != EINVAL && errno != ENOSYS)
        return errno;
    struct stat there{};
    if (::lstat(to.constData(), &there) == 0)
        return EEXIST;
    if (errno != ENOENT)
        return errno;
    return ::rename(from.constData(), to.constData()) == 0 ? 0 : errno;
}

} // namespace

bool sameEntry(const QString &a, const QString &b)
{
    struct stat one{};
    struct stat other{};
    if (::lstat(QFile::encodeName(a).constData(), &one) != 0 ||
        ::lstat(QFile::encodeName(b).constData(), &other) != 0)
        return false;
    if (!sameInode(one, other))
        return readsAsOne(one, other);
    if (one.st_nlink < 2)
        return true;
    struct stat oneFolder{};
    struct stat otherFolder{};
    // A folder that can't be read counts as the same one: nothing is deleted on a doubt.
    return ::stat(QFile::encodeName(QFileInfo(a).path()).constData(), &oneFolder) != 0 ||
           ::stat(QFile::encodeName(QFileInfo(b).path()).constData(), &otherFolder) != 0 ||
           sameInode(oneFolder, otherFolder);
}

Removed remove(const QString &source, const QString &target, int *error)
{
    *error = 0;
    const QByteArray from = QFile::encodeName(source);
    const QByteArray to = QFile::encodeName(target);
    struct stat before{};
    struct stat after{};
    if (opens(to, &before) != 0)
        return Removed::NoTarget;
    if (sameEntry(source, target))
        return Removed::OneFile;

    // Short and of its own, so a name at the length limit still fits.
    const QByteArray aside = QFile::encodeName(
        QFileInfo(source).path() + QStringLiteral("/.omaseed-aside-%1").arg(::getpid()));
    *error = renameNoReplace(from, aside);
    if (*error != 0)
        return Removed::Failed;
    // Gone, or changed by the rename (an overlay keeps a file open to it that has gone): one file.
    if (opens(to, &after) != 0 || !sameTime(before.st_ctim, after.st_ctim)) {
        // A hard link's change is the source's own rename; sameEntry() told those apart.
        struct stat ours{};
        if (::lstat(aside.constData(), &ours) != 0 || !sameInode(ours, after)) {
            *error = renameNoReplace(aside, from);
            return *error == 0 ? Removed::OneFile : Removed::Failed;
        }
    }
    if (::unlink(aside.constData()) != 0) {
        *error = errno;
        renameNoReplace(aside, from);
        return Removed::Failed;
    }
    return Removed::Yes;
}

} // namespace omaseed::core::SecondCopy
