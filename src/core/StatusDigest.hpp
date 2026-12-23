#pragma once

// StatusDigest — the pure parts of the status writer (plugin/STATUS.md): the speeds' rounding,
// and the ratio milestones and completions the seed console's "recent" keeps (docs/20 I6).
// Status v3 (DECISIONS C67 WT10) took the share, the hour of upload, the week, keeping alive,
// today's top seeders and the active rows out of the file, and their helpers out of here.
// integration/StatusWriter puts the pieces together.

#include "core/Torrent.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace omaseed::core {

class TorrentModel;

namespace StatusDigest {

/// `value` rounded to three significant figures (1234567 → 1230000), the precision the change
/// test uses, so a speed that wobbles in its fourth digit does not count as news.
qint64 roundSignificant(qint64 value, int figures = 3);

/// Every row of `model`, for RatioMilestones.
QList<Torrent> torrentsOf(const TorrentModel &model);

/// I6: a torrent's ratio crossing 1, 2 or 5. A torrent seen for the first time (the first
/// full sync, a new add) only sets its starting point, so nothing is announced at startup. An
/// infinite ratio passes nothing and leaves the one before it: a torrent added over files that were
/// there has one while a recheck hasn't found them yet (#391).
class RatioMilestones
{
public:
    struct Crossing
    {
        QString hash;
        int ratio = 0;
    };

    QList<Crossing> observe(const QList<Torrent> &torrents);
    /// observe() for a library that moved only in `changed` (each its current row, new ones
    /// included) and lost `removed`, everything else keeping the ratio it had (#36: a poll's
    /// diff instead of the whole library). Valid after an observe() of the whole list.
    QList<Crossing> observeChanges(const QList<Torrent> &changed, const QStringList &removed);
    void clear() { m_ratios.clear(); }

private:
    QHash<QString, double> m_ratios;
};

/// The milestones a ratio passes on the way from `before` to `after` (1, 2 and 5), highest
/// last.
QList<int> milestonesBetween(double before, double after);

/// `recent` with `entry` in front, at most `limit` long. An entry for the same hash and kind
/// (and ratio, for a milestone) replaces the older one.
QJsonArray pushRecent(const QJsonArray &recent, const QJsonObject &entry, int limit = 5);

} // namespace StatusDigest

} // namespace omaseed::core
