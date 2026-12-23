#pragma once

// SeedLedger — what this server gave and took, kept over time (docs/22 §3).
//
// qBittorrent keeps running totals only: what each torrent uploaded since it was added, and
// what the server moved since it was installed (`alltime_ul` / `alltime_dl`). It has no
// history. omaseed is resident and polls all day, so the ledger turns those totals into a
// history: every observe() takes the new totals, subtracts the last ones and books the
// difference into buckets.
//
// Resolutions, all kept in one SQLite file per server:
//   seconds   the last hour, in memory only (sampleSpeed()), for the 1 h tide and the hero
//   minutes   48 h
//   hours     90 days
//   days      forever, the server's total and one row per torrent per day it uploaded
//
// Rules:
// - The first observation ever only sets the baseline; nothing is counted until the next.
// - A step backwards (qBittorrent reinstalled, its statistics lost, a crash that lost its
//   last minutes) starts a new baseline instead of counting as a loss.
// - Session totals (setSessionTotals()) go back at each start of the daemon. That poll books the
//   whole of the new session, or what the torrents' own totals gained if that is more: what was
//   given before the restart is only in those. The same when the new session has passed the old
//   total over a span omaseed did not see (#396).
// - Totals of 0 and 0 after totals that were not are no step backwards but a server that is
//   not ready: qBittorrent answers so between its start and its first statistics refresh.
//   That poll is left out whole, its torrents too, and the next one counts from the last
//   good one (#256).
// - A difference no link could carry in the time since the last poll (`maxBytesPerSecond`)
//   is not traffic: nothing of it is counted, the span is marked `gap` and the baseline
//   starts again (#256).
// - A ledger written before those two rules can hold an hour with the server's whole
//   all-time total in it. open() mends such hours and minutes (repair(), #256).
// - A torrent removed and added again (a new `addedOn` under the same hash) counts everything
//   it reports: those totals began from nothing when it was added.
// - A torrent missing from a poll keeps its baseline for `missingKept` seconds of this run, so
//   one that qBittorrent lists late still counts what it gave meanwhile.
// - A difference that spans more than `gapSeconds` (omaseed was closed, the server was away)
//   is exact in total but not in time: it is spread evenly over the span and every bucket it
//   touches is marked `gap`, so the tide can hatch it (docs/22 D7 a).
//
// Writes are buffered in memory and flushed in one transaction every `flushInterval` seconds
// of ledger time (and on flush()/close()), so a poll a second costs no disk write; a flush
// writes only the baselines that moved. Queries read the file and add what is still buffered.
// A crash loses no bytes: the file's baselines are those of its last flush, so the next run
// counts everything since then again, as a gap (exact in total, spread in time).
//
// Everything takes "now" as an argument (unix seconds) so tests can walk days in a loop.

#include <QDate>
#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace omaseed::core {

class SeedLedger
{
public:
    /// One torrent's running totals, as maindata reports them.
    struct TorrentTotals
    {
        QString hash;
        qint64 uploaded = 0;
        qint64 downloaded = 0;
        /// When qBittorrent added it (unix seconds; 0 unknown). A new value under the same
        /// hash means it was removed and added again, its totals starting from nothing.
        qint64 addedOn = 0;
    };

    /// One bucket of the tide: average bytes per second over the bucket.
    struct Point
    {
        qint64 start = 0; ///< unix seconds, the bucket's start
        double up = 0.0;
        double down = 0.0;
        bool gap = false;   ///< some of it was spread over a span omaseed did not see
        bool known = false; ///< false before the ledger began
    };

    /// One day of the year: bytes given, -1 before the ledger began.
    struct Day
    {
        QDate date;
        qint64 up = -1;
    };

    static constexpr qint64 gapSeconds = 90;
    static constexpr qint64 flushInterval = 300;
    static constexpr qint64 minutesKept = 48 * 3600;
    static constexpr qint64 hoursKept = 90 * 86400;
    static constexpr qint64 missingKept = 86400;
    /// #256: the most a server can move between two polls, per second of the span: 100 Gbit/s,
    /// some ten times the fastest link a torrent server sits on, so no real traffic is ever
    /// over it. A difference above it comes from a wrong reference, not from traffic.
    static constexpr qint64 maxBytesPerSecond = 12'500'000'000;
    /// The shortest span that bound is worked out for: two polls a second apart (or a clock
    /// that went back) are allowed what a minute could carry.
    static constexpr qint64 maxRateFloorSeconds = 60;
    /// #256, the repair at open: an hour or a minute is wrong when it holds more than
    /// `repairFactor` times what all the torrents gave that whole day, and more than
    /// `repairFloor` (100 GB), so a small day's busy hour is never touched.
    static constexpr qint64 repairFactor = 10;
    static constexpr qint64 repairFloor = 100'000'000'000;

    SeedLedger();
    ~SeedLedger();
    SeedLedger(const SeedLedger &) = delete;
    SeedLedger &operator=(const SeedLedger &) = delete;

    /// Opens (creating) the file at `path`, closing any open one first. A file that is not a
    /// ledger (damaged, or something else) is moved aside to `<path>.broken-<when>` and a new
    /// one started. False when SQLite cannot open it at all; the ledger then keeps working in
    /// memory only. A flush that cannot write (a full disk) keeps what it held and tries again
    /// at the next one.
    /// Every open mends the hours and minutes #256 booked wrong (see repair()).
    bool open(const QString &path);
    /// Flushes and closes. Safe to call twice.
    void close();
    bool isOpen() const;
    QString path() const { return m_path; }
    /// The SQL connection's name, so a test can make the disk refuse writes.
    QString connectionName() const { return m_connection; }

    /// `~/.local/share/omaseed/ledger/<serverId>.sqlite` ($XDG_DATA_HOME honoured).
    static QString defaultPath(const QString &serverId);

    /// The totals observe() is given began with the server's session (a Deluge's), not when it was
    /// installed: they start from 0 at each start of its daemon, each torrent's own do not.
    void setSessionTotals(bool on) { m_sessionTotals = on; }
    /// One poll: the server's all-time totals and every torrent's totals (the whole list:
    /// a torrent missing from it loses its baseline, so a later re-add starts afresh).
    void
    observe(qint64 now, qint64 allTimeUp, qint64 allTimeDown, const QList<TorrentTotals> &torrents);
    /// One poll given as what changed since the last one (#36): `changed` holds every torrent
    /// whose totals may have moved (new ones included), `removed` the ones gone; every other
    /// torrent is still there with the totals it had. Books exactly what observe() would with
    /// the whole list, at the cost of the change, not the library. Needs an observe() of the
    /// whole list first in this run (see wantsWholeList()).
    void observeChanges(qint64 now,
                        qint64 allTimeUp,
                        qint64 allTimeDown,
                        const QList<TorrentTotals> &changed,
                        const QStringList &removed);
    /// True until observe() has seen the whole list since open(): observeChanges() needs it.
    bool wantsWholeList() const { return !m_wholeSeen; }
    /// The speeds of this second (`up_info_speed`, `dl_info_speed`), kept for an hour.
    void sampleSpeed(qint64 now, qint64 up, qint64 down);

    /// Writes what is buffered. observe() calls it on its own every `flushInterval`.
    void flush(qint64 now);

    /// When the ledger began (unix seconds), 0 before the first observation.
    qint64 start() const { return m_start; }

    /// `count` buckets of `bucketSeconds` ending with the one that holds `now`, oldest first.
    /// Under 60 s buckets read the in-memory seconds, under an hour the minutes, under a day
    /// the hours, and days above.
    QList<Point> series(qint64 now, qint64 bucketSeconds, int count) const;
    /// The last `count` speed samples, oldest first, 0 where none was taken (the hero's 60 s).
    QList<qint64> recentUpload(qint64 now, int count) const;
    /// The same for download.
    QList<qint64> recentDownload(qint64 now, int count) const;
    /// Every day from `from` to `to`, inclusive.
    QList<Day> days(const QDate &from, const QDate &to) const;
    /// Everything booked since the ledger began: bytes given and taken (C25 K34: the all time
    /// of an engine that keeps none).
    struct Totals
    {
        qint64 up = 0;
        qint64 down = 0;
    };
    Totals totals() const;
    /// Bytes given by each torrent from `from` to `to`, inclusive.
    QHash<QString, qint64> torrentTotals(const QDate &from, const QDate &to) const;
    /// torrentTotals(day, day), kept in memory after the first read and booked into as polls
    /// come, so asking it every poll costs no query (#47: the widget's top seeders of today).
    const QHash<QString, qint64> &dayTotals(const QDate &day) const;
    /// Goes up whenever what a torrent gave may have changed (a poll booked some, a file was
    /// opened or closed, the demo year), so a reader can keep what it worked out until then.
    quint64 revision() const { return m_revision; }
    /// Each torrent's bytes per day from `from` to `to` (one entry per day, 0 where none).
    QHash<QString, QList<qint64>> torrentDays(const QDate &from, const QDate &to) const;
    /// Days in a row with any upload, ending today (or yesterday, while today is still 0).
    int streak(const QDate &today) const;
    /// The longest such run in the ledger.
    int longestStreak() const;

    /// Dev only (OMASEED_LEDGER_DEMO): when the ledger holds under two days, makes up a year
    /// of plausible history before now for `hashes`, so the console can be judged as it will
    /// look a year in. A typical day gives about `dayBytes` (0: 10 GB), so the made-up year
    /// fits the library it is shown with. Deterministic for a given `seed`.
    void fillDemo(qint64 now, const QStringList &hashes, qint64 dayBytes = 0, quint32 seed = 22);

private:
    struct Bucket
    {
        qint64 up = 0;
        qint64 down = 0;
        bool gap = false;
    };

    /// The server's totals of a poll, after its torrents: books what moved and moves on. `taken`
    /// is what all of them downloaded since their baselines.
    void finishPoll(qint64 now,
                    qint64 allTimeUp,
                    qint64 allTimeDown,
                    const QHash<QString, qint64> &perTorrent,
                    qint64 taken);
    void book(qint64 from,
              qint64 to,
              qint64 up,
              qint64 down,
              const QHash<QString, qint64> &perTorrent,
              qint64 now);
    void addTo(QMap<qint64, Bucket> &map, qint64 key, qint64 up, qint64 down, bool gap);
    /// #256: true for a poll whose totals are both 0 while the ledger's are not, or, for a first
    /// poll, while its torrents' are not (#396): the server is not ready. The poll is then dropped,
    /// and the next one must bring the whole list.
    bool notReady(qint64 allTimeUp, qint64 allTimeDown, const QList<TorrentTotals> &torrents);
    /// #396: a whole list that is not of the server the baselines are of.
    bool isAnotherServer(const QList<TorrentTotals> &torrents) const;
    /// The next totals are a baseline again; the span up to `now` is a gap.
    void beginAgain(qint64 now);
    /// The most that can have moved from `from` to `to` (maxBytesPerSecond).
    static qint64 mostBytes(qint64 from, qint64 to);
    /// Marks every bucket from `from` to `to` a gap, booking nothing.
    void markGap(qint64 from, qint64 to, qint64 now);
    QMap<qint64, Bucket> readBuckets(const QString &table, qint64 from, qint64 to) const;
    QMap<QDate, Bucket> readDays(const QDate &from, const QDate &to) const;
    void loadState();
    void prune(qint64 now);
    /// Drops what the minutes and hours keep no longer from what is still buffered, so a
    /// ledger that cannot write (memory only, a full disk) stays small.
    void prunePending(qint64 now);
    /// Forgets what is buffered: written, or another file's.
    void dropPending();
    /// Opens the connection and the schema; `broken` when the file is not a ledger.
    bool openFile(const QString &path, bool *broken);
    /// #256: mends the file's hours and minutes that hold what no hour could. A row is wrong
    /// when (a) it holds, up or down, more than maxBytesPerSecond could carry in its hour or
    /// its minute, or (b) its upload is over repairFloor and over repairFactor times its
    /// local day's per-torrent uploads (a day with none is judged by (a) alone). Neither
    /// looks at the totals the ledger last saw: a server that lost its statistics, or a
    /// session that began again, has those under what its real hours hold. A wrong row takes the
    /// mean of the nearest sound rows before and after it (the one there is; 0 with none) and is
    /// marked a gap. The day of a wrong hour gives up what the hour did, and is marked a gap;
    /// minutes, hours and days are each booked on their own, so a minute changes no other row. One
    /// transaction; torrent_days, baselines and meta are not written. Returns how many rows
    /// changed: 0 on a second open.
    int repair();
    bool saveMeta();

    QString m_connection;
    QString m_path;
    bool m_open = false;
    bool m_flushFailed = false; ///< the last flush could not write; said once, retried each time

    qint64 m_start = 0;
    qint64 m_lastTime = 0;
    qint64 m_lastUp = -1;
    qint64 m_lastDown = -1;
    struct Baseline
    {
        qint64 uploaded = 0;
        qint64 downloaded = 0;
        qint64 addedOn = 0;
        qint64 seen = -1; ///< last poll that listed it, -1 none yet in this run
    };
    QHash<QString, Baseline> m_baselines;
    /// Baselines that changed, and torrents that went away, since the last flush: a flush
    /// writes only those rows, not the whole library.
    QSet<QString> m_baselinesDirty;
    QSet<QString> m_baselinesGone;
    /// Baselines of torrents the last poll did not list, still in their `missingKept` grace.
    QSet<QString> m_missing;
    bool m_wholeSeen = false; ///< observe() has had the whole list since open()
    qint64 m_lastFlush = 0;

    QMap<qint64, Bucket> m_pendingMinutes;
    QMap<qint64, Bucket> m_pendingHours;
    QMap<QDate, Bucket> m_pendingDays;
    QHash<QPair<QDate, QString>, qint64> m_pendingTorrentDays;
    bool m_metaDirty = false;
    bool m_sessionTotals = false;

    struct Speed
    {
        qint64 t = 0;
        qint64 up = 0;
        qint64 down = 0;
    };
    QList<Speed> m_speeds; ///< the last hour, oldest first

    /// Booked into the kept day of dayTotals(), when it is `day`.
    void bookDayTotal(const QDate &day, const QString &hash, qint64 up);
    void dropDayTotals();
    quint64 m_revision = 0;
    mutable bool m_dayTotalsValid = false;
    mutable QDate m_dayTotalsDate;
    mutable QHash<QString, qint64> m_dayTotals;
};

} // namespace omaseed::core
