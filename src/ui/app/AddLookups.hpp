#pragma once

// AddLookups — the metadata lookups behind the two add sheets, the main window's and the add
// window's (docs/29, #44, #408; DECISIONS C78 AD2), and the adds that wait for one (#193).
//
// The server has one lookup of a magnet, whoever asks: qBittorrent and Deluge both answer a
// second ask from the first. So has omaseed: one MetadataLookup per magnet (or link), polled
// once, for as long as a sheet shows it or an add waits for it. Each sheet is on its own
// torrent's, so neither takes the other's place; two on the same one share its answer.
//
// #193: qBittorrent 5.3.0 crashes on its next sync once the metadata comes in for a magnet that
// `torrents/add` took while a `torrents/fetchMetadata` lookup of the same magnet was still
// running. It is about the magnet, not about who asked, and the API can't end a lookup (docs/29
// D6). So an add of a magnet waits (`hold`) while this server may be looking it up: while either
// sheet's lookup or another add's is asking (quiet, fetching or slow), or for a minute after
// omaseed let go of one unanswered. F4's minute is the way out its words already give ("enter
// adds every file"): a magnet nobody seeds never answers, and never crashes it. Lookups of other
// magnets hold nothing. Kept for every version until a fixed qBittorrent ships.
//
// #421: the magnet is known by either of its hashes: a v1 link and a hybrid's of one torrent hold
// each other. And an add whose list has to be asked for once more (`askAgain`) goes on asking until
// the list is in or F4's minute, holding the others too.

#include "core/MetadataLookup.hpp"

#include <QDeadlineTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <array>
#include <functional>

namespace omaseed::app {

class AddLookups : public QObject
{
    Q_OBJECT

public:
    enum Sheet { Main, Window };

    /// Asks the server on show; `downloader` is a link's search plugin (C26 SR9), or "".
    using Fetch = std::function<core::Reply<core::FetchedMetadata> *(const QString &source,
                                                                     const QString &downloader)>;
    /// The library's private tracker among `trackers`, or "" (D7).
    using PrivateHost = std::function<QString(const QStringList &trackers)>;

    AddLookups(Fetch fetch, PrivateHost privateHost, QObject *parent = nullptr);

    /// What `sheet` has looked up; idle when it has nothing. Never null, and another object once
    /// lookupChanged(sheet) says so.
    core::MetadataLookup *of(Sheet sheet) const;
    /// The addable it was asked for (App::parseAddable's map), empty when nothing was.
    const QVariantMap &addable(Sheet sheet) const { return m_places.at(sheet).addable; }
    /// The token `sheet`'s list was kept under, "" until App sets it and once its torrent changes.
    QString token(Sheet sheet) const { return m_places.at(sheet).token; }
    void setToken(Sheet sheet, const QString &token) { m_places.at(sheet).token = token; }

    /// `sheet` shows `addable`: the same torrent as before changes nothing (a list already in is
    /// said again), anything that can't be looked up lets go.
    void lookUp(Sheet sheet, const QVariantMap &addable);
    /// `sheet` closed or shows nothing: its lookup ends unless the other sheet or an add uses it.
    void letGo(Sheet sheet);

    /// True when the add `request` waits for its magnet's list: `addReady` says when it goes.
    bool hold(const QVariantMap &request);
    /// The server no longer has the list of `request`'s magnet or link: asks for it once more.
    /// `then` is told once whether it came; not by F4's minute, or by the server's change, is no.
    void askAgain(const QVariantMap &request, std::function<void(bool listed)> then);
    /// Whether `hold(request)` would wait, for an add that can't.
    bool isAsking(const QVariantMap &request) const;
    bool holding() const { return !m_held.isEmpty(); }

    /// MetadataLookup::setServer, for every lookup: a magnet waiting for the server is checked
    /// against the library's private trackers first.
    void setServer(bool ready, bool canFetch);
    /// Another server comes on show: the adds that waited end, and are returned. The open sheets'
    /// lookups follow (docs/33 D14), from the start: that server was never asked.
    QList<QVariantMap> leaveServer();

    /// Test seams, MetadataLookup's: `ms` >= 0 freezes every lookup's clock there, < 0 lets go.
    void setTestClock(double ms);
    void setClockScale(double scale) { m_scale = scale; }

    /// What a lookup goes by: a magnet's torrent id, a link's URL.
    static QString keyOf(const QVariantMap &addable);

Q_SIGNALS:
    void lookupChanged(omaseed::app::AddLookups::Sheet sheet);
    /// `sheet`'s list is in: of(sheet)->metadata().
    void listIn(omaseed::app::AddLookups::Sheet sheet);
    void holdingChanged();
    /// A held add goes now: its list is in (its `untilMetadata` is then false), F4 is reached, or
    /// the server can't say.
    void addReady(QVariantMap request);

private:
    struct Place
    {
        core::MetadataLookup *own = nullptr;    ///< idle, or F5's "private": nothing asked
        core::MetadataLookup *shared = nullptr; ///< one of m_lookups, or null
        QVariantMap addable;
        QString token;
    };

    struct Held
    {
        QVariantMap request;
        core::MetadataLookup *lookup = nullptr; ///< its torrent's, by this link or another
    };
    struct LetGo
    {
        QVariantMap addable;
        QDeadlineTimer until; ///< when the server's lookup of it stops counting
    };
    struct Again
    {
        core::MetadataLookup *lookup = nullptr;
        std::function<void(bool listed)> then;
    };

    /// A lookup of `addable`, not started, its changes heard.
    core::MetadataLookup *make(const QVariantMap &addable);
    core::MetadataLookup *start(const QVariantMap &addable);
    /// The lookup running for the torrent of `request`, one let go of taken up again; or null.
    core::MetadataLookup *askingFor(const QVariantMap &request);
    /// Puts `sheet` on `lookup` (null: its own), and ends the one it leaves if nobody uses it.
    void moveTo(Sheet sheet, core::MetadataLookup *lookup);
    void endUnused(core::MetadataLookup *lookup);
    void end(core::MetadataLookup *lookup);
    void onChanged(core::MetadataLookup *lookup);
    void sayListLater(Sheet sheet);
    void setClock(core::MetadataLookup *lookup);

    Fetch m_fetch;
    PrivateHost m_privateHost;
    std::array<Place, 2> m_places;
    QHash<QString, core::MetadataLookup *> m_lookups;   ///< by keyOf
    QHash<core::MetadataLookup *, QVariantMap> m_asked; ///< every lookup made, what it asks for
    QList<Again> m_again;
    QList<Held> m_held;            ///< in the order they were pressed
    QHash<QString, LetGo> m_letGo; ///< the magnets let go of while the server was asked, by keyOf
    bool m_ready = false;
    bool m_canFetch = false;
    double m_testNow = -1;
    double m_scale = 1.0;
};

} // namespace omaseed::app
