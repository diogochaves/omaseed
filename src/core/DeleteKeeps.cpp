#include "core/DeleteKeeps.hpp"

#include "core/EmptyFolders.hpp"
#include "core/Format.hpp"
#include "core/LocateCheck.hpp"
#include "core/OtherLibraries.hpp"
#include "core/SecondCopy.hpp"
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

QStringList DeleteKeeps::left() const
{
    QStringList out;
    for (const Torrent &torrent : torrents)
        if (torrent.left())
            out << torrent.hash;
    return out;
}

QString DeleteKeeps::unreadableReason()
{
    return QStringLiteral("couldn't read its file list: nothing done");
}

QString DeleteKeeps::doubtReason(const QStringList &servers)
{
    if (servers.isEmpty())
        return QStringLiteral("couldn't read the file list of a torrent beside it: nothing done");
    return QStringLiteral("%1 may use its files (open %2 once, and omaseed knows): nothing done")
        .arg(OtherLibraries::namesText(servers),
             servers.size() == 1 ? QStringLiteral("it") : QStringLiteral("each"));
}

QString DeleteKeeps::sharedReason(const QStringList &servers)
{
    return QStringLiteral("%1 uses its files: nothing done")
        .arg(servers.isEmpty() ? QStringLiteral("another torrent")
                               : OtherLibraries::torrentOn(OtherLibraries::namesText(servers)));
}

QString DeleteKeeps::unansweredReason(const FileOwnership::Unanswered &one)
{
    if (one.own)
        return QStringLiteral("%1 doesn't answer: nothing done").arg(one.folder);
    return QStringLiteral("%1 doesn't answer, so omaseed can't tell whether %2 uses its files: "
                          "nothing done")
        .arg(one.folder,
             one.server.isEmpty() ? QStringLiteral("another torrent")
                                  : OtherLibraries::torrentOn(one.server));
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
    FileOwnership::Outside outside;
    for (const OwnershipTorrent &one : library)
        if (!deleting.contains(one.hash))
            ownership.addOutside(one.hash, &outside);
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
        out.torrents << torrent;
    }
    const QHash<QString, QStringList> elsewhereUsed = ownership.otherServersUsing(hashes);
    for (Torrent &torrent : out.torrents)
        if (!torrent.elsewhere)
            torrent.otherServers = elsewhereUsed.value(torrent.hash);
    QSet<QString> going = deleting;
    // One left alone is outside the delete too: the rest are looked at again beside it, until no
    // other is.
    for (bool again = true; again;) {
        again = false;
        QStringList stay;
        for (Torrent &torrent : out.torrents) {
            if (torrent.left())
                continue;
            // A torrent outside the delete with files under these roots: the engine's delete of
            // the folder would take them too, so omaseed deletes this one's files itself.
            const QStringList roots = ownership.rootsOf(torrent.hash);
            torrent.othersInRoots =
                std::any_of(roots.cbegin(), roots.cend(), [&](const QString &root) {
                    return ownership.isOutsideAt(root, outside);
                });
            // #376, #397: a file of its own that one of them uses, wherever it is; the files of
            // one still downloading elsewhere aren't there.
            if (!torrent.elsewhere) {
                const FileOwnership::Use use = ownership.usedOutside(torrent.hash, outside);
                torrent.sharesFiles = use.used;
                torrent.doubt = use.doubt;
                torrent.unanswered = ownership.unansweredFor(torrent.hash, going);
            }
            if (torrent.left())
                stay << torrent.hash;
        }
        for (const QString &hash : std::as_const(stay)) {
            ownership.addOutside(hash, &outside);
            going.remove(hash);
            again = true;
        }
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
    // Compared by where the files are too, read from the disk now: a file one of them reaches
    // by another path stays (#397).
    const FilePlaces places = FileOwnership(library, localFor).readPlacesFor(hashes);
    const FileOwnership others(rest, localFor, places);
    const FileOwnership all(library, localFor, places);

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
        if (save.isEmpty() || save == QLatin1String("/")) {
            // Its torrent is gone by now: files left behind are said, never taken as deleted.
            out.failed.append({it->contentPath.isEmpty() ? it->savePath : it->contentPath,
                               QStringLiteral("not deleted: this machine can't tell its folder")});
            continue;
        }
        // A folder that stopped answering since the check: whose the files are can't be told now.
        if (const FileOwnership::Unanswered one = all.unansweredFor(hash, deleting);
            !one.folder.isEmpty()) {
            out.failed.append({all.contentPath(hash), unansweredReason(one)});
            continue;
        }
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

QString DeleteKeeps::waitingReason(const QStringList &names)
{
    return QStringLiteral("waiting for %1 to check: nothing deleted yet")
        .arg(names.join(QStringLiteral(", ")));
}

QString DeleteKeeps::unseenSourceReason()
{
    return QStringLiteral("this machine can't see the source folder: nothing deleted");
}

DeleteKeeps::SourceDeleted DeleteKeeps::deleteSource(const QString &hash,
                                                     const QString &sourceSave,
                                                     const QString &targetSave,
                                                     const QList<OwnershipFile> &files,
                                                     const QList<OwnershipTorrent> &library,
                                                     const FileOwnership::LocalFor &localFor,
                                                     const QStringList &waiting,
                                                     const QStringList &bounds,
                                                     const QStringList &keep)
{
    SourceDeleted out;
    // DECISIONS C61 FT6: sharers in the same move each find the copy, and the source goes only
    // once all of them have passed; a sharer still checking may yet be pointed back at it (FT5).
    if (!waiting.isEmpty()) {
        QStringList names;
        for (const QString &other : waiting) {
            const auto it = std::find_if(library.cbegin(), library.cend(), [&other](const auto &t) {
                return t.hash == other;
            });
            names << (it != library.cend() && !it->name.isEmpty() ? it->name : other);
        }
        out.refused = waitingReason(names);
        return out;
    }
    const QString serverSave = SharedData::normalize(sourceSave);
    const QString save = localFor ? SharedData::normalize(localFor(serverSave)) : QString();
    const QString target =
        localFor ? SharedData::normalize(localFor(SharedData::normalize(targetSave))) : QString();
    if (save.isEmpty() || save == QLatin1String("/") || target.isEmpty()) {
        out.refused = unseenSourceReason();
        return out;
    }

    // C61 FT3: who owns what, read again now: the library as it is after the re-point. A torrent
    // still at the source (an outside sharer, or this one pointed back) owns its paths there.
    // By where the files are too (#397): one of them may reach the source by another path.
    QStringList atStake;
    for (const OwnershipFile &file : files)
        atStake << QDir::cleanPath(serverSave + QLatin1Char('/') + relativeOf(file.path));
    const FilePlaces places =
        FileOwnership::readPlaces(library, localFor, {serverSave, targetSave}, atStake);
    const FileOwnership ownership(library, localFor, places);
    // The torrent as it was there, to ask who else may use its files.
    if (!places.unanswered().isEmpty()) {
        OwnershipTorrent there;
        there.hash = QStringLiteral("source");
        there.savePath = serverSave;
        there.contentPath = serverSave;
        there.files = files;
        there.filesKnown = true;
        const FileOwnership with(library + QList<OwnershipTorrent>{there}, localFor, places);
        FileOwnership::Unanswered one = with.unansweredFor(there.hash, {hash});
        if (const QString to = places.unansweredFolder(target); !to.isEmpty())
            one = {to, true};
        if (!one.folder.isEmpty()) {
            out.refused = unansweredReason(one);
            out.unanswered = true;
            return out;
        }
    }
    QList<OwnershipTorrent> rest;
    for (const OwnershipTorrent &other : library)
        if (other.hash != hash)
            rest << other;
    const FileOwnership others(rest, localFor, places);
    // The torrent itself, by its text only: its file at the target being this very one is
    // SecondCopy's to find and say.
    const FileOwnership byText(library, localFor);
    // Who, by name, for FT6's "its copy in FROM stays: NAME seeds it".
    const auto ownersOf = [&](const QString &server) {
        QStringList names;
        for (const OwnershipTorrent &other : library) {
            if (other.hash != hash && ownership.uses(other.hash, server))
                names << other.name;
        }
        return names;
    };

    QStringList emptied;
    QSet<QString> stayedServer; // the torrent's own files left, never also said as kept
    QStringList roots;          // its top folders at the source, server paths
    const auto stay = [&](const QString &local, const QString &server, const QString &why) {
        out.stayed.append({local, why});
        stayedServer.insert(server);
    };
    for (const OwnershipFile &file : files) {
        const QString relative = relativeOf(file.path);
        const QString local = QDir::cleanPath(save + QLatin1Char('/') + relative);
        const QString server = QDir::cleanPath(serverSave + QLatin1Char('/') + relative);
        // Only inside the source save path, never the save path itself.
        if (local == save || !SharedData::isUnder(local, save))
            continue;
        const qsizetype slash = relative.indexOf(QLatin1Char('/'));
        if (slash > 0) {
            const QString root = serverSave + QLatin1Char('/') + relative.left(slash);
            if (!roots.contains(root))
                roots << root;
        }
        if (byText.owns(local) || others.owns(local)) {
            for (const QString &name : ownersOf(server))
                if (!out.sharedWith.contains(name))
                    out.sharedWith << name;
            continue; // C61 FT6: a torrent still uses it; it stays
        }
        const QByteArray encoded = QFile::encodeName(local);
        struct stat info{};
        if (::lstat(encoded.constData(), &info) != 0) {
            if (errno == ENOENT)
                ++out.gone; // already gone: nothing to delete, no failure
            else
                stay(local, server, QString::fromLocal8Bit(std::strerror(errno)));
            continue;
        }
        if (S_ISLNK(info.st_mode)) {
            stay(local, server, QStringLiteral("not deleted: a link"));
            continue;
        }
        if (!S_ISREG(info.st_mode)) {
            stay(local, server, QStringLiteral("not deleted: not a plain file"));
            continue;
        }
        // C61 FT3: only the copy the move checked: a file whose size changed since is not it.
        if (qint64(info.st_size) != file.size) {
            stay(local,
                 server,
                 QStringLiteral("not deleted: its size changed since the move was checked"));
            continue;
        }
        const std::optional<LocateCheck::Space> space = LocateCheck::statSpaceLocal(local);
        // Only a second copy: the same file under another name (a symlink or a bind mount above
        // it, a pool and its drive) is the torrent's own data.
        int error = 0;
        switch (SecondCopy::remove(
            local, QDir::cleanPath(target + QLatin1Char('/') + relative), &error)) {
        case SecondCopy::Removed::Yes:
            break;
        case SecondCopy::Removed::OneFile:
            ++out.oneFile;
            stay(
                local, server, QStringLiteral("not deleted: it is the same file as the one there"));
            continue;
        case SecondCopy::Removed::NoTarget:
            stay(local, server, QStringLiteral("not deleted: its copy can't be read there"));
            continue;
        case SecondCopy::Removed::Failed:
            if (error == ENOENT)
                ++out.gone;
            else
                stay(local, server, QString::fromLocal8Bit(std::strerror(error)));
            continue;
        }
        out.paths.insert(local);
        ++out.files;
        out.bytes += file.size;
        if (space)
            out.freed += space->allocated;
        if (!emptied.contains(parentOf(local)))
            emptied << parentOf(local);
    }

    // RF2: what no torrent owns under its folders there stays, named (keptText).
    if (!roots.isEmpty()) {
        const FileOwnership::Walk walk = ownership.notOwnedUnder(roots);
        for (const FileOwnership::File &file : walk.notOwned)
            if (!stayedServer.contains(file.path))
                out.kept << file;
    }
    // RF6 (C15 M17): the folders that leaves empty, `rmdir` only, never a bound nor past one.
    out.folders = EmptyFolders::removeBelowBounds(emptied, bounds, keep);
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

QString DeleteKeeps::uncheckedText(int unchecked, int of)
{
    if (unchecked <= 0)
        return QString();
    return of == 1 ? QStringLiteral("omaseed can't check its folder for other files: anything "
                                    "else in it goes too.")
                   : QStringLiteral("omaseed can't check %1 of their folders for other files: "
                                    "anything else in them goes too.")
                         .arg(unchecked);
}

} // namespace omaseed::core
