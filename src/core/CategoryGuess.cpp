#include "core/CategoryGuess.hpp"

#include "core/Torrent.hpp"

#include <QHash>
#include <QSet>

namespace omaseed::core {

QStringList CategoryGuess::hostsOf(const QStringList &trackerUrls)
{
    QStringList hosts;
    for (const QString &url : trackerUrls) {
        if (url.trimmed().isEmpty())
            continue;
        const QString host = trackerHost(url);
        if (!isPseudoHost(host) && !hosts.contains(host))
            hosts.append(host);
    }
    return hosts;
}

bool CategoryGuess::isPseudoHost(const QString &host)
{
    if (host.isEmpty() || host == trackerlessKey() || host.startsWith(QLatin1String("**")))
        return true;
    for (const char *pseudo : {"DHT", "PeX", "LSD"}) {
        if (host.compare(QLatin1String(pseudo), Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

CategoryGuess::Result CategoryGuess::guess(const QStringList &sourceHosts,
                                           const QString &sourceHash,
                                           const QList<Row> &library)
{
    QStringList hosts;
    for (const QString &host : sourceHosts) {
        if (!isPseudoHost(host) && !hosts.contains(host))
            hosts.append(host);
    }
    if (hosts.isEmpty())
        return {};
    const QSet<QString> wanted(hosts.cbegin(), hosts.cend());

    // Distinct torrents: a hash listed twice (one row per host) is still one torrent.
    QSet<QString> seen;
    QHash<QString, int> byCategory;
    QHash<QString, QStringList> sharedHosts; // hash -> the source's hosts it announces to
    QHash<QString, QString> categoryOf;
    QStringList order; // categories in the order met, for a stable answer
    for (const Row &row : library) {
        if (row.hash.isEmpty() || row.hash.compare(sourceHash, Qt::CaseInsensitive) == 0)
            continue;
        QStringList shared;
        for (const QString &host : row.hosts) {
            if (wanted.contains(host) && !shared.contains(host))
                shared.append(host);
        }
        if (shared.isEmpty())
            continue;
        const QString hash = row.hash.toLower();
        QStringList &known = sharedHosts[hash];
        for (const QString &host : shared) {
            if (!known.contains(host))
                known.append(host);
        }
        if (seen.contains(hash))
            continue;
        seen.insert(hash);
        categoryOf.insert(hash, row.category);
        if (row.category.isEmpty())
            continue;
        if (!byCategory.contains(row.category))
            order.append(row.category);
        ++byCategory[row.category];
    }

    const int total = int(seen.size());
    QString best;
    int most = 0;
    for (const QString &category : std::as_const(order)) {
        const int count = byCategory.value(category);
        if (count > most) {
            best = category;
            most = count;
        }
    }
    // At least 3, and at least 3 in 4: two categories can't both reach that, so a tie never
    // guesses.
    if (most < kMinimum || most * 4 < total * 3)
        return {};

    QHash<QString, int> perHost;
    for (auto it = categoryOf.cbegin(); it != categoryOf.cend(); ++it) {
        if (it.value() != best)
            continue;
        for (const QString &host : sharedHosts.value(it.key()))
            ++perHost[host];
    }
    QString host;
    int hostMost = 0;
    for (const QString &candidate : std::as_const(hosts)) { // the source's order breaks a tie
        if (perHost.value(candidate) > hostMost) {
            host = candidate;
            hostMost = perHost.value(candidate);
        }
    }

    Result result;
    result.category = best;
    result.matching = most;
    result.total = total;
    result.host = host;
    return result;
}

} // namespace omaseed::core
