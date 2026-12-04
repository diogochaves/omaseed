#include "ui/app/DriveRead.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QSet>
#include <QThreadPool>

#include <algorithm>

namespace omaseed::app {

using core::DriveKind;
using core::DriveLoad;
using core::DriveReading;
using core::DriveSample;
using core::DriveWatch;

namespace {

qint64 steadyMs()
{
    static QElapsedTimer clock = []() {
        QElapsedTimer started;
        started.start();
        return started;
    }();
    return clock.elapsed();
}

QVariantMap countsOf(const DriveLoad &load)
{
    return {
        {QStringLiteral("downloading"), load.downloading},
        {QStringLiteral("checking"), load.checking},
        {QStringLiteral("checkingBytes"), load.checkingBytes},
        {QStringLiteral("moving"), load.moving},
        {QStringLiteral("uploading"), load.uploading},
    };
}

} // namespace

DriveRead::DriveRead(Gather gather, QObject *parent)
    : QObject(parent)
    , m_gather(std::move(gather))
    , m_clock(steadyMs)
{
    m_timer.setInterval(kEvery);
    connect(&m_timer, &QTimer::timeout, this, &DriveRead::readNow);
}

void DriveRead::setRunning(bool running)
{
    if (running == m_timer.isActive())
        return;
    if (running) {
        m_timer.start();
        readNow(); // the first sample at once: busy needs two (DriveWatch)
        return;
    }
    m_timer.stop();
    forget();
}

void DriveRead::readNow()
{
    if (m_inFlight)
        return;
    DriveInput input = m_gather ? m_gather() : DriveInput();
    if (!input.on) {
        forget();
        Q_EMIT readDone();
        return;
    }
    QStringList folders;
    for (const DriveUse &use : std::as_const(input.uses))
        if (!use.local.isEmpty() && !folders.contains(use.local))
            folders.append(use.local);
    const qint64 atMs = m_clock();

    // sysfs, mountinfo and diskstats are files the kernel makes, but a folder's stat(2) can
    // hang on a drive that sleeps or a mount that went away: off the main thread, as
    // FileOwnership::run does, answered through the application object.
    m_inFlight = true;
    const quint64 generation = m_generation;
    QPointer<DriveRead> self(this);
    QThreadPool::globalInstance()->start(
        [self, generation, sources = m_sources, folders, input = std::move(input), atMs]() {
            const DriveKind kinds(sources);
            Found found;
            for (const QString &folder : folders) {
                const DriveKind::Drive drive = kinds.driveFor(folder);
                found.drives.insert(folder, drive);
                if (drive.kind != DriveKind::Kind::Unknown && !drive.statsDevice.isEmpty() &&
                    !found.counters.contains(drive.statsDevice))
                    found.counters.insert(drive.statsDevice, kinds.counters(drive.statsDevice));
            }
            if (!input.defaultFolder.isEmpty()) {
                const DriveKind::Drive drive = found.drives.contains(input.defaultFolder)
                                                   ? found.drives.value(input.defaultFolder)
                                                   : kinds.driveFor(input.defaultFolder);
                if (drive.kind != DriveKind::Kind::Unknown)
                    found.defaultMount = drive.mountPoint;
            }
            QCoreApplication *application = QCoreApplication::instance();
            if (application == nullptr)
                return;
            QMetaObject::invokeMethod(
                application,
                [self, generation, input, atMs, found]() {
                    if (self.isNull())
                        return;
                    self->m_inFlight = false;
                    // Stopped (or stopped and started) while it read: this answer is stale.
                    if (generation == self->m_generation)
                        self->land(input, atMs, found);
                    Q_EMIT self->readDone();
                },
                Qt::QueuedConnection);
        });
}

void DriveRead::land(const DriveInput &input, qint64 atMs, const Found &found)
{
    m_engine = input.engine;
    m_queueing = input.queueing;
    m_defaultMount = found.defaultMount;

    // BZ1: each drive's load, by its mount point; a network share, FUSE without a block
    // device, or nothing found below is Unknown and never measured (A1's handoff).
    struct OnDrive
    {
        DriveKind::Kind kind = DriveKind::Kind::Unknown;
        QString statsDevice;
        DriveLoad load;
        QStringList downloading;
        QSet<QString> moving;
    };
    QHash<QString, OnDrive> onDrives;
    QStringList order;
    m_driveOf.clear();
    for (const DriveUse &use : input.uses) {
        const DriveKind::Drive drive = found.drives.value(use.local);
        if (drive.kind == DriveKind::Kind::Unknown || drive.mountPoint.isEmpty())
            continue;
        m_driveOf.insert(use.local, drive.mountPoint);
        if (!onDrives.contains(drive.mountPoint))
            order.append(drive.mountPoint);
        OnDrive &on = onDrives[drive.mountPoint];
        on.kind = drive.kind;
        on.statsDevice = drive.statsDevice;
        switch (use.role) {
        case DriveUse::Role::Downloading:
            if (!on.downloading.contains(use.hash)) {
                on.downloading.append(use.hash);
                on.load.downloading += 1;
                on.load.writingBytesPerSecond += use.dlspeed;
            }
            break;
        case DriveUse::Role::Checking:
            on.load.checking += 1;
            on.load.checkingBytes += use.bytes;
            break;
        case DriveUse::Role::Moving:
            // A move's two ends may be one drive: the torrent counts once there.
            on.moving.insert(use.hash);
            break;
        case DriveUse::Role::Uploading:
            on.load.uploading += 1;
            break;
        }
    }

    QStringList kept;
    m_downloading.clear();
    for (const QString &folder : std::as_const(order)) {
        OnDrive &on = onDrives[folder];
        const core::DiskCounters counters = found.counters.value(on.statsDevice);
        if (!counters.valid)
            continue;
        on.load.moving = int(on.moving.size());
        std::sort(on.downloading.begin(), on.downloading.end());
        const DriveSample sample{
            atMs, counters.ioTicksMs, counters.writesCompleted, counters.sectorsWritten};
        m_watch.observe(folder, on.kind, sample, on.load);
        m_downloading.insert(folder, on.downloading);
        kept.append(folder);
    }
    m_watch.keepOnly(kept);
    publish();
}

void DriveRead::publish()
{
    QVariantList list;
    QList<DriveReading> readings = m_watch.drives();
    std::sort(readings.begin(), readings.end(), [](const DriveReading &a, const DriveReading &b) {
        return a.folder < b.folder;
    });
    for (const DriveReading &reading : std::as_const(readings)) {
        QVariantMap drive = countsOf(reading.load);
        drive.insert(QStringLiteral("folder"), reading.folder);
        drive.insert(QStringLiteral("kind"), DriveKind::kindName(reading.kind));
        drive.insert(QStringLiteral("busy"), reading.busy ? reading.busyPercent() : -1);
        drive.insert(QStringLiteral("writesPerSecond"), qRound64(reading.writesPerSecond));
        drive.insert(QStringLiteral("mbPerSecond"), reading.mbPerSecond());
        drive.insert(QStringLiteral("saturated"), reading.saturated);
        list.append(drive);
    }

    QVariantMap slow;
    if (const std::optional<DriveReading> reading = m_watch.slowest()) {
        const core::WhySlow why = DriveWatch::whySlow(*reading, m_engine, m_queueing);
        slow = countsOf(reading->load);
        slow.insert(QStringLiteral("folder"), why.folder);
        slow.insert(QStringLiteral("busy"), why.busy);
        slow.insert(QStringLiteral("sentence"), why.sentence);
        slow.insert(QStringLiteral("queueWords"), why.queueWords);
        slow.insert(QStringLiteral("wayOut"), why.wayOut);
        slow.insert(QStringLiteral("figures"), why.figures);
        slow.insert(QStringLiteral("somethingElse"), why.somethingElse);
        // BZ6's "show the N": the drive's downloading torrents, all selected by the window.
        slow.insert(QStringLiteral("hashes"), m_downloading.value(reading->folder));
        QVariantList ways;
        for (const core::SlowWay &way : why.ways)
            ways.append(QVariantMap{{QStringLiteral("way"), way.way},
                                    {QStringLiteral("count"), way.count}});
        slow.insert(QStringLiteral("ways"), ways);
    }

    if (list == m_drivesList && slow == m_slow)
        return;
    m_drivesList = list;
    m_slow = slow;
    Q_EMIT changed();
}

void DriveRead::forget()
{
    ++m_generation; // a read on its way lands nowhere
    m_watch.clear();
    m_downloading.clear();
    m_driveOf.clear();
    m_defaultMount.clear();
    m_queueing.reset();
    if (m_drivesList.isEmpty() && m_slow.isEmpty())
        return;
    m_drivesList.clear();
    m_slow.clear();
    Q_EMIT changed();
}

std::optional<DriveReading> DriveRead::defaultDrive() const
{
    if (m_defaultMount.isEmpty())
        return std::nullopt;
    return m_watch.drive(m_defaultMount);
}

std::optional<core::WhySlow> DriveRead::whySlow() const
{
    const std::optional<DriveReading> reading = m_watch.slowest();
    if (!reading)
        return std::nullopt;
    return DriveWatch::whySlow(*reading, m_engine, m_queueing);
}

} // namespace omaseed::app
