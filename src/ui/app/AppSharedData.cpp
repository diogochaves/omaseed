// App's #28 block (docs/26): which torrents use the same data on disk, for the delete
// confirm, the location sheet, a category change and turning automatic management on (#65).
// Kept out of App.cpp so it reads as one piece; the declarations sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/FileOwnership.hpp"
#include "core/Format.hpp"
#include "core/LandingFiles.hpp"
#include "core/SharedData.hpp"
#include "core/engines/qbt/QbtTranslate.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "ui/app/OwnershipRead.hpp"

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <memory>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

/// "tracker.b.example" from an announce URL; the URL itself when it has no host.
QString trackerHost(const QString &url)
{
    if (url.isEmpty())
        return QString();
    const QString host = QUrl(url).host();
    return host.isEmpty() ? url : host;
}

/// "/data/torrents" for "/data/torrents/" (and "/" stays "/").
QString withoutTrailingSlash(QString path)
{
    while (path.size() > 1 && (path.endsWith(QLatin1Char('/')) || path.endsWith(QLatin1Char('\\'))))
        path.chop(1);
    return path;
}

} // namespace

QVariantMap App::sharedData(const QStringList &hashes, bool fresh)
{
    return sharedDataPlaced(hashes, {}, fresh);
}

QList<OwnershipTorrent> App::placedUsers(const QHash<QString, QString> &placed) const
{
    QList<OwnershipTorrent> users = fileUsers(m_engine->torrents(), filesAlsoAt());
    if (placed.isEmpty())
        return users;
    for (OwnershipTorrent &user : users) {
        const auto to = placed.constFind(user.hash);
        if (to == placed.cend() || user.contentPath.isEmpty())
            continue;
        user.contentPath = LandingFiles::contentAt(user.savePath, user.contentPath, *to);
        user.savePath = *to;
    }
    return users;
}

QVariantMap
App::sharedDataPlaced(const QStringList &hashes, const QHash<QString, QString> &placed, bool fresh)
{
    if (fresh) {
        m_sharedFiles.clear();
        m_sharedFileSizes.clear();
        m_sharedUnread.clear();
        m_sharedPlaces = {};
        m_sharedPlacesFor.clear();
        m_sharedPlacesBusy = false;
        ++m_sharedPlacesRead; // one still running answers nothing
    }

    TorrentModel *model = m_engine->torrents();
    const QList<OwnershipTorrent> users = placedUsers(placed);
    QList<SharedDataRow> library;
    library.reserve(users.size());
    for (const OwnershipTorrent &user : users) {
        SharedDataRow one{user.hash, user.savePath, user.contentPath, user.size};
        one.alsoAt = user.alsoAt;
        library.append(one);
    }

    QStringList unread;
    // The other servers' folders too, for sharedElsewhere (C85 RC1).
    const bool placing = readSharedPlaces(hashes, users + otherUsers(), &unread);
    // C14 E11: by text alone where this machine can't see the server's disks.
    const FileOwnership::LocalFor nameFor = ownershipNameFor();
    const SharedData::PlaceOf placeOf = [this, nameFor](const QString &serverPath) {
        const QString local = nameFor(serverPath);
        return local.isEmpty() ? QString() : m_sharedPlaces.key(SharedData::normalize(local));
    };
    const SharedData::Result found =
        SharedData::find(hashes,
                         library,
                         m_sharedFiles,
                         m_demoMode || !disksSeenOnce() ? SharedData::PlaceOf() : placeOf,
                         m_sharedFileSizes);

    // The no-root case: fetch what is missing, once, and say when it is in.
    const bool pending = fetchSharedFiles(found.needFiles) || placing;
    for (const QString &hash : found.needFiles)
        if (m_sharedUnread.contains(hash) && !unread.contains(hash))
            unread << hash;
    const auto sharerMap = [&](const QString &hash) {
        const Torrent &torrent = model->torrent(hash);
        return QVariantMap{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("name"), torrent.name},
            {QStringLiteral("tracker"), trackerHost(torrent.tracker)},
            {QStringLiteral("stateText"), torrent.stateText()},
            {QStringLiteral("ratioText"), Format::ratio(torrent.ratio)},
            {QStringLiteral("missingFiles"), torrent.status.phase == TorrentPhase::Missing},
        };
    };

    QVariantList sharing;
    for (const QString &hash : found.sharing) {
        QVariantList sharers;
        for (const QString &other : found.outsideOf.value(hash))
            sharers.append(sharerMap(other));
        sharing.append(QVariantMap{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("name"), model->torrent(hash).name},
            {QStringLiteral("sharers"), sharers},
        });
    }
    int insideCount = 0;
    for (const QStringList &group : found.inside)
        insideCount += int(group.size());

    return QVariantMap{
        {QStringLiteral("sharing"), sharing},
        {QStringLiteral("outside"), found.outside},
        {QStringLiteral("insideCount"), insideCount},
        {QStringLiteral("insideSize"), found.insideSize},
        {QStringLiteral("diskSize"), found.diskSize},
        {QStringLiteral("diskSizeWithOutside"), found.diskSizeWithOutside},
        {QStringLiteral("keptSize"), found.keptSize},
        {QStringLiteral("pending"), pending},
        {QStringLiteral("unread"), unread},
    };
}

void App::refuseUnread(const QString &action)
{
    Q_EMIT actionFailed(action,
                        tr("Not changed: omaseed couldn't read the file lists it needs from %1 to "
                           "know whether another torrent uses these files.")
                            .arg(serverName()));
}

bool App::readSharedPlaces(const QStringList &hashes,
                           const QList<OwnershipTorrent> &library,
                           QStringList *unread)
{
    if (m_demoMode || !m_hasServer || !disksSeenOnce())
        return false;
    const FileOwnership::LocalFor nameFor = ownershipNameFor();
    const QSet<QString> asked(hashes.cbegin(), hashes.cend());
    QHash<QString, QStringList> savesOf; // of the asked ones, every place of each
    QSet<QString> saves;
    QStringList folders;
    for (const OwnershipTorrent &one : library) {
        const QStringList at = QStringList{one.savePath} + one.alsoAt;
        if (asked.contains(one.hash))
            savesOf.insert(one.hash, at);
        for (const QString &save : at) {
            if (saves.contains(save))
                continue;
            saves.insert(save);
            if (!one.otherServer.isEmpty())
                folders << save; // this machine's already
            else if (const QString local = nameFor(save); !local.isEmpty())
                folders << local;
        }
    }
    QStringList atStake;
    bool lookAcross = false;
    if (m_sharedPlaces.knows(folders)) {
        QStringList own;
        for (const QStringList &at : std::as_const(savesOf))
            for (const QString &save : at)
                if (const QString local = nameFor(save); !local.isEmpty())
                    own << local;
        if (!m_sharedPlaces.acrossPool(own))
            return false;
        // A pool shows a drive's files as its own: only the files themselves tell (FilePlaces).
        if (fetchSharedFiles(hashes))
            return true;
        for (const QString &hash : hashes)
            if (m_sharedUnread.contains(hash))
                *unread << hash;
        // A read for more torrents answers for these too: the delete confirm asks for the
        // selection and for it with its sharers by turns (C85 RC7).
        lookAcross = !std::all_of(hashes.cbegin(), hashes.cend(), [this](const QString &hash) {
            return m_sharedPlacesFor.contains(hash);
        });
        if (!lookAcross)
            return false;
        for (auto it = savesOf.cbegin(); it != savesOf.cend(); ++it)
            for (const QString &save : it.value())
                for (const QString &name : m_sharedFiles.value(it.key()))
                    atStake << SharedData::normalize(save) + QLatin1Char('/') + name;
    }
    if (m_sharedPlacesBusy)
        return true;
    m_sharedPlacesBusy = true;
    const quint64 turn = ++m_sharedPlacesRead;
    FileOwnership::run<FilePlaces>(
        FileOwnership(library, nameFor),
        [library, nameFor, atStake](const FileOwnership &) {
            return FileOwnership::readPlaces(library, nameFor, {}, atStake);
        },
        this,
        [this, turn, lookAcross, hashes](const FilePlaces &places) {
            if (turn != m_sharedPlacesRead)
                return;
            m_sharedPlacesBusy = false;
            m_sharedPlaces = places;
            m_sharedPlacesFor.clear();
            if (lookAcross)
                m_sharedPlacesFor = QSet<QString>(hashes.cbegin(), hashes.cend());
            Q_EMIT sharedFilesLoaded();
        });
    return true;
}

bool App::fetchSharedFiles(const QStringList &hashes)
{
    bool pending = false;
    for (const QString &hash : hashes) {
        if (m_sharedFiles.contains(hash) || m_sharedUnread.contains(hash))
            continue;
        if (m_demoMode) {
            // Demo rows have no server to ask. A list a test gave (`patchDemoFiles`) comes in
            // on a later turn of the event loop, as a reply would; without one, what cannot be
            // settled shares nothing.
            if (!m_demoSharedFiles.contains(hash))
                continue;
            pending = true;
            if (m_sharedFilesInFlight.contains(hash))
                continue;
            m_sharedFilesInFlight.insert(hash);
            QTimer::singleShot(0, this, [this, hash] {
                m_sharedFilesInFlight.remove(hash);
                ++m_sharedListsIn;
                m_sharedFiles.insert(hash, m_demoSharedFiles.value(hash));
                if (m_sharedFilesInFlight.isEmpty())
                    Q_EMIT sharedFilesLoaded();
            });
            continue;
        }
        pending = true;
        if (!m_hasServer || m_sharedFilesInFlight.contains(hash))
            continue;
        m_sharedFilesInFlight.insert(hash);
        m_client->files(hash)->then(this, [this, hash](const Result<QList<ContentFile>> &result) {
            m_sharedFilesInFlight.remove(hash);
            ++m_sharedListsIn;
            // Said once all that were asked are in: each look at them goes through the whole
            // library, and 500 torrents were 500 looks.
            const auto said = qScopeGuard([this]() {
                if (m_sharedFilesInFlight.isEmpty())
                    Q_EMIT sharedFilesLoaded();
            });
            // Gone meanwhile: it shares nothing, and asking again would only be refused again.
            // Any other error says nothing about its files (#376): it stays unread, and
            // whoever asked says so instead of going ahead.
            if (result.isError() && result.error().kind() != ApiError::Kind::NotFound &&
                m_engine->torrents()->indexOfHash(hash) >= 0) {
                m_sharedUnread.insert(hash);
                return;
            }
            QStringList names;
            QList<qint64> sizes;
            if (!result.isError()) {
                for (const ContentFile &file : result.value()) {
                    names.append(file.path);
                    sizes.append(file.size);
                }
            }
            m_sharedFiles.insert(hash, names);
            m_sharedFileSizes.insert(hash, sizes);
        });
    }
    return pending;
}

QHash<QString, QStringList> App::fileListsOf(const QStringList &hashes, bool *pending)
{
    const bool waiting = fetchSharedFiles(hashes);
    if (pending != nullptr)
        *pending = waiting;
    QHash<QString, QStringList> out;
    for (const QString &hash : hashes) {
        if (const auto found = m_sharedFiles.constFind(hash); found != m_sharedFiles.constEnd())
            out.insert(hash, found.value());
        else if (m_sharedUnread.contains(hash) && pending != nullptr)
            *pending = true; // #376: never "no files"; the caller gives up and says so
        else if (!m_sharedFilesInFlight.contains(hash) && (m_demoMode || !m_hasServer))
            out.insert(hash, {}); // nothing to ask: no files known, so it meets nothing
    }
    return out;
}

QStringList App::movedByCategory(const QStringList &hashes, const QString &category) const
{
    QStringList moved;
    TorrentModel *model = m_engine->torrents();
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0)
            continue;
        const Torrent &torrent = model->torrent(hash);
        if (torrent.autoTmm && torrent.category != category)
            moved.append(hash);
    }
    return moved;
}

QStringList App::movedByAutoManagement(const QStringList &hashes) const
{
    // Where automatic management puts a torrent (autoManagedFolder()). When that is not
    // known, or the torrent is not complete (its files may sit in the incomplete folder),
    // it counts as moving.
    TorrentModel *model = m_engine->torrents();
    QStringList moved;
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0)
            continue;
        const Torrent &torrent = model->torrent(hash);
        if (torrent.autoTmm)
            continue;
        const QString folder = autoManagedFolder(torrent.category);
        if (!folder.isEmpty() && torrent.progress >= 1.0 &&
            folder == withoutTrailingSlash(torrent.savePath))
            continue;
        moved.append(hash);
    }
    return moved;
}

QString App::autoManagedFolder(const QString &category) const
{
    // The category's folder; a relative one, or none (then the category's name), under the
    // default save path; the default save path itself without a category.
    const QString defaultPath =
        withoutTrailingSlash(m_prefs->value(QStringLiteral("save_path")).toString());
    if (defaultPath.isEmpty() || category.isEmpty())
        return defaultPath;
    const QString own = m_engine->categories()->savePathOf(category);
    if (own.isEmpty())
        return defaultPath + QLatin1Char('/') + category;
    if (QDir::isAbsolutePath(own))
        return withoutTrailingSlash(own);
    return defaultPath + QLatin1Char('/') + withoutTrailingSlash(own);
}

void App::setAutoManagementWithCategories(const QStringList &hashes, const QVariantMap &categories)
{
    QHash<QString, QStringList> byCategory;
    for (auto it = categories.cbegin(); it != categories.cend(); ++it)
        byCategory[it.value().toString()].append(it.key());
    if (byCategory.isEmpty() || m_demoMode || !m_hasServer) {
        for (auto it = byCategory.cbegin(); it != byCategory.cend(); ++it)
            applyCategory(it.value(), it.key());
        setAutoManagement(hashes, true);
        return;
    }
    // The requests may run side by side: management goes on only once every category is
    // set, or a sharer would move to its old category's folder first.
    auto remaining = std::make_shared<qsizetype>(byCategory.size());
    auto refused = std::make_shared<bool>(false);
    for (auto it = byCategory.cbegin(); it != byCategory.cend(); ++it) {
        const QString name = it.key();
        // DECISIONS C43 Y2: a line per torrent at the OK (sendCategory).
        sendCategory(
            it.value(), name, [this, hashes, name, remaining, refused](const Result<Done> &result) {
                if (result.isError()) {
                    *refused = true;
                    qWarning().noquote()
                        << QStringLiteral("set category %1 failed, automatic management "
                                          "left off: %2")
                               .arg(name, result.error().toString());
                }
                if (--*remaining == 0 && !*refused)
                    setAutoManagement(hashes, true);
            });
    }
}

void App::patchDemoFiles(const QVariantMap &files)
{
    if (!m_demoMode)
        return;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const QStringList names = it.value().toStringList();
        if (names.isEmpty())
            m_demoSharedFiles.remove(it.key());
        else
            m_demoSharedFiles.insert(it.key(), names);
    }
}

void App::patchDemoTorrents(const QVariantMap &torrents)
{
    if (!m_demoMode)
        return;
    m_engine->applyDemoData(QbtTranslate::syncDelta(
        QJsonObject{{QStringLiteral("torrents"), QJsonObject::fromVariantMap(torrents)}}));
}

void App::patchDemoPrefs(const QVariantMap &values, const QStringList &removed)
{
    if (!m_demoMode)
        return;
    QVariantMap next = m_prefs->values();
    for (const QString &key : removed)
        next.remove(key);
    next.insert(values);
    m_prefs->setOffline(next);
}

} // namespace omaseed::app
