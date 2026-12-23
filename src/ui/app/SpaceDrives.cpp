#include "ui/app/SpaceDrives.hpp"

#include "core/TorrentFilterModel.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QThreadPool>
#include <QVariantMap>

#include <algorithm>
#include <utility>

namespace omaseed::app {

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

/// A timer's tick may come a hair before the minute is up: it still counts as a minute.
constexpr qint64 kSlackMs = 1000;

} // namespace

SpaceDrives::SpaceDrives(Gather gather,
                         Folders folders,
                         core::StorageReader reader,
                         QObject *parent)
    : QObject(parent)
    , m_gather(std::move(gather))
    , m_folders(std::move(folders))
    , m_reader(std::move(reader))
    , m_clock(steadyMs)
{
    m_timer.setInterval(kEvery);
    connect(&m_timer, &QTimer::timeout, this, &SpaceDrives::readNow);
}

void SpaceDrives::setRunning(bool running)
{
    if (running == m_timer.isActive())
        return;
    if (running) {
        m_timer.start();
        readNow();
        return;
    }
    // A reading on its way goes on, and lands: opened again meanwhile, Space waits for it (#396).
    m_timer.stop();
}

void SpaceDrives::readNow()
{
    if (m_inFlight)
        return;
    if (m_everRead && m_clock() - m_lastAllAt + kSlackMs < qint64(kEvery.count()))
        return;
    readAll();
}

bool SpaceDrives::coversFolders() const
{
    if (!m_folders)
        return true;
    const QSet<QString> folders = m_folders();
    return std::all_of(folders.cbegin(), folders.cend(), [this](const QString &folder) {
        return m_known.contains(folder);
    });
}

bool SpaceDrives::isFresh() const
{
    return m_hasRead && m_everRead && m_clock() - m_lastAllAt < qint64(kEvery.count()) &&
           coversFolders();
}

void SpaceDrives::whenFresh(std::function<void(bool)> done)
{
    if (isFresh()) {
        done(true);
        return;
    }
    const quint64 wait = ++m_nextWait;
    m_waiting.insert(wait, std::move(done));
    QTimer::singleShot(m_waitLimit, this, [this, wait]() { // #396: a drive that hangs
        if (const std::function<void(bool)> late = m_waiting.take(wait))
            late(false);
    });
    if (!m_inFlight)
        readAll();
}

void SpaceDrives::serveWaiting(bool landed)
{
    if (m_waiting.isEmpty())
        return;
    if (landed ? coversFolders() : isFresh()) {
        answerWaiting();
        return;
    }
    if (!m_inFlight)
        readAll();
}

void SpaceDrives::answerWaiting()
{
    const QMap<quint64, std::function<void(bool)>> waiting = std::exchange(m_waiting, {});
    for (const std::function<void(bool)> &done : waiting)
        done(true);
}

void SpaceDrives::readAll()
{
    SpaceDrivesInput input = m_gather ? m_gather() : SpaceDrivesInput();
    if (!input.on) {
        forget();
        Q_EMIT readDone();
        // No server: nothing to read; the callers answer with what there is (elsewhere).
        answerWaiting();
        return;
    }
    if (m_onDisk >= kMostOnDisk) { // other servers', dropped: mounts that hang pile up no more
        m_inFlight = true;
        m_readAfter = true;
        return;
    }
    const QStringList folders = input.localOf.keys();
    read(folders, true, std::move(input));
}

void SpaceDrives::poll()
{
    if (!isRunning() || m_inFlight || m_onDisk >= kMostOnDisk || !m_hasRead || !m_folders)
        return;
    QStringList fresh;
    for (const QString &folder : m_folders()) {
        if (!m_known.contains(folder))
            fresh.append(folder);
    }
    if (fresh.isEmpty())
        return;
    SpaceDrivesInput input = m_gather ? m_gather() : SpaceDrivesInput();
    if (!input.on)
        return;
    read(fresh, false, std::move(input));
}

void SpaceDrives::read(const QStringList &folders, bool all, SpaceDrivesInput input)
{
    m_inFlight = true;
    ++m_onDisk;
    const quint64 generation = m_generation;
    const qint64 startedAt = m_clock();
    QPointer<SpaceDrives> self(this);
    QThreadPool::globalInstance()->start(
        [self, generation, startedAt, all, folders, reader = m_reader, input = std::move(input)]() {
            QHash<QString, core::StorageReading> readings;
            for (const QString &folder : folders) {
                const QString local = input.localOf.value(folder);
                // C52 S2: a folder the path map leaves out is never read (it would read as
                // whichever drive holds the same path here).
                readings.insert(
                    folder, local.isEmpty() || !reader ? core::StorageReading() : reader(local));
            }
            QCoreApplication *application = QCoreApplication::instance();
            if (application == nullptr)
                return;
            QMetaObject::invokeMethod(
                application,
                [self, generation, startedAt, all, readings, input]() {
                    if (self.isNull())
                        return;
                    --self->m_onDisk;
                    // Another server while it read: this answer is stale.
                    if (generation != self->m_generation) {
                        if (std::exchange(self->m_readAfter, false))
                            self->readAll();
                        return;
                    }
                    self->m_inFlight = false;
                    // Only one that lands counts for the minute, from its start (#396).
                    if (all) {
                        self->m_everRead = true;
                        self->m_lastAllAt = startedAt;
                    }
                    self->land(all, readings, input);
                    Q_EMIT self->readDone();
                    if (!self.isNull())
                        self->serveWaiting(all);
                },
                Qt::QueuedConnection);
        });
}

void SpaceDrives::land(bool all,
                       const QHash<QString, core::StorageReading> &readings,
                       const SpaceDrivesInput &input)
{
    QHash<QString, QString> driveOf = all ? QHash<QString, QString>() : m_driveOf;
    QHash<QString, core::StorageReading> drives =
        all ? QHash<QString, core::StorageReading>() : m_drives;
    if (all)
        m_known.clear();
    for (auto it = readings.constBegin(); it != readings.constEnd(); ++it) {
        m_known.insert(it.key());
        const core::StorageReading &reading = it.value();
        // C52 S2: only a folder that is itself here; a parent's drive is a guess.
        if (reading.valid && reading.exists && !reading.rootPath.isEmpty()) {
            driveOf.insert(it.key(), reading.rootPath);
            drives.insert(reading.rootPath, reading);
        } else {
            driveOf.remove(it.key());
        }
    }

    // Each drive's torrent bytes, as `omaseed space` sums them (C52 S2).
    QList<core::SpaceTorrent> torrents = input.torrents;
    for (core::SpaceTorrent &torrent : torrents)
        torrent.drive = driveOf.value(torrent.folder, core::TorrentFilterModel::elsewhereKey());
    const QHash<QString, qint64> torrentBytes = core::SpaceSums::driveTorrentBytes(torrents);

    QStringList roots;
    for (const QString &root : driveOf)
        if (!roots.contains(root))
            roots.append(root);
    std::sort(roots.begin(), roots.end(), [&torrentBytes](const QString &a, const QString &b) {
        const qint64 left = torrentBytes.value(a);
        const qint64 right = torrentBytes.value(b);
        return left != right ? left > right : a < b;
    });
    QVariantList list;
    QHash<QString, core::StorageReading> kept;
    for (const QString &root : std::as_const(roots)) {
        const core::StorageReading reading = drives.value(root);
        kept.insert(root, reading);
        const qint64 bytes = torrentBytes.value(root);
        list.append(QVariantMap{
            {QStringLiteral("root"), root},
            {QStringLiteral("fileSystem"), reading.fileSystem},
            {QStringLiteral("total"), reading.bytesTotal},
            {QStringLiteral("free"), reading.bytesFree},
            {QStringLiteral("torrentBytes"), bytes},
            {QStringLiteral("notTorrents"),
             core::SpaceSums::notTorrents(reading.bytesTotal, reading.bytesFree, bytes)},
        });
    }

    const bool changedAny = !m_hasRead || driveOf != m_driveOf || list != m_drivesList;
    m_hasRead = true;
    m_driveOf = std::move(driveOf);
    m_drives = std::move(kept);
    m_drivesList = std::move(list);
    if (changedAny)
        Q_EMIT changed();
}

void SpaceDrives::forget()
{
    ++m_generation;
    const bool dropped = std::exchange(m_inFlight, false);
    m_readAfter = false;
    m_everRead = false;
    m_known.clear();
    m_drives.clear();
    if (m_hasRead || !m_driveOf.isEmpty() || !m_drivesList.isEmpty()) {
        m_hasRead = false;
        m_driveOf.clear();
        m_drivesList.clear();
        Q_EMIT changed();
    }
    if (dropped)
        serveWaiting(false); // an agent still waits: read the new server's for it
}

} // namespace omaseed::app
