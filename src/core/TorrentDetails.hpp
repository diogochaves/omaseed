#pragma once

// TorrentDetails — everything the details pane of spec §2 needs for one torrent.
//
// It owns the tab models (files, trackers, peers, web seeds), keeps the General tab's key/value
// strings in `properties`, and runs the polling that keeps them fresh:
//
//   * properties + files + trackers every 2 s while a torrent is selected and the pane is
//     visible (they are cheap and all three feed something on screen);
//   * peers every 2 s, but only while the Peers tab is the one on show — setPeersActive() —
//     because `sync/torrentPeers` is the one call of the four that costs the server real
//     work, and its rid diff is worthless when nobody is looking;
//   * pieceStates (docs/12 G3's bar) with properties, but only while the General tab is the
//     one on show — setGeneralActive() — since it is one number per piece;
//   * webseeds (#10's HTTP sources tab) on every selection change, every tick while that
//     tab is on show — setWebSeedsActive() — and every tenth tick otherwise. No other call
//     says whether a torrent has web seeds at all, and the pane shows the tab only when it
//     does; the list changes only when someone edits it (or a magnet's metadata arrives),
//     so 20 s is soon enough to notice from another tab.
//
// setVisible(false) stops everything (the window went away), and so does
// setServerReachable(false) (#322: the sync engine lost the server, or its loop stopped): the
// pane keeps the numbers it has, as the list does, and polls once as soon as the server is
// back, so it catches up at once. setHash({}) means "no torrent",
// clears the models and stops the timers. Errors are values: a failed poll is logged once
// per selection, left in `lastError`, and retried on the next tick — the pane keeps showing
// the numbers it already has rather than blanking. A 404 is the exception: the torrent is
// gone (deleted under the pane), so polling stops quietly until another hash is set, and a
// hash the synced TorrentModel no longer holds is not asked about at all.
//
// applyDemo() is the door for `--demo details` and for the tests: it fills the same models
// and the same `properties` from a TorrentDetailsData, with no client and no timers.
//
// With `rememberViewState` on (App turns it on for a real run; demos and tests leave it off,
// so they never write state.json), the Files tab keeps what #9 asks for through
// FilesViewState: each torrent's filter, put back when that torrent is selected again, and
// the hide-skipped preference.

#include "core/ApiError.hpp"
#include "core/TorrentFilesModel.hpp"
#include "core/TorrentPeersModel.hpp"
#include "core/TorrentTrackersModel.hpp"
#include "core/TorrentWebSeedsModel.hpp"
#include "core/engines/DetailsData.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

namespace omaseed::core {

class EngineClient;
class TorrentModel;

class TorrentDetails : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString hash READ hash NOTIFY hashChanged)
    Q_PROPERTY(omaseed::core::TorrentFilesModel *files READ files CONSTANT)
    Q_PROPERTY(omaseed::core::TorrentTrackersModel *trackers READ trackers CONSTANT)
    Q_PROPERTY(omaseed::core::TorrentPeersModel *peers READ peers CONSTANT)
    Q_PROPERTY(omaseed::core::TorrentWebSeedsModel *webSeeds READ webSeeds CONSTANT)

    /// The General tab's ready-to-draw strings (spec §2 Fig. 1's `.kv` block). Keys:
    /// name, savePath, hashV1, hashV2, downloaded, uploaded, wasted, pieces ("1 264 × 1 MiB"),
    /// piecesHave ("617 of 1 264"), availability, seeds, peers, timeActive, shareLimit,
    /// createdBy, comment, createdOn, and docs/12 G2's connections, lastSeen, seedingTime,
    /// completedOn, avgSpeed, reannounce, private, magnet (the whole link, from the torrent
    /// row) and magnetText (the same, shortened for the eye). Every value is a QString
    /// already through Format; a value the server did not send, or sent as "unknown", is an
    /// empty string, and the view leaves that row out.
    Q_PROPERTY(QVariantMap properties READ properties NOTIFY propertiesChanged)

    /// True while any real tracker of this torrent is failing — the Trackers tab's badge.
    Q_PROPERTY(bool hasTrackerError READ hasTrackerError NOTIFY hasTrackerErrorChanged)

    /// docs/12 G3: how many pieces `torrents/pieceStates` last answered with, and how many of
    /// them are had. 0 pieces means "no bar" (no metadata yet, or the General tab not shown).
    Q_PROPERTY(int pieceCount READ pieceCount NOTIFY pieceStatesChanged)
    Q_PROPERTY(int piecesHaveCount READ piecesHaveCount NOTIFY pieceStatesChanged)
    /// Empty while the polls are going through; the last failure's message otherwise.
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(bool rememberViewState READ rememberViewState WRITE setRememberViewState NOTIFY
                   rememberViewStateChanged)

public:
    explicit TorrentDetails(QObject *parent = nullptr);
    ~TorrentDetails() override;

    /// The client to poll through. Not owned; nullptr means "demo or no server".
    void setClient(EngineClient *client);
    /// Where the share limits come from: `torrents/properties` does not carry them, but the
    /// torrent row of `sync/maindata` does. Not owned; optional.
    void setTorrentModel(TorrentModel *torrents);

    TorrentFilesModel *files() const { return m_files; }
    TorrentTrackersModel *trackers() const { return m_trackers; }
    TorrentPeersModel *peers() const { return m_peers; }
    TorrentWebSeedsModel *webSeeds() const { return m_webSeeds; }

    QString hash() const { return m_hash; }
    QVariantMap properties() const { return m_properties; }
    bool hasTrackerError() const;
    QString lastError() const { return m_lastError; }

    /// Selects a torrent; an empty hash clears the pane. Polls once straight away.
    void setHash(const QString &hash);

    bool rememberViewState() const { return m_rememberViewState; }
    /// On: reads hideSkipped, this torrent's filter and the Files tab's tree · flat (C47 I6)
    /// from state.json now, and keeps them there from then on.
    void setRememberViewState(bool remember);
    /// The Peers tab is the one on show, so sync/torrentPeers is worth asking for.
    void setPeersActive(bool active);
    /// The General tab is the one on show, so torrents/pieceStates is worth asking for
    /// (docs/12 G3). True by default: General is the tab the pane opens on.
    void setGeneralActive(bool active);
    /// The HTTP sources tab is the one on show: its list is asked for on every tick.
    void setWebSeedsActive(bool active);
    /// Asks for the web seeds now (after an add or a remove).
    void refreshWebSeeds();
    /// The engine reports a torrent's web seeds (EngineFeatures::webSeeds). Deluge doesn't
    /// (board 47 H): nothing is asked, so its "not supported" answer never reads as the
    /// torrent gone, and the list stays empty.
    void setWebSeedsReported(bool reported);

    int pieceCount() const { return int(m_pieceStates.size()); }
    /// The last torrents/pieceStates answer, one PieceStates::State per piece; empty while
    /// the story tab has not asked (the skipped files' reading takes it when it is there).
    QByteArray pieceStates() const { return m_pieceStates; }
    int piecesHaveCount() const;
    /// The pieces bar's cells for a bar `buckets` pixels wide: PieceStates::bucket().
    Q_INVOKABLE QList<int> pieceBuckets(int buckets) const;
    /// The window (or the pane) went away: everything stops until it comes back.
    void setVisible(bool visible);
    /// #322: false while the sync engine has lost the server (or isn't running): nothing is
    /// asked, the models keep what they have. Back to true polls once straight away.
    void setServerReachable(bool reachable);
    bool serverReachable() const { return m_serverReachable; }
    /// Polls now instead of on the next tick.
    void refreshNow();

    /// Fills the models with `details` and stops polling. `--demo details` and the tests use
    /// this (QbtTranslate::details() reads the demo's JSON); nothing here touches a network.
    void applyDemo(const TorrentDetailsData &details);

    /// The poll cadence, 2000 ms by default. Only the tests move it.
    int pollInterval() const;
    void setPollInterval(int milliseconds);

Q_SIGNALS:
    void hashChanged();
    void propertiesChanged();
    void hasTrackerErrorChanged();
    void pieceStatesChanged();
    void lastErrorChanged();
    void rememberViewStateChanged();
    /// One poll cycle of properties + files + trackers came back (for the live tests).
    void refreshed();

private:
    /// Empties the tab models for `hash`, keeping the Files filter of the torrent being left
    /// and putting back the one remembered for `hash` (with rememberViewState).
    void switchModels(const QString &hash);
    void saveFilesFilter();
    void poll();
    void pollPeers();
    /// The timers' ticks: a poll, unless the last one's requests are still out.
    void pollTick();
    void pollPeersTick();
    void pollPieceStates();
    void pollWebSeeds();
    void updateTimers();
    void applyProperties(const TorrentProperties &properties);
    void setPieceStates(const QByteArray &states);
    void noteError(const QString &what, const ApiError &error);
    /// False once the torrent is known to be gone (a 404, or no longer in the synced
    /// model): nothing more is asked about it until another hash is selected.
    bool torrentExists() const;
    void noteSuccess();
    void setLastError(const QString &message);

    QPointer<EngineClient> m_client;
    QPointer<TorrentModel> m_torrents;

    TorrentFilesModel *m_files = nullptr;
    TorrentTrackersModel *m_trackers = nullptr;
    TorrentPeersModel *m_peers = nullptr;
    TorrentWebSeedsModel *m_webSeeds = nullptr;

    QTimer *m_timer = nullptr;
    QTimer *m_peersTimer = nullptr;
    /// Typing a filter writes state.json once it rests, not on every key.
    QTimer *m_filterSaveTimer = nullptr;
    /// The hash whose filter the Files model holds, saved under it.
    QString m_filterHash;

    QString m_hash;
    QVariantMap m_properties;
    QString m_lastError;
    QByteArray m_pieceStates; ///< one PieceStates::State per piece

    bool m_visible = true;
    bool m_serverReachable = true;
    bool m_peersActive = false;
    bool m_generalActive = true;
    bool m_webSeedsActive = false;
    bool m_webSeedsReported = true;
    int m_pollTick = 0; ///< poll() calls since the selection changed: webseeds every tenth
    bool m_demo = false;
    bool m_errorLogged = false;
    bool m_trackerError = false;
    bool m_rememberViewState = false;
    bool m_switching = false; ///< switchModels() is clearing and refilling the Files filter
    bool m_gone = false;      ///< the server answered 404 for m_hash: deleted under the pane

    /// Requests a poll sent and not yet answered. A tick waits for them, so a server that
    /// stops answering isn't sent a new round every 2 s: those would fill the client's
    /// connections, and sync/maindata, which finds out that it stopped, would queue behind.
    struct Outstanding
    {
        int count = 0;
        QElapsedTimer since; ///< the oldest still out; past kPollStale a tick goes anyway
        void sent();
        void answered();
        bool busy() const;
    };
    Outstanding m_pollOut;
    Outstanding m_peersOut;
};

} // namespace omaseed::core
