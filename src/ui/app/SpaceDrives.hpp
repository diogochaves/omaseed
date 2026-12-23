#pragma once

// SpaceDrives — Space by drive's reading (DECISIONS C58 SB8, SB11; C52 S2's drives): the drive
// under each save folder, read off the main thread (a folder's stat(2) can hang on a sleeping
// drive or a mount that went away) at most once a minute, and only while Space shows by drive.
// A folder is mapped through the server's path map first and read only when it is here, so a
// container's `/downloads` with no map is the drive `elsewhere`, never the root drive. A folder
// new since the last reading (a torrent added to it) is read alone at the next poll. App feeds
// the filter model's driveOf() from it; its drives() list is the drive's second line (SB8).
// `omaseed space` reads its drives from here too (C52, amended in #315 step 3): the last
// reading when it is under a minute old, else a reading on the worker, never a stat on the UI
// thread.

#include "core/FreeSpace.hpp"
#include "core/SpaceSums.hpp"

#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include <chrono>
#include <functional>

namespace omaseed::app {

/// What App hands SpaceDrives for one reading.
struct SpaceDrivesInput
{
    /// A server is current: otherwise nothing is read and every drive is forgotten.
    bool on = false;
    /// Each save folder (as SharedData::normalize() writes the server's) → where this machine
    /// finds it after the path map; "" when the map leaves it out (then it is elsewhere).
    QHash<QString, QString> localOf;
    /// The torrents, for each drive's torrent bytes (folder normalised, name, contentPath,
    /// completed); their `drive` is filled here.
    QList<core::SpaceTorrent> torrents;
};

class SpaceDrives : public QObject
{
    Q_OBJECT

public:
    using Gather = std::function<SpaceDrivesInput()>;
    /// The save folders now (normalised), for the poll's look for new ones: cheap, no disk.
    using Folders = std::function<QSet<QString>()>;
    /// Milliseconds on a steady clock; only differences matter.
    using Clock = std::function<qint64()>;

    static constexpr std::chrono::milliseconds kEvery{60000}; ///< SB8: at most once a minute
    /// How long whenFresh() waits for a drive: a sleeping disk wakes within it, and it ends well
    /// before `omaseed space` stops waiting (AgentWords::kReplyTimeoutMs).
    static constexpr std::chrono::milliseconds kWaitLimit{10000};
    /// Readings on the pool at once, dropped ones too: one that hangs leaves the next server its
    /// own (#396).
    static constexpr int kMostOnDisk = 2;

    SpaceDrives(Gather gather,
                Folders folders,
                core::StorageReader reader = core::FreeSpaceProbe::readLocal,
                QObject *parent = nullptr);

    /// Reads now unless a reading is under a minute old, then every minute, while `running`.
    /// Stopping keeps what was read, and lets a reading on its way land.
    void setRunning(bool running);
    bool isRunning() const { return m_timer.isActive(); }

    /// Tests: their own clock and reader.
    void setClock(Clock clock) { m_clock = std::move(clock); }
    void setReader(core::StorageReader reader) { m_reader = std::move(reader); }
    void setWaitLimit(std::chrono::milliseconds limit) { m_waitLimit = limit; }

    /// A poll landed: while running, the folders no reading has seen yet are read, alone.
    void poll();
    /// Every folder read again now, if the last whole reading is a minute old (the timer's
    /// tick); skipped while a reading is on its way.
    void readNow();
    /// Forgets every drive (another server), and drops a reading on its way.
    void forget();

    /// The drives are under a minute old and every save folder now has been read.
    bool isFresh() const;
    /// Calls `done` on this thread once the drives are fresh: at once when they are, else after
    /// a whole reading on the worker, whether or not Space shows by drive (`omaseed space`).
    /// `fresh` false: a drive didn't answer in kWaitLimit, and there is only what was read before.
    void whenFresh(std::function<void(bool fresh)> done);

    /// A reading is on its way, or waits for one of two forgotten servers' to end.
    bool isReading() const { return m_inFlight; }
    /// A reading has landed since the last forget(): before it, Space groups by folder.
    bool hasRead() const { return m_hasRead; }
    /// Each folder read whose drive this machine sees → the drive's mount point; a folder
    /// missing from it is elsewhere.
    QHash<QString, QString> driveOf() const { return m_driveOf; }
    /// SB8's drives, the most torrent bytes first: `[{root, fileSystem, total, free,
    /// torrentBytes, notTorrents}]` (C52 S2's sums, core/SpaceSums).
    QVariantList drives() const { return m_drivesList; }
    /// Each drive in driveOf(), as read, by mount point.
    QHash<QString, core::StorageReading> readings() const { return m_drives; }

Q_SIGNALS:
    /// driveOf, drives or hasRead changed.
    void changed();
    /// A reading landed (whether or not anything changed): tests wait on it.
    void readDone();

private:
    /// Reads `folders` on the pool; `all` is a whole reading (the minute's).
    void read(const QStringList &folders, bool all, SpaceDrivesInput input);
    /// A whole reading now, whatever its age.
    void readAll();
    /// Every save folder now has been read.
    bool coversFolders() const;
    /// Answers whenFresh()'s callers if the drives are fresh (`landed`: a whole reading just
    /// landed, fresh however long it took), else starts a reading for them.
    void serveWaiting(bool landed);
    /// Answers every one of whenFresh()'s callers.
    void answerWaiting();
    void land(bool all,
              const QHash<QString, core::StorageReading> &readings,
              const SpaceDrivesInput &input);

    Gather m_gather;
    Folders m_folders;
    core::StorageReader m_reader;
    Clock m_clock;
    QTimer m_timer;
    std::chrono::milliseconds m_waitLimit = kWaitLimit;
    bool m_inFlight = false;
    int m_onDisk = 0;         ///< readings on the pool, dropped ones too: kMostOnDisk at most
    bool m_readAfter = false; ///< a whole reading waits for one of them to end
    bool m_hasRead = false;
    bool m_everRead = false; ///< m_lastAllAt means something
    quint64 m_generation = 0;
    qint64 m_lastAllAt = 0;
    QSet<QString> m_known; ///< every folder a reading has seen
    QHash<QString, QString> m_driveOf;
    QHash<QString, core::StorageReading> m_drives; ///< by mount point
    QVariantList m_drivesList;
    QMap<quint64, std::function<void(bool)>> m_waiting; ///< whenFresh()'s callers
    quint64 m_nextWait = 0;
};

} // namespace omaseed::app
