#include "core/FileOwnership.hpp"

#include "core/LandingFiles.hpp"
#include "core/SharedData.hpp"

#include <QDirIterator>
#include <QFileInfo>
#include <QMap>

#include <algorithm>

namespace omaseed::core {

namespace {

/// "a/b" with '\' read as '/', no leading or trailing '/'.
QString relativeOf(const QString &path)
{
    QString result = path;
    result.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (result.startsWith(QLatin1Char('/')))
        result.remove(0, 1);
    while (result.endsWith(QLatin1Char('/')))
        result.chop(1);
    return result;
}

QString joined(const QString &folder, const QString &relative)
{
    if (relative.isEmpty())
        return folder;
    return folder.endsWith(QLatin1Char('/')) ? folder + relative
                                             : folder + QLatin1Char('/') + relative;
}

/// `folders` normalized, each once, none under another.
QStringList outermost(const QStringList &folders)
{
    QStringList sorted;
    for (const QString &folder : folders) {
        const QString normal = SharedData::normalize(folder);
        if (!normal.isEmpty() && !sorted.contains(normal))
            sorted.append(normal);
    }
    std::sort(sorted.begin(), sorted.end());
    QStringList result;
    for (const QString &folder : std::as_const(sorted)) {
        const bool inside = std::any_of(result.cbegin(), result.cend(), [&](const QString &kept) {
            return SharedData::isUnder(folder, kept);
        });
        if (!inside)
            result.append(folder);
    }
    return result;
}

/// The folder above `path`: "/" for "/a", "" for "/" and for a place's top ("8:1:").
QString above(const QString &path)
{
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    return slash == 0 && path.size() > 1 ? QStringLiteral("/")
                                         : path.left(std::max<qsizetype>(0, slash));
}

/// `path` and every folder above it, into `holders`.
void addHolders(const QString &path, QSet<QString> *holders)
{
    for (QString at = path; !at.isEmpty() && !holders->contains(at); at = above(at))
        holders->insert(at);
}

/// Whether `path` is one of `folders`, or under one.
bool isUnderOne(const QString &path, const QSet<QString> &folders)
{
    if (folders.isEmpty())
        return false;
    for (QString at = path; !at.isEmpty(); at = above(at))
        if (folders.contains(at))
            return true;
    return false;
}

} // namespace

FileOwnership::FileOwnership(const QList<OwnershipTorrent> &library,
                             LocalFor localFor,
                             FilePlaces places,
                             LocalFor nameFor)
    : m_library(library)
    , m_localFor(std::move(localFor))
    , m_nameFor(nameFor ? std::move(nameFor) : m_localFor)
    , m_places(std::move(places))
{
    for (qsizetype i = 0; i < m_library.size(); ++i)
        m_index.insert(m_library.at(i).hash, i);
}

const OwnershipTorrent *FileOwnership::find(const QString &hash) const
{
    const auto at = m_index.constFind(hash);
    return at == m_index.constEnd() ? nullptr : &m_library.at(*at);
}

QString FileOwnership::localOf(const QString &serverPath) const
{
    const QString key = SharedData::normalize(serverPath);
    const auto known = m_localCache.constFind(key);
    if (known != m_localCache.constEnd())
        return *known;
    const QString local = m_localFor ? SharedData::normalize(m_localFor(key)) : QString();
    m_localCache.insert(key, local);
    return local;
}

QString FileOwnership::localOf(const OwnershipTorrent &torrent, const QString &path) const
{
    return torrent.otherServer.isEmpty() ? localOf(path) : SharedData::normalize(path);
}

QString FileOwnership::placeOf(const OwnershipTorrent &torrent, const QString &path) const
{
    return torrent.otherServer.isEmpty() ? placeOf(path)
                                         : m_places.key(SharedData::normalize(path));
}

FilePlaces FileOwnership::readPlaces(const QList<OwnershipTorrent> &library,
                                     const LocalFor &localFor,
                                     const QStringList &folders,
                                     const QStringList &atStake)
{
    if (!localFor)
        return {};
    QStringList locals;
    QSet<QString> asked;
    QSet<QString> others;
    const auto add = [&](const QString &serverPath) {
        const QString path = SharedData::normalize(serverPath);
        if (path.isEmpty() || asked.contains(path))
            return;
        asked.insert(path);
        if (const QString local = localFor(path); !local.isEmpty())
            locals << local;
    };
    for (const QString &folder : folders)
        add(folder);
    for (const OwnershipTorrent &torrent : library) {
        if (!torrent.otherServer.isEmpty()) {
            if (!others.contains(torrent.savePath))
                locals << torrent.savePath;
            others.insert(torrent.savePath);
            continue;
        }
        add(torrent.savePath);
        for (const QString &save : torrent.alsoAt)
            add(save);
        // Content outside the save path (the incomplete folder): the folder it is in.
        const QString content = SharedData::normalize(torrent.contentPath);
        if (!content.isEmpty() &&
            !SharedData::isUnder(content, SharedData::normalize(torrent.savePath)))
            add(content.left(std::max<qsizetype>(1, content.lastIndexOf(QLatin1Char('/')))));
    }
    QStringList files;
    files.reserve(atStake.size());
    for (const QString &file : atStake)
        if (const QString local = localFor(file); !local.isEmpty())
            files << local;
    return FilePlaces::read(locals, files);
}

FilePlaces FileOwnership::readPlacesFor(const QStringList &hashes) const
{
    QStringList files;
    for (const QString &hash : hashes)
        for (const File &file : filesOf(hash))
            files << file.path;
    return readPlaces(m_library, m_nameFor, {}, files);
}

QString FileOwnership::placeOf(const QString &serverPath) const
{
    const QString local = m_nameFor ? m_nameFor(SharedData::normalize(serverPath)) : QString();
    return local.isEmpty() ? QString() : m_places.key(SharedData::normalize(local));
}

bool FileOwnership::isAt(const QString &path, const QString &folder) const
{
    if (SharedData::isUnder(path, folder))
        return true;
    const QString place = placeOf(path);
    return !place.isEmpty() && SharedData::isUnder(place, placeOf(folder));
}

QList<FileOwnership::Spot> FileOwnership::spotsOf(const OwnershipTorrent &torrent)
{
    const QString save = SharedData::normalize(torrent.savePath);
    QList<Spot> spots{{save,
                       torrent.contentPath.trimmed().isEmpty()
                           ? joined(save, relativeOf(torrent.name))
                           : SharedData::normalize(torrent.contentPath)}};
    for (const QString &also : torrent.alsoAt) {
        const QString there = SharedData::normalize(also);
        if (there.isEmpty() || there == save)
            continue;
        const QString content = LandingFiles::contentAt(save, spots.constFirst().content, there);
        spots.append({there, content});
    }
    return spots;
}

QString FileOwnership::contentPath(const QString &hash) const
{
    const OwnershipTorrent *torrent = find(hash);
    return torrent ? spotsOf(*torrent).constFirst().content : QString();
}

QList<FileOwnership::File> FileOwnership::filesAt(const OwnershipTorrent &torrent,
                                                  const QString &save)
{
    QList<File> result;
    result.reserve(torrent.files.size());
    for (const OwnershipFile &file : torrent.files)
        result.append({joined(save, relativeOf(file.path)), file.size, file.done});
    return result;
}

QList<FileOwnership::File> FileOwnership::filesOf(const QString &hash) const
{
    const OwnershipTorrent *torrent = find(hash);
    return torrent && torrent->filesKnown
               ? filesAt(*torrent, SharedData::normalize(torrent->savePath))
               : QList<File>();
}

QStringList FileOwnership::rootsOf(const QString &hash) const
{
    const OwnershipTorrent *torrent = find(hash);
    if (!torrent)
        return {};
    const QString save = SharedData::normalize(torrent->savePath);
    QStringList roots;
    if (!torrent->filesKnown) {
        const QString content = contentPath(hash);
        if (content != save && SharedData::isUnder(content, save))
            roots.append(content);
        return roots;
    }
    for (const OwnershipFile &file : torrent->files) {
        const QString relative = relativeOf(file.path);
        const qsizetype slash = relative.indexOf(QLatin1Char('/'));
        if (slash <= 0)
            continue;
        const QString root = joined(save, relative.left(slash));
        if (!roots.contains(root))
            roots.append(root);
    }
    std::sort(roots.begin(), roots.end());
    return roots;
}

QStringList FileOwnership::sharesWith(const QString &hash) const
{
    return sharing(hash, false);
}

QStringList FileOwnership::missingFilesToShare(const QString &hash) const
{
    return sharing(hash, true);
}

QStringList FileOwnership::sharing(const QString &hash, bool needed) const
{
    if (!contains(hash))
        return {};
    QList<SharedDataRow> rows;
    rows.reserve(m_library.size());
    QHash<QString, QStringList> files;
    for (const OwnershipTorrent &torrent : m_library) {
        if (!torrent.otherServer.isEmpty())
            continue;
        SharedDataRow row{torrent.hash, torrent.savePath, contentPath(torrent.hash), torrent.size};
        row.alsoAt = torrent.alsoAt;
        rows.append(row);
        if (torrent.filesKnown) {
            QStringList names;
            names.reserve(torrent.files.size());
            for (const OwnershipFile &file : torrent.files)
                names.append(relativeOf(file.path));
            files.insert(torrent.hash, names);
        }
    }
    const SharedData::Result found = SharedData::find(
        {hash}, rows, files, [this](const QString &path) { return placeOf(path); });
    return needed ? found.needFiles : found.outsideOf.value(hash);
}

QStringList FileOwnership::missingFilesFor(const QStringList &folders) const
{
    const QStringList walked = outermost(folders);
    QStringList places;
    for (const QString &folder : walked)
        if (const QString place = placeOf(folder); !place.isEmpty())
            places << place;
    const auto meets = [](const QStringList &among, const QString &content, const QString &save) {
        return std::any_of(among.cbegin(), among.cend(), [&](const QString &f) {
            return SharedData::isUnder(content, f) || SharedData::isUnder(f, content) ||
                   SharedData::isUnder(save, f);
        });
    };
    QStringList result;
    for (const OwnershipTorrent &torrent : m_library) {
        if (torrent.filesKnown || walked.isEmpty() || !torrent.otherServer.isEmpty())
            continue;
        const QList<Spot> spots = spotsOf(torrent);
        if (std::any_of(spots.cbegin(), spots.cend(), [&](const Spot &at) {
                return meets(walked, at.content, at.save) ||
                       meets(places, placeOf(at.content), placeOf(at.save));
            }))
            result.append(torrent.hash);
    }
    return result;
}

QStringList FileOwnership::missingFilesForDelete(const QStringList &hashes) const
{
    QStringList roots;
    for (const QString &hash : hashes)
        roots << rootsOf(hash);
    const QStringList underRoots = missingFilesFor(roots);
    // Every folder that holds one of their files, by text and by place: the library's torrents
    // are then looked up in it, not compared with each file.
    QSet<QString> holders;
    for (const QString &hash : hashes) {
        const OwnershipTorrent *own = find(hash);
        if (!own || !own->filesKnown)
            continue;
        for (const Spot &at : spotsOf(*own))
            for (const File &file : filesAt(*own, at.save)) {
                addHolders(file.path, &holders);
                addHolders(placeOf(file.path), &holders);
            }
    }
    QStringList result;
    for (const OwnershipTorrent &torrent : m_library) {
        if (torrent.filesKnown || !torrent.otherServer.isEmpty())
            continue;
        const QList<Spot> spots = spotsOf(torrent);
        if (underRoots.contains(torrent.hash) ||
            std::any_of(spots.cbegin(), spots.cend(), [&](const Spot &at) {
                return holders.contains(at.content) || holders.contains(placeOf(at.content));
            }))
            result.append(torrent.hash);
    }
    return result;
}

void FileOwnership::addOutside(const QString &hash, Outside *outside) const
{
    const OwnershipTorrent *torrent = find(hash);
    if (!torrent)
        return;
    for (const Spot &at : spotsOf(*torrent)) {
        QList<File> files;
        if (torrent->filesKnown)
            files = filesAt(*torrent, at.save);
        else
            files.append({at.content, 0, 0});
        QSet<QString> &own = torrent->filesKnown     ? outside->files
                             : at.content == at.save ? outside->loose
                                                     : outside->whole;
        for (const File &file : files) {
            const QString place = placeOf(*torrent, file.path);
            if (torrent->otherServer.isEmpty()) {
                own.insert(file.path);
                addHolders(file.path, &outside->holders);
            }
            if (!place.isEmpty()) {
                own.insert(place);
                addHolders(place, &outside->holders);
            }
        }
    }
}

bool FileOwnership::uses(const QString &hash, const QString &path) const
{
    const OwnershipTorrent *torrent = find(hash);
    if (!torrent)
        return false;
    const QList<Spot> spots = spotsOf(*torrent);
    const bool ours = torrent->otherServer.isEmpty();
    const QString place = placeOf(path);
    return std::any_of(spots.cbegin(), spots.cend(), [&](const Spot &at) {
        if (!torrent->filesKnown)
            return ours ? isAt(path, at.content)
                        : !place.isEmpty() &&
                              SharedData::isUnder(place, placeOf(*torrent, at.content));
        const QList<File> files = filesAt(*torrent, at.save);
        return std::any_of(files.cbegin(), files.cend(), [&](const File &file) {
            return (ours && file.path == path) ||
                   (!place.isEmpty() && placeOf(*torrent, file.path) == place);
        });
    });
}

FileOwnership::Use FileOwnership::usedOutside(const QString &hash, const Outside &outside) const
{
    Use use;
    const OwnershipTorrent *own = find(hash);
    if (!own)
        return use;
    const QList<Spot> spots = spotsOf(*own);
    if (!own->filesKnown) {
        use.doubt = std::any_of(spots.cbegin(), spots.cend(), [&](const Spot &at) {
            return isOutsideAt(at.content, outside);
        });
        return use;
    }
    for (const Spot &at : spots) {
        for (const File &file : filesAt(*own, at.save)) {
            const Use one = fileUsedOutside(file.path, outside);
            use.used = use.used || one.used;
            use.doubt = use.doubt || one.doubt;
            if (use.used && use.doubt)
                return use;
        }
    }
    return use;
}

FileOwnership::Use FileOwnership::fileUsedOutside(const QString &path, const Outside &outside) const
{
    const QString place = placeOf(path);
    // With a folder of its own, what is in it is its; without one it may be any file.
    return {outside.files.contains(path) || outside.files.contains(place) ||
                isUnderOne(path, outside.whole) || isUnderOne(place, outside.whole),
            isUnderOne(path, outside.loose) || isUnderOne(place, outside.loose)};
}

QMap<QString, FileOwnership::Outside> FileOwnership::otherServers() const
{
    QMap<QString, Outside> servers;
    for (const OwnershipTorrent &torrent : m_library)
        if (!torrent.otherServer.isEmpty())
            addOutside(torrent.hash, &servers[torrent.otherServer]);
    return servers;
}

QHash<QString, QStringList> FileOwnership::otherServersUsing(const QStringList &hashes) const
{
    QHash<QString, QStringList> out;
    const QMap<QString, Outside> servers = otherServers();
    if (servers.isEmpty())
        return out;
    for (const QString &hash : hashes) {
        const QStringList roots = rootsOf(hash);
        for (auto it = servers.cbegin(); it != servers.cend(); ++it) {
            const Use use = usedOutside(hash, *it);
            if (use.used || use.doubt ||
                std::any_of(roots.cbegin(), roots.cend(), [&](const QString &root) {
                    return isOutsideAt(root, *it);
                }))
                out[hash] << it.key();
        }
    }
    return out;
}

FileOwnership::Elsewhere FileOwnership::usedElsewhere(const QStringList &hashes) const
{
    Elsewhere out;
    const QMap<QString, Outside> servers = otherServers();
    if (servers.isEmpty())
        return out;
    QSet<QString> counted;
    for (const QString &hash : hashes) {
        const OwnershipTorrent *own = find(hash);
        if (own == nullptr)
            continue;
        for (auto it = servers.cbegin(); it != servers.cend(); ++it) {
            const Use use = usedOutside(hash, *it);
            if (!use.used && !use.doubt)
                continue;
            // Its own list unknown, its content answers: only one with no folder of its own there
            // leaves it open.
            const QList<Spot> spots = spotsOf(*own);
            const bool sure =
                use.used ||
                (!own->filesKnown && std::any_of(spots.cbegin(), spots.cend(), [&](const Spot &at) {
                    const QString place = placeOf(at.content);
                    return it->holders.contains(place) || isUnderOne(place, it->whole);
                }));
            (sure ? out.servers : out.maybe)[hash] << it.key();
        }
        if (!out.servers.contains(hash))
            continue;
        for (const File &file : filesOf(hash)) {
            const QString place = placeOf(file.path);
            const QString &key = place.isEmpty() ? file.path : place;
            if (counted.contains(key) ||
                std::none_of(servers.cbegin(), servers.cend(), [&](const Outside &outside) {
                    return fileUsedOutside(file.path, outside).used;
                }))
                continue;
            counted.insert(key);
            out.bytes += file.size;
        }
    }
    return out;
}

QStringList FileOwnership::namesOf(const OwnershipTorrent &torrent) const
{
    const auto named = [&](const QString &path) {
        const QString local = !torrent.otherServer.isEmpty() ? path
                              : m_nameFor                    ? m_nameFor(path)
                                                             : QString();
        return SharedData::normalize(local);
    };
    QStringList out;
    for (const Spot &at : spotsOf(torrent)) {
        if (at.content != at.save)
            out << named(at.content);
        if (torrent.filesKnown)
            for (const File &file : filesAt(torrent, at.save))
                out << named(file.path);
    }
    out.removeAll(QString());
    return out;
}

const QList<FileOwnership::Lost> &FileOwnership::lost() const
{
    if (m_lost)
        return *m_lost;
    QList<Lost> &out = m_lost.emplace();
    if (m_places.unanswered().isEmpty())
        return out;
    for (qsizetype row = 0; row < m_library.size(); ++row) {
        const OwnershipTorrent &torrent = m_library.at(row);
        const QStringList paths = namesOf(torrent);
        QStringList looked = paths;
        if (paths.isEmpty())
            looked << (torrent.otherServer.isEmpty()
                           ? (m_nameFor ? m_nameFor(SharedData::normalize(torrent.savePath))
                                        : QString())
                           : torrent.savePath);
        for (const QString &path : std::as_const(looked))
            if (const QString folder = m_places.unansweredFolder(path); !folder.isEmpty()) {
                out.append({row, folder, paths});
                break;
            }
    }
    return out;
}

FileOwnership::Unanswered FileOwnership::unansweredFor(const QString &hash,
                                                       const QSet<QString> &deleting) const
{
    const OwnershipTorrent *own = find(hash);
    if (own == nullptr || lost().isEmpty())
        return {};
    for (const Lost &one : lost())
        if (one.row == m_index.value(hash))
            return {one.folder, true};
    // Its files by name and by place: a link to its folder may lead to one of another name.
    PathNames names;
    for (const QString &path : namesOf(*own)) {
        names.add(path);
        names.add(m_places.key(path));
    }
    const bool any = names.isEmpty();
    for (const Lost &one : lost()) {
        const OwnershipTorrent &other = m_library.at(one.row);
        if (deleting.contains(other.hash))
            continue;
        if (any || one.paths.isEmpty() ||
            std::any_of(one.paths.cbegin(), one.paths.cend(), [&names](const QString &path) {
                return names.meets(path);
            }))
            return {one.folder, false, other.otherServer};
    }
    return {};
}

QHash<QString, QStringList> FileOwnership::unansweredElsewhere(const QStringList &hashes) const
{
    QHash<QString, QStringList> out;
    if (m_places.unanswered().isEmpty())
        return out;
    QSet<QString> others;
    for (const OwnershipTorrent &torrent : m_library)
        if (torrent.otherServer.isEmpty())
            others.insert(torrent.hash);
    for (const QString &hash : hashes)
        if (const Unanswered one = unansweredFor(hash, others); !one.server.isEmpty())
            out[hash] << one.server;
    return out;
}

bool FileOwnership::isOutsideAt(const QString &path, const Outside &outside) const
{
    const auto meets = [&outside](const QString &at) {
        return outside.holders.contains(at) || isUnderOne(at, outside.whole) ||
               isUnderOne(at, outside.loose);
    };
    return meets(path) || meets(placeOf(path));
}

void FileOwnership::buildOwned() const
{
    if (m_ownedBuilt)
        return;
    m_ownedBuilt = true;
    for (const OwnershipTorrent &torrent : m_library) {
        for (const Spot &at : spotsOf(torrent)) {
            if (!torrent.filesKnown) {
                const QString local = localOf(torrent, at.content);
                if (!local.isEmpty())
                    m_ownedWhole << local << m_places.key(local);
                continue;
            }
            const QString save = localOf(torrent, at.save);
            if (save.isEmpty())
                continue;
            for (const OwnershipFile &file : torrent.files) {
                const QString local = joined(save, relativeOf(file.path));
                m_owned.insert(local);
                m_owned.insert(m_places.key(local));
            }
        }
    }
}

bool FileOwnership::owns(const QString &local) const
{
    buildOwned();
    const QString place = m_places.key(local);
    const auto isOwned = [this](const QString &path) {
        if (m_owned.contains(path))
            return true;
        for (const char *suffix : {".!qB", ".part"}) {
            const QLatin1String end(suffix);
            if (path.endsWith(end) && m_owned.contains(path.chopped(end.size())))
                return true;
        }
        return isUnderOne(path, m_ownedWhole);
    };
    const QString name = local.mid(local.lastIndexOf(QLatin1Char('/')) + 1);
    if (name.startsWith(QLatin1Char('.')) && name.endsWith(QLatin1String(".parts")))
        return true;
    return isOwned(local) || (place != local && isOwned(place));
}

FileOwnership::Walk FileOwnership::notOwnedUnder(const QStringList &folders, int cap) const
{
    Walk walk;
    int looked = 0;
    for (const QString &folder : outermost(folders)) {
        if (walk.capped)
            break;
        const QString local = localOf(folder);
        if (local.isEmpty() || !m_places.unansweredFolder(local).isEmpty()) {
            walk.seen = false;
            continue;
        }
        if (!QFileInfo(local).isDir())
            continue;
        // Folders are listed too, for the links among them; none is followed (#346): a link
        // is never a torrent's file, whatever it points at, so it counts as not owned and a
        // delete keeps it.
        QDirIterator it(local,
                        QDir::Files | QDir::Dirs | QDir::Hidden | QDir::System |
                            QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QFileInfo info = it.fileInfo();
            if (!info.isSymLink() && info.isDir()) // never what a link leads to
                continue;
            if (++looked > cap) {
                walk.capped = true;
                break;
            }
            if (!info.isSymLink() && owns(path))
                continue;
            walk.notOwned.append({joined(folder, relativeOf(path.mid(local.size()))),
                                  info.isSymLink() ? 0 : info.size(),
                                  0});
        }
    }
    std::sort(walk.notOwned.begin(), walk.notOwned.end(), [](const File &a, const File &b) {
        return a.path < b.path;
    });
    return walk;
}

FileOwnership::Walk FileOwnership::notOwnedInRoots(const QStringList &hashes, int cap) const
{
    QStringList roots;
    bool seen = true;
    for (const QString &hash : hashes) {
        roots.append(rootsOf(hash));
        if (const OwnershipTorrent *torrent = find(hash);
            torrent && (localOf(torrent->savePath).isEmpty() ||
                        !m_places.unansweredFolder(localOf(torrent->savePath)).isEmpty()))
            seen = false;
    }
    Walk walk = notOwnedUnder(roots, cap);
    walk.seen = walk.seen && seen;
    return walk;
}

void FileOwnership::notOwnedUnderAsync(const QStringList &folders,
                                       QObject *context,
                                       WalkDone done,
                                       int cap) const
{
    run<Walk>(
        *this,
        [folders, cap](const FileOwnership &ownership) {
            return ownership.notOwnedUnder(folders, cap);
        },
        context,
        [done = std::move(done)](const Walk &walk) { done(walk); });
}

void FileOwnership::notOwnedInRootsAsync(const QStringList &hashes,
                                         QObject *context,
                                         WalkDone done,
                                         int cap) const
{
    run<Walk>(
        *this,
        [hashes, cap](const FileOwnership &ownership) {
            return ownership.notOwnedInRoots(hashes, cap);
        },
        context,
        [done = std::move(done)](const Walk &walk) { done(walk); });
}

} // namespace omaseed::core
