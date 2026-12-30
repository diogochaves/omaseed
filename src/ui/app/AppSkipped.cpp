// App's #118 block (board 44 §2, DECISIONS C17 D1–D4): what the details torrent's skipped
// files hold on this machine's disk, "Free the space…", and adding a hybrid or a v2-only
// torrent again (C29). Kept out of App.cpp so it reads as one piece; the declarations sit at
// the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/CheckReading.hpp"
#include "core/CheckedStart.hpp"
#include "core/Format.hpp"
#include "core/LandingFiles.hpp"
#include "core/ProblemLog.hpp"
#include "core/RemovedKeep.hpp"
#include "core/SharedData.hpp"
#include "core/SkippedOutlook.hpp"
#include "core/TorrentFilesModel.hpp"
#include "core/Version.hpp"
#include "core/engines/qbt/AddAgainJob.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "ui/app/OwnershipRead.hpp"

#include <QCoreApplication>
#include <QSet>

#include <algorithm>

namespace omaseed::app {

using namespace omaseed::core;

namespace {

/// The most rows the sheet lists; the rest are "… N more".
constexpr int kPlanRows = 200;

bool isRunning(TorrentPhase phase)
{
    switch (phase) {
    case TorrentPhase::Stopped:
    case TorrentPhase::Errored:
    case TorrentPhase::Missing:
        return false;
    default:
        return true;
    }
}

/// The plan's `version` for the sheet (C29): "v1", "v2" or "hybrid".
QString versionName(HashVersion version)
{
    switch (version) {
    case HashVersion::V2:
        return QStringLiteral("v2");
    case HashVersion::Hybrid:
        return QStringLiteral("hybrid");
    case HashVersion::V1:
        break;
    }
    return QStringLiteral("v1");
}

/// C17 D3, C29: what a skipped file with downloaded pieces may come to on `torrent`.
HashVersion hashVersionOf(const Torrent &torrent)
{
    return torrent.isHybrid()   ? HashVersion::Hybrid
           : torrent.isV2Only() ? HashVersion::V2
                                : HashVersion::V1;
}

QString verdictName(FreeItem::Verdict verdict)
{
    switch (verdict) {
    case FreeItem::Verdict::Delete:
        return QStringLiteral("delete");
    case FreeItem::Verdict::Open:
        return QStringLiteral("open");
    case FreeItem::Verdict::Pieces:
        return QStringLiteral("pieces");
    case FreeItem::Verdict::Shared:
        return QStringLiteral("shared");
    case FreeItem::Verdict::Outside:
        return QStringLiteral("outside");
    }
    return QString();
}

/// planFreeSkipped()'s map for `plan`, `folder` the torrent's content path.
QVariantMap planMap(const FreeSkippedJob::Input &input,
                    const QString &folder,
                    const SkippedReading &reading,
                    const FreePlan &plan)
{
    QVariantList items;
    for (const FreeItem &item : plan.items) {
        if (items.size() >= kPlanRows)
            break;
        items.append(QVariantMap{{QStringLiteral("name"), item.file.path},
                                 {QStringLiteral("holdsText"), Format::size(item.file.allocated)},
                                 {QStringLiteral("verdict"), verdictName(item.verdict)},
                                 {QStringLiteral("openBy"), item.openBy}});
    }
    return {{QStringLiteral("name"), input.name},
            {QStringLiteral("folder"), folder},
            {QStringLiteral("seen"), reading.seen},
            {QStringLiteral("hybrid"), input.version == HashVersion::Hybrid},
            {QStringLiteral("version"), versionName(input.version)},
            {QStringLiteral("running"), input.running},
            {QStringLiteral("freed"), plan.freed},
            {QStringLiteral("freedText"), Format::size(plan.freed)},
            {QStringLiteral("deletes"), plan.deletes},
            {QStringLiteral("recheck"), plan.recheck},
            {QStringLiteral("leftWithPieces"), plan.leftWithPieces},
            {QStringLiteral("leftText"), Format::size(plan.leftWithPiecesBytes)},
            // C30 F15: what adding it again frees, all of it.
            {QStringLiteral("allText"), Format::size(plan.freed + plan.leftWithPiecesBytes)},
            {QStringLiteral("kept"), int(plan.items.size()) - plan.deletes},
            {QStringLiteral("items"), items},
            {QStringLiteral("more"), int(plan.items.size()) - int(items.size())}};
}

} // namespace

void App::setUpSkipped()
{
    // #119 (C17 D5–D7): the hold's window ran out; or another torrent: what waits goes.
    connect(m_hold, &SelectionHold::due, this, &App::sendHeldSelection);
    connect(m_hold, &SelectionHold::changed, this, [this]() {
        if (m_hold->hash() == m_details->hash() || !m_hold->waiting())
            m_details->files()->setHeldPriorities(m_hold->targets());
        Q_EMIT heldSelectionChanged();
    });
    connect(m_details, &TorrentDetails::hashChanged, this, &App::sendHeldSelection);
    connect(qApp, &QCoreApplication::aboutToQuit, this, &App::sendHeldSelection);
    // #385 (DECISIONS C70): nor does it go to another server.
    connect(this, &App::serverLeft, this, [this]() {
        if (!m_hold->waiting())
            return;
        QString name = torrents()->torrent(m_hold->hash()).name;
        if (name.isEmpty())
            name = tr("the torrent");
        m_hold->clear();
        m_details->files()->setHeldPriorities({});
        Q_EMIT actionFailed(
            QString(),
            tr("The file choices of %1 weren't sent: the server was switched").arg(name));
    });
    m_skipped = new SkippedOnDisk(SkippedOnDisk::readAllocated, this);
    connect(m_skipped, &SkippedOnDisk::readingChanged, this, [this]() {
        const SkippedReading &reading = m_skipped->reading();
        if (reading.hash == m_details->hash())
            m_details->files()->setOnDisk(reading.allocatedByIndex());
        else if (reading.hash.isEmpty())
            m_details->files()->setOnDisk({});
        Q_EMIT skippedOnDiskChanged();
    });
    // Another torrent: its own reading, once its file list is in.
    connect(m_details, &TorrentDetails::hashChanged, this, [this]() {
        m_skipped->clear();
        m_skippedPriorities.clear();
        m_skippedAfterRefresh = m_filesTabActive;
    });
    // #180: a skip or a tick is read once the server's file list carries it (docs/44 §7), not
    // on the first refresh after the key, whose list can be the old one (a poll in flight, a
    // tick still held) or not in yet (TorrentDetails::refreshed is the properties' answer).
    // A change made elsewhere, in qBittorrent's own Web UI, is read the same way.
    connect(m_details->files(), &TorrentFilesModel::filesApplied, this, &App::readSkippedIfDue);
}

void App::readSkippedIfDue()
{
    if (!m_filesTabActive)
        return;
    // Nothing the last reading went by has changed: the disk is not read again.
    if (!m_skippedAfterRefresh &&
        serverPrioritiesOf(m_details->files()->files()) == m_skippedPriorities)
        return;
    m_skippedAfterRefresh = false;
    refreshSkippedOnDisk();
}

QHash<int, int> App::serverPrioritiesOf(const QList<ContentFile> &files)
{
    QHash<int, int> priorities;
    priorities.reserve(files.size());
    for (qsizetype at = 0; at < files.size(); ++at) {
        const ContentFile &file = files.at(at);
        priorities.insert(file.index.value_or(int(at)), file.priority.value_or(1));
    }
    return priorities;
}

QVariantMap App::skippedOnDiskMap() const
{
    const SkippedReading &reading = m_skipped->reading();
    QVariantMap map{{QStringLiteral("hash"), reading.hash},
                    {QStringLiteral("seen"), reading.seen},
                    {QStringLiteral("held"), reading.held},
                    {QStringLiteral("heldText"), Format::size(reading.held)},
                    {QStringLiteral("holding"), reading.holding},
                    {QStringLiteral("band"), reading.seen && reading.bandShown()},
                    {QStringLiteral("partlyWritten"), reading.partlyWritten},
                    {QStringLiteral("busy"), !m_skippedStep.isEmpty()},
                    {QStringLiteral("step"), m_skippedStep}};
    if (!reading.hash.isEmpty() && m_engine->torrents()->indexOfHash(reading.hash) >= 0) {
        const Torrent &torrent = m_engine->torrents()->torrent(reading.hash);
        const FreeSpaceProbe::Answer answer = m_freeSpace.answer(torrent.savePath);
        map.insert(QStringLiteral("where"), answer.where);
        map.insert(QStringLiteral("fileSystem"), answer.fileSystem);
        map.insert(QStringLiteral("name"), torrent.name);
        // DECISIONS C30 F12–F16: what freeing it can do, from this reading alone.
        const SkippedOutlook outlook = SkippedOutlook::of(reading, hashVersionOf(torrent));
        map.insert(QStringLiteral("outlook"), SkippedOutlook::kindName(outlook.kind));
        map.insert(QStringLiteral("version"), versionName(outlook.version));
        map.insert(QStringLiteral("freeableText"), Format::size(outlook.freeable));
        map.insert(QStringLiteral("readdText"), Format::size(outlook.readdOnly));
        map.insert(QStringLiteral("readdFiles"), outlook.readdFiles);
        // F17–F18: the size fact's tail and the files head's words.
        const TorrentFilesModel *files = m_details->files();
        const bool current = reading.hash == m_details->hash();
        map.insert(QStringLiteral("stillText"), SkippedOutlook::stillOnDisk(reading.held));
        map.insert(QStringLiteral("sizeTail"),
                   current ? SkippedOutlook::sizeTail(files->skippedCount(),
                                                      reading.held,
                                                      reading.seen,
                                                      files->skippedDownloaded())
                           : QString());
    }
    return map;
}

void App::setFilesTabActive(bool active)
{
    if (m_filesTabActive == active)
        return;
    m_filesTabActive = active;
    if (!active)
        return;
    // Read now if the list is here; otherwise once it comes in.
    if (m_details->files()->fileCount() > 0)
        refreshSkippedOnDisk();
    else
        m_skippedAfterRefresh = true;
}

SkippedOnDisk::LocalPathOf App::localPathOfFiles(const Torrent &torrent) const
{
    // D4: without a view of the server's disks nothing is read, and nothing is claimed.
    if (!m_freeSpace.seesServerDisks())
        return {};
    const FreeSpaceProbe probe = m_freeSpace;
    const QString contentPath = torrent.contentPath;
    const QString savePath = torrent.savePath;
    return [probe, contentPath, savePath](const QString &path) {
        return probe.localPathFor(TorrentFilesModel::serverPathOf(contentPath, savePath, path));
    };
}

void App::refreshSkippedOnDisk()
{
    const QString hash = m_details->hash();
    if (hash.isEmpty() || m_demoMode || !m_hasServer || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    // The server's last file list, not the rows: they show a change before it is sent (N1)
    // and a held one until it is (C17 D5), and the disk follows only what qBittorrent has.
    const QList<ContentFile> files = m_details->files()->files();
    m_skippedPriorities = serverPrioritiesOf(files);
    const SkippedOnDisk::LocalPathOf localPathOf = localPathOfFiles(torrent);
    const qint64 size = torrent.totalSize > 0 ? torrent.totalSize : torrent.size;
    // The column and the band need the disk alone; the outlook (C30 F16) takes the pieces as
    // the details last read them, when the story asked (a file at progress 0 that shares a
    // downloaded piece), and the plan at delete time reads them again.
    m_skipped->refresh(hash, files, m_details->pieceStates(), size, localPathOf);
}

FreeSkippedJob::Input App::freeInputFor(const Torrent &torrent) const
{
    FreeSkippedJob::Input input;
    input.session = m_sessions.current();
    input.hash = torrent.hash;
    input.name = torrent.name;
    input.running = isRunning(torrent.status.phase);
    // C17 D3 and C29: what a skipped file with downloaded pieces may come to.
    input.version = hashVersionOf(torrent);
    input.torrentSize = torrent.totalSize > 0 ? torrent.totalSize : torrent.size;
    input.localPathOf = localPathOfFiles(torrent);
    input.contentLocal = m_freeSpace.localPathFor(torrent.contentPath);
    // Board 26's guard: what every other torrent of the library uses, and the folders all of
    // it is in, to compare by where they really are (C68, #398).
    const QList<OwnershipTorrent> users =
        fileUsers(m_engine->torrents(), filesAlsoAt(), otherUsers());
    QSet<QString> seen;
    const auto addFolder = [this, &input, &seen](const QString &serverPath) {
        if (serverPath.isEmpty() || seen.contains(serverPath))
            return;
        seen.insert(serverPath);
        if (const QString local = m_freeSpace.localPathFor(serverPath); !local.isEmpty())
            input.folders.append(local);
    };
    for (const OwnershipTorrent &other : users) {
        if (!other.otherServer.isEmpty()) { // its paths are this machine's (C85 RC1)
            if (!seen.contains(other.savePath))
                input.folders.append(other.savePath);
            seen.insert(other.savePath);
            if (!other.filesKnown)
                input.sharedRoots.append(other.contentPath);
            for (const OwnershipFile &file : other.files)
                input.sharedRoots.append(other.savePath + QLatin1Char('/') + file.path);
            continue;
        }
        addFolder(other.savePath);
        // Content outside the save path (the incomplete folder): the folder it is in.
        const QString content = SharedData::normalize(other.contentPath);
        if (!SharedData::isUnder(content, SharedData::normalize(other.savePath)))
            addFolder(content.left(std::max<qsizetype>(0, content.lastIndexOf(QLatin1Char('/')))));
        if (other.hash == torrent.hash)
            continue;
        const QString local = m_freeSpace.localPathFor(other.contentPath);
        if (!local.isEmpty())
            input.sharedRoots.append(local);
        for (const QString &also : other.alsoAt) {
            addFolder(also);
            const QString there = m_freeSpace.localPathFor(
                LandingFiles::contentAt(other.savePath, other.contentPath, also));
            if (!other.contentPath.isEmpty() && !there.isEmpty())
                input.sharedRoots.append(there);
        }
    }
    return input;
}

void App::planFreeSkipped(const QString &hash)
{
    makeFreePlan(hash, [this](const QVariantMap &plan, const FreePlan &) {
        Q_EMIT freeSkippedPlanned(plan);
    });
}

void App::makeFreePlan(const QString &hash,
                       const std::function<void(const QVariantMap &, const FreePlan &)> &done)
{
    if (hash.isEmpty() || m_demoMode || !m_hasServer || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    const FreeSkippedJob::Input input = freeInputFor(torrent);
    auto answer = [hash, done](QVariantMap map, const FreePlan &plan) {
        map.insert(QStringLiteral("hash"), hash);
        done(map, plan);
    };
    m_client->files(hash)->then(
        this,
        [this, input, folder = torrent.contentPath, answer](
            const Result<QList<ContentFile>> &files) {
            if (files.isError()) {
                answer({{QStringLiteral("error"), actionFailureText(files.error())}}, FreePlan());
                return;
            }
            const QList<ContentFile> list = files.value();
            m_client->pieceStates(input.hash)
                ->then(this, [this, input, folder, list, answer](const Result<QByteArray> &pieces) {
                    const QByteArray states = pieces.isError() ? QByteArray() : pieces.value();
                    const SkippedReading reading = SkippedOnDisk::read(input.hash,
                                                                       list,
                                                                       states,
                                                                       input.torrentSize,
                                                                       input.localPathOf,
                                                                       input.reader);
                    SkippedOnDisk::readPlaces(
                        reading,
                        input.folders,
                        this,
                        [input, folder, reading, answer](const FilePlaces &places) {
                            const FreePlan plan =
                                SkippedOnDisk::plan(reading,
                                                    input.version,
                                                    input.contentLocal,
                                                    input.sharedRoots,
                                                    SkippedOnDisk::openFileHolders(
                                                        reading.holdingPaths(), input.procRoot),
                                                    places);
                            answer(planMap(input, folder, reading, plan), plan);
                        });
                });
        });
}

void App::freeSkippedSpace(const QString &hash)
{
    if (hash.isEmpty() || demoGuard(QStringLiteral("freeSkippedSpace"), 1) || !m_hasServer ||
        !m_skippedStep.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    auto *job = new FreeSkippedJob(m_client, this);
    connect(job, &FreeSkippedJob::step, this, [this](const QString &what) {
        m_skippedStep = what;
        Q_EMIT skippedOnDiskChanged();
    });
    connect(job,
            &FreeSkippedJob::finished,
            this,
            [this, job, hash](const FreeSkippedJob::Outcome &outcome) {
                job->deleteLater();
                m_skippedStep.clear();
                m_freeingStopped.clear();
                if (outcome.rechecked)
                    m_engine->problems()->noteRechecked({hash});
                Q_EMIT skippedSpaceFreed(
                    {{QStringLiteral("hash"), hash},
                     {QStringLiteral("ok"), outcome.ok},
                     {QStringLiteral("error"), outcome.error},
                     {QStringLiteral("deleted"), outcome.deleted},
                     {QStringLiteral("freedText"), Format::size(outcome.freed)},
                     {QStringLiteral("kept"), outcome.kept},
                     {QStringLiteral("failed"), int(outcome.failed.size())},
                     {QStringLiteral("rechecked"), outcome.rechecked}});
                Q_EMIT skippedOnDiskChanged();
                m_skippedAfterRefresh = m_filesTabActive;
                m_details->refreshNow();
            });
    m_skippedStep = QStringLiteral("starting");
    Q_EMIT skippedOnDiskChanged();
    FreeSkippedJob::Input input = freeInputFor(torrent);
    input.checks = m_checkedStart;
    input.stoppedUnder = m_engine->torrents()->stoppedUnder(hash).value_or(false);
    if (!input.running)
        m_freeingStopped = hash.toLower();
    if (torrent.status.phase == TorrentPhase::Errored ||
        torrent.status.phase == TorrentPhase::Missing)
        input.recheck = [this, hash](const auto &answer) { recheckFailed({hash}, answer); };
    job->start(input);
}

void App::addTorrentAgain(const QString &hash, bool freeLeftovers)
{
    if (hash.isEmpty() || demoGuard(QStringLiteral("addTorrentAgain"), 1) || !m_hasServer ||
        !m_skippedStep.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    // C17 D3: a qBittorrent surface (engines/qbt/AddAgainJob), for a server that can.
    QbtEngine *engine = qbtEngine();
    if (!engine || !m_features.addAgain)
        return;
    const QString name = m_engine->torrents()->torrent(hash).name;
    if (!freeLeftovers) {
        startAddAgain(engine, hash, name, {});
        return;
    }
    // DECISIONS C30 F13, F16: the files and pieces are read now, whatever a sheet planned before
    // (#389: a file ticked since then stays), or with no sheet (shift+f, straight to the confirm).
    m_skippedStep = QStringLiteral("reading");
    Q_EMIT skippedOnDiskChanged();
    makeFreePlan(hash,
                 [this, engine, hash, name, session = m_sessions.current()](const QVariantMap &map,
                                                                            const FreePlan &plan) {
                     QString error = map.value(QStringLiteral("error")).toString();
                     // #389: the torrent is the server's it was asked on, never another's of
                     // that hash.
                     if (error.isEmpty() && session.over())
                         error = tr("the server was switched, so nothing was removed");
                     if (error.isEmpty()) {
                         startAddAgain(engine, hash, name, plan.leftovers());
                         return;
                     }
                     addAgainFailed(hash, name, error);
                 });
}

void App::addAgainFailed(const QString &hash, const QString &name, const QString &error)
{
    m_skippedStep.clear();
    Q_EMIT skippedOnDiskChanged();
    Q_EMIT torrentAddedAgain({{QStringLiteral("hash"), hash},
                              {QStringLiteral("ok"), false},
                              {QStringLiteral("error"), error},
                              {QStringLiteral("name"), name},
                              {QStringLiteral("deleted"), 0}});
}

void App::startAddAgain(QbtEngine *engine,
                        const QString &hash,
                        const QString &name,
                        const QMap<int, QString> &leftovers)
{
    m_skippedStep = QStringLiteral("reading");
    Q_EMIT skippedOnDiskChanged();
    askWhichRan({hash},
                [this, engine, hash, name, leftovers, session = m_sessions.current()](
                    const Result<SyncEngine::Ran> &ran) {
                    if (session.over())
                        addAgainFailed(
                            hash, name, tr("the server was switched, so nothing was removed"));
                    else if (ran.isError())
                        addAgainFailed(hash, name, actionFailureText(ran.error()));
                    else
                        runAddAgain(engine, hash, name, leftovers, ran.value());
                });
}

void App::runAddAgain(QbtEngine *engine,
                      const QString &hash,
                      const QString &name,
                      const QMap<int, QString> &leftovers,
                      const SyncEngine::Ran &ran)
{
    AddAgainJob::Input input;
    input.hash = hash;
    input.server.appVersion = version();
    input.server.serverName = m_server.name;
    input.server.serverUrl = m_server.url.toString();
    input.server.engine = m_server.engine;
    input.leftovers = leftovers;
    input.localPathFor = [this](const QString &path) { return m_freeSpace.localPathFor(path); };
    // C88 RU: whole before, it isn't to download over files that read short now.
    const Torrent was = m_engine->torrents()->torrent(hash);
    // A check's own progress says nothing of what it had.
    const bool runs = ran.ran.contains(hash);
    const bool fills = runs && (CheckReading::checking(was.status.phase)
                                    ? !was.completionOn.isValid()
                                    : was.progress < 1 && CheckedStart::wasDownloading(was));
    input.ran = ran.of(hash);
    input.stopped = ran.stopped.contains(hash);
    if (runs)
        m_addingAgain = QStringList{hash};
    const bool ours = m_checkedStart->stoppedRunning(hash);
    input.startOnceRead = [this, hash, runs, fills](const QString &added) {
        // Stopped by the person meanwhile (staysStopped), it is only checked.
        const bool stopped = runs && !m_addingAgain.contains(hash);
        m_checkedStart->add({added},
                            QString(),
                            stopped ? std::optional(false)
                            : runs  ? std::optional(true)
                                    : std::nullopt,
                            fills && !stopped);
        m_checkedStart->go({added});
    };
    // What a program opened since the plan stays (C17 D3).
    input.remove = [](const QString &path) {
        if (!SkippedOnDisk::openFileHolders({path}).isEmpty())
            return false;
        return QFile::remove(path);
    };
    auto *job = new AddAgainJob(engine, this);
    connect(job, &AddAgainJob::step, this, [this, hash](const QString &what) {
        if (what == QLatin1String("removing"))
            m_checkedStart->forget({hash});
        m_skippedStep = what;
        Q_EMIT skippedOnDiskChanged();
    });
    connect(job,
            &AddAgainJob::finished,
            this,
            [this, job, hash, name, ours, fills, session = m_sessions.current()](
                const AddAgainJob::Outcome &outcome) {
                job->deleteLater();
                m_addingAgain.clear();
                if (!session.over() && !outcome.ok) {
                    if (!outcome.hash.isEmpty()) {
                        // Back with a name refused: a resume isn't to start it either.
                        m_checkedStart->leave({outcome.hash});
                    } else if (outcome.keptId.isEmpty() && ours &&
                               !m_checkedStart->stoppedRunning(hash)) {
                        // Never removed, and what was to start it has let go of it meanwhile.
                        m_checkedStart->add({hash}, QString(), true, fills);
                        m_checkedStart->go({hash});
                    }
                }
                m_skippedStep.clear();
                Q_EMIT torrentAddedAgain(
                    {{QStringLiteral("hash"), outcome.hash.isEmpty() ? hash : outcome.hash},
                     {QStringLiteral("ok"), outcome.ok},
                     {QStringLiteral("error"), outcome.error},
                     {QStringLiteral("name"), name},
                     {QStringLiteral("deleted"), outcome.deleted},
                     {QStringLiteral("warnings"), outcome.warnings}});
                refreshRemovedKept();
                // C69 AA2: gone from the server, so the strip offers the way back kept for it,
                // in an add back's own words.
                if (!outcome.keptId.isEmpty())
                    m_outcomes->reportWords(
                        {{QStringLiteral("kind"), QStringLiteral("mixed")},
                         {QStringLiteral("mark"), QStringLiteral("!")},
                         {QStringLiteral("headline"), tr("%1 didn't come back").arg(name)},
                         {QStringLiteral("line"),
                          tr("%1 · kept %2 days").arg(outcome.error).arg(RemovedKeep::kDays)},
                         {QStringLiteral("keptIds"), QStringList{outcome.keptId}}});
                // The same hash, a new torrent: read its disk again once its list is in.
                m_skipped->clear();
                m_skippedAfterRefresh = m_filesTabActive;
                m_details->refreshNow();
            });
    job->start(input);
}

// ---- #119: a big selection waits (C17 D5–D7) -------------------------------------------------

QVariantMap App::tickRoom(const QString &hash, qint64 added) const
{
    if (hash.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return {};
    const Torrent &torrent = m_engine->torrents()->torrent(hash);
    const FreeSpaceProbe::Answer answer = m_freeSpace.answer(torrent.savePath);
    if (answer.source == FreeSpaceProbe::Source::Unknown || answer.fileSystem.isEmpty())
        return {};
    const bool allocates = FileSystems::allocatesInFull(answer.fileSystem);
    const bool tooShort = allocates && added > answer.bytesFree;
    return {{QStringLiteral("fileSystem"), answer.fileSystem},
            {QStringLiteral("allocates"), allocates},
            {QStringLiteral("free"), answer.bytesFree},
            {QStringLiteral("freeText"), Format::size(answer.bytesFree)},
            {QStringLiteral("short"), tooShort},
            {QStringLiteral("text"),
             tooShort
                 ? tr("Needs %1, %2 free on %3: every ticked file takes its full size there "
                      "at once, so qBittorrent would stop with \"No space left on "
                      "device\". Select fewer files, or save to another disk.")
                       .arg(Format::size(added), Format::size(answer.bytesFree), answer.fileSystem)
                 : QString()}};
}

QVariantMap App::heldSelectionMap() const
{
    int changed = 0;
    const QMap<int, QList<int>> net = m_hold->net();
    for (const QList<int> &ids : net)
        changed += int(ids.size());
    return {{QStringLiteral("room"), tickRoom(m_hold->hash(), m_hold->addedBytes())},
            {QStringLiteral("waiting"), m_hold->waiting()},
            {QStringLiteral("hash"), m_hold->hash()},
            {QStringLiteral("files"), m_hold->addedFiles()},
            {QStringLiteral("bytes"), m_hold->addedBytes()},
            {QStringLiteral("bytesText"), Format::size(m_hold->addedBytes())},
            {QStringLiteral("changed"), changed},
            {QStringLiteral("deadlineMs"),
             m_hold->waiting() ? m_hold->deadline().toMSecsSinceEpoch() : qint64(0)},
            {QStringLiteral("windowMs"), m_hold->windowMs()}};
}

void App::undoHeldSelection()
{
    if (!m_hold->waiting())
        return;
    const QString hash = m_hold->hash();
    const QMap<int, QList<int>> back = m_hold->originals();
    m_hold->clear();
    if (m_details->hash() != hash)
        return;
    m_details->files()->setHeldPriorities({});
    for (auto it = back.cbegin(); it != back.cend(); ++it) {
        QVariantList ids;
        for (const int id : it.value())
            ids.append(id);
        m_details->files()->setLocalPriority(ids, it.key());
    }
}

void App::sendHeldSelection()
{
    if (!m_hold->waiting())
        return;
    const QString hash = m_hold->hash();
    const QMap<int, QList<int>> net = m_hold->take();
    // Sent: the polls say what the server has from now on.
    m_details->files()->setHeldPriorities({});
    if (m_demoMode || !m_hasServer)
        return;
    for (auto it = net.cbegin(); it != net.cend(); ++it)
        sendFilePriority(hash, withPadding(it.value(), m_heldPadding), it.key());
}

} // namespace omaseed::app
