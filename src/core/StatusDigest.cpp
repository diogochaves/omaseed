#include "core/StatusDigest.hpp"

#include "core/TorrentModel.hpp"

#include <QJsonValue>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace omaseed::core::StatusDigest {

qint64 roundSignificant(qint64 value, int figures)
{
    if (value == 0)
        return 0;
    const bool negative = value < 0;
    const qint64 magnitude = negative ? -value : value;
    qint64 limit = 1;
    for (int i = 0; i < figures; ++i)
        limit *= 10;
    // The power of ten below the last figure kept; half up at the first figure dropped.
    qint64 factor = 1;
    while (magnitude / factor >= limit)
        factor *= 10;
    const qint64 rounded = (magnitude + factor / 2) / factor * factor;
    return negative ? -rounded : rounded;
}

QList<Torrent> torrentsOf(const TorrentModel &model)
{
    QList<Torrent> rows;
    rows.reserve(model.count());
    for (int row = 0; row < model.count(); ++row)
        rows.append(model.torrentAt(row));
    return rows;
}

// --- RatioMilestones -------------------------------------------------------------------------

QList<int> milestonesBetween(double before, double after)
{
    QList<int> passed;
    for (const int mark : {1, 2, 5}) {
        if (before < mark && after >= mark)
            passed.append(mark);
    }
    return passed;
}

QList<RatioMilestones::Crossing> RatioMilestones::observe(const QList<Torrent> &torrents)
{
    QList<Crossing> crossings;
    QHash<QString, double> next;
    next.reserve(torrents.size());
    for (const Torrent &torrent : torrents) {
        const auto it = m_ratios.constFind(torrent.hash);
        if (it != m_ratios.constEnd() && std::isinf(torrent.ratio)) {
            next.insert(torrent.hash, it.value()); // nothing to divide by, for now
            continue;
        }
        next.insert(torrent.hash, torrent.ratio);
        if (it == m_ratios.constEnd())
            continue;
        for (const int mark : milestonesBetween(it.value(), torrent.ratio))
            crossings.append(Crossing{torrent.hash, mark});
    }
    m_ratios = std::move(next);
    return crossings;
}

QList<RatioMilestones::Crossing> RatioMilestones::observeChanges(const QList<Torrent> &changed,
                                                                 const QStringList &removed)
{
    // Removed and added again in one poll: still listed, so observe() would compare it with
    // the ratio it had.
    if (!removed.isEmpty()) {
        QSet<QString> listed;
        for (const Torrent &torrent : changed)
            listed.insert(torrent.hash);
        for (const QString &hash : removed) {
            if (!listed.contains(hash))
                m_ratios.remove(hash);
        }
    }
    QList<Crossing> crossings;
    for (const Torrent &torrent : changed) {
        const auto it = m_ratios.find(torrent.hash);
        if (it == m_ratios.end()) {
            m_ratios.insert(torrent.hash, torrent.ratio);
            continue;
        }
        if (std::isinf(torrent.ratio))
            continue; // as in observe()
        for (const int mark : milestonesBetween(it.value(), torrent.ratio))
            crossings.append(Crossing{torrent.hash, mark});
        it.value() = torrent.ratio;
    }
    return crossings;
}

// --- recent ----------------------------------------------------------------------------------

QJsonArray pushRecent(const QJsonArray &recent, const QJsonObject &entry, int limit)
{
    const auto sameAs = [&entry](const QJsonObject &other) {
        if (other.value(QStringLiteral("hash")) != entry.value(QStringLiteral("hash")) ||
            other.value(QStringLiteral("kind")) != entry.value(QStringLiteral("kind")))
            return false;
        return entry.value(QStringLiteral("kind")).toString() != QLatin1String("milestone") ||
               other.value(QStringLiteral("ratio")) == entry.value(QStringLiteral("ratio"));
    };
    QJsonArray next{entry};
    for (const QJsonValue &value : recent) {
        if (next.size() >= limit)
            break;
        if (!value.isObject() || sameAs(value.toObject()))
            continue;
        next.append(value);
    }
    return next;
}

} // namespace omaseed::core::StatusDigest
