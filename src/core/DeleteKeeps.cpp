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

QStringList DeleteKeeps::unreadable() const
{
    QStringList out;
    for (const Torrent &torrent : torrents)
        if (torrent.unreadable())
            out << torrent.hash;
    return out;
}

QString DeleteKeeps::unreadableReason()
{
    return QStringLiteral("couldn't read its file list: nothing done");
}

QString DeleteKeeps::serverGoneReason()
{
    return QStringLiteral("the server went away: nothing deleted");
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
            if (one.hash == hash) {
                torrent.name = one.name;
                torrent.filesKnown = one.filesKnown;
            }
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

    // `size`: the size its torrent's list gives, checked against the file's own before it
    // goes (-1: none to check, qBittorrent's `.parts`).
    const auto removeOne = [&out](const QString &path, qint64 size) -> bool {
        const QByteArray encoded = QFile::encodeName(path);
        struct stat info{};
        if (::lstat(encoded.constData(), &info) != 0) {
            if (errno != ENOENT) // not there: nothing to delete
                out.failed.append({path, QString::fromLocal8Bit(std::strerror(errno))});
            return false;
        }
        if (S_ISDIR(info.st_mode) || S_ISLNK(info.st_mode))
            return false; // never a folder, never a link (FileOwnership counts it kept)
        if (!S_ISREG(info.st_mode)) {
            out.failed.append({path, QStringLiteral("not deleted: not a plain file")});
            return false;
        }
        // Not the torrent's if its size isn't: a guess at this machine's path gone wrong
        // (FreeSpace's) must never take someone else's file. Its blocks may be fewer (a
        // partial or sparse file); its size may not differ.
        if (size >= 0 && qint64(info.st_size) != size) {
            out.failed.append({path, QStringLiteral("not deleted: its size isn't the torrent's")});
            return false;
        }
        const std::optional<LocateCheck::Space> space = LocateCheck::statSpaceLocal(path);
        if (::unlink(encoded.constData()) != 0) {
            if (errno != ENOENT) // gone meanwhile: nothing left to delete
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
                removeOne(path, file.size);
            emptied[save] << parentOf(local);
        }
        // libtorrent's part file for pieces of skipped files, in the save path.
        removeOne(save + QStringLiteral("/.") + hash.toLower() + QStringLiteral(".parts"), -1);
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
