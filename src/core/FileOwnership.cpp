#include "core/FileOwnership.hpp"

#include "core/SharedData.hpp"

#include <QDirIterator>
#include <QFileInfo>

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

} // namespace

FileOwnership::FileOwnership(const QList<OwnershipTorrent> &library, LocalFor localFor)
    : m_library(library)
    , m_localFor(std::move(localFor))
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

QString FileOwnership::contentPath(const QString &hash) const
{
    const OwnershipTorrent *torrent = find(hash);
    if (!torrent)
        return QString();
    if (!torrent->contentPath.trimmed().isEmpty())
        return SharedData::normalize(torrent->contentPath);
    return joined(SharedData::normalize(torrent->savePath), relativeOf(torrent->name));
}

QList<FileOwnership::File> FileOwnership::filesOf(const QString &hash) const
{
    QList<File> result;
    const OwnershipTorrent *torrent = find(hash);
    if (!torrent || !torrent->filesKnown)
        return result;
    const QString save = SharedData::normalize(torrent->savePath);
    result.reserve(torrent->files.size());
    for (const OwnershipFile &file : torrent->files)
        result.append({joined(save, relativeOf(file.path)), file.size, file.done});
    return result;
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
        rows.append({torrent.hash, torrent.savePath, contentPath(torrent.hash), torrent.size});
        if (torrent.filesKnown) {
            QStringList names;
            names.reserve(torrent.files.size());
            for (const OwnershipFile &file : torrent.files)
                names.append(relativeOf(file.path));
            files.insert(torrent.hash, names);
        }
    }
    const SharedData::Result found = SharedData::find({hash}, rows, files);
    return needed ? found.needFiles : found.outsideOf.value(hash);
}

QStringList FileOwnership::missingFilesFor(const QStringList &folders) const
{
    const QStringList walked = outermost(folders);
    QStringList result;
    for (const OwnershipTorrent &torrent : m_library) {
        if (torrent.filesKnown)
            continue;
        const QString content = contentPath(torrent.hash);
        const QString save = SharedData::normalize(torrent.savePath);
        const bool needed = std::any_of(walked.cbegin(), walked.cend(), [&](const QString &f) {
            return SharedData::isUnder(content, f) || SharedData::isUnder(f, content) ||
                   SharedData::isUnder(save, f);
        });
        if (needed)
            result.append(torrent.hash);
    }
    return result;
}

void FileOwnership::buildOwned() const
{
    if (m_ownedBuilt)
        return;
    m_ownedBuilt = true;
    for (const OwnershipTorrent &torrent : m_library) {
        if (!torrent.filesKnown) {
            const QString local = localOf(contentPath(torrent.hash));
            if (!local.isEmpty())
                m_ownedWhole.append(local);
            continue;
        }
        const QString save = localOf(torrent.savePath);
        if (save.isEmpty())
            continue;
        for (const OwnershipFile &file : torrent.files)
            m_owned.insert(joined(save, relativeOf(file.path)));
    }
}

bool FileOwnership::owns(const QString &local) const
{
    buildOwned();
    if (m_owned.contains(local))
        return true;
    for (const char *suffix : {".!qB", ".part"}) {
        const QLatin1String end(suffix);
        if (local.endsWith(end) && m_owned.contains(local.chopped(end.size())))
            return true;
    }
    const QString name = local.mid(local.lastIndexOf(QLatin1Char('/')) + 1);
    if (name.startsWith(QLatin1Char('.')) && name.endsWith(QLatin1String(".parts")))
        return true;
    return std::any_of(m_ownedWhole.cbegin(), m_ownedWhole.cend(), [&](const QString &whole) {
        return SharedData::isUnder(local, whole);
    });
}

FileOwnership::Walk FileOwnership::notOwnedUnder(const QStringList &folders, int cap) const
{
    Walk walk;
    int looked = 0;
    for (const QString &folder : outermost(folders)) {
        if (walk.capped)
            break;
        const QString local = localOf(folder);
        if (local.isEmpty()) {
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
            if (info.isDir() && !info.isSymLink())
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
            torrent && localOf(torrent->savePath).isEmpty())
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
