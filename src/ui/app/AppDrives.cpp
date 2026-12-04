// App's #328 block (board 71, DECISIONS C60): what is active on which folder, handed to
// DriveRead every 5 s, and the queueing its words need. BZ4: no notice, and StatusWriter and the
// bar widget read none of it. The declarations sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/MoveJob.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"

namespace omaseed::app {

using namespace omaseed::core;

void App::setUpDrives()
{
    m_driveRead = new DriveRead([this]() { return driveInput(); }, this);
    connect(m_driveRead, &DriveRead::changed, this, &App::drivesChanged);
    // The probe is set again whenever the server, its default folder or its free space moves
    // (updateFreeSpace), which is when seesServerDisks can change.
    connect(this, &App::freeSpaceChanged, this, &App::followDrives);
    connect(this, &App::serverChanged, this, &App::followDrives);
}

void App::followDrives()
{
    // Another server's drives are not this one's: start over.
    if (m_server.id != m_drivesServerId) {
        m_drivesServerId = m_server.id;
        m_driveRead->setRunning(false);
    }
    // BZ1: never a server whose disks omaseed can't see, nor the demo's made-up one.
    m_driveRead->setRunning(!m_demoMode && m_hasServer && m_freeSpace.seesServerDisks());
}

DriveInput App::driveInput() const
{
    DriveInput input;
    input.on = !m_demoMode && m_hasServer && m_freeSpace.seesServerDisks();
    if (!input.on)
        return input;
    input.engine = m_server.engine != EngineKind::Unknown ? m_server.engine : addEngine();
    input.queueing = queueingNow();
    if (const QString folder = m_freeSpace.defaultSavePath(); !folder.isEmpty())
        input.defaultFolder = m_freeSpace.localPathFor(folder);

    const auto local = [this](const QString &serverPath) {
        return serverPath.isEmpty() ? QString() : m_freeSpace.localPathFor(serverPath);
    };
    const auto add = [&input](const QString &hash,
                              const QString &folder,
                              DriveUse::Role role,
                              qint64 bytes = 0,
                              qint64 dlspeed = 0) {
        if (folder.isEmpty())
            return;
        input.uses.append(DriveUse{hash, folder, role, bytes, dlspeed});
    };

    // MoveController's running job: each torrent it has with the server, or whose copy is
    // being pointed or checked, at both ends (BZ1 "moving", BZ5 "to or from it"). The job's
    // torrents read Moving on the server too: counted once, here, where both ends are known.
    QSet<QString> inJob;
    if (const MoveJob *job = m_move != nullptr ? m_move->job() : nullptr;
        job != nullptr && job->isActive()) {
        for (const MoveJob::Entry &entry : job->entries()) {
            switch (entry.step) {
            case MoveJob::Step::Queued:
            case MoveJob::Step::Moving:
            case MoveJob::Step::Pointing:
            case MoveJob::Step::Checking:
                break;
            default:
                continue;
            }
            inJob.insert(entry.hash);
            add(entry.hash, local(entry.from), DriveUse::Role::Moving);
            add(entry.hash, local(entry.to), DriveUse::Role::Moving);
        }
    }

    // BZ1's active torrents: downloading (queued too) at the incomplete folder while it is
    // used, else the save path (a magnet still fetching its metadata writes nothing yet); checking,
    // an engine's own move and uploading at the save path. Torrents as the last poll left them, so
    // a server that stopped answering keeps its last states (#349 BZ7's "last seen").
    const TorrentModel *torrents = m_engine->torrents();
    for (int row = 0; row < torrents->count(); ++row) {
        const Torrent &t = torrents->torrentAt(row);
        switch (t.status.phase) {
        case TorrentPhase::Downloading:
        case TorrentPhase::Allocating:
            add(t.hash,
                local(t.downloadPath.isEmpty() ? t.savePath : t.downloadPath),
                DriveUse::Role::Downloading,
                0,
                t.dlspeed);
            break;
        case TorrentPhase::Checking:
            add(t.hash, local(t.savePath), DriveUse::Role::Checking, t.size);
            break;
        case TorrentPhase::Moving:
            if (!inJob.contains(t.hash))
                add(t.hash, local(t.savePath), DriveUse::Role::Moving);
            break;
        case TorrentPhase::Seeding:
            if (t.upspeed > 0)
                add(t.hash, local(t.savePath), DriveUse::Role::Uploading);
            break;
        default:
            break;
        }
    }
    return input;
}

void App::addBusyDrive(ErrorWords::Subject &subject) const
{
    // BZ7: only a drive omaseed measures, and only while BZ2 calls it saturated. The reads
    // go on while the server is silent: its torrents as the last poll left them.
    const std::optional<DriveReading> drive = m_driveRead->defaultDrive();
    if (!drive || !drive->saturated)
        return;
    subject.busyFolder = drive->folder;
    subject.busyPercent = drive->busyPercent();
}

std::optional<AgentAnswers::QueueingNow> App::queueingNow() const
{
    const GlobalState *state = m_engine->globalState();
    if (!m_hasServer || !state->connected())
        return std::nullopt;
    AgentAnswers::QueueingNow queueing;
    queueing.on = state->queueing();
    if (!m_prefs->isLoaded())
        return queueing;
    const QVariantMap values = m_prefs->values();
    const auto limit = [&values](const QString &key) -> std::optional<int> {
        if (!values.contains(key))
            return std::nullopt;
        return values.value(key).toInt();
    };
    const auto flag = [&values](const QString &key) -> std::optional<bool> {
        if (!values.contains(key))
            return std::nullopt;
        return values.value(key).toBool();
    };
    if (qbtEngine() != nullptr && !m_prefs->isSession()) {
        // C54 QD4: as Settings › qBittorrent › Queue reads them.
        if (const std::optional<bool> on = flag(QStringLiteral("queueing_enabled")))
            queueing.on = *on;
        queueing.downloads = limit(QStringLiteral("max_active_downloads"));
        queueing.uploads = limit(QStringLiteral("max_active_uploads"));
        queueing.torrents = limit(QStringLiteral("max_active_torrents"));
        queueing.ignoreSlow = flag(QStringLiteral("dont_count_slow_torrents"));
        return queueing;
    }
    switch (m_server.engine) {
    case EngineKind::Transmission:
        // Its download queue: a switch and a size (Settings › Transmission › Queue).
        if (const std::optional<bool> on = flag(QStringLiteral("download_queue_enabled")))
            queueing.on = *on;
        queueing.downloads = limit(QStringLiteral("download_queue_size"));
        break;
    case EngineKind::Deluge:
        // Deluge always queues: its active downloading limit is the queue (C54 QD4), -1 none.
        queueing.on = true;
        queueing.downloads = limit(QStringLiteral("max_active_downloading"));
        queueing.uploads = limit(QStringLiteral("max_active_seeding"));
        queueing.torrents = limit(QStringLiteral("max_active_limit"));
        queueing.ignoreSlow = flag(QStringLiteral("dont_count_slow_torrents"));
        break;
    default:
        break;
    }
    return queueing;
}

} // namespace omaseed::app
