#include "core/SpaceSums.hpp"

#include "core/Torrent.hpp"
#include "core/TrackerModel.hpp"

#include <QSet>

#include <algorithm>

namespace omaseed::core::SpaceSums {

const QStringList &healths()
{
    static const QStringList words{QStringLiteral("wellSeeded"),
                                   QStringLiteral("thin"),
                                   QStringLiteral("alone"),
                                   QStringLiteral("notCounted"),
                                   QStringLiteral("unknown"),
                                   QStringLiteral("incomplete")};
    return words;
}

QString healthOf(double progress, int count, int seeders)
{
    if (progress < 1.0)
        return QStringLiteral("incomplete");
    if (count < 0)
        return QStringLiteral("unknown");
    // #317: 0 on a whole torrent means the tracker isn't counting them, who have it all: a
    // private tracker that dropped it, or a public one that gives no count. 1 is only them.
    if (count == 0)
        return QStringLiteral("notCounted");
    if (count == 1)
        return QStringLiteral("alone");
    if (count < seeders)
        return QStringLiteral("thin");
    return QStringLiteral("wellSeeded");
}

QString healthOf(const SpaceTorrent &torrent, int seeders)
{
    return healthOf(torrent.progress, torrent.seeders, seeders);
}

QString hintOf(const SpaceTorrent &torrent, const QString &health)
{
    if (health != QLatin1String("notCounted"))
        return {};
    return torrent.isPrivate ? QStringLiteral("replaced?") : QStringLiteral("no count");
}

QString keyOf(const SpaceTorrent &torrent, const QString &by)
{
    if (by == QLatin1String("folder"))
        return torrent.folder;
    if (by == QLatin1String("tracker"))
        return torrent.tracker;
    return torrent.drive;
}

QString contentKey(const SpaceTorrent &torrent)
{
    if (!torrent.contentPath.isEmpty())
        return torrent.contentPath;
    QString folder = torrent.folder;
    if (!folder.endsWith(QLatin1Char('/')))
        folder += QLatin1Char('/');
    return folder + torrent.name;
}

QHash<QString, QString> fallbackHosts(const TrackerModel &trackers)
{
    QHash<QString, QString> hostOf;
    for (const QString &host : trackers.hosts()) {
        if (host == QLatin1String("DHT") || host == QLatin1String("PeX") ||
            host == QLatin1String("LSD") || host == trackerlessKey())
            continue;
        for (const QString &hash : trackers.hashesFor(host)) {
            if (!hostOf.contains(hash))
                hostOf.insert(hash, host);
        }
    }
    return hostOf;
}

QString trackerOf(const Torrent &torrent, const QHash<QString, QString> &hostFallback)
{
    return !torrent.tracker.trimmed().isEmpty()
               ? torrent.trackerHostKey()
               : hostFallback.value(torrent.hash, trackerlessKey());
}

QHash<QString, qint64> driveTorrentBytes(const QList<SpaceTorrent> &torrents)
{
    QHash<QString, qint64> bytes;
    QSet<QString> seen;
    for (const SpaceTorrent &torrent : torrents) {
        const QString content = torrent.drive + QLatin1Char('\n') + contentKey(torrent);
        if (seen.contains(content))
            continue;
        seen.insert(content);
        bytes[torrent.drive] += torrent.completed;
    }
    return bytes;
}

qint64 notTorrents(qint64 bytesTotal, qint64 bytesFree, qint64 torrentBytes)
{
    const qint64 used = std::max<qint64>(0, bytesTotal - bytesFree);
    return std::max<qint64>(0, used - torrentBytes);
}

void Sums::add(qint64 size, qint64 completed, bool isPrivate, const QString &health)
{
    ++count;
    bytes += size;
    onDisk += completed;
    if (isPrivate)
        ++privateCount;
    auto &slot = byHealth[health];
    ++slot.first;
    slot.second += size;
}

QJsonObject Sums::json() const
{
    QJsonObject health;
    for (const QString &word : healths()) {
        const auto slot = byHealth.value(word);
        health.insert(word,
                      QJsonObject{{QStringLiteral("count"), slot.first},
                                  {QStringLiteral("bytes"), slot.second}});
    }
    return QJsonObject{{QStringLiteral("count"), count},
                       {QStringLiteral("bytes"), bytes},
                       {QStringLiteral("onDisk"), onDisk},
                       {QStringLiteral("private"), privateCount},
                       {QStringLiteral("health"), health}};
}

QVariantMap Sums::healthMap() const
{
    QVariantMap health;
    for (const QString &word : healths()) {
        const auto slot = byHealth.value(word);
        health.insert(word,
                      QVariantMap{{QStringLiteral("count"), slot.first},
                                  {QStringLiteral("bytes"), slot.second}});
    }
    return health;
}

} // namespace omaseed::core::SpaceSums
