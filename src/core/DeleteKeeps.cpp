#include "core/DeleteKeeps.hpp"

#include "core/EmptyFolders.hpp"
#include "core/Format.hpp"
#include "core/LocateCheck.hpp"
#include "core/SharedData.hpp"

#include <QDir>
#include <QFile>
#include <QHash>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace omaseed::core {

namespace {

QString relativeOf(const QString &path)
{
    QString result = path;
    result.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (result.startsWith(QLatin1Char('/')))
        result.remove(0, 1);
    return result;
}

QString parentOf(const QString &path)
{
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    return slash <= 0 ? QString() : path.left(slash);
}

} // namespace

bool DeleteKeeps::unchecked() const
{
    return std::any_of(torrents.cbegin(), torrents.cend(), [](const Torrent &torrent) {
        return torrent.unchecked();
    });
}

QStringList DeleteKeeps::keeping() const
{
    QStringList out;
    for (const Torrent &torrent : torrents)
        if (torrent.keeping())
            out << torrent.hash;
    return out;
}

QList<FileOwnership::File> DeleteKeeps::kept() const
{
    QList<FileOwnership::File> out;
    QSet<QString> seen;
    for (const Torrent &torrent : torrents)
        for (const FileOwnership::File &file : torrent.kept)
            if (!seen.contains(file.path)) {
                seen.insert(file.path);
                out << file;
            }
    return out;
}

DeleteKeeps DeleteKeeps::check(const FileOwnership &ownership,
                               const QList<OwnershipTorrent> &library,
                               const QStringList &hashes,
                               const QSet<QString> &elsewhere)
{
    DeleteKeeps out;
    out.library = library;
    const QSet<QString> deleting(hashes.cbegin(), hashes.cend());
    for (const QString &hash : hashes) {
        if (!ownership.contains(hash))
            continue;
        Torrent torrent;
        torrent.hash = hash;
        for (const OwnershipTorrent &one : library)
            if (one.hash == hash)
                torrent.name = one.name;
        torrent.elsewhere = elsewhere.contains(hash);
        const FileOwnership::Walk walk = ownership.notOwnedInRoots({hash});
        torrent.kept = walk.notOwned;
        torrent.seen = walk.seen;
        torrent.capped = walk.capped;
        // A torrent outside the delete with files under these roots: the engine's delete of
        // the folder would take them too, so omaseed deletes this one's files itself.
        const QStringList roots = ownership.rootsOf(hash);
        const auto underRoots = [&roots](const QString &path) {
            return std::any_of(roots.cbegin(), roots.cend(), [&path](const QString &root) {
                return SharedData::isUnder(path, root);
            });
        };
        for (const OwnershipTorrent &other : library) {
            if (deleting.contains(other.hash) || torrent.othersInRoots)
                continue;
            if (!other.filesKnown) {
                const QString content = ownership.contentPath(other.hash);
                torrent.othersInRoots =
                    underRoots(content) ||
                    std::any_of(roots.cbegin(), roots.cend(), [&content](const QString &root) {
                        return SharedData::isUnder(root, content);
                    });
                continue;
            }
            const QList<FileOwnership::File> files = ownership.filesOf(other.hash);
            torrent.othersInRoots =
                std::any_of(files.cbegin(), files.cend(), [&underRoots](const auto &file) {
                    return underRoots(file.path);
                });
        }
        out.torrents << torrent;
    }
    return out;
}

DeleteKeeps::Deleted DeleteKeeps::deleteOwn(const QList<OwnershipTorrent> &library,
                                            const QStringList &hashes,
                                            const FileOwnership::LocalFor &localFor)
{
    Deleted out;
    const QSet<QString> deleting(hashes.cbegin(), hashes.cend());
    // Who still owns what once these are gone: the library without them. A torrent whose list
    // is unknown owns everything under its content path, so a guess never deletes its files.
    QList<OwnershipTorrent> rest;
    for (const OwnershipTorrent &torrent : library)
        if (!deleting.contains(torrent.hash))
            rest << torrent;
    const FileOwnership others(rest, localFor);

    const auto removeOne = [&out](const QString &path) -> bool {
        struct stat info{};
        if (::lstat(QFile::encodeName(path).constData(), &info) != 0)
            return false; // not there: nothing to delete
        if (S_ISDIR(info.st_mode))
            return false; // never a folder
        const std::optional<LocateCheck::Space> space = LocateCheck::statSpaceLocal(path);
        if (::unlink(QFile::encodeName(path).constData()) != 0) {
            out.failed.append({path, QString::fromLocal8Bit(std::strerror(errno))});
            return false;
        }
        out.paths.insert(path);
        ++out.files;
        if (space)
            out.freed += space->allocated;
        return true;
    };

    QHash<QString, QStringList> emptied; // local save path → folders files left
    for (const QString &hash : hashes) {
        const auto it = std::find_if(
            library.cbegin(), library.cend(), [&hash](const auto &t) { return t.hash == hash; });
        if (it == library.cend() || !it->filesKnown)
            continue;
        const QString save =
            localFor ? SharedData::normalize(localFor(SharedData::normalize(it->savePath)))
                     : QString();
        if (save.isEmpty() || save == QLatin1String("/"))
            continue;
        for (const OwnershipFile &file : it->files) {
            const QString local = QDir::cleanPath(save + QLatin1Char('/') + relativeOf(file.path));
            // Only inside its save path, never the save path itself.
            if (local == save || !SharedData::isUnder(local, save))
                continue;
            if (others.owns(local))
                continue;
            for (const QString &path :
                 {local, local + QStringLiteral(".!qB"), local + QStringLiteral(".part")})
                removeOne(path);
            emptied[save] << parentOf(local);
        }
        // libtorrent's part file for pieces of skipped files, in the save path.
        removeOne(save + QStringLiteral("/.") + hash.toLower() + QStringLiteral(".parts"));
    }
    for (auto it = emptied.cbegin(); it != emptied.cend(); ++it)
        out.folders += EmptyFolders::remove(it.key(), it.value(), false);
    return out;
}

QString DeleteKeeps::keptText(const QList<FileOwnership::File> &kept)
{
    if (kept.isEmpty())
        return QString();
    qint64 size = 0;
    QStringList names;
    for (const FileOwnership::File &file : kept) {
        size += file.size;
        if (names.size() < 2)
            names << file.path.mid(file.path.lastIndexOf(QLatin1Char('/')) + 1);
    }
    const QString shown =
        names.join(QStringLiteral(", ")) + (kept.size() > 2 ? QStringLiteral("…") : QString());
    return kept.size() == 1
               ? QStringLiteral("1 file not in any torrent (%1, %2)").arg(shown, Format::size(size))
               : QStringLiteral("%1 files not in any torrent (%2, %3)")
                     .arg(kept.size())
                     .arg(shown, Format::size(size));
}

} // namespace omaseed::core
