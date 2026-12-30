// App's #400 block (DECISIONS C85 RC1): the files another saved server's torrents use. The list of
// the server omaseed is on is kept now and then (core::OtherLibraries), and the others' last ones
// count wherever App or MoveController asks who uses a file (fileUsers). Kept out of App.cpp so
// it reads as one piece; the declarations sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/GlobalState.hpp"
#include "core/Reply.hpp"
#include "core/ServerListModel.hpp"
#include "core/ServerStore.hpp"
#include "core/SyncEngine.hpp"
#include "core/engines/DetailsData.hpp"
#include "core/engines/EngineClient.hpp"
#include "ui/app/OwnershipRead.hpp"

#include <QCoreApplication>
#include <QTimer>

#include <chrono>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

/// How often a list that changes is written at most, but for a switch and a quit (C63).
constexpr std::chrono::minutes kKeepEvery{5};
/// File lists of torrents with no folder of their own asked at once.
constexpr int kListsInFlight = 4;

} // namespace

void App::setUpOtherServers()
{
    m_otherLibraries = std::make_unique<OtherLibraries>();
    auto *timer = new QTimer(this);
    timer->setInterval(kKeepEvery);
    connect(timer, &QTimer::timeout, this, &App::keepLibrary);
    timer->start();
    // The first full list, once it is known whether this machine sees the server's disks.
    connect(m_engine, &SyncEngine::synced, this, [this]() {
        if (m_freeSpace.isCalibrated() &&
            (!m_libraryKept || (!m_librarySeen && m_freeSpace.seesServerDisks())))
            keepLibrary();
    });
    connect(m_servers, &ServerStore::removed, this, [this](const QString &id) {
        m_otherLibraries->forget(id);
    });
    if (QCoreApplication::instance() != nullptr)
        connect(
            QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &App::keepLibrary);
}

void App::keepLibrary()
{
    // One not saved (the environment's, the demo's) is never another server.
    if (m_demoMode || !m_hasServer || !m_servers->byId(m_server.id))
        return;
    // Lost, the last list is still on show; before the first there is none.
    if (!m_libraryKept && !m_engine->globalState()->connected())
        return;
    const OtherLibraries::Library library =
        OtherLibraries::read(m_engine->torrents(),
                             filesAlsoAt(),
                             m_freeSpace,
                             m_server,
                             pathMapEnabled(),
                             m_rootlessLists,
                             m_otherLibraries->find(m_server, pathMapEnabled()),
                             QDateTime::currentDateTimeUtc());
    m_otherLibraries->keep(m_server.id, library);
    m_libraryKept = true;
    m_librarySeen = library.seesDisks;
    for (auto it = library.rootless.cbegin(); it != library.rootless.cend(); ++it) {
        // Once a session, and again for a link whose details came since: its list was empty.
        const QString ask = it.key() + QLatin1Char('/') +
                            QString::number(m_engine->torrents()->torrent(it.key()).totalSize);
        if (m_rootlessAsked.contains(ask))
            continue;
        m_rootlessAsked.insert(ask);
        m_rootlessQueue << it.key();
    }
    askRootless();
}

void App::askRootless()
{
    while (!m_rootlessQueue.isEmpty() && m_rootlessInFlight < kListsInFlight &&
           m_engine->globalState()->connected()) {
        const QString hash = m_rootlessQueue.takeFirst();
        ++m_rootlessInFlight;
        m_client->files(hash)->then(
            this,
            [this, hash, session = m_sessions.current()](const Result<QList<ContentFile>> &result) {
                if (session.over())
                    return;
                --m_rootlessInFlight;
                // Refused: it keeps the list it had, or counts as using all of its folder.
                if (!result.isError()) {
                    QStringList files;
                    for (const ContentFile &file : result.value())
                        files << file.path;
                    m_rootlessLists.insert(hash, files);
                }
                if (m_rootlessQueue.isEmpty() && m_rootlessInFlight == 0)
                    keepLibrary();
                else
                    askRootless();
            });
    }
}

void App::leaveLibrary()
{
    keepLibrary();
    m_libraryKept = m_librarySeen = false;
    m_rootlessLists.clear();
    m_rootlessAsked.clear();
    m_rootlessQueue.clear();
    m_rootlessInFlight = 0;
}

QList<OwnershipTorrent> App::otherUsers() const
{
    // Paths are compared on this machine: without its disks here, unsureServers() says so.
    if (m_demoMode || !m_hasServer || !m_freeSpace.seesServerDisks())
        return {};
    return m_otherLibraries->users(m_server, m_servers->servers(), pathMapEnabled());
}

QList<OtherLibraries::Unsure> App::unsureServers(const QStringList &paths) const
{
    if (m_demoMode || !m_hasServer)
        return {};
    QList<OtherLibraries::Unsure> out = m_otherLibraries->unsure(
        m_server, m_freeSpace.seesServerDisks(), m_servers->servers(), pathMapEnabled(), paths);
    for (OtherLibraries::Unsure &one : out)
        if (one.why != OtherLibraries::Unsure::Why::NoList)
            one.at = otherListAt(one.id);
    return out;
}

QString App::unsureText(const QStringList &paths) const
{
    return OtherLibraries::unsureText(unsureServers(paths));
}

QVariantMap App::sharedElsewhere(const QStringList &hashes)
{
    return sharedElsewherePlaced(hashes, {});
}

QVariantMap App::sharedElsewherePlaced(const QStringList &hashes,
                                       const QHash<QString, QString> &placed)
{
    const TorrentModel *model = m_engine->torrents();
    const QSet<QString> asked(hashes.cbegin(), hashes.cend());
    QList<OwnershipTorrent> library;
    QStringList looked;
    QStringList contents;
    for (const OwnershipTorrent &user : placedUsers(placed)) {
        if (!asked.contains(user.hash) || isInIncompleteFolder(model->torrent(user.hash)))
            continue;
        OwnershipTorrent own = user;
        const auto files = m_sharedFiles.constFind(user.hash);
        own.filesKnown = files != m_sharedFiles.constEnd();
        if (own.filesKnown) {
            const QList<qint64> sizes = m_sharedFileSizes.value(user.hash);
            for (qsizetype i = 0; i < files->size(); ++i)
                own.files.append({files->at(i), sizes.value(i), sizes.value(i)});
        }
        library << own;
        looked << user.hash;
        if (!user.contentPath.isEmpty())
            contents << user.contentPath;
    }

    FileOwnership::Elsewhere used;
    bool pending = false;
    QStringList unread;
    if (const QList<OwnershipTorrent> others = otherUsers(); !others.isEmpty()) {
        used = FileOwnership(library + others, ownershipLocalFor(), m_sharedPlaces)
                   .usedElsewhere(looked);
        // Their own lists tell how much of them that is, and settle one with no folder of its own.
        const QStringList need = used.servers.keys();
        pending = fetchSharedFiles(need);
        for (const QString &hash : need)
            if (m_sharedUnread.contains(hash))
                unread << hash;
    }
    QVariantList torrents;
    QStringList servers;
    for (const QString &hash : hashes) {
        const QStringList names = used.servers.value(hash);
        if (names.isEmpty())
            continue;
        torrents.append(QVariantMap{{QStringLiteral("hash"), hash},
                                    {QStringLiteral("name"), model->torrent(hash).name},
                                    {QStringLiteral("servers"), names}});
        servers += names;
    }
    servers.sort();
    servers.removeDuplicates();
    return {{QStringLiteral("torrents"), torrents},
            {QStringLiteral("servers"), OtherLibraries::namesText(servers)},
            {QStringLiteral("size"), used.bytes},
            {QStringLiteral("pending"), pending},
            {QStringLiteral("unread"), unread},
            {QStringLiteral("unsure"), contents.isEmpty() ? QString() : unsureText(contents)}};
}

QDateTime App::otherListAt(const QString &serverId) const
{
    const std::optional<Server> server = m_servers->byId(serverId);
    const OtherLibraries::Library *library =
        server ? m_otherLibraries->find(*server, pathMapEnabled()) : nullptr;
    if (library == nullptr)
        return {};
    // Not written again while nothing changed: it was still so when the server last answered.
    const QDateTime seen =
        m_serverList->serverMap(serverId).value(QStringLiteral("lastSeenAt")).toDateTime();
    return seen.isValid() && seen > library->at ? seen : library->at;
}

} // namespace omaseed::app
