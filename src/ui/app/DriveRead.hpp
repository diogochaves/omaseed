#pragma once

// DriveRead — DECISIONS C60 BZ1's wiring: every 5 s while a server is current and omaseed sees
// its disks, the drives under the active torrents' folders are found (core::DriveKind) and
// their diskstats lines read off the main thread, then core::DriveWatch is fed a sample and the
// load per drive. App gathers what is active (AppDrives.cpp) and shows `drives` and `slowDrive`.
// BZ4: it notifies nothing and writes nothing; the window and `status` only read it.

#include "core/AgentAnswers.hpp"
#include "core/DriveKind.hpp"
#include "core/DriveWatch.hpp"
#include "core/engines/EngineKind.hpp"

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <chrono>
#include <functional>
#include <optional>

namespace omaseed::app {

/// One torrent's part in a drive's load (C60 BZ1, BZ5's counts), at a folder on this machine.
struct DriveUse
{
    enum class Role {
        Downloading, ///< downloading, queued ones too
        Checking,    ///< checking or rechecking
        Moving,      ///< omaseed's move to or from it (both ends), or the engine's own move
        Uploading,   ///< seeding with an upload going
    };

    QString hash;
    QString local; ///< the folder as this machine sees it (after the path map)
    Role role = Role::Downloading;
    qint64 bytes = 0;   ///< Checking: the size the check reads
    qint64 dlspeed = 0; ///< Downloading: what it writes there
};

/// What App hands DriveRead for one read.
struct DriveInput
{
    /// A server is current and omaseed sees its disks (FreeSpaceProbe::seesServerDisks):
    /// otherwise nothing is read and every drive is forgotten (BZ1: never a server whose disks
    /// omaseed can't see).
    bool on = false;
    core::EngineKind engine = core::EngineKind::Unknown;
    std::optional<core::AgentAnswers::QueueingNow> queueing;
    QList<DriveUse> uses;
    /// The server's default save folder as this machine sees it, "" when unknown: BZ7 asks
    /// whether its drive is the saturated one. It adds no load of its own.
    QString defaultFolder;
};

class DriveRead : public QObject
{
    Q_OBJECT

public:
    using Gather = std::function<DriveInput()>;
    /// Milliseconds on a steady clock; only differences matter (DriveSample::atMs).
    using Clock = std::function<qint64()>;

    static constexpr std::chrono::milliseconds kEvery{5000}; ///< BZ1: every 5 s

    explicit DriveRead(Gather gather, QObject *parent = nullptr);

    /// Reads every kEvery while `running`; stopping forgets every drive.
    void setRunning(bool running);
    bool isRunning() const { return m_timer.isActive(); }

    /// Tests: a fixture sysfs, mountinfo and diskstats, their own clock and interval.
    void setSources(core::DriveKind::Sources sources) { m_sources = std::move(sources); }
    void setClock(Clock clock) { m_clock = std::move(clock); }
    void setInterval(std::chrono::milliseconds every) { m_timer.setInterval(every); }

    /// One read now (the timer's tick). Skipped while one is still on its way.
    void readNow();
    /// A read is on its way (readNow would be skipped).
    bool isReading() const { return m_inFlight; }

    const core::DriveWatch &watch() const { return m_watch; }
    /// BZ8's `drives[]` as the window reads it: one map per drive (folder, kind, busy -1 before
    /// a second reading, writesPerSecond, mbPerSecond, saturated, downloading, checking,
    /// checkingBytes, moving, uploading).
    QVariantList drives() const { return m_drivesList; }
    /// The saturated drive the window names (DriveWatch::slowest), empty when none: folder,
    /// busy, sentence, queueWords, wayOut, figures (the dim line), somethingElse, the counts,
    /// `hashes` (its downloading torrents, for "show the N", BZ6) and ways [{way, count}].
    QVariantMap slowDrive() const { return m_slow; }
    /// The slowest drive's words, for `status` (BZ8's whySlow); empty when none is saturated.
    std::optional<core::WhySlow> whySlow() const;
    /// The torrents downloading on the drive under `folder` (a mount point), at the last read.
    QStringList downloadingOn(const QString &folder) const { return m_downloading.value(folder); }
    /// The drive (its mount point) the last read found under a local folder, "" when none.
    QString driveOf(const QString &local) const { return m_driveOf.value(local); }
    /// C60 BZ7: the drive under the default save folder (DriveInput::defaultFolder) as the last
    /// read measured it, when it is one of the drives watched (an active torrent there).
    std::optional<core::DriveReading> defaultDrive() const;

Q_SIGNALS:
    /// `drives` or `slowDrive` changed.
    void changed();
    /// A read landed (whether or not anything changed): tests wait on it.
    void readDone();

private:
    struct Found
    {
        QHash<QString, core::DriveKind::Drive> drives; ///< local folder → its drive
        QHash<QString, core::DiskCounters> counters;   ///< stats device → its line
        QString defaultMount; ///< the default save folder's drive, "" when none is known
    };

    void land(const DriveInput &input, qint64 atMs, const Found &found);
    void publish();
    void forget();

    Gather m_gather;
    Clock m_clock;
    core::DriveKind::Sources m_sources;
    QTimer m_timer;
    bool m_inFlight = false;
    quint64 m_generation = 0;

    core::DriveWatch m_watch;
    core::EngineKind m_engine = core::EngineKind::Unknown;
    std::optional<core::AgentAnswers::QueueingNow> m_queueing;
    QHash<QString, QStringList> m_downloading;
    QHash<QString, QString> m_driveOf;
    QString m_defaultMount;
    QVariantList m_drivesList;
    QVariantMap m_slow;
};

} // namespace omaseed::app
