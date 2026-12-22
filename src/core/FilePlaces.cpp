#include "core/FilePlaces.hpp"

#include "core/MountInfo.hpp"
#include "core/SecondCopy.hpp"
#include "core/SharedData.hpp"

#include <QFile>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>

namespace omaseed::core {

namespace {

QString parentOf(const QString &path)
{
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    if (slash < 0 || path.size() == 1)
        return QString();
    return slash == 0 ? QStringLiteral("/") : path.left(slash);
}

/// `folder` with `rest` ("" or "/a/b") under it.
QString with(const QString &folder, const QString &rest)
{
    return folder.endsWith(QLatin1Char('/')) && !rest.isEmpty() ? folder + rest.mid(1)
                                                                : folder + rest;
}

/// What of `path` is below `folder`, which holds it: "" or "/a/b".
QString restOf(const QString &path, const QString &folder)
{
    const QString rest = path.mid(folder.size());
    return rest.isEmpty() || rest.startsWith(QLatin1Char('/')) ? rest : QLatin1Char('/') + rest;
}

bool isFolder(const QString &path, struct stat *info)
{
    return ::stat(QFile::encodeName(path).constData(), info) == 0 && S_ISDIR(info->st_mode);
}

/// A filesystem that may show files another one holds: a pool, a FUSE or a network mount. They
/// have no drive of their own (device major 0); the ones listed have none either, and show
/// only their own files.
bool showsOthers(const MountInfo::Entry &mount)
{
    static const QSet<QString> own{QStringLiteral("btrfs"),
                                   QStringLiteral("zfs"),
                                   QStringLiteral("bcachefs"),
                                   QStringLiteral("tmpfs"),
                                   QStringLiteral("ramfs")};
    return mount.majMin.startsWith(QLatin1String("0:")) && !own.contains(mount.fsType);
}

/// The top of what `mount` shows, as keys write it: "8:1:", "8:1:/films" for a bind of a folder.
QString topOf(const MountInfo::Entry &mount)
{
    return mount.majMin + QLatin1Char(':') +
           (mount.root == QLatin1String("/") ? QString() : mount.root);
}

/// A path on this machine as it really is.
struct Real
{
    QString path; ///< symlinks followed; what isn't there yet kept as given
    const MountInfo::Entry *mount = nullptr;
    /// Where its filesystem has it: "8:1:/films/Movie".
    QString key() const
    {
        return mount == nullptr ? path : topOf(*mount) + restOf(path, mount->mountPoint);
    }
};

Real realOf(const QString &path, const QList<MountInfo::Entry> &mounts)
{
    Real real;
    QString at = path;
    for (; !at.isEmpty(); at = parentOf(at)) {
        char *found = ::realpath(QFile::encodeName(at).constData(), nullptr);
        if (found == nullptr)
            continue;
        const QString there = QFile::decodeName(found);
        std::free(found);
        real.path = with(there, restOf(path, at));
        // The mount it is on: the one the kernel says, or by its path where it doesn't.
        struct statx info{};
        const bool told = ::statx(AT_FDCWD,
                                  QFile::encodeName(there).constData(),
                                  AT_NO_AUTOMOUNT,
                                  STATX_MNT_ID,
                                  &info) == 0 &&
                          (info.stx_mask & STATX_MNT_ID) != 0;
        for (const MountInfo::Entry &mount : mounts) {
            if (!SharedData::isUnder(there, mount.mountPoint))
                continue;
            if (told ? quint64(mount.id) == info.stx_mnt_id
                     : real.mount == nullptr ||
                           mount.mountPoint.size() >= real.mount->mountPoint.size())
                real.mount = &mount;
        }
        return real;
    }
    real.path = path;
    return real;
}

/// The links to folders straight in `folder`: their paths.
QStringList folderLinksIn(const QString &folder)
{
    QStringList out;
    DIR *dir = ::opendir(QFile::encodeName(folder).constData());
    if (dir == nullptr)
        return out;
    while (const dirent *entry = ::readdir(dir)) {
        if (entry->d_type != DT_LNK && entry->d_type != DT_UNKNOWN)
            continue;
        const QString path = with(folder, QLatin1Char('/') + QFile::decodeName(entry->d_name));
        struct stat info{};
        if (entry->d_type == DT_UNKNOWN &&
            (::lstat(QFile::encodeName(path).constData(), &info) != 0 || !S_ISLNK(info.st_mode)))
            continue;
        if (isFolder(path, &info))
            out << path;
    }
    ::closedir(dir);
    return out;
}

} // namespace

FilePlaces FilePlaces::read(const QStringList &folders, const QStringList &atStake)
{
    FilePlaces out;
    const QList<MountInfo::Entry> mounts = MountInfo::read();
    const auto place = [](const Real &real) {
        return Place{real.key(),
                     real.mount == nullptr ? QString() : real.mount->majMin,
                     real.mount != nullptr && showsOthers(*real.mount)};
    };

    QHash<QString, Real> realFolders; // each folder given, once
    QHash<QPair<quint64, quint64>, QString> byInode;
    for (const QString &folder : folders) {
        const QString path = SharedData::normalize(folder);
        if (path.isEmpty() || out.m_read.contains(path))
            continue;
        out.m_read.insert(path);
        const Real real = realOf(path, mounts);
        const Place at = place(real);
        out.m_folders.insert(path, at);
        realFolders.insert(path, real);
        // One folder under two names a path doesn't tell (exFAT in another case).
        struct stat info{};
        if (isFolder(path, &info)) {
            const QPair<quint64, quint64> inode(info.st_dev, info.st_ino);
            const auto known = byInode.constFind(inode);
            if (known == byInode.constEnd())
                byInode.insert(inode, at.key);
            else
                out.join(at.key, *known);
        }
        for (const QString &link : folderLinksIn(path))
            if (!out.m_folders.contains(link))
                out.m_folders.insert(link, place(realOf(link, mounts)));
        // What is mounted below it is somewhere else.
        for (const MountInfo::Entry &mount : mounts) {
            if (mount.mountPoint == real.path || !SharedData::isUnder(mount.mountPoint, real.path))
                continue;
            const QString below = with(path, restOf(mount.mountPoint, real.path));
            if (!out.m_folders.contains(below))
                out.m_folders.insert(below, place(realOf(below, mounts)));
        }
    }

    // A pool and the drive under it. Each folder's files at stake, looked for in every folder read
    // across a pool: under it, by the last parts of their paths, longest first.
    QHash<QString, QStringList> stakes; // folder → names
    for (const QString &file : atStake) {
        const QString path = SharedData::normalize(file);
        stakes[parentOf(path)] << path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
    }
    for (auto it = stakes.cbegin(); it != stakes.cend(); ++it) {
        const Real mine = realOf(it.key(), mounts);
        if (mine.mount == nullptr)
            continue;
        const bool mineShows = showsOthers(*mine.mount);
        const QStringList parts = mine.path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (auto other = realFolders.cbegin(); other != realFolders.cend(); ++other) {
            const Real &theirs = other.value();
            if (theirs.mount == nullptr || theirs.mount->majMin == mine.mount->majMin)
                continue;
            const bool theirsShows = showsOthers(*theirs.mount);
            if (!mineShows && !theirsShows)
                continue;
            for (qsizetype from = 0; from <= parts.size(); ++from) {
                const QStringList tail = parts.mid(from);
                const QString there =
                    tail.isEmpty()
                        ? theirs.path
                        : with(theirs.path, QLatin1Char('/') + tail.join(QLatin1Char('/')));
                struct stat info{};
                if (!isFolder(there, &info))
                    continue;
                const Real found = realOf(there, mounts);
                if (found.mount == nullptr || found.mount->majMin == mine.mount->majMin ||
                    out.resolved(found.key()) == out.resolved(mine.key()))
                    continue;
                const bool same =
                    std::any_of(it.value().cbegin(), it.value().cend(), [&](const QString &name) {
                        return SecondCopy::sameEntry(with(mine.path, QLatin1Char('/') + name),
                                                     with(there, QLatin1Char('/') + name));
                    });
                if (!same)
                    continue;
                // The same as far up as their names agree: the pool's root and the drive's.
                QString one = mine.key();
                QString two = found.key();
                const QString oneTop = topOf(*mine.mount);
                const QString twoTop = topOf(*found.mount);
                while (one != oneTop && two != twoTop &&
                       one.section(QLatin1Char('/'), -1) == two.section(QLatin1Char('/'), -1)) {
                    one.truncate(one.lastIndexOf(QLatin1Char('/')));
                    two.truncate(two.lastIndexOf(QLatin1Char('/')));
                }
                out.join(one, two);
            }
        }
    }
    return out;
}

void FilePlaces::join(const QString &one, const QString &two)
{
    // A drive in two pools joins them too, so what is joined is what each goes by already.
    QList<QPair<QString, QString>> pairs{{one, two}};
    while (!pairs.isEmpty()) {
        const auto [first, second] = pairs.takeLast();
        QString from = resolved(first);
        QString to = resolved(second);
        if (from == to)
            continue;
        // Always to the shorter, or the first of two as long, whatever is below them: each step
        // of resolved() then goes down, and it can't go round.
        if (from.size() < to.size() || (from.size() == to.size() && from < to))
            std::swap(from, to);
        // A folder under it went by a name of its own: the same folder under `to` goes by it.
        for (auto it = m_same.begin(); it != m_same.end();) {
            if (SharedData::isUnder(it.key(), from)) {
                pairs.append({it.key(), it.value()});
                it = m_same.erase(it);
            } else {
                ++it;
            }
        }
        m_same.insert(from, to);
    }
}

QString FilePlaces::resolved(const QString &path) const
{
    if (m_same.isEmpty())
        return path;
    QString key = path;
    for (QString at = key; !at.isEmpty();) {
        const auto same = m_same.constFind(at);
        if (same == m_same.constEnd()) {
            at = parentOf(at);
            continue;
        }
        key = with(*same, restOf(key, at)); // shorter, or earlier: join()
        at = key;
    }
    return key;
}

QString FilePlaces::key(const QString &local) const
{
    for (QString at = local; !at.isEmpty(); at = parentOf(at)) {
        const auto found = m_folders.constFind(at);
        if (found != m_folders.constEnd())
            return resolved(with(found->key, restOf(local, at)));
    }
    return local;
}

bool FilePlaces::knows(const QStringList &folders) const
{
    return std::all_of(folders.cbegin(), folders.cend(), [this](const QString &folder) {
        return m_read.contains(SharedData::normalize(folder));
    });
}

bool FilePlaces::acrossPool(const QStringList &folders) const
{
    return std::any_of(folders.cbegin(), folders.cend(), [this](const QString &folder) {
        const auto mine = m_folders.constFind(SharedData::normalize(folder));
        return mine != m_folders.constEnd() &&
               std::any_of(m_folders.cbegin(), m_folders.cend(), [&mine](const Place &other) {
                   return other.mount != mine->mount && (mine->view || other.view);
               });
    });
}

} // namespace omaseed::core
