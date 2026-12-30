#include "ui/app/MoveController.hpp"

#include "ui/app/MoveWords.hpp"
#include "ui/app/OwnershipRead.hpp"

#include "core/CheckedStart.hpp"
#include "core/CopyJournal.hpp"
#include "core/DeleteKeeps.hpp"
#include "core/EmptyFolders.hpp"
#include "core/ErrorWords.hpp"
#include "core/FileOwnership.hpp"
#include "core/Format.hpp"
#include "core/FreeSpace.hpp"
#include "core/GlobalState.hpp"
#include "core/LocateCheck.hpp"
#include "core/MoveFeed.hpp"
#include "core/ProblemLog.hpp"
#include "core/ScopeSentence.hpp"
#include "core/SharedData.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/EngineClient.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QThread>
#include <QThreadPool>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace omaseed::app {

using core::FolderTree;
using core::MoveJob;
using core::MovePlan;
using core::SharedData;
using namespace movewords;

namespace {

/// J4's "omaseed was closed for 9 min" stays this long after the job is taken up again.
constexpr qint64 kRestoredLineSeconds = 600;
/// E3: a torrent that never reads "checking" within these polls is taken as checked.
constexpr int kRecheckQuietPolls = 4;

bool isChecking(const core::TorrentStatus &status)
{
    return status.phase == core::TorrentPhase::Checking ||
           status.phase == core::TorrentPhase::Loading;
}

QString stateKey(MoveJob::State state)
{
    switch (state) {
    case MoveJob::State::Idle:
        return QStringLiteral("idle");
    case MoveJob::State::Running:
        return QStringLiteral("running");
    case MoveJob::State::Pausing:
        return QStringLiteral("pausing");
    case MoveJob::State::Paused:
        return QStringLiteral("paused");
    case MoveJob::State::Ending:
        return QStringLiteral("ending");
    case MoveJob::State::Carrying:
        return QStringLiteral("carrying");
    case MoveJob::State::Done:
        return QStringLiteral("done");
    case MoveJob::State::Ended:
        return QStringLiteral("ended");
    }
    return QStringLiteral("idle");
}

/// The summary's "N left out (…)", grouped by what was found at each one's target (DECISIONS
/// C61 FT1, MoveJob::Entry::found): "2 left out (1 partly there, 1 different at the
/// destination)"; one kind alone is said without its count.
QString leftOutText(const MoveJob &job, int leftOut)
{
    const QStringList order{QStringLiteral("partly-at-destination"),
                            QStringLiteral("differs-at-destination"),
                            QStringLiteral("cannot-compare"),
                            QStringLiteral("same"),
                            QString()};
    QHash<QString, int> counts;
    for (const MoveJob::Entry &entry : job.entries()) {
        if (entry.step == MoveJob::Step::LeftOut)
            ++counts[order.contains(entry.found) ? entry.found : QString()];
    }
    const auto words = [](const QString &found) {
        if (found == QLatin1String("partly-at-destination"))
            return MoveController::tr("partly there");
        if (found == QLatin1String("differs-at-destination"))
            return MoveController::tr("different at the destination");
        if (found == QLatin1String("cannot-compare"))
            return MoveController::tr("not compared there");
        if (found == QLatin1String("same"))
            return MoveController::tr("a copy there, not used");
        return MoveController::tr("a different file at the destination");
    };
    QStringList each;
    for (const QString &found : order) {
        if (counts.value(found) > 0)
            each << MoveController::tr("%1 %2").arg(counts.value(found)).arg(words(found));
    }
    const QString why =
        counts.size() == 1 ? words(*counts.keyBegin()) : each.join(QStringLiteral(", "));
    return MoveController::tr("%1 left out (%2)").arg(leftOut).arg(why);
}

} // namespace

MoveController::MoveController(QObject *parent)
    : QObject(parent)
    , m_folders(new core::FolderModel(this))
{
    // qBittorrent's ways until the server's engine is known (setFeatures).
    m_features.listFolders = true;
    m_foldersTimer.setSingleShot(true);
    m_foldersTimer.setInterval(0);
    connect(&m_foldersTimer, &QTimer::timeout, this, &MoveController::rebuildFolders);
    // A start waiting for file lists or the server's listings goes once they are in.
    connect(this, &MoveController::planChanged, this, [this]() {
        if (m_job != nullptr)
            m_job->startQueued(); // #388: accepted before those
        tryPending();
    });
}

MoveController::~MoveController()
{
    stopCarry();
    saveNow();
    m_feed.reset();
}

void MoveController::setHooks(Hooks hooks)
{
    m_hooks = std::move(hooks);
    if (m_hooks.engine == nullptr)
        return;
    connect(m_hooks.engine, &core::SyncEngine::synced, this, &MoveController::onSynced);
    // K22: the band says when the engine is busy moving, and when it answers again.
    connect(m_hooks.engine->globalState(),
            &core::GlobalState::busyMovingChanged,
            this,
            &MoveController::bump);
    core::TorrentModel *torrents = m_hooks.engine->torrents();
    connect(torrents, &core::TorrentModel::modelReset, this, &MoveController::scheduleFolders);
    connect(torrents, &core::TorrentModel::rowsRemoved, this, &MoveController::scheduleFolders);
    connect(torrents, &core::TorrentModel::rowsInserted, this, &MoveController::scheduleFolders);
}

void MoveController::setServer(const QString &serverId)
{
    if (serverId == m_serverId && (m_job != nullptr || serverId.isEmpty())) {
        sayLeft(); // edited
        return;
    }
    detachJob();
    m_serverId = serverId;
    m_files.clear();
    m_filesUnread.clear();
    m_filesAt.clear();
    m_synced = false;
    m_blindAnswers = 0;
    m_contents.clear();
    m_filesPending.clear();
    m_serverFolders.clear();
    m_serverFoldersAt.clear();
    m_listingsPending.clear();
    m_serverLists = m_features.listFolders;
    m_serverRoom.clear();
    m_serverRoomAt.clear();
    m_serverRoomUnread.clear();
    m_roomPending.clear();
    m_loose.clear();
    m_rechecks.clear();
    m_recheckStarts.clear();
    m_recheckHash.clear();
    m_pending.clear();
    m_disksWait = false;
    m_recents =
        !serverId.isEmpty() && m_hooks.loadRecents ? m_hooks.loadRecents(serverId) : QStringList();
    // C18 D8: that server's finished moves, what is past the limits dropped.
    m_history = !serverId.isEmpty() && m_hooks.loadHistory
                    ? core::MoveHistory::fromJson(m_hooks.loadHistory(serverId))
                    : core::MoveHistory();
    if (m_history.prune(now()))
        saveHistory();
    ++m_historyRevision;
    Q_EMIT historyChanged();
    if (!serverId.isEmpty())
        attachJob();
    scheduleFolders();
    bump();
    Q_EMIT planChanged();
    Q_EMIT rechecksChanged();
    sayLeft();
}

void MoveController::reloadHistory()
{
    if (m_serverId.isEmpty())
        return;
    if (m_hooks.loadRecents)
        m_recents = m_hooks.loadRecents(m_serverId);
    if (m_hooks.loadHistory)
        m_history = core::MoveHistory::fromJson(m_hooks.loadHistory(m_serverId));
    if (m_history.prune(now()))
        saveHistory();
    ++m_historyRevision;
    Q_EMIT historyChanged();
    bump();
}

void MoveController::leaveServer()
{
    for (const QJsonObject &spec : std::exchange(m_pending, {}))
        m_left << spec.value(QStringLiteral("title")).toString();
    // Not left to setServer(): after an edit the server is the same one there (#385).
    m_rechecksCut += rechecksLeft();
    m_rechecks.clear();
    m_recheckStarts.clear();
    m_recheckHash.clear();
    // Its list is empty until it answers again (#388).
    m_synced = false;
    m_blindAnswers = 0;
    Q_EMIT rechecksChanged();
}

void MoveController::sayLeft()
{
    const QStringList left = std::exchange(m_left, {});
    const int rechecks = std::exchange(m_rechecksCut, 0);
    if (left.isEmpty() && rechecks == 0)
        return;
    const QString why = tr("the server was switched");
    for (const QString &title : left)
        Q_EMIT note(tr("%1 wasn't moved: %2").arg(title, why), {}, true);
    QStringList headline; // one strip for both
    if (!left.isEmpty())
        headline << tr("%1 didn't move").arg(left.join(QStringLiteral(", ")));
    if (rechecks > 0) {
        headline << tr("Rechecking after the move ended with %1 left").arg(rechecks);
        Q_EMIT note(headline.constLast() + QStringLiteral(": ") + why, {}, true);
    }
    Q_EMIT movesLeft({{QStringLiteral("kind"), QStringLiteral("failed")},
                      {QStringLiteral("mark"), QStringLiteral("✕")},
                      {QStringLiteral("headline"), headline.join(QStringLiteral(" · "))},
                      {QStringLiteral("line"), why}});
}

core::MoveHistory MoveController::historyOf(const QString &serverId) const
{
    if (serverId == m_serverId)
        return m_history;
    core::MoveHistory history = !serverId.isEmpty() && m_hooks.loadHistory
                                    ? core::MoveHistory::fromJson(m_hooks.loadHistory(serverId))
                                    : core::MoveHistory();
    history.prune(now());
    return history;
}

std::unique_ptr<MoveJob> MoveController::savedJobOf(const QString &serverId) const
{
    if (serverId.isEmpty())
        return nullptr;
    QFile file(MoveJob::defaultFilePath(serverId));
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    auto job = std::make_unique<MoveJob>();
    if (m_hooks.clock)
        job->setClock(m_hooks.clock);
    // No file path: the job reads its journal and never writes it (C45 V11).
    if (!document.isObject() || !job->fromJson(document.object()))
        return nullptr;
    return job;
}

void MoveController::setFeatures(const core::EngineFeatures &features)
{
    const bool listed = m_features.listFolders;
    m_features = features;
    if (listed != features.listFolders)
        m_serverLists = features.listFolders;
    if (m_feed != nullptr)
        m_feed->setFeatures(features);
    ++m_planRevision;
    Q_EMIT planChanged();
    bump();
}

void MoveController::attachJob()
{
    m_job = std::make_unique<MoveJob>();
    if (m_hooks.clock)
        m_job->setClock(m_hooks.clock);
    if (m_hooks.lowDiskBytes)
        m_job->setLowDiskThreshold(m_hooks.lowDiskBytes());
    m_job->setFilePath(MoveJob::defaultFilePath(m_serverId));
    m_job->setEngineName(engineName());
    connect(m_job.get(), &MoveJob::changed, this, &MoveController::onJobChanged);
    connect(m_job.get(), &MoveJob::stateChanged, this, &MoveController::onJobChanged);
    connect(m_job.get(), &MoveJob::finished, this, &MoveController::onFinished);
    connect(m_job.get(), &MoveJob::pausedItself, this, &MoveController::onPausedItself);
    connect(m_job.get(), &MoveJob::carryWanted, this, &MoveController::onCarryWanted);
    connect(m_job.get(),
            &MoveJob::notMoved,
            this,
            [this](const QString &hash, const QString &to, const QDateTime &at) {
                m_notMoved.insert(m_serverId + QLatin1Char('\n') + hash, {to, at});
            });
    // DECISIONS C61 FT5 (#330's B2): a copy that checked short gets its block and story line,
    // kept after the summary closes.
    connect(m_job.get(), &MoveJob::copyShort, this, [this](const QString &hash) {
        const MoveJob::Entry *entry = m_job == nullptr ? nullptr : m_job->entry(hash);
        if (entry == nullptr)
            return;
        // C61 FT8: the journal's line for it, a check that never ended in its own words.
        qInfo().noquote()
            << (entry->causeKey == QLatin1String("copyStuck")
                    ? core::CopyJournal::stuckShort(
                          entry->name, entry->to, entry->from, MoveJob::kCheckStuckSeconds / 60)
                    : core::CopyJournal::checkedShort(
                          entry->name, entry->to, entry->from, entry->checkedPercent));
        m_copyShorts.insert(m_serverId + QLatin1Char('\n') + hash, copyShortFrom(*entry));
        ++m_historyRevision;
        Q_EMIT historyChanged();
    });
    // #244: a summary whose torrents were all deleted closes, as its close would. Not from
    // inside the job's own signal: the next queued move may start from here.
    connect(m_job.get(), &MoveJob::allGone, this, [this]() {
        QPointer<MoveController> self(this);
        QTimer::singleShot(0, this, [self]() {
            if (self.isNull() || self->m_job == nullptr)
                return;
            if (self->m_job->state() == MoveJob::State::Done ||
                self->m_job->state() == MoveJob::State::Ended)
                self->forgetSummary();
        });
    });
    // DECISIONS C61 FT3, FT6: a copy that passed its gate frees its source copy, here so every
    // move gets it (the window's, an agent's); one that checked short may free its sharers'.
    // Queued: the job says so from inside its own poll.
    connect(m_job.get(),
            &MoveJob::copyChecked,
            this,
            &MoveController::deleteCopiedSources,
            Qt::QueuedConnection);
    // C61 FT8: a copy that keeps its source (the tick off, a sharer outside the move) has its
    // journal line now; one whose source goes has it when the delete answers.
    connect(m_job.get(), &MoveJob::copyChecked, this, [this](const QString &hash) {
        const MoveJob::Entry *entry = m_job == nullptr ? nullptr : m_job->entry(hash);
        if (entry != nullptr && entry->keepSource)
            journalCopyUsed(*entry, nullptr);
    });
    connect(m_job.get(),
            &MoveJob::copyShort,
            this,
            &MoveController::deleteCopiedSources,
            Qt::QueuedConnection);
    // L12: a queued move is checked again when its turn comes.
    m_job->setReplan([this](const QJsonObject &spec) { return replan(spec); });
    connect(m_job.get(), &MoveJob::queuedDropped, this, [this](const QString &title) {
        const QString why = m_dropWhy.isEmpty() ? tr("nothing in it can move any more") : m_dropWhy;
        sayDropped(title, why);
    });
    if (m_hooks.engine != nullptr) {
        m_feed = std::make_unique<core::MoveFeed>(m_hooks.engine, m_job.get());
        m_feed->setFreeSpace(m_hooks.probe);
        m_feed->setChecks(m_hooks.checks);
        m_feed->setFeatures(m_features);
    }
    if (m_job->restore()) {
        m_restoredAt = now();
        // The torrents were done and the loose files due when omaseed stopped (#98 carries
        // them; here nothing is).
        if (m_job->state() == MoveJob::State::Carrying)
            QTimer::singleShot(0, this, &MoveController::onCarryWanted);
        QString from;
        QString to;
        QList<core::CarryFile> files;
        if (m_job->state() == MoveJob::State::Done &&
            loadCarry(m_job->root(), &from, &to, &files)) {
            m_carryResult = core::LooseCarry::tally(files);
            m_carryDone = true;
        }
        // It ended while its source copies were still going, a move behind it (#388).
        m_closeDue = !m_job->isActive() && !m_job->queuedSpecs().isEmpty();
        // L6: a quiet move that ended unseen has nothing to show.
        if (!m_job->wasShown())
            closeQuietSummary();
    }
}

void MoveController::detachJob()
{
    if (m_job == nullptr)
        return;
    stopCarry();
    forgetCarryLists();
    m_job->saveNow();
    m_feed.reset();
    m_job.reset();
    m_held.reset();
    m_deletingSource.clear();
    forgetSourceDeletes();
    m_closeDue = false;
    // #385: what this job carried is not the next server's.
    m_carryResult = {};
    m_carryProgress = {};
    m_carryDone = false;
    m_carryPaused = false;
    m_restoredAt = QDateTime();
}

void MoveController::bump()
{
    ++m_revision;
    updateMarks();
    Q_EMIT changed();
}

void MoveController::onJobChanged()
{
    // A held summary gives way once the job under it shows.
    if (m_held.has_value() && m_job != nullptr && m_job->wasShown())
        m_held.reset();
    refreshCopyShorts();
    bump();
}

void MoveController::refreshCopyShorts()
{
    // #399: the words kept for after the summary follow each one's way back.
    if (m_job == nullptr)
        return;
    bool changed = false;
    for (const MoveJob::Entry &entry : m_job->entries()) {
        if (!entry.useCopy || entry.step != MoveJob::Step::Short)
            continue;
        const auto kept = m_copyShorts.find(m_serverId + QLatin1Char('\n') + entry.hash);
        if (kept == m_copyShorts.end() || kept->isEmpty()) // none, or dismissed: that wins
            continue;
        CopyShort fresh = copyShortFrom(entry);
        fresh.at = kept->at;
        if (fresh.back == kept->back && fresh.line == kept->line)
            continue;
        *kept = fresh;
        changed = true;
    }
    if (changed) {
        ++m_historyRevision;
        Q_EMIT historyChanged();
    }
}

void MoveController::onSynced()
{
    m_synced = true;
    if (m_hooks.probe != nullptr) {
        // A figure nothing disputes ends the count: a 0 after it, from a server started again, is
        // as new as the first (C86 FD1).
        if (m_hooks.probe->isCalibrated() && !m_hooks.probe->isZeroDisputed())
            m_blindAnswers = 0;
        else if (!disksSaid())
            ++m_blindAnswers;
    }
    // #388: queued, so the job reads this answer before a move starts.
    if (m_disksWait)
        QMetaObject::invokeMethod(this, &MoveController::disksAnswered, Qt::QueuedConnection);
    if (m_carryWait == CarryWait::Sync)
        onCarryWanted();
    // #388: a source copy whose delete waited for the server, and what waits for it. Queued: the
    // job reads this answer first (after a restart, each gate again).
    const bool waits = m_job != nullptr && m_job->state() == MoveJob::State::Idle &&
                       !m_job->queuedSpecs().isEmpty();
    if (m_job != nullptr && (m_closeDue || waits || sourcesDue())) {
        QMetaObject::invokeMethod(
            this,
            [this]() {
                deleteCopiedSources();
                closeWaiting();
                if (m_job != nullptr)
                    m_job->startQueued();
            },
            Qt::QueuedConnection);
    }
    scheduleFolders();
    if (!m_recheckHash.isEmpty())
        recheckNext();
    // #244: a held summary (a move ran under it) closes once every torrent it names was
    // deleted, as the job's own does (MoveJob::allGone). One that keeps any stays as held.
    if (holding() && !m_held->hashes.isEmpty() && m_hooks.engine != nullptr) {
        const core::TorrentModel *torrents = m_hooks.engine->torrents();
        if (std::none_of(
                m_held->hashes.cbegin(), m_held->hashes.cend(), [torrents](const QString &hash) {
                    return torrents->indexOfHash(hash) >= 0;
                }))
            closeSummary();
    }
}

QDateTime MoveController::now() const
{
    return m_hooks.clock ? m_hooks.clock() : QDateTime::currentDateTime();
}

QString MoveController::serverName() const
{
    return m_hooks.serverName ? m_hooks.serverName() : QString();
}

QString MoveController::engineName() const
{
    const QString engine = m_hooks.engineName ? m_hooks.engineName() : QString();
    return engine.isEmpty() ? QStringLiteral("qBittorrent") : engine;
}

// ---- the folders (F1–F3) --------------------------------------------------------------------

QList<core::Torrent> MoveController::library() const
{
    QList<core::Torrent> out;
    if (m_hooks.engine == nullptr)
        return out;
    const core::TorrentModel *torrents = m_hooks.engine->torrents();
    const int rows = torrents->rowCount();
    out.reserve(rows);
    for (int row = 0; row < rows; ++row)
        out << torrents->torrentAt(row);
    return out;
}

QString MoveController::mountRootOf(const QString &serverPath) const
{
    // F1: a drive's top is the heading. This machine knows its mount points; the server's path
    // for one is the server path less what the path map put below the mount.
    if (m_hooks.probe == nullptr || !m_hooks.probe->seesServerDisks())
        return {};
    const QString local = SharedData::normalize(m_hooks.probe->localPathFor(serverPath));
    const core::FreeSpaceProbe::Answer answer = m_hooks.probe->answer(serverPath);
    if (local.isEmpty() || answer.source != core::FreeSpaceProbe::Source::Local)
        return {};
    const QString mount = SharedData::normalize(answer.where);
    if (mount.isEmpty() || !SharedData::isUnder(local, mount))
        return {};
    const QString below = mount == QLatin1String("/") ? local.mid(1) : local.mid(mount.size() + 1);
    const QString server = SharedData::normalize(serverPath);
    if (below.isEmpty())
        return server;
    if (!server.endsWith(QLatin1Char('/') + below))
        return {};
    const QString top = server.left(server.size() - below.size() - 1);
    return top.isEmpty() ? QStringLiteral("/") : top;
}

void MoveController::scheduleFolders()
{
    if (!m_foldersTimer.isActive())
        m_foldersTimer.start();
}

void MoveController::rebuildFolders()
{
    QHash<QString, QString> mounts;
    const auto mountRoot = [this, &mounts](const QString &path) {
        const auto cached = mounts.constFind(path);
        if (cached != mounts.cend())
            return *cached;
        const QString root = mountRootOf(path);
        mounts.insert(path, root);
        return root;
    };
    // The rows follow the list on show, a demo's too; only the job needs a server.
    m_folders->setNodes(FolderTree::build(library(), mountRoot));
    updateMarks();
}

void MoveController::updateMarks()
{
    QHash<QString, QString> marks;
    // A selection's common folder isn't what moves: only a folder's move marks the rail.
    if (m_job != nullptr && m_job->kind() == QLatin1String("folder")) {
        switch (m_job->state()) {
        case MoveJob::State::Running:
        case MoveJob::State::Pausing:
        case MoveJob::State::Paused:
        case MoveJob::State::Ending: {
            // F3: the folder being moved shows the job's percentage, the save paths below it
            // the moving glyph.
            const QString root = SharedData::normalize(m_job->root());
            for (const core::FolderNode &node : m_folders->nodes()) {
                if (node.path == root)
                    marks.insert(node.path, QStringLiteral("%1 %").arg(m_job->percent()));
                else if (SharedData::isUnder(node.path, root))
                    marks.insert(node.path, QStringLiteral("↻"));
            }
            break;
        }
        default:
            break;
        }
    }
    m_folders->setMarks(marks);
}

QString MoveController::folderOf(const QString &hash) const
{
    if (m_hooks.engine == nullptr || m_hooks.engine->torrents()->indexOfHash(hash) < 0)
        return {};
    return SharedData::normalize(m_hooks.engine->torrents()->torrent(hash).savePath);
}

QString MoveController::folderLine(const QString &path) const
{
    // DECISIONS C24 H5 (board 46): the title bar's sentence for a folder, the scope line's
    // facts (C15 M1) in the board's order; its name is the title. While this folder moves, the
    // move's progress instead.
    const QString normal = SharedData::normalize(path);
    const QVariantMap figures = m_folders->figures(normal);
    if (figures.isEmpty())
        return {};
    if (m_job != nullptr && m_job->kind() == QLatin1String("folder") &&
        SharedData::normalize(m_job->root()) == normal) {
        switch (m_job->state()) {
        case MoveJob::State::Running:
        case MoveJob::State::Pausing:
        case MoveJob::State::Paused:
        case MoveJob::State::Ending:
            return core::ScopeSentence::folderMoving(
                m_job->newPath(), m_job->moved(), m_job->total());
        default:
            break;
        }
    }
    int loose = 0;
    const auto walk = m_loose.constFind(figures.value(QStringLiteral("path")).toString());
    if (walk != m_loose.cend() && !walk->running && walk->result.complete)
        loose = walk->result.loose;
    return core::ScopeSentence::folder(figures.value(QStringLiteral("count")).toInt(),
                                       figures.value(QStringLiteral("bytes")).toLongLong(),
                                       figures.value(QStringLiteral("savePaths")).toInt(),
                                       loose,
                                       figures.value(QStringLiteral("path")).toString());
}

bool MoveController::start(const QString &rootIn, const QString &newPathIn, bool carry)
{
    // A folder's move (C15); its spec lets a queued one be planned again (C16 L12).
    QJsonObject copies;
    const bool useCopies = takeCopies(copies);
    if (m_job == nullptr)
        return false;
    const QString root = SharedData::normalize(rootIn);
    const QString newPath = SharedData::normalize(newPathIn.trimmed());
    MovePlan plan = makePlan(root, newPath, carry);
    // C28 (#176): "replace it": the empty files in the way go first, then the plan again.
    const QStringList replaced = removeReplaced(plan, std::exchange(m_replace, {}));
    if (!replaced.isEmpty())
        plan = makePlan(root, newPath, carry);
    if (!plan.canMove() || plan.namesCheck() == MovePlan::NamesCheck::Pending)
        return false;
    // DECISIONS C61: copies alone, and nobody said to use them: nothing would move.
    if (!useCopies && plan.toMove().isEmpty())
        return false;
    // J3's "move the rest…": the summary of the last job gives way to the new one.
    // With source copies still to delete it waits behind that job (#388).
    if (closeHeldBack())
        m_closeDue = true;
    else if (m_job->state() == MoveJob::State::Done || m_job->state() == MoveJob::State::Ended)
        m_job->closeSummary();
    qint64 looseBytes = 0;
    if (carry) {
        const auto walk = m_loose.constFind(root);
        if (walk != m_loose.cend())
            looseBytes = walk->result.looseBytes;
    }
    if (m_hooks.lowDiskBytes)
        m_job->setLowDiskThreshold(m_hooks.lowDiskBytes());
    m_restoredAt = QDateTime();
    rememberDestination(newPath);
    QJsonObject spec{{QStringLiteral("kind"), QStringLiteral("folder")},
                     {QStringLiteral("title"), FolderTree::baseName(root)},
                     {QStringLiteral("root"), root},
                     {QStringLiteral("newPath"), newPath},
                     {QStringLiteral("carry"), carry}};
    if (!replaced.isEmpty())
        spec.insert(QStringLiteral("replaced"), QJsonArray::fromStringList(replaced));
    for (auto it = copies.constBegin(); it != copies.constEnd(); ++it)
        spec.insert(it.key(), it.value());
    const bool started = m_job->start(plan, m_serverId, carry, looseBytes, spec);
    if (started) {
        // M9/M17: the dry run shown in the sheet is what gets carried, so it is kept with the
        // job and survives a restart. A job queued behind another walks its folder afresh
        // when its turn comes (onCarryWanted).
        QFile::remove(carryFilePath());
        m_carryResult = {};
        forgetSourceDeletes(); // C61: the last job's source deletes
        m_carryDone = false;
        m_carryPaused = false;
        const auto walk = m_loose.constFind(root);
        if (carry && walk != m_loose.cend() && !walk->running && walk->result.complete &&
            m_hooks.probe != nullptr) {
            QList<core::CarryFile> files;
            for (const core::LooseFile &file : walk->result.files) {
                core::CarryFile item;
                item.relative = file.relative;
                item.size = file.size;
                item.modified = file.modified;
                item.why = file.why;
                switch (file.verdict) {
                case core::LooseFile::Verdict::Loose:
                    item.why.clear();
                    break;
                case core::LooseFile::Verdict::Recent:
                    item.outcome = core::CarryFile::Outcome::Recent;
                    break;
                case core::LooseFile::Verdict::Unknown:
                    item.outcome = core::CarryFile::Outcome::Unknown;
                    break;
                case core::LooseFile::Verdict::NeverCounts:
                    continue;
                }
                files << item;
            }
            QSaveFile out(carryFilePath());
            QDir().mkpath(QFileInfo(carryFilePath()).path());
            if (out.open(QIODevice::WriteOnly)) {
                out.write(
                    QJsonDocument(
                        QJsonObject{{QStringLiteral("root"), root},
                                    {QStringLiteral("from"), walk->local},
                                    {QStringLiteral("to"), m_hooks.probe->localPathFor(newPath)},
                                    {QStringLiteral("files"), core::LooseCarry::toJson(files)}})
                        .toJson(QJsonDocument::Compact));
                out.commit();
            }
        }
    }
    bump();
    return true;
}

// ---- the job --------------------------------------------------------------------------------

bool MoveController::startSelection(const QStringList &hashes,
                                    const QString &newPath,
                                    const QString &rule)
{
    return startSpec(selectionSpec(hashes, newPath, rule));
}

bool MoveController::startBackOf(const QString &id, const QString &only, bool carry)
{
    QJsonObject spec = backSpecOf(id, only);
    if (!carry)
        spec.insert(QStringLiteral("carry"), false);
    return !spec.isEmpty() && startSpec(spec);
}

bool MoveController::startBack(bool carry)
{
    QJsonObject spec = backSpec();
    if (!carry)
        spec.insert(QStringLiteral("carry"), false);
    return !spec.isEmpty() && startSpec(spec);
}

bool MoveController::startSpec(const QJsonObject &specIn)
{
    const QStringList asked = std::exchange(m_replace, {});
    const QString by = std::exchange(m_nextBy, {});
    QJsonObject spec = specIn;
    // DECISIONS C61 FT7: the window's sheet or `do move` said the copies (useCopiesNext()); a
    // queued or pending spec already carries it.
    const bool useCopies = takeCopies(spec) || spec.value(QStringLiteral("useCopies")).toBool();
    if (m_job == nullptr)
        return false;
    if (!by.isEmpty())
        spec.insert(QStringLiteral("by"), by); // C45 V18
    if (!asked.isEmpty())
        spec.insert(QStringLiteral("replace"), QJsonArray::fromStringList(asked));
    MovePlan plan = planFor(spec);
    // The file lists and the server's listings first (M8, #102), and whether omaseed sees the disks
    // (#388): it starts once they are in, and after those asked for before it.
    if (awaitDisks() || fetchFor(plan) || !m_pending.isEmpty()) {
        if (!m_pending.contains(spec)) // asked for twice is one move
            m_pending << spec;
        return true;
    }
    // C28 (#176): "replace it": the empty files in the way go first, then the plan again.
    const QStringList replace = spec.take(QStringLiteral("replace")).toVariant().toStringList();
    const QStringList replaced = removeReplaced(plan, replace);
    if (!replaced.isEmpty()) {
        const QStringList before =
            spec.value(QStringLiteral("replaced")).toVariant().toStringList();
        spec.insert(QStringLiteral("replaced"), QJsonArray::fromStringList(before + replaced));
        plan = planFor(spec);
    }
    // DECISIONS C61: copies alone, and nobody said to use them: nothing would move.
    const bool copiesUnused = !useCopies && plan.toMove().isEmpty();
    if (!plan.canMove() || copiesUnused) {
        const QVariantMap words = selectionWords(plan, spec);
        QString why = words.value(QStringLiteral("blocker")).toString();
        if (why.isEmpty())
            why = tr("nothing to move");
        const QString title = spec.value(QStringLiteral("title")).toString();
        const QStringList about = plan.leftOut() + (copiesUnused ? plan.useCopy() : QStringList()) +
                                  plan.intoItself() + plan.movedSince();
        Q_EMIT note(tr("%1 wasn't moved: %2").arg(title, why), about, true);
        // C18 D1: the strip names it by its title ("games", "3 torrents"), never a list.
        Q_EMIT outcome(
            {{QStringLiteral("action"), QStringLiteral("move")},
             {QStringLiteral("hashes"), about},
             {QStringLiteral("failedHashes"), about},
             {QStringLiteral("name"), title},
             {QStringLiteral("failedName"), title},
             {QStringLiteral("target"), spec.value(QStringLiteral("newPath")).toString()},
             {QStringLiteral("cause"), why}});
        return false;
    }
    // The last job's summary: move back and retry are its own actions and take its place
    // (L11, M16); any other move runs under it, and it stays until closed (#105).
    const QString kind = spec.value(QStringLiteral("kind")).toString();
    const bool fromSummary = kind == QLatin1String("back") || kind == QLatin1String("retry");
    if (fromSummary)
        m_held.reset();
    if (m_job->state() == MoveJob::State::Done || m_job->state() == MoveJob::State::Ended) {
        if (!fromSummary && m_job->wasShown())
            holdSummary();
        else
            forgetSummary();
    }
    if (m_hooks.lowDiskBytes)
        m_job->setLowDiskThreshold(m_hooks.lowDiskBytes());
    m_restoredAt = QDateTime();
    if (!plan.newPath().isEmpty())
        rememberDestination(plan.newPath());
    // C32 D19: a move back carries back the loose files on the list its spec holds (the one
    // the move kept), after the torrents, as a folder's move carries them (M17).
    const bool carry =
        kind == QLatin1String("back") && spec.value(QStringLiteral("carry")).toBool();
    qint64 looseBytes = 0;
    if (carry) {
        for (const core::CarryFile &file :
             core::LooseCarry::fromJson(spec.value(QStringLiteral("carryFiles")).toArray())) {
            if (file.outcome == core::CarryFile::Outcome::ToDo)
                looseBytes += file.size;
        }
    }
    if (m_job->start(plan, m_serverId, carry, looseBytes, spec)) {
        // Not queued: the last job's carry is over and done with.
        QFile::remove(carryFilePath());
        m_carryResult = {};
        forgetSourceDeletes(); // C61: the last job's source deletes
        m_carryDone = false;
        m_carryPaused = false;
    }
    bump();
    return true;
}

QStringList MoveController::removeReplaced(const MovePlan &plan, const QStringList &paths) const
{
    QStringList gone;
    if (paths.isEmpty() || m_hooks.probe == nullptr)
        return gone;
    // Only what this plan, made now, still finds an empty file no torrent owns.
    const QStringList replaceable = plan.replaceable();
    const core::MoveDisk disk = core::MoveDisk::real();
    for (const QString &asked : paths) {
        const QString path = SharedData::normalize(asked);
        if (!replaceable.contains(path) || gone.contains(path))
            continue;
        const QString local = m_hooks.probe->localPathFor(path);
        if (local.isEmpty() || !disk.removeEmpty(local))
            continue;
        qInfo().noquote()
            << QStringLiteral("move: deleted the empty file no torrent owned at %1").arg(path);
        gone << path;
    }
    return gone;
}

void MoveController::tryPending()
{
    QList<QJsonObject> waiting = std::exchange(m_pending, {});
    while (!waiting.isEmpty() && m_pending.isEmpty()) // one that still waits puts itself back
        startSpec(waiting.takeFirst());
    m_pending << waiting;
}

void MoveController::sayDropped(const QString &title, const QString &why)
{
    Q_EMIT note(tr("%1 wasn't moved: %2").arg(title, why), {}, true);
    Q_EMIT outcome({{QStringLiteral("action"), QStringLiteral("move")},
                    {QStringLiteral("name"), title},
                    {QStringLiteral("failedName"), title},
                    {QStringLiteral("cause"), why}});
}

void MoveController::rememberDestination(const QString &path)
{
    // L4: the last 8 per server, newest first.
    const QString normal = SharedData::normalize(path);
    if (normal.isEmpty() || m_serverId.isEmpty())
        return;
    m_recents.removeAll(normal);
    m_recents.prepend(normal);
    while (m_recents.size() > 8)
        m_recents.removeLast();
    if (m_hooks.saveRecents)
        m_hooks.saveRecents(m_serverId, m_recents);
}

// ---- the history (board 45 D7–D8, C18, #133) ------------------------------------------------

QString MoveController::recordIdOfJob() const
{
    // The id recordFinished gave the job: two moves of one title that start in the same
    // instant (a test's clock, a queued move that lands at once) are two records.
    if (m_job == nullptr || m_job->recordId().isEmpty())
        return {};
    return m_history.find(m_job->recordId()) != nullptr ? m_job->recordId() : QString();
}

void MoveController::recordFinished()
{
    const QHash<QString, QString> from = m_job->movedFrom();
    if (m_job->kind() == QLatin1String("back")) {
        // A move back of a record: what went back leaves it. The move back itself isn't
        // recorded: its summary offers moving them again while it shows.
        const QString of = m_job->spec().value(QStringLiteral("historyId")).toString();
        // C32 D19: and the loose files it carried back.
        QStringList filesBack;
        if (m_job->carryLoose() && m_carryDone) {
            for (const core::CarryFile &file : m_carryResult.files) {
                if (file.carried())
                    filesBack << file.relative;
            }
        }
        if (!of.isEmpty() && m_history.backDone(of, from.keys(), filesBack))
            saveHistory();
        return;
    }
    // Once per job, even when it ends again after being read back from its file.
    if (from.isEmpty() || !m_job->recordId().isEmpty())
        return;
    core::MoveRecord record;
    record.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    record.kind = m_job->kind();
    record.title = m_job->title();
    record.newPath = m_job->newPath();
    record.startedAt = m_job->startedAt();
    record.finishedAt = now();
    record.from = from;
    record.to = m_job->movedTo();
    for (const MoveJob::Entry &entry : m_job->entries()) {
        if (from.contains(entry.hash))
            record.names.insert(entry.hash, entry.name);
    }
    // DECISIONS C61 FT8 (#330's B2): the copies used, and their source copies' deletes as far
    // as they have answered (noteCopyDeleted() writes the rest in when they do).
    for (const MoveJob::Entry &entry : m_job->entries()) {
        if (!entry.useCopy || entry.step != MoveJob::Step::Checked)
            continue;
        core::UsedCopy copy;
        copy.checkedPercent = entry.checkedPercent >= 0 ? entry.checkedPercent : 100;
        copy.checkingAt = entry.checkingAt;
        copy.keptAsAsked = entry.keepSource && entry.sharedWith.isEmpty();
        copy.sharedWith = entry.sharedWith;
        if (const auto done = m_sourceDeleted.constFind(entry.hash); done != m_sourceDeleted.cend())
            applyDeleted(copy, *done);
        record.usedCopy.insert(entry.hash, copy);
    }
    record.hadAutoTmm = m_job->hadAutoTmm();
    record.replaced = m_job->spec().value(QStringLiteral("replaced")).toVariant().toStringList();
    record.by = m_job->spec().value(QStringLiteral("by")).toString(); // C45 V18
    record.foldersRemoved = m_carryResult.foldersRemoved;             // C56 RF6
    if (m_carryDone && m_carryResult.carried > 0) {
        record.carried = m_carryResult.carried;
        record.carriedTo = m_job->newPath();
        // C32 D19: the list move back carries back, as each file lies at the new place now.
        record.carriedFrom = m_job->root();
        const QString at =
            m_hooks.probe == nullptr ? QString() : m_hooks.probe->localPathFor(record.carriedTo);
        if (!at.isEmpty())
            record.carriedFiles = core::LooseCarry::asCarried(at, m_carryResult.files);
    }
    m_job->setRecordId(record.id);
    m_history.add(std::move(record), now());
    saveHistory();
}

void MoveController::applyDeleted(core::UsedCopy &copy,
                                  const core::DeleteKeeps::SourceDeleted &result)
{
    if (!result.refused.isEmpty()) {
        copy.refused = result.refused;
        return;
    }
    copy.filesDeleted = result.files;
    copy.bytesDeleted = result.bytes;
    copy.keptFiles = int(result.kept.size());
    copy.stayed = int(result.stayed.size());
    for (const QString &name : result.sharedWith) {
        if (!copy.sharedWith.contains(name))
            copy.sharedWith << name;
    }
}

void MoveController::journalCopyUsed(const MoveJob::Entry &entry,
                                     const core::DeleteKeeps::SourceDeleted *result)
{
    core::CopyJournal::Used copy;
    copy.name = entry.name;
    copy.to = entry.to;
    copy.from = entry.from;
    copy.checkedPercent = entry.checkedPercent >= 0 ? entry.checkedPercent : 100;
    copy.sharedWith = entry.sharedWith;
    copy.keptAsAsked = entry.keepSource && entry.sharedWith.isEmpty();
    if (result != nullptr) {
        copy.refused = result->refused;
        copy.filesDeleted = result->files;
        copy.bytesDeleted = result->bytes;
        copy.kept = int(result->kept.size());
        // FT3's size changed, in its words; any other cause (a link, an error) is said on the
        // file's own line after this one.
        copy.stayed = int(
            std::count_if(result->stayed.cbegin(), result->stayed.cend(), [](const auto &stayed) {
                return stayed.second.contains(QLatin1String("size changed since the move"));
            }));
        for (const QString &name : result->sharedWith) {
            if (!copy.sharedWith.contains(name))
                copy.sharedWith << name;
        }
    }
    qInfo().noquote() << core::CopyJournal::used(copy);
}

void MoveController::noteCopyDeleted(const QString &hash,
                                     const core::DeleteKeeps::SourceDeleted &result)
{
    // B1's handoff: the delete can answer after the job is Done and recorded: its record, the
    // newest that used this copy and has no answer yet, takes it now.
    for (const core::MoveRecord &record : m_history.records()) {
        const auto copy = record.usedCopy.constFind(hash);
        if (copy == record.usedCopy.cend())
            continue;
        if (copy->filesDeleted >= 0 || !copy->refused.isEmpty())
            return;
        core::MoveRecord *mine = m_history.find(record.id);
        applyDeleted(mine->usedCopy[hash], result);
        saveHistory();
        return;
    }
}

void MoveController::saveHistory()
{
    if (!m_serverId.isEmpty() && m_hooks.saveHistory)
        m_hooks.saveHistory(m_serverId, m_history.toJson());
    ++m_historyRevision;
    Q_EMIT historyChanged();
}

QHash<QString, QString> MoveController::savePaths() const
{
    QHash<QString, QString> out;
    for (const core::Torrent &torrent : library())
        out.insert(torrent.hash, torrent.savePath);
    return out;
}

void MoveController::closeQuietSummary()
{
    // Not from inside the job's own signal: the next queued move may start from here.
    QPointer<MoveController> self(this);
    QTimer::singleShot(0, this, [self]() {
        if (self.isNull() || self->m_job == nullptr || self->m_job->wasShown())
            return;
        if (self->m_job->state() == MoveJob::State::Done ||
            self->m_job->state() == MoveJob::State::Ended)
            self->forgetSummary();
    });
}

bool MoveController::holding() const
{
    return m_held.has_value() && (m_job == nullptr || !m_job->wasShown());
}

void MoveController::holdSummary()
{
    if (m_job == nullptr || !m_job->wasShown() ||
        (m_job->state() != MoveJob::State::Done && m_job->state() != MoveJob::State::Ended))
        return;
    if (closeHeldBack()) {
        m_closeDue = true;
        return;
    }
    Held held;
    held.band = band();
    held.kind = kind();
    held.title = title();
    held.state = stateName();
    held.root = root();
    held.newPath = newPath();
    held.details = detailsText();
    held.hashes = jobHashes();
    held.failed = failedHashes();
    for (const QString &hash : std::as_const(held.hashes)) {
        if (wasRunning(hash))
            held.running.insert(hash);
    }
    held.carryRows = carryRows();
    for (const QString &hash : std::as_const(held.hashes))
        held.steps.insert(hash, stepFor(hash));
    held.back = backSpec();
    held.retry = retrySpec();
    forgetSummary();
    // A folder's move shows at once, and takes the band.
    if (m_job == nullptr || !m_job->wasShown())
        m_held = std::move(held);
    bump();
}

bool MoveController::noticeWanted() const
{
    // M16: a folder's move always gives one; L8: another only when its band showed and it
    // ran past a minute or the window was hidden at its end.
    if (m_job == nullptr)
        return false;
    if (!m_job->isQuiet())
        return true;
    if (!m_job->wasShown())
        return false;
    const bool hidden = m_hooks.engine != nullptr && !m_hooks.engine->isVisible();
    const qint64 ran = m_job->startedAt().isValid() ? m_job->startedAt().secsTo(now()) : 0;
    return hidden || ran > 60;
}

void MoveController::dropQueued(int index)
{
    if (m_job != nullptr)
        m_job->dropQueued(index);
    bump();
}

bool MoveController::shown() const
{
    if (holding())
        return true;
    return m_job != nullptr && m_job->state() != MoveJob::State::Idle && m_job->wasShown();
}

bool MoveController::active() const
{
    // A quiet move with no band yet is with qBittorrent already: nothing to ask (board 43 §9).
    return m_job != nullptr && m_job->isActive() && m_job->wasShown();
}

QString MoveController::kind() const
{
    if (holding())
        return m_held->kind;
    return m_job == nullptr || m_job->state() == MoveJob::State::Idle ? QString() : m_job->kind();
}

QString MoveController::title() const
{
    if (holding())
        return m_held->title;
    return m_job == nullptr ? QString() : m_job->title();
}

QStringList MoveController::queued() const
{
    return m_job == nullptr ? QStringList() : m_job->queuedTitles();
}

QString MoveController::stateName() const
{
    if (holding())
        return m_held->state;
    return m_job == nullptr ? QStringLiteral("idle") : stateKey(m_job->state());
}

QString MoveController::root() const
{
    if (holding())
        return m_held->root;
    return m_job == nullptr ? QString() : m_job->root();
}

QString MoveController::newPath() const
{
    if (holding())
        return m_held->newPath;
    return m_job == nullptr ? QString() : m_job->newPath();
}

QStringList MoveController::stoppedToRun() const
{
    return m_job == nullptr ? QStringList() : m_job->stoppedToRun();
}

QStringList MoveController::noteStopped(const QStringList &hashes)
{
    return m_job == nullptr ? QStringList() : m_job->noteStopped(hashes);
}

void MoveController::noteStarted(const QStringList &hashes)
{
    if (m_job != nullptr)
        m_job->noteStarted(hashes);
}

QStringList MoveController::jobHashes() const
{
    if (holding())
        return m_held->hashes;
    QStringList out;
    if (m_job == nullptr)
        return out;
    for (const MoveJob::Entry &entry : m_job->entries())
        out << entry.hash;
    return out;
}

bool MoveController::ownsMoveOf(const QString &hash) const
{
    // The job underneath a held summary is the one that runs (holdSummary()).
    if (m_job != nullptr) {
        switch (m_job->state()) {
        case MoveJob::State::Running:
        case MoveJob::State::Pausing:
        case MoveJob::State::Paused:
        case MoveJob::State::Ending:
        case MoveJob::State::Carrying:
            for (const MoveJob::Entry &entry : m_job->entries())
                if (entry.hash == hash)
                    return true;
            break;
        case MoveJob::State::Idle:
        case MoveJob::State::Done:
        case MoveJob::State::Ended:
            break;
        }
    }
    const QDateTime at = now();
    const auto ended = m_ownMoveEndedAt.constFind(m_serverId + QLatin1Char('\n') + hash);
    if (ended != m_ownMoveEndedAt.constEnd() && ended->secsTo(at) <= kOwnMoveSeconds)
        return true;
    const core::MoveRecord *record = m_history.lastFor(hash);
    return record != nullptr && record->finishedAt.isValid() &&
           record->finishedAt.secsTo(at) <= kOwnMoveSeconds;
}

void MoveController::pause()
{
    if (m_job == nullptr)
        return;
    if (m_job->state() == MoveJob::State::Carrying) {
        // L1's pause: the file being copied is dropped (its partial copy removed) and the
        // carry waits; resume, or the next start, takes it up again.
        if (m_carryStop != nullptr)
            m_carryStop->store(true);
        if (m_carryWait != CarryWait::None) {
            m_carryWait = CarryWait::None;
            m_carryPaused = true;
            bump();
        }
        return;
    }
    m_job->pause();
}

void MoveController::resume()
{
    if (m_job == nullptr)
        return;
    if (m_job->state() == MoveJob::State::Carrying) {
        if (m_carryPaused)
            onCarryWanted();
        return;
    }
    m_job->resume();
}

void MoveController::end()
{
    if (m_job != nullptr)
        m_job->end();
}

void MoveController::keepWaiting()
{
    if (m_job != nullptr)
        m_job->keepWaiting();
}

void MoveController::closeSummary()
{
    if (m_held.has_value()) {
        // The held summary goes; the move under it goes on.
        const bool wasHolding = holding();
        m_held.reset();
        bump();
        if (wasHolding)
            return;
    }
    if (closeHeldBack())
        m_job->hideSummary();
    forgetSummary();
}

bool MoveController::closeHeldBack() const
{
    // #388: closing it is what forgets the source copies still to go, and what starts the next
    // move, which may be about the same files. After a restart that one is checked against the
    // server's first answer, and no source copy reads as due while the list is empty.
    if (sourcesDue())
        return true;
    if (m_job == nullptr || m_job->isActive() || m_synced)
        return false;
    const QList<MoveJob::Entry> &entries = m_job->entries();
    return !m_job->queuedSpecs().isEmpty() ||
           std::any_of(entries.cbegin(), entries.cend(), [this](const MoveJob::Entry &entry) {
               return sourceOwed(entry);
           });
}

void MoveController::closeWaiting()
{
    if (!m_closeDue || closeHeldBack())
        return;
    m_closeDue = false;
    if (m_job == nullptr || m_job->isActive())
        return;
    if (!m_job->wasShown()) {
        forgetSummary();
        return;
    }
    const QList<QJsonObject> next = m_job->queuedSpecs();
    if (next.isEmpty())
        return; // taken off the queue meanwhile: the summary stays until it is closed
    // As startSpec(): a move back or a retry takes the summary's place, another runs under it.
    const QString kind = next.constFirst().value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("back") || kind == QLatin1String("retry"))
        forgetSummary();
    else
        holdSummary();
}

void MoveController::forgetSummary()
{
    if (closeHeldBack()) {
        m_closeDue = true;
        bump();
        return;
    }
    if (m_job != nullptr &&
        (m_job->state() == MoveJob::State::Done || m_job->state() == MoveJob::State::Ended)) {
        QFile::remove(carryFilePath());
        m_carryResult = {};
        m_carryDone = false;
        forgetSourceDeletes(); // the next job may be about the same torrents
    }
    if (m_job != nullptr)
        m_job->closeSummary();
    bump();
}

void MoveController::pauseForQuit()
{
    if (m_job == nullptr)
        return;
    stopCarry();
    m_job->pause(MoveJob::PauseReason::Quit);
    m_job->saveNow();
}

void MoveController::saveNow()
{
    if (m_job != nullptr)
        m_job->saveNow();
}

QVariantMap MoveController::stepFor(const QString &hash) const
{
    if (m_job == nullptr)
        return {};
    const MoveJob::Entry *entry = m_job->entry(hash);
    if (entry == nullptr)
        return holding() ? m_held->steps.value(hash) : QVariantMap();
    QString text;
    QString glyph;
    QString kind = QStringLiteral("dim");
    switch (entry->step) {
    case MoveJob::Step::Waiting:
        glyph = QStringLiteral("·");
        text = tr("waiting");
        break;
    case MoveJob::Step::Queued:
        glyph = QStringLiteral("◌");
        text = tr("queued");
        kind = QStringLiteral("busy");
        break;
    case MoveJob::Step::Moving:
        glyph = QStringLiteral("↻");
        text = tr("moving now");
        kind = QStringLiteral("busy");
        break;
    case MoveJob::Step::Moved:
        glyph = QStringLiteral("✓");
        text = tr("moved");
        kind = QStringLiteral("ok");
        break;
    // DECISIONS C61 FT8: a copy already there reads checking while it is pointed and checked,
    // then as a move of its own kind; FT5's short one says how far it got.
    case MoveJob::Step::Pointing:
    case MoveJob::Step::Checking:
        glyph = QStringLiteral("↻");
        text = tr("checking");
        kind = QStringLiteral("busy");
        break;
    case MoveJob::Step::Checked:
        glyph = QStringLiteral("✓");
        text = tr("used the copy there, checked");
        kind = QStringLiteral("ok");
        break;
    case MoveJob::Step::Short:
        glyph = QStringLiteral("✕");
        text = entry->causeKey == QLatin1String("copyStuck")
                   ? tr("its copy there never finished checking: pointed back")
               : entry->checkedPercent >= 0
                   ? tr("its copy there checked %1 %: pointed back").arg(entry->checkedPercent)
                   : tr("its copy there didn't check: pointed back");
        kind = QStringLiteral("bad");
        break;
    case MoveJob::Step::Failed:
        glyph = QStringLiteral("✕");
        text = tr("failed");
        kind = QStringLiteral("bad");
        break;
    case MoveJob::Step::LeftOut:
        glyph = QStringLiteral("✕");
        text = tr("left out");
        kind = QStringLiteral("bad");
        break;
    case MoveJob::Step::AlreadyThere:
        glyph = QStringLiteral("·");
        text = tr("already there");
        break;
    case MoveJob::Step::Removed:
        glyph = QStringLiteral("·");
        text = tr("removed");
        break;
    case MoveJob::Step::Elsewhere:
        glyph = QStringLiteral("·");
        text = tr("moved elsewhere");
        break;
    }
    // L10 (B3): how much of the moving one is at its target, when this machine can tell.
    const qint64 live = m_job->liveBytes(hash);
    const int progress = live >= 0 && entry->bytes > 0 ? int(live * 100 / entry->bytes) : -1;
    return {{QStringLiteral("text"), text},
            {QStringLiteral("glyph"), glyph},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("reason"), entry->reason},
            {QStringLiteral("progress"), progress}};
}

QStringList MoveController::failedHashes() const
{
    if (holding())
        return m_held->failed;
    if (m_job == nullptr)
        return {};
    QList<const MoveJob::Entry *> failed;
    for (const MoveJob::Entry &entry : m_job->entries()) {
        if (entry.step == MoveJob::Step::Failed)
            failed << &entry;
    }
    std::stable_sort(
        failed.begin(), failed.end(), [](const MoveJob::Entry *a, const MoveJob::Entry *b) {
            return a->bytes < b->bytes;
        });
    QStringList out;
    for (const MoveJob::Entry *entry : failed)
        out << entry->hash;
    return out;
}

QString MoveController::trayLine() const
{
    if (m_job == nullptr || !m_job->wasShown())
        return {};
    const QString name = m_job->title();
    switch (m_job->state()) {
    case MoveJob::State::Running: {
        const QString left = timeLeft(m_job->secondsLeft());
        return left.isEmpty() ? tr("Moving %1: %2 %").arg(name).arg(m_job->percent())
                              : tr("Moving %1: %2 %, %3").arg(name).arg(m_job->percent()).arg(left);
    }
    case MoveJob::State::Pausing:
    case MoveJob::State::Paused:
        return tr("Moving %1: paused at %2 %").arg(name).arg(m_job->percent());
    case MoveJob::State::Ending:
        return tr("Moving %1: ending").arg(name);
    case MoveJob::State::Carrying:
        return tr("Moving %1: carrying the loose files").arg(name);
    default:
        return {};
    }
}

QString MoveController::quitLine() const
{
    if (m_job == nullptr || !m_job->isActive())
        return {};
    const QString moved = tr("%1 of %2 moved.").arg(m_job->moved()).arg(m_job->total());
    const int with = m_job->withServer();
    if (with == 0)
        return moved + QLatin1Char(' ') +
               tr("Quitting pauses it: the rest wait until omaseed runs again.");
    return moved + QLatin1Char(' ') +
           counted(with,
                   tr("Quitting pauses it: the %1 with %2 finishes, and the rest wait "
                      "until omaseed runs again."),
                   tr("Quitting pauses it: the %1 with %2 finish, and the rest wait "
                      "until omaseed runs again."))
               .arg(engineName());
}

QVariantMap MoveController::band() const
{
    if (holding())
        return m_held->band;
    QVariantMap band;
    // C16 L6: a quiet move shows no band until it has run 3 s.
    if (m_job == nullptr || m_job->state() == MoveJob::State::Idle || !m_job->wasShown())
        return band;
    const MoveJob &job = *m_job;
    const QString name = job.title();
    const bool folder = job.kind() == QLatin1String("folder");
    const bool back = job.kind() == QLatin1String("back");
    // Board 43 B1/B2: one torrent, across drives: its own progress, or none.
    const bool single = !folder && job.total() == 1 && !job.sameDrive();
    const QString server = serverName();
    // DECISIONS C61 FT8 (board 72 §7): the copies already there are counted beside the moved,
    // "21 of 34 landed · copies: 2 of 4 checked, 1 checking".
    const MoveJob::Summary counts = job.summary();
    const int copies = counts.copies;
    const bool copiesOnly = copies > 0 && copies == job.total();
    const auto moved = [&job, copies]() {
        return copies > 0 ? tr("%1 of %2 landed").arg(job.moved()).arg(job.total() - copies)
                          : tr("%1 of %2").arg(job.moved()).arg(job.total());
    };
    const auto copiesLine = [&counts]() {
        QString text = tr("copies: %1 of %2 checked").arg(counts.copiesChecked).arg(counts.copies);
        if (counts.copiesChecking > 0)
            text += QStringLiteral(", ") + tr("%1 checking").arg(counts.copiesChecking);
        if (counts.copiesShort > 0)
            text += QStringLiteral(", ") + tr("%1 short").arg(counts.copiesShort);
        return text;
    };
    const auto entryName = [&job](const QString &hash) {
        const MoveJob::Entry *entry = job.entry(hash);
        return entry == nullptr ? QString() : entry->name;
    };
    QVariantList actions;
    QString kind = QStringLiteral("accent");
    QString glyph;
    QString headline;
    QString line;
    QString failedText;
    double progress = -1;
    if (job.failed() > 0)
        failedText = tr("%1 failed").arg(job.failed());

    switch (job.state()) {
    case MoveJob::State::Idle:
        break;
    case MoveJob::State::Running: {
        glyph = QStringLiteral("↻");
        progress = job.percent() / 100.0;
        // C25 K22 (board 47 §E, busy): the engine answers nothing until this torrent has
        // moved, so the band says so instead of the figures it can't read meanwhile.
        const QStringList busy =
            m_hooks.engine == nullptr ? QStringList() : m_hooks.engine->globalState()->busyMoving();
        if (!busy.isEmpty() && job.isConnected()) {
            kind = QStringLiteral("yellow");
            glyph = QStringLiteral("→");
            const QString who = server.isEmpty() ? tr("The server") : server;
            const MoveJob::Entry *entry = job.entry(busy.constFirst());
            headline =
                tr("%1 is busy moving %2")
                    .arg(who,
                         entry != nullptr ? entry->name
                                          : (busy.size() == 1 ? tr("a torrent") : tr("torrents")));
            QStringList parts;
            const qint64 live = entry == nullptr ? -1 : job.liveBytes(entry->hash);
            if (live >= 0 && entry != nullptr)
                parts << tr("%1 of %2 there")
                             .arg(core::Format::size(live), core::Format::size(entry->bytes));
            const QString listTime = m_hooks.engine->globalState()->lastSyncText();
            parts << tr("%1 answers again once this torrent has moved.").arg(engineName()) +
                         (listTime.isEmpty()
                              ? QString()
                              : QLatin1Char(' ') + tr("The list is from %1.").arg(listTime)) +
                         QLatin1Char(' ') +
                         tr("omaseed waits; it calls %1 down only if the move looks stuck.")
                             .arg(server.isEmpty() ? tr("the server") : server);
            line = parts.join(QStringLiteral(" · "));
            if (!single)
                actions << action(QStringLiteral("pause"), tr("pause"));
            actions << action(QStringLiteral("details"), tr("details"));
            break;
        }
        const bool resumed = m_restoredAt.isValid() &&
                             m_restoredAt.secsTo(now()) < kRestoredLineSeconds &&
                             job.secondsAway() > 0;
        headline = back ? tr("Moving %1 back").arg(name)
                        : (job.sameDrive() ? tr("Renaming %1 to %2") : tr("Moving %1 to %2"))
                              .arg(name, job.newPath());
        if (resumed)
            headline += tr(", resumed");
        QStringList parts;
        if (!job.isConnected()) {
            parts << tr("waiting for %1").arg(server.isEmpty() ? tr("the server") : server)
                  << moved();
        } else {
            if (resumed)
                parts << tr("omaseed was closed for %1; %2 landed meanwhile")
                             .arg(span(job.secondsAway()))
                             .arg(job.landedWhileAway());
            const QString current = job.current();
            const qint64 live = job.liveBytes(current);
            if (copiesOnly) {
                // C61 FT2: nothing is copied; the rechecks are the move.
                parts << copiesLine();
            } else if (single && !current.isEmpty() && live < 0) {
                // B2: qBittorrent says nothing between "moving" and "moved".
                const MoveJob::Entry *entry = job.entry(current);
                parts.clear();
                parts << core::Format::size(entry->bytes);
                if (entry->movingSince.isValid())
                    parts << tr("moving for %1").arg(span(entry->movingSince.secsTo(now())));
                // K21: Transmission doesn't say how far a move is either; Deluge does, from
                // its next poll on.
                if (!m_features.moveProgress)
                    parts
                        << (m_hooks.probe != nullptr && m_hooks.probe->seesServerDisks()
                                ? tr("%1 doesn't report a single move's progress").arg(engineName())
                                : tr("%1 doesn't report a single move's progress, and "
                                     "omaseed can't see %2's disks")
                                      .arg(engineName(), server));
                progress = -1;
            } else {
                if (!single)
                    parts << moved();
                if (copies > 0)
                    parts << copiesLine();
                if (!job.sameDrive())
                    parts << tr("%1 of %2")
                                 .arg(core::Format::size(job.bytesMoved()),
                                      core::Format::size(job.bytesTotal()));
                parts << QStringLiteral("%1 %").arg(job.percent());
                if (!job.sameDrive()) {
                    const QString left = timeLeft(job.secondsLeft());
                    if (!left.isEmpty())
                        parts << (job.speed() > 0
                                      ? tr("%1 at %2").arg(left, core::Format::speed(job.speed()))
                                      : left);
                }
                if (single && live >= 0 && m_hooks.probe != nullptr) {
                    // B1: measured at the destination.
                    const QString where = m_hooks.probe->answer(job.entry(current)->to).where;
                    if (!where.isEmpty())
                        parts << tr("measured at %1").arg(where);
                } else if (!current.isEmpty() && !single) {
                    const MoveJob::Entry *entry = job.entry(current);
                    parts << tr("now %1 (%2)").arg(entry->name, core::Format::size(entry->bytes));
                }
            }
            // J3: what waits behind it.
            const QList<QJsonObject> queued = job.queuedSpecs();
            if (!queued.isEmpty()) {
                const QJsonObject next = queued.constFirst();
                const QString to = next.value(QStringLiteral("newPath")).toString();
                const QString title = job.queuedTitles().constFirst();
                parts << (to.isEmpty() ? tr("next: %1").arg(title)
                                       : tr("next: %1 to %2").arg(title, to));
            }
        }
        line = parts.join(QStringLiteral(" · "));
        // B1: one torrent is already with qBittorrent and can't be taken back (M11).
        if (!single)
            actions << action(QStringLiteral("pause"), tr("pause"));
        actions << action(QStringLiteral("show"), tr("show"))
                << action(QStringLiteral("details"), tr("details"));
        break;
    }
    case MoveJob::State::Pausing:
        glyph = QStringLiteral("‖");
        headline = tr("Pausing the move of %1").arg(name);
        line = tr("%1 · %2 still with %3, which finishes them · nothing more is sent")
                   .arg(moved())
                   .arg(job.withServer())
                   .arg(engineName());
        actions << action(QStringLiteral("resume"), tr("resume"))
                << action(QStringLiteral("end"), tr("end the move"))
                << action(QStringLiteral("details"), tr("details"));
        break;
    case MoveJob::State::Paused: {
        actions << action(QStringLiteral("resume"), tr("resume"));
        switch (job.pauseReason()) {
        case MoveJob::PauseReason::FirstFailed:
        case MoveJob::PauseReason::Refused: {
            // T2: the first torrent didn't move; nothing else was sent.
            kind = QStringLiteral("red");
            glyph = QStringLiteral("✕");
            const QStringList failed = failedHashes();
            const MoveJob::Entry *first = failed.isEmpty() ? nullptr : job.entry(failed.first());
            const QString target = first == nullptr ? job.newPath() : first->to;
            if (first != nullptr && first->causeKey == QLatin1String("cantCreate")) {
                headline = tr("%1 can't create %2").arg(engineName(), target);
            } else {
                const core::ErrorWords::Text words = core::ErrorWords::forMoveFailure(
                    first == nullptr ? QString() : first->name,
                    target,
                    QString(),
                    first == nullptr ? QStringLiteral("noAccess") : first->causeKey,
                    first == nullptr ? QString() : first->reason,
                    engineName());
                headline = words.headline;
            }
            const bool silent = first != nullptr && first->causeKey == QLatin1String("silent");
            // Board 47 §E on Deluge: no words of its own to quote.
            if (silent)
                line = job.pauseReason() == MoveJob::PauseReason::FirstFailed
                           ? (folder ? tr("The first torrent, %1, didn't move, and %2 doesn't say "
                                          "why. Nothing else was sent; everything is still at %3.")
                                           .arg(first->name, engineName(), job.root())
                                     : tr("The first torrent, %1, didn't move, and %2 doesn't say "
                                          "why. Nothing else was sent; everything is still where "
                                          "it was.")
                                           .arg(first->name, engineName()))
                           : tr("%1 didn't move, and %2 doesn't say why. Nothing more is sent.")
                                 .arg(first->name, engineName());
            else
                line =
                    job.pauseReason() == MoveJob::PauseReason::FirstFailed
                        ? (folder ? tr("The first torrent, %1, didn't move: “%2”. Nothing else was "
                                       "sent; everything is still at %3.")
                                        .arg(first == nullptr ? QString() : first->name,
                                             first == nullptr ? QString() : first->reason,
                                             job.root())
                                  : tr("The first torrent, %1, didn't move: “%2”. Nothing else was "
                                       "sent; everything is still where it was.")
                                        .arg(first == nullptr ? QString() : first->name,
                                             first == nullptr ? QString() : first->reason))
                        : tr("%1 didn't move: “%2”. Nothing more is sent.")
                              .arg(first == nullptr ? QString() : first->name,
                                   first == nullptr ? QString() : first->reason);
            failedText.clear(); // the headline says it
            actions.clear();
            actions << action(QStringLiteral("changeFolder"), tr("change the folder…"))
                    << action(QStringLiteral("end"), tr("end the move"));
            break;
        }
        case MoveJob::PauseReason::NoSpace:
        case MoveJob::PauseReason::NearlyFull: {
            // T3: the destination fills up.
            kind = QStringLiteral("yellow");
            glyph = QStringLiteral("!");
            const QString drive = job.newPath();
            const QString hash = job.nearlyFullTorrent();
            const core::ErrorWords::Text words =
                core::ErrorWords::forNearlyFull(entryName(hash), drive, job.nearlyFullFreeAfter());
            // T3 and board 42 §8: a disk qBittorrent found full says so; "nearly full" is
            // omaseed's own reading before it sends (M5).
            headline = job.pauseReason() == MoveJob::PauseReason::NoSpace
                           ? tr("The move of %1 is paused: %2 is full").arg(name, drive)
                           : tr("The move of %1 is paused: %2").arg(name, words.headline);
            line = (job.pauseReason() == MoveJob::PauseReason::NearlyFull
                        ? words.line
                        : tr("%1 reports “No space left on device”.").arg(engineName())) +
                   QLatin1Char(' ') +
                   tr("%1 moved, %2 waiting.").arg(job.moved()).arg(job.waiting());
            actions << action(QStringLiteral("end"), tr("end the move"));
            break;
        }
        case MoveJob::PauseReason::Stuck: {
            // T4.
            kind = QStringLiteral("yellow");
            glyph = QStringLiteral("!");
            const QString current = job.current();
            const MoveJob::Entry *entry = current.isEmpty() ? nullptr : job.entry(current);
            const qint64 movingFor = entry == nullptr || !entry->movingSince.isValid()
                                         ? 0
                                         : entry->movingSince.secsTo(now());
            const core::ErrorWords::Text words =
                core::ErrorWords::forStuck(entry == nullptr ? QString() : entry->name,
                                           std::chrono::seconds(movingFor),
                                           job.lastLandedAt(),
                                           job.expected(),
                                           engineName());
            headline = words.headline;
            line = words.line + QLatin1Char(' ') + tr("omaseed has stopped sending.");
            actions.clear();
            actions << action(QStringLiteral("keepWaiting"), tr("keep waiting"))
                    << action(QStringLiteral("end"), tr("end the move"));
            break;
        }
        default:
            glyph = QStringLiteral("‖");
            headline = tr("The move of %1 is paused").arg(name);
            line = tr("%1 · %2 waiting · nothing is sent until you resume")
                       .arg(moved())
                       .arg(job.waiting());
            actions << action(QStringLiteral("end"), tr("end the move"));
            break;
        }
        actions << action(QStringLiteral("details"), tr("details"));
        break;
    }
    case MoveJob::State::Ending:
        glyph = QStringLiteral("‖");
        headline = tr("Ending the move of %1").arg(name);
        line = tr("%1 · %2 still with %3, which finishes them · nothing more is sent")
                   .arg(moved())
                   .arg(job.withServer() + job.copiesBusy() + job.copiesGoingBack())
                   .arg(engineName());
        actions << action(QStringLiteral("details"), tr("details"));
        break;
    case MoveJob::State::Carrying: {
        // L1: the same band, after the torrents.
        const core::LooseCarry::Progress &carry = m_carryProgress;
        QStringList parts;
        if (carry.total > 0) {
            parts << tr("%1 of %2").arg(carry.done).arg(carry.total);
            if (carry.bytesTotal > 0) {
                parts << tr("%1 of %2")
                             .arg(core::Format::size(carry.bytesDone),
                                  core::Format::size(carry.bytesTotal));
                progress = double(carry.bytesDone) / double(carry.bytesTotal);
            }
        }
        if (m_carryPaused) {
            glyph = QStringLiteral("‖");
            headline = back ? tr("Carrying the loose files back to %1: paused").arg(carryTarget())
                            : tr("Carrying the loose files to %1: paused").arg(job.newPath());
            parts << tr("nothing is being copied");
            actions << action(QStringLiteral("resume"), tr("resume"));
        } else {
            glyph = QStringLiteral("↻");
            headline = back && carry.total > 0 ? counted(carry.total,
                                                         tr("Carrying %1 loose file back to %2"),
                                                         tr("Carrying %1 loose files back to %2"))
                                                     .arg(carryTarget())
                       : back ? tr("Carrying the loose files back to %1").arg(carryTarget())
                       : carry.total > 0 ? counted(carry.total,
                                                   tr("Carrying %1 loose file to %2"),
                                                   tr("Carrying %1 loose files to %2"))
                                               .arg(job.newPath())
                                         : tr("Carrying the loose files to %1").arg(job.newPath());
            const qint64 seconds = m_carryStartedAt.isValid() ? m_carryStartedAt.secsTo(now()) : 0;
            const qint64 copied = m_carryStartBytes < 0 ? 0 : carry.bytesDone - m_carryStartBytes;
            if (seconds >= 5 && copied > 0 && carry.bytesTotal > carry.bytesDone) {
                const QString left =
                    timeLeft((carry.bytesTotal - carry.bytesDone) * seconds / copied);
                if (!left.isEmpty())
                    parts << left;
            }
            if (!carry.current.isEmpty())
                parts << (carry.checking ? tr("now %1/%2 (checking the copy)")
                                         : tr("now %1/%2 (copying, then checking)"))
                             .arg(name, carry.current);
            if (parts.isEmpty())
                parts << tr("%1 · then the files no torrent owns").arg(moved());
            actions << action(QStringLiteral("pause"), tr("pause"));
        }
        line = parts.join(QStringLiteral(" · "));
        actions << action(QStringLiteral("details"), tr("details"));
        break;
    }
    case MoveJob::State::Done: {
        // E1.
        const MoveJob::Summary summary = job.summary();
        kind = QStringLiteral("green");
        glyph = QStringLiteral("✓");
        headline =
            back ? tr("%1 moved back").arg(name) : tr("%1 moved to %2").arg(name, job.newPath());
        // Nothing moved, something failed: not a green "moved to", but board 45's failure
        // headline (#242). A one-torrent move that fails once its band shows (L6) ends here;
        // so does Deluge's silent failure, after L6's 3 s (assumed, C25).
        // #330's B2: the headline says only what landed, moved or on a copy already there
        // (C61 FT8): a selection's title counts the left-out and the short ones too, and a
        // move back's is its record's, every torrent that move moved.
        const int landed = summary.moved + summary.copiesChecked;
        if (!folder && landed > 0 && (back || landed < int(job.entries().size()))) {
            QString one;
            for (const MoveJob::Entry &entry : job.entries()) {
                if (entry.step == MoveJob::Step::Moved || entry.step == MoveJob::Step::Checked)
                    one = entry.name;
            }
            const QString what =
                landed == 1 ? one : counted(landed, tr("%1 torrent"), tr("%1 torrents"));
            headline = back ? tr("%1 moved back").arg(what)
                            : tr("%1 moved to %2").arg(what, job.newPath());
        }
        if (landed == 0 && (summary.failed > 0 || summary.copiesShort > 0)) {
            kind = QStringLiteral("red");
            glyph = QStringLiteral("✕");
            headline = tr("%1 didn't move").arg(name);
        }
        QStringList parts;
        const qint64 took = summary.startedAt.isValid() && summary.endedAt.isValid()
                                ? summary.startedAt.secsTo(summary.endedAt)
                                : -1;
        const bool carried = job.carryLoose() && m_carryDone &&
                             (m_carryResult.carried > 0 || m_carryResult.stayed > 0);
        if (carried) {
            // L2: the end, with loose files; a move back's are carried back (C32 D19).
            headline = back ? tr("%1 moved back, loose files too").arg(name)
                            : tr("%1 moved, loose files too").arg(name);
            parts << (back ? tr("%1 torrents and %2 back at %3") : tr("%1 torrents and %2 at %3"))
                         .arg(summary.moved)
                         .arg(counted(m_carryResult.carried, tr("%1 file"), tr("%1 files")),
                              carryTarget());
            if (m_carryResult.stayed > 0) {
                int recent = 0;
                int unreadable = 0;
                int different = 0;
                int noRoom = 0;
                int other = 0;
                QStringList changed; // a move back's: changed at the new place since the move
                for (const core::CarryFile &file : m_carryResult.files) {
                    switch (file.outcome) {
                    case core::CarryFile::Outcome::Recent:
                    case core::CarryFile::Outcome::Changed:
                        if (back)
                            changed << file.relative;
                        else
                            ++recent;
                        break;
                    case core::CarryFile::Outcome::Unknown:
                        ++unreadable;
                        break;
                    case core::CarryFile::Outcome::Different:
                        ++different;
                        break;
                    case core::CarryFile::Outcome::NoRoom:
                        ++noRoom;
                        break;
                    case core::CarryFile::Outcome::ToDo:
                    case core::CarryFile::Outcome::Carried:
                    case core::CarryFile::Outcome::AlreadyThere:
                        break;
                    default:
                        ++other;
                    }
                }
                QStringList stayed;
                // C32 D19: a file changed since the move stays, and is named.
                if (changed.size() > 0 && changed.size() <= 3)
                    stayed << tr("%1 (changed after the move)")
                                  .arg(changed.join(QStringLiteral(", ")));
                else if (changed.size() > 3)
                    stayed << tr("%1 changed after the move").arg(changed.size());
                if (recent > 0)
                    stayed << counted(recent, tr("%1 recent file"), tr("%1 recent files"));
                if (unreadable > 0)
                    stayed << tr("%1 unreadable").arg(unreadable);
                if (different > 0)
                    stayed << tr("%1 with a different file at the destination").arg(different);
                if (noRoom > 0)
                    stayed << tr("%1 for want of room").arg(noRoom);
                if (other > 0)
                    stayed << tr("%1 other").arg(other);
                parts
                    << tr("stayed at %1: %2").arg(carrySource(), stayed.join(QStringLiteral(", ")));
            }
            if (m_carryResult.foldersRemoved > 0)
                parts << counted(m_carryResult.foldersRemoved,
                                 tr("%1 empty folder removed there"),
                                 tr("%1 empty folders removed there"));
            if (took >= 0)
                parts << tr("in %1").arg(span(took));
        } else if (copies == 0) {
            parts
                << (took >= 0
                        ? tr("%1 of %2 in %3").arg(summary.moved).arg(summary.total).arg(span(took))
                        : tr("%1 of %2").arg(summary.moved).arg(summary.total));
        } else if (!copiesOnly) {
            parts << tr("%1 moved").arg(summary.moved);
        }
        // DECISIONS C61 FT8 (board 72 §7): the copies used, what their source copies freed,
        // and what stayed (FT3's changed sizes, FT4's tick, FT6's sharers).
        if (copies > 0) {
            parts << copySummary(summary);
            if (copiesOnly && took >= 0)
                parts << tr("in %1").arg(span(took));
        }
        // C25 K24 (#238): an engine that stops a torrent whose move failed (Transmission) says
        // so, in the strip's words, since its retry finds them stopped, not seeding. Deluge
        // pauses them, and only a recheck clears their error; the ones it didn't move without
        // a word (board 47 §E) still run where they were.
        int silent = 0;
        for (const QString &hash : summary.failedHashes) {
            const MoveJob::Entry *entry = job.entry(hash);
            if (entry != nullptr && entry->causeKey == QLatin1String("silent"))
                ++silent;
        }
        const int halted = summary.failed - silent;
        const bool stopped = m_features.moveStopsOnFailure && halted > 0;
        const bool paused = stopped && m_features.pausesOnError;
        if (paused)
            parts << counted(halted,
                             tr("%1 failed · %2 paused the torrent; a recheck clears it"),
                             tr("%1 failed · %2 paused the torrents; a recheck clears them"))
                         .arg(engineName());
        else if (stopped)
            parts << counted(halted,
                             tr("%1 failed · %2 stopped the torrent"),
                             tr("%1 failed · %2 stopped the torrents"))
                         .arg(engineName());
        else if (halted > 0)
            parts << tr("%1 failed").arg(halted);
        if (silent > 0)
            parts << counted(silent,
                             tr("%1 failed · %2 didn't move it and doesn't say why"),
                             tr("%1 failed · %2 didn't move them and doesn't say why"))
                         .arg(engineName());
        if (summary.alreadyThere > 0)
            parts << counted(
                summary.alreadyThere, tr("%1 was already there"), tr("%1 were already there"));
        if (summary.leftOut > 0)
            parts << leftOutText(job, summary.leftOut);
        if (summary.removed > 0)
            parts << tr("%1 removed during the move").arg(summary.removed);
        if (summary.elsewhere > 0)
            parts << tr("%1 moved elsewhere by %2").arg(summary.elsewhere).arg(engineName());
        const int added = int(job.addedDuring().size());
        if (added > 0)
            parts << counted(added,
                             tr("%1 added during the move is still at %2"),
                             tr("%1 added during the move are still at %2"))
                         .arg(job.root());
        // C56 RF6 (#343): what a selection's move or a move back left empty at the source.
        if (m_carryResult.foldersRemoved > 0)
            parts << counted(m_carryResult.foldersRemoved,
                             tr("%1 empty folder removed"),
                             tr("%1 empty folders removed"));
        line = parts.join(QStringLiteral(" · "));
        failedText.clear();
        // C61 FT5: a copy that checked short is the summary's red line, as a failure is.
        failedText = copyShortText();
        if (paused) {
            // Board 47 §F on Deluge: recheck first (K24), the move's retry next to it.
            actions << action(QStringLiteral("recheck"), tr("recheck the %1…").arg(summary.failed))
                    << action(QStringLiteral("retry"), tr("retry the %1").arg(summary.failed));
        } else if (stopped) {
            // The strip's "start it here" leads (K24), the move's retry next to it.
            actions << action(QStringLiteral("startHere"),
                              counted(summary.failed, tr("start it here"), tr("start the %1 here")))
                    << action(QStringLiteral("retry"), tr("retry the %1").arg(summary.failed))
                    << action(QStringLiteral("recheck"), tr("recheck the %1…").arg(summary.failed));
        } else if (summary.failed > 0 && silent == summary.failed) {
            // Board 47 §E on Deluge: nothing happened to them; nothing to recheck.
            actions << action(QStringLiteral("retry"), tr("retry the %1").arg(summary.failed));
        } else if (summary.failed > 0) {
            actions << action(QStringLiteral("recheck"), tr("recheck the %1…").arg(summary.failed))
                    << action(QStringLiteral("retry"), tr("retry the %1").arg(summary.failed));
        }
        if (carried && m_carryResult.stayed > 0)
            actions << action(QStringLiteral("stayed"), tr("show what stayed"));
        // L11: every job's summary. C61 FT8: a copy used is a move, and goes back as one.
        if (summary.moved + summary.copiesChecked > 0)
            actions << action(QStringLiteral("moveBack"), tr("move back…"));
        actions << action(QStringLiteral("show"), tr("show"))
                << action(QStringLiteral("details"), tr("details"))
                << action(QStringLiteral("close"), tr("close"));
        break;
    }
    case MoveJob::State::Ended: {
        // J3.
        const MoveJob::Summary summary = job.summary();
        glyph = QStringLiteral("■");
        headline = tr("The move of %1 ended early").arg(name);
        line =
            (folder ? tr("%1 moved to %2 · %3 not moved, still at %4 · every torrent is whole on "
                         "one side or the other")
                          .arg(summary.moved)
                          .arg(job.newPath())
                          .arg(summary.notMoved)
                          .arg(job.root())
                    : tr("%1 moved · %2 not moved, still where they were · every torrent is "
                         "whole on one side or the other")
                          .arg(summary.moved)
                          .arg(summary.notMoved));
        failedText.clear();
        actions << action(QStringLiteral("moveRest"), tr("move the rest…"));
        // L11: every job's summary.
        if (summary.moved > 0)
            actions << action(QStringLiteral("moveBack"), tr("move back…"));
        actions << action(QStringLiteral("show"), tr("show"))
                << action(QStringLiteral("close"), tr("close"));
        break;
    }
    }
    band.insert(QStringLiteral("kind"), kind);
    band.insert(QStringLiteral("glyph"), glyph);
    band.insert(QStringLiteral("headline"), headline);
    band.insert(QStringLiteral("line"), line);
    band.insert(QStringLiteral("failedText"), failedText);
    band.insert(QStringLiteral("progress"), progress);
    band.insert(QStringLiteral("actions"), actions);
    band.insert(QStringLiteral("withServer"), job.withServer());
    return band;
}

namespace {

/// #174: what became of a moved torrent later (MoveJob::Entry::later, M15), in the word the
/// table's status cell uses (Torrent::stateText) and what fixes it (docs/28's actions for
/// each), never qBittorrent's own state name.
QString laterText(const QString &later)
{
    if (later == QLatin1String("missingFiles"))
        return MoveController::tr("later: missing files · set location… or recheck it");
    if (later == QLatin1String("error"))
        return MoveController::tr("later: error · its details say why");
    return MoveController::tr("later: %1").arg(later);
}

} // namespace

QString MoveController::detailsText() const
{
    if (holding())
        return m_held->details;
    if (m_job == nullptr || m_job->state() == MoveJob::State::Idle)
        return {};
    const MoveJob &job = *m_job;
    QStringList lines;
    // #174: the band above already says its headline and line; the record starts after them.
    if (job.startedAt().isValid())
        lines << tr("started %1").arg(core::Format::relativeTime(job.startedAt()));
    if (job.kind() == QLatin1String("folder")) {
        lines << tr("from %1 to %2").arg(job.root(), job.newPath());
    } else {
        // A selection's torrents can come from, and go to, several folders (L5, L11).
        QStringList froms;
        QStringList tos;
        for (const MoveJob::Entry &entry : job.entries()) {
            if (!entry.from.isEmpty() && !froms.contains(entry.from))
                froms << entry.from;
            if (!entry.to.isEmpty() && !tos.contains(entry.to))
                tos << entry.to;
        }
        const QString from =
            froms.size() == 1 ? froms.constFirst() : tr("%1 places").arg(froms.size());
        const QString to = tos.size() == 1 ? tos.constFirst()
                           : job.newPath().isEmpty()
                               ? tr("%1 places").arg(tos.size())
                               : tr("%1 places below %2").arg(tos.size()).arg(job.newPath());
        lines << tr("from %1 to %2").arg(from, to);
    }
    lines << QString();
    for (const MoveJob::Entry &entry : job.entries()) {
        const QString step = stepFor(entry.hash).value(QStringLiteral("text")).toString();
        lines << QStringLiteral("%1 · %2 · %3 → %4").arg(step, entry.name, entry.from, entry.to);
        if (!entry.reason.isEmpty())
            lines << QStringLiteral("    ") + entry.reason;
        if (!entry.why.isEmpty())
            lines << QStringLiteral("    ") + entry.why;
        if (!entry.line.isEmpty())
            lines << QStringLiteral("    ") + entry.line;
        if (!entry.later.isEmpty())
            lines << QStringLiteral("    ") + laterText(entry.later);
    }
    return lines.join(QLatin1Char('\n'));
}

QVariantMap MoveController::quietOutcome(const MoveJob::Summary &summary,
                                         const QString &cause,
                                         const QString &details) const
{
    // C18 D1, D3: the torrents it sent, the ones that didn't land, and the first of those
    // by name for the line. Left-out ones were never sent: the plan said so before.
    QStringList hashes;
    QString name;
    QString failedName;
    for (const MoveJob::Entry &entry : m_job->entries()) {
        const bool failed = summary.failedHashes.contains(entry.hash);
        if (entry.step != MoveJob::Step::Moved && !failed)
            continue;
        hashes << entry.hash;
        name = entry.name;
    }
    if (!summary.failedHashes.isEmpty()) {
        if (const MoveJob::Entry *first = m_job->entry(summary.failedHashes.constFirst()))
            failedName = first->name;
    }
    // C25 K24 (board 47's strip): an engine that stops a torrent whose move failed
    // (Transmission) says so, and the strip offers to start it where its files still are;
    // Deluge pauses it and a recheck clears it, so the strip offers that. One Deluge didn't
    // move without a word (board 47 §E) still runs where it was: nothing to add.
    const MoveJob::Entry *first =
        summary.failedHashes.isEmpty() ? nullptr : m_job->entry(summary.failedHashes.constFirst());
    const bool silent = first != nullptr && first->causeKey == QLatin1String("silent");
    const bool stops = m_features.moveStopsOnFailure && !summary.failedHashes.isEmpty() && !silent;
    const bool one = summary.failedHashes.size() == 1;
    const QString tail = !stops                     ? QString()
                         : m_features.pausesOnError ? (one ? tr("it paused the torrent; a recheck "
                                                                "clears it")
                                                           : tr("it paused the torrents; a "
                                                                "recheck clears them"))
                         : one                      ? tr("it stopped the torrent")
                                                    : tr("it stopped the torrents");
    const QString why =
        !tail.isEmpty() && !cause.isEmpty() ? cause + QStringLiteral(" · ") + tail : cause;
    return {{QStringLiteral("action"),
             m_job->kind() == QLatin1String("back") ? QStringLiteral("moveBack")
                                                    : QStringLiteral("move")},
            {QStringLiteral("hashes"), hashes},
            {QStringLiteral("failedHashes"), summary.failedHashes},
            {QStringLiteral("name"), hashes.size() == 1 ? name : QString()},
            {QStringLiteral("failedName"), failedName},
            {QStringLiteral("target"), m_job->newPath()},
            {QStringLiteral("cause"), why},
            {QStringLiteral("details"), details},
            {QStringLiteral("startHere"), stops && !m_features.pausesOnError},
            {QStringLiteral("recheckFirst"), stops && m_features.pausesOnError},
            // C45 V18: "· by an agent" on the strip.
            {QStringLiteral("byAgent"),
             m_job->spec().value(QStringLiteral("by")).toString() == QLatin1String("agent")}};
}

void MoveController::onFinished()
{
    bump();
    if (m_job == nullptr)
        return;
    // C43 Y6: its torrents' save paths stay this move's for a minute (ownsMoveOf()).
    const QDateTime ended = now();
    m_ownMoveEndedAt.removeIf([&ended](const std::pair<const QString &, QDateTime &> &entry) {
        return entry.second.secsTo(ended) > kOwnMoveSeconds;
    });
    for (const MoveJob::Entry &entry : m_job->entries())
        m_ownMoveEndedAt.insert(m_serverId + QLatin1Char('\n') + entry.hash, ended);
    removeEmptied();
    recordFinished();
    const MoveJob::Summary summary = m_job->summary();
    if (!m_job->wasShown()) {
        // C16 L7: a quiet move is told in the footer's note, and leaves no summary.
        if (summary.failed == 0) {
            const QString where = m_job->kind() == QLatin1String("back")
                                      ? tr("moved back")
                                      : tr("moved to %1").arg(m_job->newPath());
            // The one that moved by its name: the title counts the selection, left-out
            // ones too.
            // C61 FT8: a copy used landed as a move does.
            QString one = summary.title;
            for (const MoveJob::Entry &entry : m_job->entries()) {
                if (entry.step == MoveJob::Step::Moved || entry.step == MoveJob::Step::Checked)
                    one = entry.name;
            }
            const int landed = summary.moved + summary.copiesChecked;
            QString said =
                landed == 1 ? tr("%1 %2").arg(one, where) : tr("%1 %2").arg(landed).arg(where);
            // C56 RF6 (#343): and the folders it left empty at the source.
            if (m_carryResult.foldersRemoved > 0)
                said += QStringLiteral(" · ") + counted(m_carryResult.foldersRemoved,
                                                        tr("%1 empty folder removed"),
                                                        tr("%1 empty folders removed"));
            Q_EMIT note(said, m_job->hashes(), false);
            Q_EMIT outcome(quietOutcome(summary, QString(), QString()));
        } else {
            const MoveJob::Entry *first = m_job->entry(summary.failedHashes.constFirst());
            QString why = first == nullptr ? QString() : first->reason;
            // M19: what qBittorrent refused is the folder, never the sign-in.
            if (first != nullptr && first->causeKey == QLatin1String("cantCreate"))
                why = tr("%1 can't create %2").arg(engineName(), first->to);
            else if (first != nullptr && (first->causeKey == QLatin1String("noAccess") ||
                                          first->causeKey == QLatin1String("readOnly")))
                why = tr("%1 can't write to %2").arg(engineName(), first->to);
            Q_EMIT note(summary.total == 1 && first != nullptr
                            ? tr("%1 didn't move: %2").arg(first->name, why)
                            : tr("%1 of %2 didn't move: %3")
                                  .arg(summary.failed)
                                  .arg(summary.total)
                                  .arg(why),
                        summary.failedHashes,
                        true);
            Q_EMIT outcome(quietOutcome(summary, why, first == nullptr ? QString() : first->line));
        }
        closeQuietSummary();
        return;
    }
    if (!m_job->queuedTitles().isEmpty()) {
        // L12 (Q4): what waits behind it goes now, under its summary. Not from inside the
        // job's own signal.
        QPointer<MoveController> self(this);
        QTimer::singleShot(0, this, [self]() {
            if (!self.isNull())
                self->holdSummary();
        });
    }
    if (!m_hooks.notify || !noticeWanted())
        return;
    // E2: one notice, after the loose files.
    const QString name = summary.title;
    QStringList parts;
    parts << tr("%1 moved").arg(summary.moved + summary.copiesChecked); // C61 FT8: copies too
    if (summary.copiesShort > 0)
        parts << counted(summary.copiesShort,
                         tr("%1 copy there checked short"),
                         tr("%1 copies there checked short"));
    if (summary.failed > 0)
        parts << tr("%1 failed").arg(summary.failed);
    if (summary.endedEarly)
        parts << tr("%1 not moved").arg(summary.notMoved);
    if (m_carryDone && m_carryResult.carried > 0)
        parts << (summary.kind == QLatin1String("back") ? counted(m_carryResult.carried,
                                                                  tr("%1 loose file carried back"),
                                                                  tr("%1 loose files carried back"))
                                                        : counted(m_carryResult.carried,
                                                                  tr("%1 loose file carried"),
                                                                  tr("%1 loose files carried")));
    if (m_carryDone && m_carryResult.stayed > 0)
        parts << counted(m_carryResult.stayed, tr("%1 file stayed"), tr("%1 files stayed"));
    if (m_carryResult.foldersRemoved > 0)
        parts << counted(m_carryResult.foldersRemoved,
                         tr("%1 empty folder removed"),
                         tr("%1 empty folders removed"));
    m_hooks.notify(summary.endedEarly ? tr("The move of %1 ended early").arg(name)
                   : summary.kind == QLatin1String("back") ? tr("%1 moved back").arg(name)
                                                           : tr("%1 moved").arg(name),
                   parts.join(QStringLiteral(", ")));
}

void MoveController::onPausedItself(MoveJob::PauseReason reason)
{
    Q_UNUSED(reason)
    bump();
    // E2: a job that paused itself gives one notice too, since nothing moves until someone
    // looks (for a selection, L8's rule).
    if (!m_hooks.notify || !noticeWanted())
        return;
    const QVariantMap words = band();
    m_hooks.notify(words.value(QStringLiteral("headline")).toString(),
                   words.value(QStringLiteral("line")).toString());
}

bool MoveController::disksSaid() const
{
    constexpr int kSettled = 2; // answers with the same 0: the third one counts
    return m_hooks.probe->isCalibrated() &&
           (!m_hooks.probe->isZeroDisputed() || m_blindAnswers > kSettled);
}

bool MoveController::disksUnknown() const
{
    return m_hooks.probe != nullptr && !disksSaid() && !disksNeverKnown();
}

bool MoveController::disksNeverKnown() const
{
    constexpr int kAnswers = 30; // a minute or so of polls
    return m_hooks.probe != nullptr && !disksSaid() && m_blindAnswers > kAnswers;
}

bool MoveController::noFigureSaid() const
{
    const core::GlobalState *state =
        m_hooks.engine != nullptr ? m_hooks.engine->globalState() : nullptr;
    return state != nullptr && state->freeSpaceSaid() && state->freeSpaceOnDisk() < 0;
}

bool MoveController::defaultFolderMissing() const
{
    return m_features.moveReplacesFile && m_hooks.probe != nullptr && !disksSaid() &&
           noFigureSaid();
}

bool MoveController::awaitDisks()
{
    if (!disksUnknown() || noFigureSaid())
        return false;
    m_disksWait = true;
    return true;
}

void MoveController::disksAnswered()
{
    if (!m_disksWait)
        return;
    if (awaitDisks()) {
        if (m_hooks.readSavePath)
            m_hooks.readSavePath();
        return;
    }
    m_disksWait = false;
    // As a queued one (replan()): never known, it isn't sent where a file would be replaced.
    if (disksNeverKnown() && m_features.moveReplacesFile && !defaultFolderMissing()) {
        const QString why = namesUnchecked();
        for (const QJsonObject &spec : std::exchange(m_pending, {}))
            sayDropped(spec.value(QStringLiteral("title")).toString(), why);
    }
    ++m_planRevision;
    Q_EMIT planChanged();
}

QString MoveController::namesUnchecked() const
{
    return tr("names at the destination can't be checked on %1").arg(engineName());
}

void MoveController::onCarryWanted()
{
    // M17: the torrents are done; carry the files no torrent owns, off the main thread.
    if (m_job == nullptr || m_job->state() != MoveJob::State::Carrying)
        return;
    if (m_carryRunning != nullptr && m_carryRunning->load())
        return;
    // #377: after a restart no torrent is known before the server's first answer, and what
    // owns a file is read again now: one renamed since the sheet's dry run is still its own.
    m_carryPaused = false;
    if (!m_synced) {
        m_carryWait = CarryWait::Sync;
        return;
    }
    m_carryWait = CarryWait::None;
    if (!m_carrySince.isValid())
        m_carrySince = now();
    const QString root = m_job->root();
    QString from;
    QString to;
    QList<core::CarryFile> files;
    LooseAsk ask;
    const bool kept = loadCarry(root, &from, &to, &files);
    bool recorded = kept;
    if (!kept && disksUnknown()) {
        m_carryWait = CarryWait::Sync;
        return;
    }
    if (!kept && disksNeverKnown()) {
        // Not over: the files are still in two places. Its band has a resume.
        forgetCarryLists();
        m_carryPaused = true;
        bump();
        return;
    }
    if (!recorded && m_job->kind() == QLatin1String("back")) {
        // C32 D19: a move back carries the list its spec holds, the other way; it never walks
        // a folder, so nothing the move didn't carry goes.
        const QJsonObject spec = m_job->spec();
        if (m_hooks.probe != nullptr && m_hooks.probe->seesServerDisks()) {
            from = m_hooks.probe->localPathFor(spec.value(QStringLiteral("carryFrom")).toString());
            to = m_hooks.probe->localPathFor(spec.value(QStringLiteral("carryTo")).toString());
        }
        files = core::LooseCarry::fromJson(spec.value(QStringLiteral("carryFiles")).toArray());
        recorded = true;
    } else if (!recorded && m_hooks.probe != nullptr && m_hooks.probe->seesServerDisks()) {
        // No dry run kept (the job was queued behind another, or omaseed stopped before it
        // was written): walk the folder now. The torrents have left it, so only those still
        // there (failed, left out) own anything in it.
        from = m_hooks.probe->localPathFor(root);
        to = m_hooks.probe->localPathFor(m_job->newPath());
    }
    if (from.isEmpty() || to.isEmpty()) {
        forgetCarryLists();
        m_job->finishCarry(0, 0);
        return;
    }
    ask = looseAsk(from, m_carrySince);

    m_carryProgress = {};
    m_carryStartedAt = now();
    m_carryStartBytes = -1;
    m_carryStop = std::make_shared<std::atomic_bool>(false);
    m_carryRunning = std::make_shared<std::atomic_bool>(true);
    bump();

    QPointer<MoveController> self(this);
    const QString serverId = m_serverId;
    const QString record = carryFilePath();
    const QDateTime at = now();
    QThreadPool::globalInstance()->start([self,
                                          stop = m_carryStop,
                                          running = m_carryRunning,
                                          serverId,
                                          root,
                                          from,
                                          to,
                                          files,
                                          kept,
                                          recorded,
                                          ask,
                                          blind = m_carryBlind,
                                          record,
                                          at]() mutable {
        const auto post = [self](auto &&work) {
            if (QCoreApplication *app = QCoreApplication::instance())
                QMetaObject::invokeMethod(
                    app, std::forward<decltype(work)>(work), Qt::QueuedConnection);
        };
        const LooseAnswer answer = walkLoose(ask, at);
        if (!answer.unlisted.isEmpty() && !blind) {
            const bool stopped = stop->load();
            running->store(false);
            post([self, serverId, unlisted = answer.unlisted, stopped]() {
                if (!self.isNull())
                    self->onCarryLists(serverId, unlisted, stopped);
            });
            return;
        }
        const core::LooseFiles::Result &walk = answer.result;
        if (recorded) {
            // #377: the dry run's files, but for one that is a torrent's now.
            QSet<QString> free;
            for (const core::LooseFile &file : walk.files)
                free.insert(file.relative);
            for (core::CarryFile &item : files) {
                using Outcome = core::CarryFile::Outcome;
                if (item.carried() || item.outcome == Outcome::Recent ||
                    item.outcome == Outcome::Unknown || item.outcome == Outcome::Gone ||
                    (walk.complete && (free.contains(item.relative) ||
                                       !QFileInfo::exists(from + u'/' + item.relative))))
                    continue;
                item.outcome = Outcome::Unknown;
                item.why = walk.complete ? tr("a torrent uses it")
                                         : tr("a torrent's files there aren't known");
            }
        } else {
            for (const core::LooseFile &file : walk.files) {
                // Fail closed: an incomplete walk carries nothing.
                if (file.verdict == core::LooseFile::Verdict::NeverCounts)
                    continue;
                core::CarryFile item;
                item.relative = file.relative;
                item.size = file.size;
                item.modified = file.modified;
                if (file.verdict != core::LooseFile::Verdict::Loose || !walk.complete) {
                    item.outcome = file.verdict == core::LooseFile::Verdict::Recent
                                       ? core::CarryFile::Outcome::Recent
                                       : core::CarryFile::Outcome::Unknown;
                    item.why =
                        file.why.isEmpty() ? tr("a torrent's files there aren't known") : file.why;
                }
                files << item;
            }
        }
        const auto write = [&](const QList<core::CarryFile> &list) {
            QSaveFile out(record);
            QDir().mkpath(QFileInfo(record).path());
            if (!out.open(QIODevice::WriteOnly))
                return;
            out.write(QJsonDocument(
                          QJsonObject{{QStringLiteral("root"), root},
                                      {QStringLiteral("from"), from},
                                      {QStringLiteral("to"), to},
                                      {QStringLiteral("files"), core::LooseCarry::toJson(list)}})
                          .toJson(QJsonDocument::Compact));
            out.commit();
        };
        // #388: before the first file goes: killed halfway, the next start goes on from this list,
        // and names a temporary copy left alone (DECISIONS C68 FP8).
        if (!kept)
            write(files);
        QElapsedTimer since;
        since.start();
        const core::LooseCarry::Result result = core::LooseCarry::run(
            from,
            to,
            files,
            QDateTime::currentDateTime(),
            std::chrono::minutes(15),
            [stop]() { return stop->load(); },
            [&](const core::LooseCarry::Progress &progress) {
                if (since.elapsed() < 200 && !progress.current.isEmpty())
                    return;
                since.restart();
                post([self, progress]() {
                    if (self.isNull())
                        return;
                    self->m_carryProgress = progress;
                    if (self->m_carryStartBytes < 0)
                        self->m_carryStartBytes = progress.bytesDone;
                    self->bump();
                });
            });
        // The record is written here too, so a quit right after still finds it.
        write(result.files);
        running->store(false);
        post([self, serverId, root, from, to, result]() {
            if (!self.isNull())
                self->onCarryRan(serverId, root, from, to, result);
        });
    });
}

void MoveController::onCarryLists(const QString &serverId,
                                  const QStringList &unlisted,
                                  bool stopped)
{
    if (m_job == nullptr || serverId != m_serverId || m_job->state() != MoveJob::State::Carrying)
        return;
    if (stopped) {
        m_carryPaused = true;
        bump();
        return;
    }
    QStringList need;
    for (const QString &hash : unlisted)
        if (!m_files.contains(hash) || m_filesAt.value(hash) < m_carrySince)
            need << hash;
    if (canAsk() && !need.isEmpty()) {
        m_carryWait = CarryWait::Lists;
        fetchFiles(need, m_carrySince);
        return;
    }
    // The server didn't give one: asked again on its next answers, then nothing is taken.
    constexpr int kTries = 3;
    if (canAsk() && ++m_carryTries < kTries) {
        m_carrySince = now();
        m_carryWait = CarryWait::Sync;
        return;
    }
    m_carryBlind = true;
    onCarryWanted();
}

void MoveController::forgetCarryLists()
{
    m_carryWait = CarryWait::None;
    m_carrySince = QDateTime();
    m_carryTries = 0;
    m_carryBlind = false;
}

void MoveController::onCarryRan(const QString &serverId,
                                const QString &root,
                                const QString &from,
                                const QString &to,
                                const core::LooseCarry::Result &result)
{
    Q_UNUSED(from)
    Q_UNUSED(to)
    if (m_job == nullptr || serverId != m_serverId || m_job->root() != root ||
        m_job->state() != MoveJob::State::Carrying)
        return;
    if (result.stopped) {
        m_carryPaused = true;
        bump();
        return;
    }
    forgetCarryLists();
    m_carryResult = result;
    m_carryDone = true;
    m_job->finishCarry(result.carried, result.stayed);
}

void MoveController::removeEmptied()
{
    // M17 (#203): the folders the torrents' own move left empty at the source go, as the
    // carry's do. qBittorrent removes each torrent's own subfolders as it moves it, never the
    // save path it leaves (games/handheld, games). For a folder's move, whose folder goes with
    // it once empty, and for a move back of one, from below the move's destination (that
    // folder too). C56 RF6 (#343): a selection's move (the window's, an agent's `do move`, a
    // plan's line) and any other move back, from each torrent's root folder and save path up
    // to the drive's mount point or the home folder, never those. On a disk this machine
    // sees, empty folders only (rmdir), never a destination, a folder a torrent is saved in,
    // qBittorrent's default save path, or a folder holding one.
    if (m_job == nullptr || m_hooks.probe == nullptr || !m_hooks.probe->seesServerDisks())
        return;
    const QString kind = m_job->kind();
    const QHash<QString, QString> from = m_job->movedFrom();
    if (from.isEmpty())
        return;
    QString root;
    bool withRoot = false;
    bool toBounds = false;
    if (kind == QLatin1String("folder")) {
        root = m_job->root();
        withRoot = true;
    } else if (kind == QLatin1String("back") &&
               m_job->spec().value(QStringLiteral("backOfKind")).toString() ==
                   QLatin1String("folder")) {
        root = m_job->spec().value(QStringLiteral("backFrom")).toString();
        withRoot = true;
        if (root.isEmpty()) {
            // Each kept its place below a new root: their deepest common folder bounds it,
            // and stays.
            root = MovePlan::commonFolder(from.values());
            withRoot = false;
        }
    } else {
        toBounds = true;
    }
    QString localRoot;
    if (!toBounds) {
        localRoot = m_hooks.probe->localPathFor(root);
        if (localRoot.isEmpty())
            return;
    }
    QStringList emptied;
    for (auto it = from.constBegin(); it != from.constEnd(); ++it) {
        const QString local = m_hooks.probe->localPathFor(it.value());
        if (local.isEmpty())
            continue;
        // RF6: the torrent's own root folder at the source, which an engine may leave.
        if (m_hooks.engine != nullptr) {
            const core::Torrent &torrent = m_hooks.engine->torrents()->torrent(it.key());
            const QString save = QDir::cleanPath(torrent.savePath);
            const QString content = QDir::cleanPath(torrent.contentPath);
            if (!torrent.savePath.isEmpty() && !torrent.contentPath.isEmpty() && content != save &&
                core::SharedData::isUnder(content, save)) {
                const QString top = content.mid(save.size())
                                        .section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty);
                if (!top.isEmpty())
                    emptied << local + QLatin1Char('/') + top;
            }
        }
        emptied << local;
    }
    QStringList keep;
    const auto keepPath = [this, &keep](const QString &serverPath) {
        if (serverPath.isEmpty())
            return;
        const QString local = m_hooks.probe->localPathFor(serverPath);
        if (!local.isEmpty())
            keep << local;
    };
    keepPath(m_job->newPath());
    for (const QString &path : m_job->movedTo())
        keepPath(path);
    keepPath(m_hooks.probe->defaultSavePath());
    for (const core::Torrent &torrent : library())
        keepPath(torrent.savePath);
    if (!toBounds) {
        m_carryResult.foldersRemoved +=
            core::EmptyFolders::remove(localRoot, emptied, withRoot, keep);
        return;
    }
    QStringList bounds;
    if (m_hooks.sweepBounds) {
        bounds = m_hooks.sweepBounds();
    } else {
        bounds = core::LocateCheck::readMounts().mounted;
        bounds << QDir::homePath();
    }
    m_carryResult.foldersRemoved += core::EmptyFolders::removeBelowBounds(emptied, bounds, keep);
}

// ---- a copy already there (board 72, DECISIONS C61) -----------------------------------------

bool MoveController::takeCopies(QJsonObject &spec)
{
    const NextCopies next = std::exchange(m_nextCopies, NextCopies::No);
    if (next == NextCopies::No)
        return false;
    spec.insert(QStringLiteral("useCopies"), true);
    // FT4: the sheet's tick off, `--keep-source`.
    if (next == NextCopies::UseKeep)
        spec.insert(QStringLiteral("keepSource"), true);
    return true;
}

namespace {

/// C61 FT6: the files a copy's torrent lists at its source, as server paths.
QSet<QString> sourcePaths(const MoveJob::Entry &entry)
{
    QSet<QString> out;
    for (const core::ContentFile &file : entry.copyFiles)
        out.insert(QDir::cleanPath(entry.from + QLatin1Char('/') + file.path));
    return out;
}

/// How many times a source copy kept for a folder that doesn't answer is looked at, and how far
/// apart: a move waiting behind it waits a minute more, never for good (C95 DM1).
constexpr int kSourceLooks = 3;
constexpr int kSourceLookSeconds = 30;

bool rechecking(const core::Torrent &torrent)
{
    return torrent.status.phase == core::TorrentPhase::Checking ||
           torrent.status.phase == core::TorrentPhase::Loading;
}

} // namespace

void MoveController::forgetSourceDeletes()
{
    m_sourceDeleted.clear();
    m_sourceRetries.clear();
}

bool MoveController::sourceOwed(const MoveJob::Entry &entry) const
{
    return entry.useCopy && entry.step == MoveJob::Step::Checked && !entry.keepSource &&
           entry.deletedBytes < 0 && !m_deletingSource.contains(entry.hash) &&
           !m_sourceDeleted.contains(entry.hash);
}

QStringList MoveController::dueSources() const
{
    // C61 FT3: each torrent alone, right after its own recheck passed; FT6: sharers in the same
    // move each find the copy, and their source goes only once none of them is still to check
    // (one that checks short is pointed back there, and its files then stay as its own). Every
    // checked copy whose sharers have all passed goes now, so the last to pass frees them all.
    if (m_job == nullptr || m_hooks.engine == nullptr)
        return {};
    const core::TorrentModel *torrents = m_hooks.engine->torrents();
    const QList<MoveJob::Entry> &entries = m_job->entries();
    QHash<QString, QSet<QString>> paths;
    for (const MoveJob::Entry &entry : entries) {
        if (entry.useCopy)
            paths.insert(entry.hash, sourcePaths(entry));
    }
    QStringList due;
    for (const MoveJob::Entry &entry : entries) {
        if (!sourceOwed(entry))
            continue;
        // #388: it may have waited since its check: only while it still is at its copy, and well.
        if (torrents->indexOfHash(entry.hash) < 0)
            continue;
        const core::Torrent &torrent = torrents->torrent(entry.hash);
        if (SharedData::normalize(torrent.savePath) != entry.to ||
            torrent.status.phase == core::TorrentPhase::Errored ||
            torrent.status.phase == core::TorrentPhase::Missing ||
            (torrent.progress < 1.0 && !rechecking(torrent)))
            continue;
        const QSet<QString> &mine = paths[entry.hash];
        const bool waiting =
            std::any_of(entries.cbegin(), entries.cend(), [&](const MoveJob::Entry &other) {
                const bool toCheck = other.step == MoveJob::Step::Waiting ||
                                     other.step == MoveJob::Step::Pointing ||
                                     other.step == MoveJob::Step::Checking;
                return other.useCopy && other.hash != entry.hash && toCheck &&
                       paths[other.hash].intersects(mine);
            });
        if (!waiting)
            due << entry.hash;
    }
    return due;
}

bool MoveController::sourcesDue() const
{
    if (m_job == nullptr || m_job->isActive() || m_job->state() == MoveJob::State::Idle)
        return false;
    return !m_deletingSource.isEmpty() || m_job->copiesBusy() > 0 || m_job->copiesGoingBack() > 0 ||
           !dueSources().isEmpty();
}

void MoveController::deleteCopiedSources()
{
    const QStringList due = dueSources();
    // One at a time, so sharers freed together don't split their files between them: the
    // first deletes them, the next finds them gone. The next starts when one ends.
    for (const QString &hash : std::as_const(due)) {
        if (!m_deletingSource.isEmpty() || disksUnknown())
            return;
        if (const auto retry = m_sourceRetries.constFind(hash);
            retry != m_sourceRetries.cend() && now() < retry->next)
            continue;
        if (!rechecking(m_hooks.engine->torrents()->torrent(hash))) // someone's: after it
            deleteSourceOf(hash);
    }
}

void MoveController::deleteSourceOf(const QString &hash)
{
    const MoveJob::Entry *entry = m_job == nullptr ? nullptr : m_job->entry(hash);
    if (entry == nullptr)
        return;
    // C14 E11: only at this machine's paths; a server whose disks it can't see keeps both.
    if (m_hooks.probe == nullptr || !m_hooks.probe->seesServerDisks() ||
        m_hooks.engine == nullptr) {
        core::DeleteKeeps::SourceDeleted none;
        none.refused = core::DeleteKeeps::unseenSourceReason();
        m_sourceDeleted.insert(hash, none);
        noteCopyDeleted(hash, none);
        journalCopyUsed(*entry, &none);
        bump();
        return;
    }
    m_deletingSource.insert(hash);
    const QString from = entry->from;
    const QString to = entry->to;
    const MoveJob::Entry used = *entry; // its journal line, once the delete answers
    // FT3: the files as the plan noted them, each at the size it had then.
    QList<core::OwnershipFile> files;
    QStringList roots;
    for (const core::ContentFile &file : entry->copyFiles) {
        files << core::OwnershipFile{file.path, file.size, file.size};
        const QString top = file.path.section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty);
        const QString root = QDir::cleanPath(from + QLatin1Char('/') + top);
        if (!top.isEmpty() && !roots.contains(root))
            roots << root;
    }
    // RF6: as the selection move's sweep (removeEmptied): up to a mount point or home, never
    // the destination nor the default save path.
    QStringList keep;
    const auto keepPath = [this, &keep](const QString &serverPath) {
        if (serverPath.isEmpty())
            return;
        const QString local = m_hooks.probe->localPathFor(serverPath);
        if (!local.isEmpty())
            keep << local;
    };
    keepPath(entry->to);
    keepPath(m_hooks.probe->defaultSavePath());
    QStringList bounds;
    if (m_hooks.sweepBounds) {
        bounds = m_hooks.sweepBounds();
    } else {
        bounds = core::LocateCheck::readMounts().mounted;
        bounds << QDir::homePath();
    }
    const core::FileOwnership::LocalFor localFor = [probe =
                                                        *m_hooks.probe](const QString &serverPath) {
        return probe.localPathFor(serverPath);
    };
    // FT3: who owns what, read again now: the library as it is after the re-point, with the
    // file lists of the torrents that could own something there.
    auto read = std::make_shared<OwnershipRead>(
        m_hooks.engine->torrents(),
        m_job->filesAlsoAt(),
        m_hooks.otherUsers ? m_hooks.otherUsers() : QList<core::OwnershipTorrent>());
    QPointer<MoveController> self(this);
    const QString server = m_serverId;
    const auto run = [self, server, read, hash, from, to, used, files, localFor, bounds, keep]() {
        if (self.isNull())
            return;
        const QList<core::OwnershipTorrent> library = read->library;
        core::FileOwnership::run<core::DeleteKeeps::SourceDeleted>(
            core::FileOwnership(library, localFor),
            [hash, from, to, files, library, localFor, bounds, keep](const core::FileOwnership &) {
                return core::DeleteKeeps::deleteSource(
                    hash, from, to, files, library, localFor, {}, bounds, keep);
            },
            self.data(),
            [self, server, hash, used](const core::DeleteKeeps::SourceDeleted &result) {
                // Back on this server, its job finds the files gone and says so then.
                if (self.isNull() || self->m_serverId != server)
                    return;
                self->m_deletingSource.remove(hash);
                // Its disk may only be slow to wake: looked at again with a later answer of the
                // server (onSynced), and kept for good after the last look.
                if (result.unanswered) {
                    SourceRetry &retry = self->m_sourceRetries[hash];
                    if (++retry.looks < kSourceLooks) {
                        retry.next = self->now().addSecs(kSourceLookSeconds);
                        self->deleteCopiedSources(); // the next one due
                        return;
                    }
                }
                self->m_sourceDeleted.insert(hash, result);
                self->noteCopyDeleted(hash, result); // C61 FT8: its record, if made already
                journalCopyUsed(used, &result);
                // Each file that stayed, with its own cause (a size changed, a link, an error).
                for (const auto &stayed : result.stayed)
                    qInfo().noquote() << QStringLiteral("move: %1: stayed %2: %3")
                                             .arg(used.name, stayed.first, stayed.second);
                if (result.refused.isEmpty() && self->m_job != nullptr &&
                    self->m_job->entry(hash) != nullptr)
                    self->m_job->noteSourceDeleted(hash, result.bytes);
                self->bump();
                self->deleteCopiedSources(); // the next one due
                self->closeWaiting();
            });
    };
    core::EngineClient *client = m_hooks.engine->client();
    if (client == nullptr) {
        // No server to read lists from (a demo, a test): every list stays unknown, and each
        // torrent then owns the whole of its folder.
        run();
        return;
    }
    // #397: where the folders really are first, on a worker: a torrent that reaches the source by
    // another path needs its list read too.
    QStringList atStake;
    for (const core::OwnershipFile &file : std::as_const(files))
        atStake << from + QLatin1Char('/') + file.path;
    const QList<core::OwnershipTorrent> before = read->library;
    core::FileOwnership::run<core::FilePlaces>(
        core::FileOwnership(before, localFor),
        [before, localFor, from, atStake](const core::FileOwnership &) {
            return core::FileOwnership::readPlaces(before, localFor, {from}, atStake);
        },
        this,
        [self, server, read, hash, roots, localFor, run](const core::FilePlaces &places) {
            if (self.isNull() || self->m_serverId != server)
                return;
            core::EngineClient *client =
                self->m_hooks.engine == nullptr ? nullptr : self->m_hooks.engine->client();
            const core::FileOwnership ownership(read->library, localFor, places);
            OwnershipRead::fill(read,
                                client,
                                self.data(),
                                ownership.missingFilesFor(roots),
                                [self, server, hash, run](bool ok) {
                                    if (self.isNull() || self->m_serverId != server)
                                        return;
                                    if (!ok) {
                                        // #346: lists never read delete nothing; the next pass (or
                                        // a resume) tries again.
                                        self->m_deletingSource.remove(hash);
                                        return;
                                    }
                                    run();
                                });
        });
}

QStringList MoveController::copySummary(const MoveJob::Summary &summary) const
{
    QStringList out;
    if (m_job == nullptr)
        return out;
    if (summary.copiesChecked > 0)
        out << counted(summary.copiesChecked,
                       tr("%1 used the copy already there, checked"),
                       tr("%1 used the copies already there, checked"));
    QStringList froms;
    int seeded = 0;    // FT6: a torrent that stays still uses it
    int asked = 0;     // FT4: the tick was off
    int changed = 0;   // FT3: files whose size changed since the move was checked
    int oneFolder = 0; // FROM and TO are one folder under two names: nothing to delete
    int unseen = 0;    // refused: nothing deleted
    int unanswered = 0;
    int deleting = 0; // passed, its delete still to come
    for (const MoveJob::Entry &entry : m_job->entries()) {
        if (!entry.useCopy || entry.step != MoveJob::Step::Checked)
            continue;
        if (!froms.contains(entry.from))
            froms << entry.from;
        const auto done = m_sourceDeleted.constFind(entry.hash);
        if (entry.keepSource) {
            (entry.sharedWith.isEmpty() ? asked : seeded) += 1;
            continue;
        }
        if (done == m_sourceDeleted.cend()) {
            deleting += entry.deletedBytes < 0 ? 1 : 0;
            continue;
        }
        if (!done->refused.isEmpty()) {
            ++(done->unanswered ? unanswered : unseen);
            continue;
        }
        seeded += done->sharedWith.isEmpty() ? 0 : 1;
        oneFolder += done->oneFile > 0 ? 1 : 0;
        for (const auto &stayed : done->stayed)
            changed += stayed.second.contains(QLatin1String("size changed")) ? 1 : 0;
    }
    const QString from = froms.size() == 1 ? froms.constFirst() : MovePlan::commonFolder(froms);
    if (summary.bytesDeleted > 0 || seeded > 0) {
        QString deleted =
            tr("%1 deleted from %2").arg(core::Format::size(summary.bytesDeleted), from);
        if (seeded > 0)
            deleted += QStringLiteral(" (") +
                       counted(seeded,
                               tr("%1 copy stays: another torrent seeds it"),
                               tr("%1 copies stay: other torrents seed them")) +
                       QLatin1Char(')');
        out << deleted;
    }
    if (asked > 0)
        out << counted(
                   asked, tr("%1 copy kept in %2, as asked"), tr("%1 copies kept in %2, as asked"))
                   .arg(from);
    if (deleting > 0)
        out << tr("deleting their copies in %1").arg(from);
    if (changed > 0)
        out << counted(changed,
                       tr("%1 file stayed in %2: its size changed since the move was checked"),
                       tr("%1 files stayed in %2: their size changed since the move was "
                          "checked"))
                   .arg(from);
    if (oneFolder > 0)
        out << tr("nothing deleted from %1: it is the same folder under another name").arg(from);
    if (unseen > 0)
        out << counted(unseen,
                       tr("%1 copy stays in %2: this machine can't see it"),
                       tr("%1 copies stay in %2: this machine can't see them"))
                   .arg(from);
    if (unanswered > 0)
        out << counted(unanswered,
                       tr("%1 copy stays in %2: a folder here doesn't answer, so omaseed can't "
                          "tell who else uses it"),
                       tr("%1 copies stay in %2: a folder here doesn't answer, so omaseed can't "
                          "tell who else uses them"))
                   .arg(from);
    return out;
}

MoveController::CopyShort MoveController::copyShortFrom(const MoveJob::Entry &entry) const
{
    CopyShort out;
    out.to = entry.to;
    out.from = entry.from;
    out.percent = entry.checkedPercent;
    out.stuck = entry.causeKey == QLatin1String("copyStuck");
    out.back = entry.backStage == 0;
    out.line = entry.line;
    out.checkingAt = entry.checkingAt;
    out.at = entry.sentAt.isValid() ? entry.sentAt : now();
    return out;
}

MoveController::CopyShort MoveController::copyShortOf(const QString &hash) const
{
    const QString key = m_serverId + QLatin1Char('\n') + hash;
    const auto kept = m_copyShorts.constFind(key);
    // The running job's entry knows how far its way back has gone; a dismissal wins.
    if (kept != m_copyShorts.cend() && kept->isEmpty())
        return {};
    const MoveJob::Entry *entry = m_job == nullptr ? nullptr : m_job->entry(hash);
    if (entry != nullptr && entry->useCopy && entry->step == MoveJob::Step::Short) {
        CopyShort out = copyShortFrom(*entry);
        if (kept != m_copyShorts.cend())
            out.at = kept->at;
        return out;
    }
    return kept == m_copyShorts.cend() ? CopyShort() : *kept;
}

QVariantMap MoveController::copyShortBlock(const QString &hash) const
{
    const CopyShort copy = copyShortOf(hash);
    if (copy.isEmpty())
        return {};
    // Board 72 §4, "a copy that fails": what the check read, where it is now, both kept.
    const QString headline = copy.stuck ? tr("Its copy in %1 never finished checking").arg(copy.to)
                             : copy.percent < 0
                                 ? tr("Its copy in %1 couldn't be checked").arg(copy.to)
                                 : tr("Its copy in %1 checked %2 %").arg(copy.to).arg(copy.percent);
    QString detail = copy.stuck
                         ? tr("Still checking after %1 min. ").arg(MoveJob::kCheckStuckSeconds / 60)
                         : QString();
    if (!copy.line.isEmpty())
        detail += tr("%1.").arg(copy.line.left(1).toUpper() + copy.line.mid(1));
    else if (copy.back)
        detail += tr("Pointed back at %1 and checked there; nothing deleted.").arg(copy.from);
    else
        detail += tr("Being pointed back at %1; nothing deleted.").arg(copy.from);
    return {
        {QStringLiteral("kind"), QStringLiteral("copy")},
        {QStringLiteral("headline"), headline},
        {QStringLiteral("detail"), detail},
        {QStringLiteral("advice"),
         tr("Both copies are kept, the one in %1 as omaseed found it.").arg(copy.to)},
        {QStringLiteral("destination"), copy.to},
        {QStringLiteral("percent"), copy.percent},
        {QStringLiteral("stuck"), copy.stuck},
        {QStringLiteral("loggedAtText"), core::Format::relativeTime(copy.at.toLocalTime())},
        {QStringLiteral("actions"),
         QStringList{QStringLiteral("copyRest"), QStringLiteral("bothFolders")}},
    };
}

void MoveController::dismissCopyShort(const QString &hash)
{
    if (copyShortOf(hash).isEmpty())
        return;
    m_copyShorts.insert(m_serverId + QLatin1Char('\n') + hash, CopyShort());
    ++m_historyRevision;
    Q_EMIT historyChanged();
}

MoveController::NotMoved MoveController::checkingOf(const QString &hash) const
{
    const MoveJob::Entry *entry = m_job == nullptr ? nullptr : m_job->entry(hash);
    // Checked and not yet recorded (the move goes on): still this line until the record's.
    if (entry == nullptr || !entry->useCopy ||
        (entry->step != MoveJob::Step::Checking &&
         (entry->step != MoveJob::Step::Checked || !m_job->recordId().isEmpty())))
        return {};
    return {entry->to, entry->checkingAt};
}

QString MoveController::copyShortText() const
{
    if (m_job == nullptr)
        return {};
    QStringList out;
    for (const MoveJob::Entry &entry : m_job->entries()) {
        if (!entry.useCopy || entry.step != MoveJob::Step::Short)
            continue;
        // #330's B2: a check that never ended, in its own words.
        if (entry.causeKey == QLatin1String("copyStuck")) {
            out << tr("%1: the copy in %2 was still checking after %3 min. Pointed back at %4. "
                      "Both copies kept.")
                       .arg(entry.name, entry.to)
                       .arg(MoveJob::kCheckStuckSeconds / 60)
                       .arg(entry.from);
            continue;
        }
        out << (entry.checkedPercent >= 0
                    ? tr("%1: the copy in %2 checked %3 %. Pointed back at %4. Both copies kept.")
                          .arg(entry.name, entry.to)
                          .arg(entry.checkedPercent)
                          .arg(entry.from)
                    : tr("%1: the copy in %2 didn't check. Pointed back at %3. Both copies kept.")
                          .arg(entry.name, entry.to, entry.from));
    }
    return out.join(QLatin1Char(' '));
}

QString MoveController::carrySource() const
{
    if (m_job == nullptr)
        return {};
    return m_job->kind() == QLatin1String("back")
               ? m_job->spec().value(QStringLiteral("carryFrom")).toString()
               : m_job->root();
}

QString MoveController::carryTarget() const
{
    if (m_job == nullptr)
        return {};
    return m_job->kind() == QLatin1String("back")
               ? m_job->spec().value(QStringLiteral("carryTo")).toString()
               : m_job->newPath();
}

QString MoveController::carryFilePath() const
{
    if (m_job == nullptr || m_job->filePath().isEmpty())
        return {};
    QString path = m_job->filePath();
    if (path.endsWith(QLatin1String(".json")))
        path.chop(5);
    return path + QStringLiteral(".carry.json");
}

bool MoveController::loadCarry(const QString &root,
                               QString *from,
                               QString *to,
                               QList<core::CarryFile> *files) const
{
    QFile file(carryFilePath());
    if (carryFilePath().isEmpty() || !file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    if (object.value(QStringLiteral("root")).toString() != root)
        return false;
    *from = object.value(QStringLiteral("from")).toString();
    *to = object.value(QStringLiteral("to")).toString();
    *files = core::LooseCarry::fromJson(object.value(QStringLiteral("files")).toArray());
    return !from->isEmpty();
}

void MoveController::stopCarry()
{
    if (m_carryStop != nullptr)
        m_carryStop->store(true);
    // The worker stops within one read (1 MiB) and removes its partial copy; wait for that,
    // so a quit never leaves a temporary file behind.
    QElapsedTimer waited;
    waited.start();
    while (m_carryRunning != nullptr && m_carryRunning->load() && waited.elapsed() < 10000)
        QThread::msleep(5);
}

QVariantList MoveController::carryRows() const
{
    if (holding())
        return m_held->carryRows;
    QVariantList rows;
    if (m_job == nullptr)
        return rows;
    const QString name = FolderTree::baseName(carrySource());
    QList<core::CarryFile> files = m_carryResult.files;
    std::stable_sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
        return !a.carried() && b.carried();
    });
    for (const core::CarryFile &file : files) {
        if (file.outcome == core::CarryFile::Outcome::ToDo)
            continue;
        rows << QVariantMap{{QStringLiteral("path"), name + QLatin1Char('/') + file.relative},
                            {QStringLiteral("size"), core::Format::size(file.size)},
                            {QStringLiteral("what"),
                             file.carried() ? tr("carried") : tr("stays: %1").arg(file.why)},
                            {QStringLiteral("kind"),
                             file.carried() ? QStringLiteral("ok")
                             : file.outcome == core::CarryFile::Outcome::Unknown
                                 ? QStringLiteral("unknown")
                             : file.outcome == core::CarryFile::Outcome::Recent ||
                                     file.outcome == core::CarryFile::Outcome::Changed
                                 ? QStringLiteral("warn")
                                 : QStringLiteral("unknown")}};
    }
    return rows;
}

QString MoveController::carryText() const
{
    QStringList lines;
    for (const QVariant &row : carryRows()) {
        const QVariantMap map = row.toMap();
        lines << QStringLiteral("%1\t%2\t%3")
                     .arg(map.value(QStringLiteral("path")).toString(),
                          map.value(QStringLiteral("size")).toString(),
                          map.value(QStringLiteral("what")).toString());
    }
    return lines.join(QLatin1Char('\n'));
}

// ---- E3: recheck smallest first, then start the complete ones ------------------------------

bool MoveController::wasRunning(const QString &hash) const
{
    if (holding())
        return m_held->running.contains(hash);
    if (m_job == nullptr)
        return false;
    const MoveJob::Entry *entry = m_job->entry(hash);
    return entry != nullptr && entry->wasRunning;
}

QVariantList MoveController::recheckRows(const QStringList &hashes) const
{
    QVariantList rows;
    if (m_hooks.engine == nullptr)
        return rows;
    const core::TorrentModel *torrents = m_hooks.engine->torrents();
    QList<core::Torrent> list;
    for (const QString &hash : hashes) {
        if (torrents->indexOfHash(hash) >= 0)
            list << torrents->torrent(hash);
    }
    std::stable_sort(list.begin(), list.end(), [](const core::Torrent &a, const core::Torrent &b) {
        return a.completed < b.completed;
    });
    // DECISIONS C20 (#138): only one running when the job sent it starts again.
    for (const core::Torrent &torrent : list) {
        // C21 (#144): a failed move may have split a hybrid's files between the two places,
        // and libtorrent 2.1.2 answers its recheck with an error only adding it again clears.
        const bool hybrid = torrent.isHybrid();
        const bool starts = !hybrid && wasRunning(torrent.hash);
        QString then = tr("stays stopped");
        if (hybrid)
            then = tr("not rechecked");
        else if (starts)
            then = tr("starts if complete");
        rows << QVariantMap{
            {QStringLiteral("hash"), torrent.hash},
            {QStringLiteral("name"), torrent.name},
            {QStringLiteral("bytes"), core::Format::size(torrent.completed)},
            {QStringLiteral("starts"), starts},
            {QStringLiteral("hybrid"), hybrid},
            {QStringLiteral("then"), then},
            {QStringLiteral("why"),
             hybrid ? tr("Its files may be split between the two places, and on a hybrid torrent "
                         "(v1 and v2) a recheck would put it in an error that only adding it "
                         "again clears.")
                    : QString()}};
    }
    return rows;
}

void MoveController::recheckSmallestFirst(const QStringList &hashes)
{
    recheckListed(recheckRows(hashes));
}

void MoveController::recheckListed(const QVariantList &rows)
{
    m_rechecks.clear();
    // Decided now: the job or its summary may be gone by the time a recheck ends.
    m_recheckStarts.clear();
    const core::TorrentModel *torrents =
        m_hooks.engine == nullptr ? nullptr : m_hooks.engine->torrents();
    for (const QVariant &value : rows) {
        const QVariantMap row = value.toMap();
        const QString hash = row.value(QStringLiteral("hash")).toString();
        // C21: never a hybrid, whatever the row says.
        if (hash.isEmpty() || row.value(QStringLiteral("hybrid")).toBool() ||
            (torrents != nullptr && torrents->indexOfHash(hash) >= 0 &&
             torrents->torrent(hash).isHybrid()))
            continue;
        m_rechecks << hash;
        if (row.value(QStringLiteral("starts")).toBool())
            m_recheckStarts.insert(hash);
    }
    m_recheckHash.clear();
    recheckNext();
    Q_EMIT rechecksChanged();
}

void MoveController::recheckNext()
{
    if (m_hooks.engine == nullptr || m_hooks.engine->client() == nullptr)
        return;
    core::TorrentModel *torrents = m_hooks.engine->torrents();
    if (!m_recheckHash.isEmpty() && torrents->indexOfHash(m_recheckHash) >= 0) {
        const core::Torrent &torrent = torrents->torrent(m_recheckHash);
        if (m_recheckAsksRan || (m_recheckStopped && m_hooks.checks->reads(m_recheckHash)))
            return; // it lets go of one that never ends, too
        if (!m_recheckStopped && isChecking(torrent.status)) {
            m_recheckSeenChecking = true;
            // #418: one that never ends doesn't hold the ones after it.
            if (!m_recheckRead.checkStuck(core::CheckReading::readingOfAll(*torrents), now()))
                return;
            qWarning().noquote()
                << QStringLiteral("recheck: %1 didn't end, the next one goes").arg(torrent.name);
        } else if (!m_recheckStopped && !m_recheckSeenChecking &&
                   ++m_recheckPolls < kRecheckQuietPolls) {
            return;
        }
    }
    m_recheckHash.clear();
    if (m_rechecks.isEmpty()) {
        Q_EMIT rechecksChanged();
        return;
    }
    m_recheckHash = m_rechecks.takeFirst();
    m_recheckSeenChecking = false;
    m_recheckPolls = 0;
    m_recheckRead = {};
    const QString hash = m_recheckHash;
    const core::TorrentPhase phase = torrents->torrent(hash).status.phase;
    const bool failed =
        phase == core::TorrentPhase::Errored || phase == core::TorrentPhase::Missing;
    const bool starts = m_recheckStarts.contains(hash);
    m_recheckStopped =
        m_hooks.checks != nullptr && (failed || (starts && phase == core::TorrentPhase::Stopped));
    m_recheckAsksRan = false;
    if (!m_recheckStopped) {
        // It runs without an error, or is to stay stopped: the engine's own (C88 PE3).
        m_hooks.engine->client()->recheck({hash});
    } else if (!failed || !starts || m_features.moveStopsOnFailure ||
               m_hooks.checks->stoppedRunning(hash)) {
        // One that such an engine, or omaseed, stopped itself says nothing of a person's: as the
        // job knew it.
        recheckStopped(hash, starts);
    } else {
        m_recheckAsksRan = true;
        m_hooks.engine->askRan(
            {hash}, [this, hash](const core::Result<core::SyncEngine::Ran> &ran) {
                if (m_recheckHash != hash || !std::exchange(m_recheckAsksRan, false))
                    return;
                recheckStopped(hash, ran.isError() ? std::nullopt : ran.value().of(hash));
            });
    }
    Q_EMIT rechecksChanged();
}

void MoveController::recheckStopped(const QString &hash, std::optional<bool> ran)
{
    m_hooks.checks->add({hash}, QString(), ran, false);
    m_hooks.checks->go({hash}, false);
}

void MoveController::retryFailed()
{
    const QJsonObject spec = holding() ? m_held->retry : retrySpec();
    if (!spec.isEmpty())
        startSpec(spec);
}

bool MoveController::moveAgain(const QString &hash)
{
    const QJsonObject spec = failedSpec(hash, false);
    return !spec.isEmpty() && startSpec(spec);
}

bool MoveController::moveFailedBack(const QString &hash)
{
    const QJsonObject spec = failedSpec(hash, true);
    return !spec.isEmpty() && startSpec(spec);
}

QJsonObject MoveController::failedSpec(const QString &hash, bool back) const
{
    // C21 (#144): one failed torrent, read from the retry the summary offers (its targets are
    // where the job meant each to go, its expectedAt where each was): again to that target,
    // as retry, or back to where it was, as move back.
    const QJsonObject retry = holding() ? m_held->retry : retrySpec();
    const QString to = retry.value(QStringLiteral("targets")).toObject().value(hash).toString();
    const QString from =
        retry.value(QStringLiteral("expectedAt")).toObject().value(hash).toString();
    if (to.isEmpty() || from.isEmpty())
        return {};
    QString title = tr("1 torrent");
    if (m_hooks.engine != nullptr && m_hooks.engine->torrents()->indexOfHash(hash) >= 0)
        title = m_hooks.engine->torrents()->torrent(hash).name;
    if (!back)
        return {{QStringLiteral("kind"), QStringLiteral("retry")},
                {QStringLiteral("title"), title},
                {QStringLiteral("hashes"), QJsonArray{hash}},
                {QStringLiteral("rule"), QStringLiteral("eachOwn")},
                {QStringLiteral("targets"), QJsonObject{{hash, to}}},
                {QStringLiteral("expectedAt"), QJsonObject{{hash, from}}}};
    // Back from wherever qBittorrent has it now: no expectedAt, so it isn't left out as moved
    // since.
    return {{QStringLiteral("kind"), QStringLiteral("back")},
            {QStringLiteral("title"), title},
            {QStringLiteral("hashes"), QJsonArray{hash}},
            {QStringLiteral("rule"), QStringLiteral("eachOwn")},
            {QStringLiteral("targets"), QJsonObject{{hash, from}}},
            {QStringLiteral("backOf"), this->title()},
            {QStringLiteral("backFrom"), newPath()}};
}

QJsonObject MoveController::retrySpec() const
{
    if (m_job == nullptr)
        return {};
    // M16: again to the place the job meant for each; C16 L9: as a job of its own, so its log
    // is read for its whole life.
    QStringList hashes;
    QJsonObject targets;
    QJsonObject expected;
    for (const QString &hash : failedHashes()) {
        const MoveJob::Entry *entry = m_job->entry(hash);
        if (entry == nullptr || entry->to.isEmpty())
            continue;
        hashes << hash;
        targets.insert(hash, entry->to);
        expected.insert(hash, entry->from);
    }
    if (hashes.isEmpty())
        return {};
    return {
        {QStringLiteral("kind"), QStringLiteral("retry")},
        {QStringLiteral("title"), counted(int(hashes.size()), tr("%1 torrent"), tr("%1 torrents"))},
        {QStringLiteral("hashes"), QJsonArray::fromStringList(hashes)},
        {QStringLiteral("rule"), QStringLiteral("eachOwn")},
        {QStringLiteral("targets"), targets},
        {QStringLiteral("expectedAt"), expected}};
}

} // namespace omaseed::app
