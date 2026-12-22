// App's #168 block (board 46 H3–H4, DECISIONS C24): which display shows the library in the
// rail's scope, remembered per scope (core/LibraryDisplays) in state.json's `displays`, and the
// grouping of `filtered` that display wants: the rows under the five questions, space by folder
// (board 51 D12 a), the table none. The declarations sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/LibraryDisplays.hpp"
#include "core/SharedData.hpp"
#include "core/StallProbe.hpp"
#include "core/StateFile.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentFilterModel.hpp"
#include "core/TorrentModel.hpp"

#include <QFile>

namespace omaseed::app {

using core::LibraryDisplays;
using core::TorrentFilterModel;

namespace {

const QString kDisplaysKey = QStringLiteral("displays");

/// The demo's drives: made up from the folder's first part ("/data"), no disk read. A demo
/// never reads this machine's disks.
core::StorageReading demoReading(const QString &local)
{
    core::StorageReading reading;
    const qsizetype second = local.indexOf(QLatin1Char('/'), 1);
    reading.valid = true;
    reading.exists = true;
    reading.rootPath = second > 0 ? local.left(second) : local;
    reading.fileSystem = QStringLiteral("ext4");
    reading.bytesTotal = 8LL * 1000 * 1000 * 1000 * 1000;
    reading.bytesFree = 1400LL * 1000 * 1000 * 1000;
    return reading;
}

} // namespace

void App::readDisplays()
{
    // H4: rows for a new install, the table for one made before this build (#168 assumed 3).
    // Decided from state.json as this run finds it, and written when a real run starts
    // (start()) or with the first thing this run writes there (writeStateSection()), so it
    // never flips. An App that writes nothing (a demo, a test) leaves no state.json (APP-16).
    const QJsonObject saved = stateSection(kDisplaysKey);
    if (saved.isEmpty()) {
        const bool exists = QFile::exists(core::StateFile::path());
        const bool existing = LibraryDisplays::isExistingInstall(
            exists ? core::StateFile::read() : QJsonObject(), exists);
        m_displays = LibraryDisplays(LibraryDisplays::initialLibrary(existing));
        m_displaysUnsaved = true;
    } else {
        m_displays = LibraryDisplays::fromJson(saved, QStringLiteral("table"));
        // #288 build call 6: a section that still says the library's (v0.27.x wrote it, the
        // migration has read it) goes with the run's first write without it (saveDisplays).
        m_displaysUnsaved = saved.contains(QLatin1String("library"));
    }
    // The walks pick their display explicitly (scripts/dev): every scope starts on it.
    const QString forced = LibraryDisplays::canonical(qEnvironmentVariable("OMASEED_DISPLAY"));
    if (LibraryDisplays::isName(forced)) {
        // It pins the display, not what space groups by or paints (C58 SB1, SB3): those are
        // kept.
        const QString by = m_displays.spaceBy();
        const QString paint = m_displays.spacePaint();
        m_displays = LibraryDisplays(forced);
        m_displays.setSpaceBy(by);
        m_displays.setSpacePaint(paint);
        m_displaysUnsaved = true;
    }
}

void App::setUpLibraryDisplays()
{
    readDisplays();

    connect(m_filtered, &TorrentFilterModel::questionChanged, this, &App::updateDisplay);
    connect(m_filtered, &TorrentFilterModel::categoryChanged, this, &App::updateDisplay);
    connect(m_filtered, &TorrentFilterModel::tagChanged, this, &App::updateDisplay);
    connect(m_filtered, &TorrentFilterModel::trackerChanged, this, &App::updateDisplay);
    connect(m_filtered, &TorrentFilterModel::folderChanged, this, &App::updateDisplay);
    connect(m_filtered, &TorrentFilterModel::onlyHashesChanged, this, &App::updateDisplay);

    // C58 SB8: the drives under the save folders, read on a worker while Space shows by drive.
    m_spaceDrives = new SpaceDrives(
        [this]() { return spaceDrivesInput(); },
        [this]() {
            QSet<QString> folders;
            const core::TorrentModel *torrents = m_engine->torrents();
            for (int row = 0; row < torrents->count(); ++row)
                folders.insert(core::SharedData::normalize(torrents->torrentAt(row).savePath));
            return folders;
        },
        core::FreeSpaceProbe::readLocal,
        this);
    connect(m_spaceDrives, &SpaceDrives::changed, this, [this]() {
        m_filtered->setDriveOf(m_spaceDrives->driveOf());
        applySpaceBy();
        Q_EMIT spaceByChanged();
    });
    connect(this, &App::serverChanged, this, [this]() {
        // Another server's drives are not this one's; a demo's are made up (no disk read).
        if (m_server.id != m_spaceDrivesServerId) {
            m_spaceDrivesServerId = m_server.id;
            m_spaceDrives->setRunning(false);
            m_spaceDrives->forget();
        }
        m_spaceDrives->setReader(m_demoMode ? core::StorageReader(demoReading)
                                            : core::StorageReader(core::FreeSpaceProbe::readLocal));
        applySpaceBy();
    });
    connect(m_engine, &core::SyncEngine::synced, this, [this]() {
        if (m_spaceDrives->isRunning())
            m_spaceDrives->poll();
    });
    updateDisplay();
}

void App::setSpaceBy(const QString &by)
{
    if (!m_displays.setSpaceBy(by))
        return;
    saveDisplays();
    applySpaceBy();
    core::StallProbe::note("spaceBy"); // #314: a regrouping redraws the map
    Q_EMIT spaceByChanged();
}

void App::cycleSpaceBy()
{
    const QStringList names = LibraryDisplays::spaceByNames();
    setSpaceBy(names.at((names.indexOf(m_displays.spaceBy()) + 1) % names.size()));
}

void App::setSpacePaint(const QString &paint)
{
    if (!m_displays.setSpacePaint(paint))
        return;
    saveDisplays();
    Q_EMIT spacePaintChanged();
}

void App::flipSpacePaint()
{
    setSpacePaint(m_displays.spacePaint() == QLatin1String("health") ? QStringLiteral("state")
                                                                     : QStringLiteral("health"));
}

bool App::spaceDrivesReading() const
{
    return m_displays.spaceBy() == QLatin1String("drive") && !m_spaceDrives->hasRead();
}

QVariantList App::spaceDrivesList() const
{
    return m_spaceDrives->drives();
}

void App::applySpaceBy()
{
    const QString by = m_displays.spaceBy();
    const bool drive = by == QLatin1String("drive");
    // SB8: read only while Space shows by drive, and only a server's (or the demo's).
    if (m_spaceDrives != nullptr)
        m_spaceDrives->setRunning(drive && m_display == QLatin1String("space") && m_hasServer);
    // Before the first reading, by folder ("reading drives…" in the map's line).
    m_filtered->setSpaceBy(drive ? (m_spaceDrives != nullptr && m_spaceDrives->hasRead()
                                        ? TorrentFilterModel::SpaceByDrive
                                        : TorrentFilterModel::SpaceByFolder)
                           : by == QLatin1String("tracker") ? TorrentFilterModel::SpaceByTracker
                                                            : TorrentFilterModel::SpaceByFolder);
}

SpaceDrivesInput App::spaceDrivesInput() const
{
    SpaceDrivesInput input;
    input.on = m_hasServer;
    if (!input.on)
        return input;
    const core::TorrentModel *torrents = m_engine->torrents();
    input.torrents.reserve(torrents->count());
    for (int row = 0; row < torrents->count(); ++row) {
        const core::Torrent &torrent = torrents->torrentAt(row);
        core::SpaceTorrent out;
        out.hash = torrent.hash;
        out.name = torrent.name;
        out.folder = core::SharedData::normalize(torrent.savePath);
        out.contentPath = torrent.contentPath;
        out.size = torrent.size;
        out.completed = torrent.completed;
        // C52 S2: after the path map; mapContentPathToLocal() reads no disk.
        if (!input.localOf.contains(out.folder))
            input.localOf.insert(out.folder, mapContentPathToLocal(out.folder));
        input.torrents.append(out);
    }
    return input;
}

void App::updateDisplay()
{
    const QString scope = LibraryDisplays::scopeKey(m_filtered->question(),
                                                    m_filtered->category(),
                                                    m_filtered->tag(),
                                                    m_filtered->tracker(),
                                                    m_filtered->folder());
    // #168 assumed 5: a move's torrents on show are its step column's list.
    const QString display =
        m_filtered->onlyHashes().isEmpty() ? m_displays.displayFor(scope) : QStringLiteral("table");
    // C58 SB1: the grouping inside Space before Space itself, so entering it sorts once.
    applySpaceBy();
    m_filtered->setGroupBy(display == QLatin1String("rows")    ? TorrentFilterModel::ByQuestion
                           : display == QLatin1String("space") ? TorrentFilterModel::BySpace
                                                               : TorrentFilterModel::NoGroups);
    if (scope == m_displayScope && display == m_display)
        return;
    m_displayScope = scope;
    m_display = display;
    applySpaceBy();
    core::StallProbe::note("display"); // #314: a display switch rebuilds the list's face
    Q_EMIT displayChanged();
}

void App::setDisplay(const QString &display)
{
    if (!m_filtered->onlyHashes().isEmpty() || !m_displays.set(m_displayScope, display))
        return;
    // DECISIONS C49: the library's display is the layout's (`library.display`); each other
    // scope's stays in state.json's `displays` (LY6 a).
    if (m_displayScope == LibraryDisplays::libraryKey())
        m_layout->set(QStringLiteral("library.display"), m_displays.library());
    saveDisplays();
    updateDisplay();
}

QString App::displayFor(const QString &scopeKey) const
{
    return m_displays.displayFor(scopeKey);
}

void App::resetDisplays(bool existingInstall)
{
    m_displays = LibraryDisplays(LibraryDisplays::initialLibrary(existingInstall));
    m_layout->set(QStringLiteral("library.display"), m_displays.library());
    saveDisplays();
    updateDisplay();
    applySpaceBy();
    Q_EMIT spaceByChanged();
    Q_EMIT spacePaintChanged();
}

void App::saveDisplays()
{
    m_displaysUnsaved = false;
    // DECISIONS C49 LY6 a: the library's display is the layout's (`library.display`); the
    // section's `library`, written beside it during v0.27.x for an older omaseed, is not from
    // v0.28.0 (#288 build call 6): only the migration reads it.
    QJsonObject displays = m_displays.toJson();
    displays.remove(QStringLiteral("library"));
    writeStateSection(kDisplaysKey, displays);
}

void App::saveDisplaysFirst()
{
    if (m_displaysUnsaved && !m_demoMode)
        saveDisplays();
}

} // namespace omaseed::app
