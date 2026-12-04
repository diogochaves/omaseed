#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace omaseed::core {

/// DECISIONS C57 AX6 (board 68 §6): the add window's guessed category, from trackers only.
/// The library's torrents on this server that announce to any of the source's tracker hosts
/// are counted once each (uncategorized ones too, so a public tracker that carries everything
/// falls under the bar by itself); when at least 3 of them, and at least 3 in 4, share one
/// category, that is the guess, else none. The source's own hash is never counted, and the
/// pseudo-trackers (DHT, PeX, LSD) and the trackerless row are no tracker at all. A bare hash
/// (no trackers) gets no guess.
///
/// Hosts are compared as `trackerHost` reads them (TrackerModel's groups), so a site's http
/// and udp announce URLs are one tracker.
class CategoryGuess
{
public:
    /// One library torrent: its hash, the hosts it announces to, its category ("" for none).
    struct Row
    {
        QString hash;
        QStringList hosts;
        QString category;
    };

    struct Result
    {
        QString category; ///< "" when there is no guess
        int matching = 0; ///< the torrents in `category` among those sharing a host
        int total = 0;    ///< every torrent sharing a host with the source
        QString host;     ///< the source's host with the most of `matching`

        bool isValid() const { return !category.isEmpty(); }
    };

    /// At least this many torrents in one category …
    static constexpr int kMinimum = 3;

    /// The real tracker hosts of `trackerUrls` (a magnet's `tr=`, a .torrent's announce list),
    /// in their order, each once; pseudo-trackers and empty URLs left out.
    static QStringList hostsOf(const QStringList &trackerUrls);

    /// Whether `host` (as `trackerHost` reads it) is no tracker: "DHT", "PeX", "LSD", the
    /// trackerless row's key, or an empty string.
    static bool isPseudoHost(const QString &host);

    /// The guess for a source announcing to `sourceHosts`, read off `library`.
    static Result guess(const QStringList &sourceHosts,
                        const QString &sourceHash,
                        const QList<Row> &library);
};

} // namespace omaseed::core
