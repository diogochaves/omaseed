#pragma once

#include "core/AgentAnswers.hpp"
#include "core/DriveKind.hpp"
#include "core/engines/EngineKind.hpp"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <deque>
#include <optional>

namespace omaseed::core {

/// One reading of a drive's diskstats line (DECISIONS C60 BZ1), stamped with the time it was
/// read. The counters are cumulative since boot (DriveKind's DiskCounters); DriveWatch takes the
/// differences. `atMs` is the only clock DriveWatch knows: a test passes its own.
struct DriveSample
{
    qint64 atMs = 0;
    quint64 ioTicksMs = 0;
    quint64 writes = 0;         ///< writes completed
    quint64 sectorsWritten = 0; ///< 512-byte sectors
};

/// What omaseed has on a drive (C60 BZ1, BZ5's counts): its active torrents by kind.
struct DriveLoad
{
    int downloading = 0;      ///< downloading, queued ones too
    int checking = 0;         ///< checking or rechecking
    qint64 checkingBytes = 0; ///< the size those checks read
    int moving = 0;           ///< omaseed's moves to or from it
    int uploading = 0;        ///< seeding with an upload going
    /// What omaseed's torrents write there: their download speeds, summed. Against the drive's
    /// own writes it tells "something else on this machine" (#349, assumed: under a quarter).
    qint64 writingBytesPerSecond = 0;
};

/// A drive as DriveWatch last read it (BZ8's `drives[]` entry).
struct DriveReading
{
    QString folder; ///< the mount point as this machine sees it (BZ5: never the model)
    DriveKind::Kind kind = DriveKind::Kind::Unknown;
    /// Busy over the last 30 s, or over what exists of them while fewer have been read;
    /// empty before a second reading.
    std::optional<double> busy;
    double writesPerSecond = 0;
    qint64 bytesPerSecond = 0; ///< written, over the same span as busy
    bool saturated = false;    ///< BZ2, hard disks only
    qint64 saturatedSinceMs = -1;
    DriveLoad load;

    /// busy as the words show it, rounded down (so "90 %" is never shown below the edge).
    int busyPercent() const;
    /// MB/s as `--json`'s mbPerSecond: MiB, one decimal, as Format's sizes count.
    double mbPerSecond() const;
};

/// One way out (BZ8 `ways[]`): "queueing" with the suggested downloads at once, or
/// "stop-downloads" with the torrents it would stop.
struct SlowWay
{
    QString way;
    int count = 0;

    bool operator==(const SlowWay &) const = default;
};

/// What the window's card and `whySlow` say about a saturated drive (BZ5, BZ8).
struct WhySlow
{
    QString folder;
    int busy = 0;
    QString
        sentence; ///< "/data/archive is 98 % busy: 312 downloading at once, …; queueing is off."
    QString queueWords; ///< the card's queue line, in the engine's words; empty when unknown
    QString wayOut;     ///< the way out in one line
    QString figures;    ///< the dim line: "214 writes/s · 3.40 MB/s"
    bool somethingElse = false;
    QList<SlowWay> ways;
};

/// C60 BZ2: watches the hard disks under active torrents and calls one saturated from 90 %
/// busy over the last 30 s while something downloads or checks there; it clears after 60 s of
/// readings under 70 %, or at once when nothing downloads or checks there any more. Pure: the
/// app feeds it a sample and the load per drive every 5 s; it never reads a file or a clock.
class DriveWatch
{
public:
    static constexpr qint64 kWindowMs = 30000;  ///< BZ2: busy averaged over 30 s (six readings)
    static constexpr qint64 kClearMs = 60000;   ///< BZ2: a minute under kOffPercent clears it
    static constexpr qint64 kGapMs = 15000;     ///< a longer silence starts the history again
    static constexpr double kOnPercent = 90.0;  ///< BZ2
    static constexpr double kOffPercent = 70.0; ///< BZ2
    static constexpr int kSuggestedDownloads =
        15; ///< BZ8's suggested count: C54 QD5's "15 at a time" (#349)

    /// A reading of the drive under `folder`. A sample no later than the last is ignored; one
    /// after a long silence, or whose counters went back (a device that came again), starts
    /// the drive's history over.
    void observe(const QString &folder,
                 DriveKind::Kind kind,
                 const DriveSample &sample,
                 const DriveLoad &load);
    /// Forgets every drive not in `folders` (no active torrent there any more).
    void keepOnly(const QStringList &folders);
    void clear();

    /// Every drive watched, by folder.
    QList<DriveReading> drives() const;
    std::optional<DriveReading> drive(const QString &folder) const;
    /// The saturated drive with the highest busy, if any: the one the window and whySlow name.
    std::optional<DriveReading> slowest() const;

    /// BZ5's words for a reading on a server of `engine` with that queueing (C54 QD4; empty
    /// while the server is out of reach).
    static WhySlow whySlow(const DriveReading &reading,
                           EngineKind engine,
                           const std::optional<AgentAnswers::QueueingNow> &queueing);
    /// The queue's state in the engine's words; `card` adds what it means when queueing is
    /// off ("queueing is off: every torrent downloads at once").
    static QString queueWords(EngineKind engine,
                              const std::optional<AgentAnswers::QueueingNow> &queueing,
                              bool card = false);
    /// #349 (assumed): omaseed's torrents write under a quarter of what the drive writes, and
    /// no check or move of omaseed's runs there.
    static bool somethingElse(const DriveReading &reading);
    /// The dim line: "214 writes/s · 3.40 MB/s".
    static QString figures(const DriveReading &reading);

private:
    struct Watched
    {
        DriveReading reading;
        std::deque<DriveSample> samples;
        qint64 belowSinceMs = -1; ///< start of the run of readings under kOffPercent
    };

    static void measure(Watched &watched);

    QHash<QString, Watched> m_drives;
};

} // namespace omaseed::core
