#pragma once

// SpaceSums — the sums behind `omaseed space` (DECISIONS C52) and the window's Space (C58 SB10,
// SB11): how a torrent's swarm stands, which tracker it sits under, where its files are, and a
// group's bytes and counts split by health. One code for both, so the window's groups add up to
// what an agent reads, byte for byte. Pure Qt Core.

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <utility>

namespace omaseed::core {

struct Torrent;
class TrackerModel;

/// One torrent, as space reads it.
struct SpaceTorrent
{
    QString hash;
    QString name;
    QString folder;      ///< its save path, as the server says it
    QString contentPath; ///< as the server says it; "" falls back to the folder and name
    QString tracker;     ///< the host it is grouped under (trackerOf()), or "trackerless"
    QString drive;       ///< a drive's root, or "elsewhere"
    qint64 size = 0;     ///< bytes of the selected files
    qint64 completed = 0;
    double progress = 0.0;
    int seeders = -1; ///< seeds in the swarm (num_complete); below 0 unknown
    bool isPrivate = false;
    qint64 seedingTime = 0; ///< seconds
    double ratio = 0.0;
};

namespace SpaceSums {

/// The six healths, in their order (C52 S4, S7).
const QStringList &healths();

/// How a swarm stands against `seeders` (C52): "incomplete" until it is whole (`progress` under
/// 1), then "unknown" (no count, `count` below 0), "notCounted" (0: the tracker isn't counting
/// them, #317), "alone" (1: only you), "thin" (under `seeders`) or "wellSeeded".
QString healthOf(double progress, int count, int seeders);
QString healthOf(const SpaceTorrent &torrent, int seeders);

/// A `--group` row's guess for `health` (#317): a private notCounted torrent "replaced?" (the
/// tracker most likely dropped it), a public one "no count" (its swarm unknown, likely alive);
/// "" for every other health.
QString hintOf(const SpaceTorrent &torrent, const QString &health);

/// A torrent's group key `by` "folder", "tracker" or (anything else) "drive".
QString keyOf(const SpaceTorrent &torrent, const QString &by);

/// Where a torrent's files are, as a key that two torrents seeding the same files share.
QString contentKey(const SpaceTorrent &torrent);

/// C52 S3's fallback: for each torrent hash, the first real host (not DHT, PeX, LSD or
/// trackerless) that lists it, in the rail's order (`trackers.hosts()`).
QHash<QString, QString> fallbackHosts(const TrackerModel &trackers);

/// C52 S3: the host a torrent sits under: its current tracker's, else `hostFallback`'s (made
/// by fallbackHosts()), else trackerless.
QString trackerOf(const Torrent &torrent, const QHash<QString, QString> &hostFallback);

/// C52 S2: each drive's torrent bytes (what is on disk, `completed`), by `drive`, each content
/// path counted once on a drive (a cross-seed shares its files).
QHash<QString, qint64> driveTorrentBytes(const QList<SpaceTorrent> &torrents);

/// C52 S2: what on a drive no torrent owns: its used bytes less its torrents', never below 0.
qint64 notTorrents(qint64 bytesTotal, qint64 bytesFree, qint64 torrentBytes);

/// A group's sums as they build up: bytes and counts, whole and by health.
struct Sums
{
    int count = 0;
    qint64 bytes = 0;
    qint64 onDisk = 0;
    int privateCount = 0;
    QHash<QString, std::pair<int, qint64>> byHealth;

    void add(qint64 size, qint64 completed, bool isPrivate, const QString &health);
    void add(const SpaceTorrent &torrent, const QString &health)
    {
        add(torrent.size, torrent.completed, torrent.isPrivate, health);
    }

    /// `{count, bytes, onDisk, private, health: {word: {count, bytes}}}`, as space says it.
    QJsonObject json() const;
    /// The health split alone, `{word: {count, bytes}}` for every word, for QML.
    QVariantMap healthMap() const;
};

} // namespace SpaceSums
} // namespace omaseed::core
