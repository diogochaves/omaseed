#pragma once

// App — the composition root, and the one object QML talks to.
//
// Everything the views need hangs off here: the server list, the engine client that talks to
// the chosen server (docs/DECISIONS.md C14), the sync loop, the models it feeds and the proxy the
// rail and the search box drive. `main.cpp` creates exactly one, hands it to the QML engine as the
// `App` singleton of module `Omaseed` (see `src/ui/qml/AppForeign.hpp`) and gives it the tray.
//
// Where the server comes from, in order:
//   1. `--demo table`: no server at all. `demoMode` is true, the engine never starts, and
//      the models are filled from DemoData.
//   2. ServerStore's default server (or its only one), with its secret fetched from
//      SecretStore. This is the real path once T4.6 writes the first server.
//   3. While no server is configured, the environment: OMASEED_SERVER_URL, plus optional
//      OMASEED_API_KEY or OMASEED_USERNAME/OMASEED_PASSWORD (and OMASEED_SERVER_NAME for the
//      hero line). Nothing is persisted; the log line says "(from environment)".
//   4. Nothing: `hasServer` is false, the engine never starts, and the views show the
//      first-run/empty state. There is no default port — omaseed never guesses at one.
//
// `hasServer` is true in demo mode too: there is a library to draw, it is simply fictional.
// `demoMode` is the flag that says "do not touch the network".
//
// App owns no view state (cursor, selection, open sheets): that belongs to the QML side.

#include "core/ActionOutcome.hpp"
#include "core/AddFilesModel.hpp"
#include "core/AgentGate.hpp"
#include "core/AltPresets.hpp"
#include "core/AltSpeed.hpp"
#include "core/AutoBackup.hpp"
#include "core/CategoryModel.hpp"
#include "core/CreateTrackers.hpp"
#include "core/DeleteKeeps.hpp"
#include "core/ErrorWords.hpp"
#include "core/FilterCounts.hpp"
#include "core/FreeSpace.hpp"
#include "core/GlobalState.hpp"
#include "core/LayoutFile.hpp"
#include "core/LibraryDisplays.hpp"
#include "core/LogFilterModel.hpp"
#include "core/MadeHere.hpp"
#include "core/OmarchyMenuBlock.hpp"
#include "core/OmarchyMenuFile.hpp"
#include "core/OmaseedBackup.hpp"
#include "core/OtherLibraries.hpp"
#include "core/PauseHold.hpp"
#include "core/PrivateTrackers.hpp"
#include "core/RemovedKeep.hpp"
#include "core/RenameDisk.hpp"
#include "core/SearchModel.hpp"
#include "core/SecretStore.hpp"
#include "core/SeedConsole.hpp"
#include "core/SeedLedger.hpp"
#include "core/SelectionHold.hpp"
#include "core/Server.hpp"
#include "core/ServerDetector.hpp"
#include "core/ServerListModel.hpp"
#include "core/ServerSession.hpp"
#include "core/ServerStore.hpp"
#include "core/SkippedJobs.hpp"
#include "core/SkippedOnDisk.hpp"
#include "core/StoryRecord.hpp"
#include "core/SyncEngine.hpp"
#include "core/TagModel.hpp"
#include "core/TorrentDetails.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentFilterModel.hpp"
#include "core/TorrentModel.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/TrackerModel.hpp"
#include "core/UserLayouts.hpp"
#include "core/engines/EngineClient.hpp"
#include "core/engines/qbt/CreateJob.hpp"
#include "core/engines/qbt/QbtSettingsExport.hpp"
#include "core/engines/qbt/QbtSettingsFetch.hpp"
#include "core/engines/qbt/SearchPlugins.hpp"
#include "core/engines/qbt/SearchSession.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "core/engines/qbt/TorrentsExport.hpp"
#include "core/engines/qbt/TorrentsImport.hpp"
#include "integration/AgentSkill.hpp"
#include "integration/BarMenu.hpp"
#include "integration/BarWidget.hpp"
#include "integration/Tray.hpp"
#include "ui/app/AddLookups.hpp"
#include "ui/app/AddRoute.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/DriveRead.hpp"
#include "ui/app/LayoutInForce.hpp"
#include "ui/app/MoveController.hpp"
#include "ui/app/SpaceDrives.hpp"

#include <QDate>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWindow>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>

QT_BEGIN_NAMESPACE
class QFileSystemWatcher;
class QNetworkAccessManager;
class QQmlEngine;
QT_END_NAMESPACE

namespace omaseed::core {
class CheckedStart;
class DelugeEngine;
class QbtEngine;
class TransmissionEngine;
class DelugeTorrentsExport;
class DelugeTorrentsImport;
class TransmissionTorrentsExport;
class TransmissionTorrentsImport;
} // namespace omaseed::core

namespace omaseed::integration {
class Notifier;
class StatusWriter;
class ThemeReader;
class WidgetHeartbeat;
class Xdg;
} // namespace omaseed::integration

namespace omaseed::app {

class App : public QObject
{
    Q_OBJECT

    // The models. None of these objects is ever swapped out — a server change refills them
    // in place — so every one of them is CONSTANT and QML can bind straight through.
    Q_PROPERTY(omaseed::core::TorrentModel *torrents READ torrents CONSTANT)
    Q_PROPERTY(omaseed::core::TorrentFilterModel *filtered READ filtered CONSTANT)
    Q_PROPERTY(omaseed::core::FilterCounts *counts READ counts CONSTANT)
    Q_PROPERTY(omaseed::core::CategoryModel *categories READ categories CONSTANT)
    Q_PROPERTY(omaseed::core::TagModel *tags READ tags CONSTANT)
    Q_PROPERTY(omaseed::core::TrackerModel *trackers READ trackers CONSTANT)
    Q_PROPERTY(omaseed::core::GlobalState *globalState READ globalState CONSTANT)
    Q_PROPERTY(omaseed::core::SyncEngine *engine READ engine CONSTANT)
    Q_PROPERTY(omaseed::core::ServerStore *servers READ servers CONSTANT)
    /// What the chosen server can do (docs/36 §4.3, docs/DECISIONS.md C14 E4): EngineFeatures
    /// as a map, one key per switch ("forceStart", "categories", "peerControl", …) plus the
    /// lists ("filePriorities", "shareLimitActions"). The views hide what is false wherever it
    /// would be offered; for qBittorrent everything is on.
    Q_PROPERTY(QVariantMap features READ featuresMap NOTIFY featuresChanged)
    /// C25 K31: Settings › Transmission's "test port", the engine's own test from outside:
    /// {state: "" | "testing" | "open" | "closed" | "failed", port, text}. Cleared by a switch.
    Q_PROPERTY(QVariantMap portTest READ portTest NOTIFY portTestChanged)

    // The server the hero line prints, and whether there is one at all.
    Q_PROPERTY(QString serverName READ serverName NOTIFY serverChanged)
    Q_PROPERTY(QString serverUrlText READ serverUrlText NOTIFY serverChanged)
    /// The chosen server's engine by name (DECISIONS C25 K11): "qBittorrent", "Transmission",
    /// "Deluge", one this build doesn't know as servers.json spells it (#179); "" with none.
    Q_PROPERTY(QString serverEngineName READ serverEngineName NOTIFY serverChanged)
    Q_PROPERTY(bool hasServer READ hasServer NOTIFY serverChanged)
    Q_PROPERTY(int serverCount READ serverCount NOTIFY serverChanged)

    /// True under `--demo table`: the views must not offer anything that would touch a
    /// network, because there is no server behind the numbers.
    Q_PROPERTY(bool demoMode READ isDemoMode NOTIFY demoModeChanged)

    // --- T3.4: details ---
    Q_PROPERTY(omaseed::core::TorrentDetails *details READ details CONSTANT)

public:
    explicit App(QObject *parent = nullptr);
    ~App() override;

    // --- the QML singleton ---------------------------------------------------------------
    /// main.cpp calls this before the QML engine exists, the way Theme and Xdg do.
    static void setDefaultInstance(App *instance);
    /// The `App` singleton factory of module `Omaseed`. Without a default instance (a QML
    /// test, a tool) the engine gets one of its own, stopped and serverless.
    static App *createForEngine(QQmlEngine *engine);

    // --- lifecycle -----------------------------------------------------------------------
    /// Loads the server list, picks the server (store, then environment) and starts the
    /// sync loop. Does nothing in demo mode, and nothing when there is no server.
    void start();
    /// Fills the models with `rows` fictional torrents (DemoData) and turns `demoMode` on.
    /// No client is configured and the engine stays stopped. With `seedServer`, the server
    /// list gets the fictional "home" the hero names, so Settings › Servers has a row to show
    /// (batch-2 P5); in memory only, like every server change during a demo.
    void startDemo(int rows, bool seedServer = true);
    /// The same from QML, for the qmltestrunner tests of the views: the engine-owned fallback
    /// `App` of a test has no server and no data until a test calls `App.loadDemo(16)`. It
    /// seeds no server row, so the Settings tests start from an empty list.
    Q_INVOKABLE void loadDemo(int rows) { startDemo(rows, false); }
    /// The demo path for anything that has its own JSON: tests build a maindata object,
    /// change a row, and apply it here.
    void applyDemoData(const QJsonObject &maindata);

    /// The tray, created by main.cpp once the window exists. App wires the tray's menu to
    /// its own actions and keeps the icon state, tooltip and stats up to date. Not owned.
    void attachTray(omaseed::integration::Tray *tray);
    /// The window the file pickers belong to, set by main.cpp once it exists. Not owned.
    void setDialogParent(QWindow *window);

    // --- models --------------------------------------------------------------------------
    omaseed::core::TorrentModel *torrents() const;
    omaseed::core::TorrentFilterModel *filtered() const { return m_filtered; }
    omaseed::core::FilterCounts *counts() const;
    omaseed::core::CategoryModel *categories() const;
    omaseed::core::TagModel *tags() const;
    omaseed::core::TrackerModel *trackers() const;
    omaseed::core::GlobalState *globalState() const;
    omaseed::core::SyncEngine *engine() const { return m_engine; }
    omaseed::core::ServerStore *servers() const { return m_servers; }
    /// The chosen server's engine (docs/DECISIONS.md C14): every call to the server goes
    /// through it.
    omaseed::core::EngineClient *client() const { return m_client; }
    /// The qBittorrent engine behind it, for the surfaces only qBittorrent has (its settings,
    /// the torrents backup, RSS: docs/36 §4.4); null for any other engine. Callers check the
    /// feature record (features()) for the surface first.
    omaseed::core::QbtEngine *qbtEngine() const;
    /// The Transmission the app is on; null on any other engine.
    omaseed::core::TransmissionEngine *transmissionEngine() const;
    /// The Deluge the app is on; null on any other engine.
    omaseed::core::DelugeEngine *delugeEngine() const;
    /// What the chosen server can do, resolved from its engine and version after the probe.
    const omaseed::core::EngineFeatures &features() const { return m_features; }
    QVariantMap featuresMap() const;
    QVariantMap portTest() const { return m_portTest; }
    /// C25 K31: asks the server's engine to test its peer port (`port`, the one shown).
    Q_INVOKABLE void testPort(int port);
    /// For tests: its probe runner and keychain hooks keep them off the desktop's keyring.
    omaseed::core::SecretStore *secretStore() const { return m_secrets; }

    // --- the chosen server ---------------------------------------------------------------
    QString serverName() const;
    QString serverUrlText() const;
    QString serverEngineName() const;
    bool hasServer() const { return m_hasServer; }
    int serverCount() const;
    bool isDemoMode() const { return m_demoMode; }
    /// True after serverLost/authRequired until a sync succeeds again (drives the tray).
    bool isServerLost() const { return m_serverLost; }
    /// #201 F4: a server is being reached (a switch, or the launch) and has neither answered
    /// nor failed yet: its dots are neutral, never red.
    bool serverConnecting() const { return m_serverConnecting; }

    /// The tray's icon state for a given world (spec §6 Fig. 17). Highest priority first:
    /// disconnected, error, alt-speed, downloading, idle. Static and pure so the mapping is
    /// testable without a tray.
    static omaseed::integration::Tray::State
    trayStateFor(bool connected, bool serverLost, int errored, int downloading, bool altSpeed);

public Q_SLOTS:
    /// Skips the reconnect countdown and polls now (spec §7 Fig. 23's "retry now").
    void retryNow();
    /// The window's visibility: the poll loop slows to 5 s while it is false. Hidden (in the
    /// tray), the main window also counts as unfocused for C35 W2 (`setMainWindowActive`).
    void setVisible(bool visible);

    /// A: off while the alternative limits are on, else the last preset picked (turtle or
    /// burst, DECISIONS C32 D8 a; AltPresets). The tray's checkbox is not moved here — it
    /// follows `globalState.useAltSpeedLimits`, which the next poll brings back.
    /// `outside` (DECISIONS C36 M9): asked from outside the window (the bus, the tray, the
    /// widget's ⋯), so a notice says what was picked once it has taken effect. The window's
    /// own (A, the chip, the status line's menu, the mark menu) send none.
    void toggleAltSpeed(bool outside = false);
    /// C32 D8 a: "off", "turtle" or "burst", picked from the chip's choice, a menu or the bus
    /// (C36 M8). False in the demo, with no server, or when the presets can't make it yet.
    /// `outside` as for toggleAltSpeed.
    Q_INVOKABLE bool pickAltSpeed(const QString &kind, bool outside = false);
    /// DECISIONS C67 WT2 a: as pickAltSpeed, a burst for `minutes` from now (0 until it is
    /// stopped) or a running one's end moved, the server's length kept (AltPresets::pickFor).
    bool pickAltSpeedFor(const QString &kind, int minutes, bool outside = false);
    /// DECISIONS C36 M10: stops what runs on the current server and holds it (PauseHold).
    void pauseTorrents();
    /// C36 M10: starts again exactly what the current server's pause holds.
    void resumeTorrents();

Q_SIGNALS:
    void serverChanged();
    /// #385, DECISIONS C70 SS4: the server on show is being left or edited; said first, while its
    /// torrents are still listed. What the window has open about them closes.
    void serverLeft();
    /// The chosen server's feature record moved (a probe, a switch).
    void featuresChanged();
    void portTestChanged();
    void demoModeChanged();

    /// Raised by the tray menu, the hero's gear, `,` and a notice's "settings". MainView opens
    /// the settings modal on it; main.cpp brings the window up.
    void openSettings();
    /// `omaseed --open search` (DECISIONS C36 M5): MainView opens the search view, as its
    /// key does (holding it while first run or the server's first answer is pending);
    /// main.cpp brings the window up.
    void openSearchRequested();
    /// The widget's ask band (DECISIONS C67 WT7, WT10: `ActivateAction("ask")`): Main.qml
    /// brings the open ask's window forward; nothing without one. The main window stays put.
    void askForwardRequested();
    /// The widget's "and N more in omaseed ›" and its `n` (DECISIONS C67 WT5:
    /// `ActivateAction("needs-you")`): MainView selects the rail's needs you; main.cpp brings
    /// the window up.
    void showNeedsYouRequested();
    /// The add sheet in the main window, blank: the hero's `+`, `a` and "+ add" from inside
    /// it, and `requestAdd`'s `main` route for the shared menu and the bus (C35 W2, W6).
    /// MainView opens the sheet (or holds it during first run).
    void addRequested();

private:
    void configureFromStore();
    bool configureFromEnvironment();
    void applyServer(const omaseed::core::Server &server);
    void startEngine();
    void updateTray();
    void updateTrayNumbers();
    /// Resolves m_features from the engine and the server's version (docs/36 §4.3).
    void updateFeatures();
    /// Points m_client, and everything that calls the server through it, at the engine
    /// `kind` speaks (C14 E2, E4, E6): qBittorrent's, Transmission's or Deluge's. The one left
    /// is cleared.
    void useClientFor(omaseed::core::EngineKind kind);

    /// The chosen server's engine: m_qbt, m_transmission or m_deluge (useClientFor).
    omaseed::core::EngineClient *m_client = nullptr;
    /// qBittorrent's, kept for the whole run: ServerPreferences holds it.
    omaseed::core::QbtEngine *m_qbt = nullptr;
    /// Transmission's, made the first time a Transmission server is chosen.
    omaseed::core::TransmissionEngine *m_transmission = nullptr;
    /// Deluge's, made the first time a Deluge server is chosen.
    omaseed::core::DelugeEngine *m_deluge = nullptr;
    omaseed::core::EngineFeatures m_features;
    QVariantMap m_portTest;
    /// Bumped by each test and each switch: a late answer for another one is dropped.
    quint64 m_portTestId = 0;
    omaseed::core::SyncEngine *m_engine = nullptr;
    omaseed::core::TorrentFilterModel *m_filtered = nullptr;
    omaseed::core::ServerStore *m_servers = nullptr;
    omaseed::core::SecretStore *m_secrets = nullptr;

    QPointer<omaseed::integration::Tray> m_tray;
    QPointer<QWindow> m_dialogParent;

    /// C35 W2 (requestAdd): the main window's focus now, and when it last lost it (-1: never
    /// had it), on m_addClock. Focus is Qt's `isActive()` while the window is shown: hidden to
    /// the tray, Qt on Wayland goes on saying active (#220), and a hand-off then opened its
    /// sheet in the hidden window, out of sight.
    bool m_mainActive = false;
    bool m_mainFocused = false;
    bool m_mainShown = true;
    void updateMainActive();
    qint64 m_mainInactiveSinceMs = -1;
    std::function<qint64()> m_addClock;
    qint64 addClockNow() const;

    omaseed::core::Server m_server;
    bool m_hasServer = false;
    bool m_demoMode = false;
    bool m_serverLost = false;
    bool m_serverConnecting = false; ///< #201 F4: see serverConnecting()
    void setServerConnecting(bool connecting);
    /// #385, DECISIONS C70: ended at every switch; what works in steps holds the one it began in.
    omaseed::core::ServerSessions m_sessions;
    /// The session with the last server ends, before anything of it is torn down: what an agent
    /// asked about it is withdrawn, and serverLeft is said.
    void beginServerSession();
    /// #385: `run`, an export or an import on the server on show, is cancelled when that server is
    /// left. The journals are kept by server, so the same file finishes it there.
    template<typename Run>
    void endWithServer(Run *run)
    {
        connect(this, &App::serverLeft, run, &Run::cancel);
    }
    /// `name`, the server's when `session` began, or the one it was given since (C85 RC5).
    QString nameNow(const omaseed::core::ServerSession &session, const QString &name) const
    {
        return session.over() ? name : m_server.name;
    }
    /// #403: the strip about what a server's end cut off, once the next one is on show: where it is
    /// said as well may be closed.
    void sayCutOff(const QString &headline, const QString &line);

    // --- T3.4: details -------------------------------------------------------------------
    // Everything the details pane (spec §2) adds to App lives in this one block, at the end
    // of the class and at the end of App.cpp, so the three parallel Phase 3 branches merge
    // without touching each other's lines.
public:
    /// The details pane's controller: the three tab models and the General tab's strings.
    /// Never swapped out, so QML binds straight through it.
    omaseed::core::TorrentDetails *details() const { return m_details; }

    /// The table's cursor drives this. An empty hash clears the pane. In demo mode the
    /// models are filled from DemoData instead of from the server.
    Q_INVOKABLE void selectTorrent(const QString &hash);
    /// The pane's own visibility (`i` collapses it): the detail polls stop while it is off.
    Q_INVOKABLE void setDetailsVisible(bool visible);
    /// The Peers tab is the one on show, so sync/torrentPeers is worth polling.
    Q_INVOKABLE void setPeersTabActive(bool active);
    /// The General tab is the one on show, so torrents/pieceStates is worth polling (docs/12
    /// G3).
    Q_INVOKABLE void setGeneralTabActive(bool active);
    /// The HTTP sources tab is the one on show, so torrents/webseeds is polled every tick
    /// (#10); away from it, one tick in ten.
    Q_INVOKABLE void setWebSeedsTabActive(bool active);

    /// POST torrents/filePrio. `fileIndexes` is a list of ints (the `fileIndexes` role of a
    /// TorrentFilesModel row); a no-op in demo mode, where there is no server to tell.
    /// Skipping (priority 0) a file of the torrent on show remembers the priority it had,
    /// for setFilesWanted() to bring back (DECISIONS C19 T1).
    Q_INVOKABLE void
    setFilePriority(const QString &hash, const QVariantList &fileIndexes, int priority);
    /// The Files tab's tick column, its head and `x` (#42): `wanted` false skips the files;
    /// true brings each skipped one back at the priority it had before it was skipped while
    /// omaseed has been running, and leaves the others alone. When none of them was skipped
    /// here, every one comes back at normal; when some were, only those do (#129: untick then
    /// tick gives back what was there, never-wanted files included). An untick forgets what
    /// the files it finds skipped already were, so the next tick gives back exactly what it
    /// took (DECISIONS C19 T1).
    Q_INVOKABLE void
    setFilesWanted(const QString &hash, const QVariantList &fileIndexes, bool wanted);
    /// A click on a tick, the head's or a folder's, and `x` (DECISIONS C19 T1): when any of
    /// the files is wanted, all of them are skipped, so a half tick unticks; when none is,
    /// setFilesWanted(true) brings back what was wanted before. A click never widens a half
    /// selection to every file: the priority menu does that.
    Q_INVOKABLE void toggleFilesWanted(const QString &hash, const QVariantList &fileIndexes);

    /// The fields `Details.qml`'s `torrent` property expects, for one hash: name, category,
    /// tagsText, addedOnText, sizeText, progressText, ratioText, etaLongText, stateText,
    /// stateRole, hasTrackerError, and the rows display's words (rowFact, rowCaption,
    /// rowSentence: the details' head, DECISIONS C24 H6). An unknown hash gives an empty map.
    /// It is a snapshot, not a binding — rebind it on `App.torrents.updated` to follow a live
    /// torrent.
    Q_INVOKABLE QVariantMap torrentRow(const QString &hash) const;
    /// The details' story (board 46 H6, core::TorrentStory): what happened to `hash`, oldest
    /// first, as `[{time, kind ("plain", "move", "warn", "error"), title, detail}]`.
    Q_INVOKABLE QVariantList torrentStory(const QString &hash) const;

    /// `OMASEED_DEMO_TAB` — which tab `--demo details` opens on ("", "files", "trackers",
    /// "peers"). Only the demo host reads it.
    Q_INVOKABLE QString demoTab() const;

Q_SIGNALS:
    /// Declared in Phase 3 for the details pane's `a`/`d`/`R`/`b` keys; nothing in the app
    /// emits or connects them today. `action` is one of "add", "remove", "reannounce" /
    /// "ban", "add".
    void trackerActionRequested(const QString &hash, const QString &action, const QString &url);
    void peerActionRequested(const QString &hash, const QString &action, const QString &address);

private:
    /// Created here rather than in App's constructor so that all of T3.4 stays inside this
    /// block; `this` in a default member initializer is the Qt parent, as everywhere else.
    /// The client and the torrent model are handed over on the first selectTorrent().
    omaseed::core::TorrentDetails *m_details = new omaseed::core::TorrentDetails(this);
    /// #42: per torrent hash, each skipped file's priority before the skip, for the session.
    QHash<QString, QHash<int, int>> m_beforeSkip;
    // --- end T3.4 ------------------------------------------------------------------------

    // --- T3.5: the keymap's actions ------------------------------------------------------
    // Same arrangement as the T3.4 block: everything the main window adds to App sits at the
    // end of the class so the parallel Phase 3 branches merge without touching each other.
public:
    /// A key of spec §7 Fig. 26's "act" column, re-emitted as `torrentActionRequested`.
    /// `MainView` collects the hashes — the selection, or the cursor row alone — and calls
    /// this. The actions themselves run through the T4.3 invokables below; the signal is only
    /// logged (main.cpp). QML cannot emit a C++ signal, hence the invokable.
    Q_INVOKABLE void requestTorrentAction(const QString &action, const QStringList &hashes);

    /// `Format::size` for QML (the loading state prints how much of the first sync arrived).
    Q_INVOKABLE QString sizeText(qint64 bytes) const;
    /// A rate limit in the hero's short form ("1.00M", "200K"); "∞" when there is none.
    Q_INVOKABLE static QString limitShortText(qint64 bytesPerSecond);
    /// A speed in the same short form ("4.21M", "812K", "0"), for the hero's last step.
    Q_INVOKABLE static QString speedShortText(qint64 bytesPerSecond);
    /// A speed split for drawing, against its cap when there is one (`Format::speedParts`,
    /// DECISIONS C32 D6 a): `{value, cap, unit}`, `cap` "" with none.
    Q_INVOKABLE static QVariantMap speedParts(qint64 bytesPerSecond, qint64 capBytesPerSecond);

    /// A client error ("network: GET sync/maindata: Connection refused") stripped to the
    /// reason Fig. 21's notice and Fig. 23's banner print ("connection refused").
    Q_INVOKABLE static QString errorReasonText(const QString &text);
    /// The lost-server banner's reason for `lastError` (GlobalState::lastError): a refused
    /// login in words for the server's auth mode ("this server asks for a login" when it has
    /// none), otherwise `errorReasonText`.
    Q_INVOKABLE QString lostReasonText(const QString &lastError) const;

Q_SIGNALS:
    void torrentActionRequested(const QString &action, const QStringList &hashes);
    // --- end T3.5 ------------------------------------------------------------------------

    // --- T4.7: notifications ---------------------------------------------------------------
    // Wires SyncEngine's four events (spec §6, minus Fig. 20's tracker notice — dropped in
    // T5.5 per docs/DECISIONS.md Q16: tracker health is the Trackers tab badge and the rail
    // filter, as in qBittorrent's own GUI) to the real Notifier, handles the shell's
    // ActionInvoked for them, and keeps the per-event enable/disable toggles the Notifications
    // pane (T4.5) reads and writes. Everything this adds to App sits in this one block, at the
    // end of the class and at the end of App.cpp, the same arrangement T3.4 and T3.5 use.
public:
    /// Every notice from here on goes through `notifier`; not owned. Safe to call once, from
    /// main.cpp, right after the tray. A null pointer only stops wiring; nothing else changes.
    void attachNotifier(omaseed::integration::Notifier *notifier);
    /// `xdg` reveals a completed torrent's folder ("open folder"). Not owned.
    void attachXdg(omaseed::integration::Xdg *xdg);

    /// Booleans QML can read as `enabled.completed`, `.added`, `.errored`, `.serverLost`,
    /// `.diskFull` and `.weekly`; `serverLost` covers both the lost and the back notice.
    /// Persisted under `"notifications"` in `~/.config/omaseed/state.json`, default true, but
    /// the weekly recap's (#24 T8), off. An older file's `trackerError` key is ignored.
    Q_PROPERTY(QVariantMap notificationsEnabled READ notificationsEnabled NOTIFY
                   notificationsEnabledChanged)
    QVariantMap notificationsEnabled() const;
    /// `key` is one of "completed", "added", "errored", "serverLost", "diskFull", "weekly".
    Q_INVOKABLE void setNotificationEnabled(const QString &key, bool enabled);

    /// Board 54 W5 (DECISIONS C35): "Torrent added" for `hash`, with its name, size and
    /// category from the sync model, when the `added` switch is on and a notifier is attached.
    /// A hash the model doesn't have yet (qBittorrent's OK comes before the sync that brings
    /// the row) waits for the syncs that follow and is sent once, when it arrives; after
    /// `addedNoticeWait` with no row it is dropped quietly. Asking again for a hash already
    /// waiting changes nothing.
    Q_INVOKABLE void notifyAdded(const QString &hash);
    /// How long notifyAdded() waits for its row; 15 s until set (tests).
    void setAddedNoticeWait(std::chrono::milliseconds wait) { m_addedNoticeWait = wait; }

    /// #24 T8 (docs/DECISIONS.md C6): sends the weekly recap when it is due (Sunday evening,
    /// once) and switched on. Every sync asks; tests call it with their own clock.
    void checkWeeklyRecap();
    /// The time checkWeeklyRecap() reads; the system clock until set (tests).
    void setRecapClock(std::function<QDateTime()> clock) { m_recapClock = std::move(clock); }

    /// Where "disk almost full" fires, in GiB: default 2, never below 1 (the `diskFull`
    /// toggle is the off switch). Persisted next to the toggles as `lowDiskThresholdGiB` and
    /// pushed into SyncEngine::lowDiskThreshold as bytes. It watches one number, the
    /// server's `free_space_on_disk`, which qBittorrent reports for its default save path
    /// only; other disks and per-category paths are not covered (docs/DECISIONS.md Q16).
    Q_PROPERTY(int lowDiskThresholdGiB READ lowDiskThresholdGiB WRITE setLowDiskThresholdGiB NOTIFY
                   lowDiskThresholdGiBChanged)
    int lowDiskThresholdGiB() const;
    void setLowDiskThresholdGiB(int gib);

Q_SIGNALS:
    void notificationsEnabledChanged();
    void lowDiskThresholdGiBChanged();
    /// "show": raise the window and move the table cursor to this hash. MainView's
    /// `Connections { target: App }` block, when it has one, is where this lands.
    void showTorrentRequested(const QString &hash);
    /// An add's new torrent turned up in a sync: the table's cursor goes to it. Unlike
    /// `showTorrentRequested` it never raises the main window, so an add made in the add
    /// window leaves the main window where it is, or in the tray (DECISIONS C35 W1, #220).
    void addLanded(const QString &hash);
    /// #24 T8: "open the console" on the weekly recap: raise the window and show the seed
    /// console on `range`.
    void showConsoleRequested(const QString &range);

private:
    void loadNotificationToggles();
    void saveNotificationToggles();
    /// `m_lowDiskThresholdGiB` into the engine, as bytes.
    void applyLowDiskThreshold();
    void onNotifierActionInvoked(const QString &eventClass,
                                 const QString &subjectId,
                                 const QString &actionKey);
    /// Sends "Torrent added" for `hash` from its row; false while the model has no row.
    bool sendAddedNotice(const QString &hash);
    /// Every sync: the waiting "added" notices whose row came are sent, the late are dropped.
    void flushAddedNotices();

public:
    /// The chosen server's PathMap applied to a server-side content path; the input unchanged
    /// (and unusable as a local path) when no mapping applies or Settings' "apply path map"
    /// (`pathMapEnabled`) is off.
    QString mapContentPathToLocal(const QString &remotePath) const;

private:
    /// The chosen server's path map, as configured (whether or not it is switched on).
    core::PathMap serverPathMap() const;
    /// Feeds core::FreeSpaceProbe the server's default save path and free space again.
    void updateFreeSpace();
    /// "host:port" of the chosen server, for the server-lost body (spec §6 Fig. 21).
    QString serverHostPortText() const;
    /// Strips a `serverLost` ApiError down to the reason text the notice wants.
    static QString serverLostReasonText(const omaseed::core::ApiError &error);

    QPointer<omaseed::integration::Notifier> m_notifier;
    QPointer<omaseed::integration::Xdg> m_xdg;

    /// hash -> local content path, filled by every "completed" notice, read back by its
    /// "open folder" action.
    QHash<QString, QString> m_completedContentPaths;

    bool m_notifyCompletedEnabled = true;
    bool m_notifyServerLostEnabled = true;
    /// The quiet start (setLaunchHidden): running while a loss may still go unannounced.
    QTimer m_quietStart;
    std::chrono::milliseconds m_quietStartGrace{std::chrono::minutes(2)};
    /// A loss held back by the quiet start, with the retry period it would have announced.
    std::optional<std::pair<omaseed::core::ApiError, int>> m_heldLoss;
    bool m_notifyDiskFullEnabled = true;
    bool m_notifyErroredEnabled = true; ///< docs/28 D4 a
    bool m_notifyWeeklyEnabled = false; ///< #24 T8, off by default
    QDate m_weeklyRecapSent;            ///< the Sunday the last recap went out
    bool m_recapForced = false;         ///< OMASEED_RECAP_DUE has had its one recap
    std::function<QDateTime()> m_recapClock;
    int m_lowDiskThresholdGiB = 2;
    bool m_notificationTogglesLoaded = false;
    bool m_notifyAddedEnabled = true; ///< board 54 W5 a
    /// notifyAdded()'s hashes still waiting for their row, each with when it gives up.
    QHash<QString, QDeadlineTimer> m_addedNoticesWaiting;
    std::chrono::milliseconds m_addedNoticeWait{std::chrono::seconds(15)};

    // --- T4.5: settings ------------------------------------------------------------------
    // Everything the settings modal (spec v2 §5 Fig. 16) and the server sheet (§3 Fig. 9)
    // need from App: the server list as a model, the four mutations that go with it, a
    // throwaway connection test, and the handful of persisted flags the General and
    // Appearance panes turn. Same arrangement as the T3.4/T3.5/T4.7 blocks: one delimited
    // region at the end of the class and at the end of App.cpp.
public:
    /// The server list as a `QAbstractListModel` for the Servers pane. Never swapped out.
    Q_PROPERTY(omaseed::core::ServerListModel *serverList READ serverList CONSTANT)
    omaseed::core::ServerListModel *serverList() const { return m_serverList; }

    /// The theme reader the Appearance pane's two overrides drive. main.cpp calls this once,
    /// before the QML engine exists; not owned. Applies whatever state.json remembers.
    void attachTheme(omaseed::integration::ThemeReader *reader);

    /// Adds a server (`fields` is `ServerListModel::serverFromMap`'s shape) and returns its
    /// id, or an empty string when the fields are unusable. `secret` is the API key or the
    /// password; it goes to `SecretStore`, never to `servers.json`.
    Q_INVOKABLE QString addServer(const QVariantMap &fields, const QString &secret = QString());
    /// Edits one. An empty `secret` keeps the stored one.
    Q_INVOKABLE bool updateServer(const QVariantMap &fields, const QString &secret = QString());
    /// Why servers.json couldn't be written for the last of these, in words; empty when it was,
    /// or when nothing got that far (#394). `actionFailed` has said it too.
    Q_INVOKABLE QString serversSaveError() const;
    /// Says serversSaveError() in the footer, when there is one.
    void sayServersNotSaved();
    /// Removes one, and its secrets with it.
    Q_INVOKABLE bool removeServer(const QString &id);
    /// Makes `id` the default and moves the live engine onto it: stop, reconfigure the
    /// client (including its secret), start. The hero follows through `serverChanged`.
    Q_INVOKABLE bool setDefaultServer(const QString &id);

    /// One throwaway engine client against `fields`: its probe, then the torrents to count. Answers
    /// with `serverTested()`, always exactly once. An empty `secret` on a server that already
    /// exists reads the stored one first. In demo mode the result is fictional (there is no network
    /// to reach).
    Q_INVOKABLE void testServer(const QVariantMap &fields, const QString &secret = QString());

    // General pane -----------------------------------------------------------------------
    /// Fig. 16's first behaviour row: whether the rail shows its SERVERS group at all.
    Q_PROPERTY(bool showServersGroup READ showServersGroup WRITE setShowServersGroup NOTIFY
                   settingsChanged)
    bool showServersGroup() const;
    void setShowServersGroup(bool show);

    /// Fig. 16's second row: apply the server's path map before asking the file manager.
    Q_PROPERTY(
        bool pathMapEnabled READ pathMapEnabled WRITE setPathMapEnabled NOTIFY settingsChanged)
    bool pathMapEnabled() const;
    void setPathMapEnabled(bool enabled);

    // Appearance pane --------------------------------------------------------------------
    /// The skin (docs/DECISIONS.md C24 H11, #171): "omarchy" (the default), "console", or
    /// "desktop", Follow the desktop: the built-in Console while omarchy-console's skin is on.
    /// The theme reader resolves it (ThemeReader::skinName), and `OMASEED_SKIN`, when set,
    /// wins over it for the run without changing what is saved.
    /// A user skin's name is a choice too (C37 U1), kept while its folder is gone: Omarchy's
    /// skin is drawn then, and the folder coming back draws it again.
    Q_PROPERTY(QString skinChoice READ skinChoice WRITE setSkinChoice NOTIFY settingsChanged)
    QString skinChoice() const;
    void setSkinChoice(const QString &choice);
    /// The person's skins (`~/.config/omaseed/skins`, C37 U1), sorted, the built-ins not among
    /// them: each `{name, description, reads, reason, dropped}`, `dropped` a count. Follows the
    /// folder live. Empty with no theme reader attached.
    Q_PROPERTY(QVariantList userSkins READ userSkins NOTIFY userSkinsChanged)
    QVariantList userSkins() const;
    /// Makes the skins folder and opens it in the file manager (the Skin row's open folder).
    Q_INVOKABLE void openSkinsFolder() const;
    /// The person's skins folder: the theme reader's, else the environment's (C37 U1).
    QString skinsDir() const;

    /// Off pins the bundled Tokyo Night instead of following `omarchy-theme-set`.
    Q_PROPERTY(bool followOmarchyTheme READ followOmarchyTheme WRITE setFollowOmarchyTheme NOTIFY
                   settingsChanged)
    bool followOmarchyTheme() const;
    void setFollowOmarchyTheme(bool follow);

    /// A pixel size that replaces `shell.toml`'s `[font] base-size`; 0 follows the shell.
    Q_PROPERTY(
        int baseSizeOverride READ baseSizeOverride WRITE setBaseSizeOverride NOTIFY settingsChanged)
    int baseSizeOverride() const;
    void setBaseSizeOverride(int pixels);

    /// The window's ground (DECISIONS C24 H13, #113): "opaque", the default as for every
    /// Omarchy 4.5 app, or "translucent", the launcher's alpha (Q1) or windowAlphaOverride.
    /// A state.json from before it, with an override set, reads as translucent.
    Q_PROPERTY(QString windowGround READ windowGround WRITE setWindowGround NOTIFY settingsChanged)
    QString windowGround() const;
    void setWindowGround(const QString &ground);

    /// Window transparency in percent, 50…100, while the ground is translucent; 0 means "the
    /// default", which is `Theme.defaultWindowAlpha` (docs/DECISIONS.md Q1: `shell.toml`
    /// `[launcher] background-alpha`, 0.95 when missing); this is its override.
    Q_PROPERTY(int windowAlphaOverride READ windowAlphaOverride WRITE setWindowAlphaOverride NOTIFY
                   settingsChanged)
    int windowAlphaOverride() const;
    void setWindowAlphaOverride(int percent);

    /// #24 T5 (docs/22 §6): a row that is sending pulses, a 2 px tick at its left edge that
    /// breathes faster the more it uploads. Off by default (docs/DECISIONS.md C7).
    Q_PROPERTY(bool pulseRows READ pulseRows WRITE setPulseRows NOTIFY settingsChanged)
    bool pulseRows() const;
    void setPulseRows(bool on);
    /// The desktop asks for less motion (the settings portal's `reduced-motion`, followed by
    /// main.cpp through MotionPreference): the rows' pulse and the tide's halo hold still.
    Q_PROPERTY(
        bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY reducedMotionChanged)
    bool reducedMotion() const { return m_reducedMotion; }
    void setReducedMotion(bool reduced);

    // docs/08 §5 — the rail's look, under Settings -> Appearance.
    /// How the rail, and since N3 every palette, says there is more above or below:
    /// "chevrons" (a counted line at each end, the default), "fade" or "scrollbar". Anything
    /// else reads back as "chevrons". Settings calls it "Scroll hint"; the name is kept so
    /// the stored key stays readable.
    Q_PROPERTY(
        QString railScrollHint READ railScrollHint WRITE setRailScrollHint NOTIFY settingsChanged)
    QString railScrollHint() const;
    void setRailScrollHint(const QString &hint);
    /// The rail's own fill, as a percentage of the foreground: 0 (none, the default), 4 or 8
    /// (DECISIONS C32 D16 a: the rail only, its rows on C30's nested grounds over it).
    Q_PROPERTY(int surfaceTint READ surfaceTint WRITE setSurfaceTint NOTIFY settingsChanged)
    int surfaceTint() const;
    void setSurfaceTint(int percent);
    /// Where ↓ and ↑ are drawn: "title" (the title bar, a line under each; the default) or
    /// "status" (the status line, as C24 H15 had them). DECISIONS C32 D2 a.
    Q_PROPERTY(QString speedsPlace READ speedsPlace WRITE setSpeedsPlace NOTIFY settingsChanged)
    QString speedsPlace() const;
    void setSpeedsPlace(const QString &place);
    /// How a tracker host is fitted into the rail: "prefix" (drop a leading tracker./announce./
    /// open., the default), "left" (elide the start) or "right" (elide the end).
    Q_PROPERTY(QString trackerHostStyle READ trackerHostStyle WRITE setTrackerHostStyle NOTIFY
                   settingsChanged)
    QString trackerHostStyle() const;
    void setTrackerHostStyle(const QString &style);
    /// docs/10 §5: where Details sits. "auto" (the default: right when the window is wide
    /// enough, under the table otherwise), "right" or "bottom". `I` cycles it.
    Q_PROPERTY(QString detailsPlacement READ detailsPlacement WRITE setDetailsPlacement NOTIFY
                   settingsChanged)
    QString detailsPlacement() const;
    void setDetailsPlacement(const QString &placement);
    /// DECISIONS C47 I14: the add window's layout, "two" columns (the default; I2's fallback
    /// still applies) or "one". Appearance › Add window; no control in the window.
    Q_PROPERTY(QString addWindowLayout READ addWindowLayout WRITE setAddWindowLayout NOTIFY
                   settingsChanged)
    QString addWindowLayout() const;
    void setAddWindowLayout(const QString &layout);
    /// The rail is hidden (`ctrl+b`); remembered across runs.
    Q_PROPERTY(bool railHidden READ railHidden WRITE setRailHidden NOTIFY settingsChanged)
    bool railHidden() const;
    void setRailHidden(bool hidden);
    /// DECISIONS C32 D3: the open rail's width as its edge was dragged, in Theme.space units
    /// (so a base size change keeps the proportion); 0 is the default. The window's, not a
    /// server's. Negative values read as 0.
    Q_PROPERTY(int railWidth READ railWidth WRITE setRailWidth NOTIFY settingsChanged)
    int railWidth() const;
    void setRailWidth(int units);

    /// "auto" | "always" | "never" (plan Phase 6 T6.3). `auto` behaves as `always` until the
    /// companion widget exists; the row is here now because it is cheap.
    Q_PROPERTY(QString trayIconMode READ trayIconMode WRITE setTrayIconMode NOTIFY settingsChanged)
    QString trayIconMode() const;
    void setTrayIconMode(const QString &mode);

    /// "Start at login" (Settings › General): "off", "tray" (in the tray, no window) or
    /// "window". Read from the XDG autostart entry on disk every time, so it is what the next
    /// login will do; writing it writes or removes that entry (integration/Autostart).
    Q_PROPERTY(QString startAtLogin READ startAtLogin WRITE setStartAtLogin NOTIFY settingsChanged)
    QString startAtLogin() const;
    void setStartAtLogin(const QString &mode);

    /// This process was started with `--hidden` (the autostart entry's "tray" mode): the
    /// window does not show until asked for. First run ignores it: there is nothing to do in
    /// the tray without a server.
    Q_PROPERTY(bool launchHidden READ launchHidden CONSTANT)
    bool launchHidden() const { return m_launchHidden; }
    /// Also starts the quiet start: for `quietStartGrace` a lost server sends no notice, and
    /// if it answers within that time it sends no "back" either. At login omaseed often runs
    /// before qBittorrent (a container, a service) is up; two toasts for that are noise.
    void setLaunchHidden(bool hidden);
    /// How long a hidden start waits quietly for its server (2 min; tests shorten it). Set it
    /// before setLaunchHidden().
    void setQuietStartGrace(std::chrono::milliseconds grace) { m_quietStartGrace = grace; }

    // About pane -------------------------------------------------------------------------
    /// "omaseed 0.1.0". Not `core::versionLine()`: the About pane prints the Qt version on
    /// its own row (`qtVersionText`), so VERSION repeating it read twice (batch-2 J8).
    Q_PROPERTY(QString versionText READ versionText CONSTANT)
    QString versionText() const;
    /// The Qt this binary runs against, on its own.
    Q_PROPERTY(QString qtVersionText READ qtVersionText CONSTANT)
    QString qtVersionText() const;
    /// The public repository, and the copyable line that puts the bar widget in the bar from a
    /// terminal (Settings › Appearance does the same with a switch).
    Q_PROPERTY(QString repoUrl READ repoUrl CONSTANT)
    QString repoUrl() const;
    Q_PROPERTY(QString barWidgetCommand READ barWidgetCommand CONSTANT)
    QString barWidgetCommand() const;

Q_SIGNALS:
    /// Any of the persisted settings above moved.
    void settingsChanged();
    void userSkinsChanged();
    void reducedMotionChanged();
    /// One `testServer()` finished. `id` is the id the caller passed in `fields` (empty for a
    /// server that is not saved yet), so a sheet can tell its own answer from another's.
    /// When the server turned the credential down, `error` says so in words
    /// (`credentialRefusedText`) and `errorDetail` carries the raw error, for a dim second
    /// line; otherwise `error` is the raw error and `errorDetail` is empty.
    ///
    /// `info` (#84, C25 K4–K9) says which engine answered: `engine` ("qbittorrent", …, ""
    /// when none did), `engineName`, `endpoint` (K6: where it answered), `refused` (K8, K9: a
    /// version omaseed refuses or an engine it can't drive yet; no "save anyway"),
    /// `versionRefused`, `unrecognised` (K8: something answered as no engine; "save anyway"
    /// stays), `wantsSignIn`, and Deluge's `daemons` and `daemonConnected` (K10).
    void serverTested(const QString &id,
                      bool ok,
                      const QString &version,
                      const QString &apiVersion,
                      int torrentCount,
                      int latencyMs,
                      const QString &error,
                      const QString &errorDetail,
                      const QVariantMap &info = QVariantMap());

private:
    void loadSettings();
    void saveSettings();
    void applyAppearance();
    /// state.json, section by section. A demo reads it but never writes it: its changes
    /// (appearance, notices, columns, the delete default) stay in memory, so an agent's
    /// `--demo` run cannot change how the real app starts next time.
    QJsonObject stateSection(const QString &key) const;
    void writeStateSection(const QString &key, const QJsonObject &value);
    QJsonObject m_demoState;
    /// The shared tail of `testServer()`: run the probe with the secret already resolved.
    /// `announce` false (probeOtherServers) only updates the server list: no `serverTested`.
    /// `only` is the engine to ask (K4's chip, or a saved server's own); Unknown recognises it
    /// first (EngineRecognizer, K5). An engine this build drives (qBittorrent, Transmission)
    /// then gets its signed-in probe and its count (runEngineTest).
    void runServerTest(const omaseed::core::Server &server,
                       const QString &secret,
                       bool announce,
                       omaseed::core::EngineKind only);
    /// `connectHost` (Deluge, C25 K10): the daemon the step picked, connected before the probe.
    void runEngineTest(const omaseed::core::Server &server,
                       const QString &secret,
                       bool announce,
                       const QElapsedTimer &elapsed,
                       omaseed::core::EngineKind engine,
                       const QString &connectHost = QString());
    /// A probe that passed: count the torrents, then answerTest.
    void countForTest(omaseed::core::EngineClient *client,
                      const QString &id,
                      bool announce,
                      const omaseed::core::ServerInfo &serverInfo,
                      int latency,
                      const QVariantMap &info);
    /// The end of a test: the throwaway client goes, the server list's row and (`announce`)
    /// serverTested hear the result.
    void answerTest(omaseed::core::EngineClient *client,
                    const QString &id,
                    bool announce,
                    bool ok,
                    const omaseed::core::ServerInfo &serverInfo,
                    int count,
                    int latency,
                    const QString &error,
                    const QString &detail,
                    const QVariantMap &info);
    /// C25 K10: after a Deluge probe (`probed`, or none: deluge-web has no daemon), the
    /// daemons it knows go in `info.hosts`, and `info.daemonStep` says whether the sheet asks
    /// which one (none connected, or several and `chosen` isn't the connected one).
    /// `info.daemon` is the one to store with the server.
    void testDelugeDaemons(omaseed::core::DelugeEngine *deluge,
                           const QString &id,
                           bool announce,
                           int latency,
                           const std::optional<omaseed::core::ServerInfo> &probed,
                           const QVariantMap &info,
                           const QString &chosen,
                           const QString &connectHost);
    /// serverTested's `info` for `engine` answering at `endpoint`.
    QVariantMap testInfo(omaseed::core::EngineKind engine, const QUrl &endpoint) const;
    /// Servers probeOtherServers() is waiting on.
    QSet<QString> m_probing;

    omaseed::core::ServerListModel *m_serverList =
        new omaseed::core::ServerListModel(m_servers, m_secrets, this);
    QPointer<omaseed::integration::ThemeReader> m_themeReader;

    bool m_pathMapEnabled = true;
    bool m_followOmarchyTheme = true;
    int m_baseSizeOverride = 0;
    int m_windowAlphaOverride = 0;
    QString m_windowGround = QStringLiteral("opaque");
    QString m_skinChoice = QStringLiteral("omarchy");
    QString m_trayIconMode = QStringLiteral("auto");
    bool m_launchHidden = false;
    bool m_pulseRows = false;
    bool m_reducedMotion = false;
    QString m_railScrollHint = QStringLiteral("chevrons");
    int m_surfaceTint = 0;
    QString m_trackerHostStyle = QStringLiteral("prefix");
    bool m_railHidden = false;
    bool m_settingsLoaded = false;
    // --- end T4.5 --------------------------------------------------------------------------
    // --- T4.3: torrent actions ---
    // Every action of spec §3 Fig. 6/7/8/11 and Fig. 26's "act" column that touches the
    // server lives here, over the engine client. Each one no-ops in demo mode (logging
    // "demo: <action> <n>") and otherwise reports a failure through `actionFailed` rather
    // than throwing it away, the way `toggleAltSpeed`/`pauseTorrents` do above.
public:
    /// The remembered state of Fig. 6's "also delete files from disk" toggle. Persisted under
    /// the `"deleteFiles"` section of `~/.config/omaseed/state.json`.
    Q_PROPERTY(bool deleteFilesDefault READ deleteFilesDefault WRITE setDeleteFilesDefault NOTIFY
                   deleteFilesDefaultChanged)
    bool deleteFilesDefault() const;
    void setDeleteFilesDefault(bool value);

    /// DECISIONS C18 D6: how many times the selection bar has shown its mouse hint ("ctrl+click
    /// add · shift+click range") after a plain click; it stops at 3. Kept in state.json's
    /// `"hints"` section.
    Q_PROPERTY(int selectionHintsShown READ selectionHintsShown WRITE setSelectionHintsShown NOTIFY
                   selectionHintsShownChanged)
    int selectionHintsShown() const;
    void setSelectionHintsShown(int count);

    /// `p`/`P`: stop/start decided from the cursor torrent's own state (the first hash of
    /// `hashes`), applied to every hash in the selection; `forceStart` always starts with the
    /// force flag set.
    Q_INVOKABLE void stopStart(const QStringList &hashes);
    /// The selection bar's two buttons (docs/17 M9.3): a selection can hold stopped and
    /// running torrents, so each one says which way it goes instead of following the first.
    Q_INVOKABLE void startTorrents(const QStringList &hashes);
    Q_INVOKABLE void stopTorrents(const QStringList &hashes);
    /// DECISIONS C20 (#107): "retry" on errored torrents, the error block's first action and
    /// the actions menu's own row. A start, which clears the error in qBittorrent and makes it
    /// try again.
    Q_INVOKABLE void retryTorrents(const QStringList &hashes);
    /// C20 (#142): whether `hash` is in error and stopped, as qBittorrent's `stopped` filter
    /// last said (SyncEngine::readErrorStops); what the row's "stopped" and `torrentRow()`'s
    /// `errorStopped` say.
    bool errorStopped(const QString &hash) const;
    Q_INVOKABLE void forceStart(const QStringList &hashes);
    Q_INVOKABLE void recheck(const QStringList &hashes);
    Q_INVOKABLE void reannounce(const QStringList &hashes);
    /// The Trackers tab's `d` (Fig. 3): trackers off one torrent, in one call (the tab's
    /// selection, or the cursor's row, #51 D15).
    Q_INVOKABLE void removeTrackers(const QString &hash, const QStringList &urls);
    /// The Trackers tab's `a` (ruling Q4): announce URLs onto one torrent. The details pane
    /// polls again once the server has them.
    Q_INVOKABLE void addTrackers(const QString &hash, const QStringList &urls);
    /// The HTTP sources tab's `a` (#10): web seed URLs onto one torrent; the list is asked
    /// for again once the server has them.
    Q_INVOKABLE void addWebSeeds(const QString &hash, const QStringList &urls);
    /// The HTTP sources tab's `d` (#10): web seeds off one torrent, in one call.
    Q_INVOKABLE void removeWebSeeds(const QString &hash, const QStringList &urls);
    /// The Peers tab's `a` (ruling Q4): `host:port` peers onto one torrent.
    Q_INVOKABLE void addPeers(const QString &hash, const QStringList &peers);
    /// The Peers tab's `b` (ruling Q4): `host:port` peers into qBittorrent's IP filter, in
    /// one call. The ban is permanent and global (every torrent, until removed in
    /// qBittorrent's settings), so the view asks first.
    Q_INVOKABLE void banPeers(const QStringList &addresses);
    /// The add-tracker and add-peer sheets' light check (core::PeerInput): `{entries,
    /// invalid}`, the accepted entries and the first refused one ("" when none was).
    Q_INVOKABLE QVariantMap checkTrackerUrls(const QString &text) const;
    Q_INVOKABLE QVariantMap checkPeers(const QString &text) const;
    /// The add-HTTP-source sheet's check: http or https URLs with a host (#10).
    Q_INVOKABLE QVariantMap checkWebSeedUrls(const QString &text) const;

    Q_INVOKABLE void setCategory(const QStringList &hashes, const QString &name);
    Q_INVOKABLE void addTags(const QStringList &hashes, const QStringList &tags);
    Q_INVOKABLE void removeTags(const QStringList &hashes, const QStringList &tags);

    Q_INVOKABLE void setLocation(const QStringList &hashes, const QString &path);
    /// `dl`/`ul` in bytes/s, -1 = unchanged, 0 = unlimited. `ratio` and `seedingMinutes`
    /// always go together through torrents/setShareLimits: -2 = use the global default,
    /// -1 = no limit, >=0 the limit itself (`seedingMinutes` is the API's own unit).
    /// `shareLimitAction` (T5.5 Q14) is the wire name of what happens when a limit is
    /// reached — Default, Stop, Remove, RemoveWithContent, EnableSuperSeeding; empty reads
    /// as Default. It goes on the wire when `supportsShareLimitAction` is true (Default
    /// included: 5.2.3 answers 400 without the field) and is left off for a server known to
    /// be older than API 2.15.1. `inactiveSeedingMinutes` rides in the same call (same
    /// sentinels); the sheet has no field for it, so it passes each torrent's own value
    /// (`torrentRow().inactiveSeedingTimeLimit`) and an untouched limit survives the apply.
    Q_INVOKABLE void setLimits(const QStringList &hashes,
                               qint64 dl,
                               qint64 ul,
                               double ratio,
                               qint64 seedingMinutes,
                               const QString &shareLimitAction = QString(),
                               qint64 inactiveSeedingMinutes = -2);

    /// The sheet's fallback rename (the table's inline editor is the primary one).
    Q_INVOKABLE void rename(const QString &hash, const QString &name);

    Q_INVOKABLE void queueUp(const QStringList &hashes);
    Q_INVOKABLE void queueDown(const QStringList &hashes);

    Q_INVOKABLE void remove(const QStringList &hashes, bool deleteFiles);

    /// docs/12 G4: sequential download, first/last pieces first, super seeding and automatic
    /// torrent management, set to `on` on every hash (a mixed selection comes out uniform).
    /// In demo mode the fictional rows change locally.
    Q_INVOKABLE void setSequentialDownload(const QStringList &hashes, bool on);
    Q_INVOKABLE void setFirstLastPiecePrio(const QStringList &hashes, bool on);
    Q_INVOKABLE void setSuperSeeding(const QStringList &hashes, bool on);
    Q_INVOKABLE void setAutoManagement(const QStringList &hashes, bool on);

    /// `y`/`Y`: no server round trip, so it runs in demo mode too.
    Q_INVOKABLE void copyToClipboard(const QString &text) const;
    /// `o`: the cursor torrent's `contentPath`, mapped through the server's `PathMap` and
    /// handed to `Xdg::showInFileManager`.
    Q_INVOKABLE void openFolder(const QString &hash);
    /// docs/44 D13 (#121), "Show both folders": a stuck move's incomplete folder (its content
    /// there) and the destination it never reached, each mapped and shown in the file manager.
    Q_INVOKABLE void showBothFolders(const QString &hash);
    /// DECISIONS C61 FT5 (#330's B2): a copy there that checked short: "download the rest
    /// there" points it at that copy again and rechecks (locate's way, C50 GT2), so it fills
    /// the copy; the source stays for the person. The block goes.
    Q_INVOKABLE void downloadRestThere(const QString &hash);
    /// The same block's "show both folders": its content at the source (where it is now) and
    /// the copy there, each mapped and shown in the file manager.
    Q_INVOKABLE void showBothCopies(const QString &hash);
    /// docs/44 D13: what a stuck move left in its destination, read on this machine when
    /// omaseed can see it (FreeSpaceProbe::localPathFor): "Partial copies are left in
    /// /mnt/media/Downloads/Album: 699 files, 22 MB." or "No partial copies are left in the
    /// destination."; "" when it can't see the destination (the block keeps "may be left").
    Q_INVOKABLE QString stuckMoveCopies(const QString &hash) const;
    /// `browse` / `ctrl+o` in the location sheet and Save to's `browse` in the add sheet (#41):
    /// the portal's folder picker, starting at
    /// `startDir`. An empty result means the picker was cancelled or no portal answered; the
    /// caller keeps whatever was typed.
    Q_INVOKABLE QString pickDirectory(const QString &startDir) const;
    /// Browse (#41, docs/27 D12 a): where the folder picker opens for `serverPath`, a path
    /// the server sees. Its local side when the server's path map (switched on) covers it,
    /// else the path itself.
    Q_INVOKABLE QString browseStartFor(const QString &serverPath) const;
    /// Browse: a folder picked on this machine, as the server is to be told it.
    /// `{path, local, mapped, outside, mappings}`: `path` is what the field takes; `mapped`
    /// when the map rewrote it; `outside` when the server has a map (switched on) and the pick
    /// lies outside every mapping, so the server may not see it; `mappings` lists them as
    /// "local → remote, …". Without a map the pick is taken as it is.
    Q_INVOKABLE QVariantMap serverPathForPick(const QString &localPath) const;

    /// docs/32 D3, D4 (#55): hides the move, rename or part file failure shown on `hash`'s
    /// General tab for good. Kept in state.json (`"failures"`), per server.
    Q_INVOKABLE void dismissFailure(const QString &hash);
    /// docs/32 E1 (D6): the newest .torrent copy that couldn't be written: `folder` (the
    /// export folder it tried), `text` ("The last copy failed: Permission denied, writing
    /// x.torrent"), `loggedAtText`, `line`; empty when there is none. Settings → Downloads
    /// shows it under the export folders while one of them is that folder.
    Q_PROPERTY(QVariantMap exportFailure READ exportFailure NOTIFY exportFailureChanged)
    QVariantMap exportFailure() const;

private:
    /// The live server's dismissed failures from state.json into ProblemLog, and back.
    void loadDismissedFailures();
    void saveDismissedFailures();

    // --- docs/32 §6 (#56): the log face ------------------------------------------------------
public:
    /// qBittorrent's whole log, read while the face shows (QML sets its `active`).
    Q_PROPERTY(omaseed::core::ServerLog *serverLog READ serverLog CONSTANT)
    omaseed::core::ServerLog *serverLog() const;
    /// The lines the face lists. Its levels (D10) are kept in state.json (`"log"`), per server.
    Q_PROPERTY(omaseed::core::LogFilterModel *logLines READ logLines CONSTANT)
    omaseed::core::LogFilterModel *logLines() const { return m_logLines; }

private:
    void loadLogLevels();
    void saveLogLevels();
    omaseed::core::LogFilterModel *m_logLines = nullptr;
    bool m_loadingLogLevels = false;
    // --- end #56 -----------------------------------------------------------------------------

public:
Q_SIGNALS:
    void deleteFilesDefaultChanged();
    void selectionHintsShownChanged();
    /// A server action from this block came back with an error. MainView shows it in the
    /// footer facts for a few seconds.
    void actionFailed(const QString &action, const QString &message);
    /// docs/32 D2 (N1): a move, rename or delete omaseed asked for was answered "OK" and then
    /// failed, says qBittorrent's log ("x.bin didn't move: Permission denied"). `hashes` are
    /// the torrents it is about still in the list, empty after a delete.
    void loggedFailure(const QString &text, const QStringList &hashes);
    void exportFailureChanged();
    /// `loadDuplicateTrackers`' answer: `missing` (what a merge would add) and `existing`
    /// (the torrent's real trackers, without qBittorrent's DHT / PeX / LSD rows).
    void duplicateTrackersLoaded(const QString &hash,
                                 const QStringList &missing,
                                 const QStringList &existing);
    /// `mergeTrackers` went through: `count` trackers were added to `hash`.
    void trackersMerged(const QString &hash, int count);
    /// `findFilesMatch`' answer for `token`: one map per library torrent holding the files,
    /// seeding ones first: `hash`, `name`, `tracker` (its host, or ""), `stateText`,
    /// `ratioText`, `seeding`, `savePath` and `layout` (what the add should take: "Original" or
    /// "NoSubfolder"), `fileCount`, `contentPath` (the folder on the server). Torrents that
    /// already share one folder are answered once.
    void filesMatchFound(const QString &token, const QVariantList &matches);
    /// `C`/`t`: T4.4's category/tag palettes answer these; this block only raises them.
    void categoryPickerRequested(const QStringList &hashes);
    void tagPickerRequested(const QStringList &hashes);

private:
    /// True (and logged) in demo mode, where none of these actions may touch a network.
    bool demoGuard(const QString &action, int count);
    /// G4: the hashes whose `member` (the torrent's `field`) is not `on` yet (what an
    /// endpoint must change). A change still pending in the engine counts as done, so a
    /// second press before the server has answered does not flip the same torrents back.
    QStringList hashesNotAt(const QStringList &hashes,
                            bool on,
                            bool omaseed::core::Torrent::*member,
                            omaseed::core::TorrentField field) const;
    /// G4 / M12: shows `field` = `on` on `hashes` at once (SyncEngine's pending values) and
    /// sends `reply`'s request; its answer settles them, a refusal puts the old value back.
    void sendOption(const QStringList &hashes,
                    bool on,
                    bool omaseed::core::Torrent::*member,
                    omaseed::core::TorrentField field,
                    omaseed::core::Reply<omaseed::core::Done> *reply,
                    const QString &action);
    /// G4 in demo mode: sets `field` to `on` on the fictional rows and returns true.
    bool applyDemoOption(const QStringList &hashes,
                         bool omaseed::core::Torrent::*member,
                         omaseed::core::TorrentField field,
                         bool on,
                         const QString &action);
    /// A refused action, in the footer's words (docs/33 D23): `hashes` and `folder` name
    /// what it was about when the request does not.
    void reportActionResult(const QString &action,
                            const omaseed::core::Result<omaseed::core::Done> &result,
                            const QStringList &hashes = {},
                            const QString &folder = {});
    void loadDeleteFilesDefault();
    int m_selectionHintsShown = -1; ///< -1 until read from state.json
    /// What `p` (stopStart) does to `torrent`: start it when stopped, stop it otherwise. An
    /// errored torrent is stopped (DECISIONS C20, amending docs/28's "try again"), unless it
    /// already is: then `p` starts it, which is the retry. `torrentRow()`'s `stopped` field
    /// says the same.
    bool startsOnToggle(const omaseed::core::Torrent &torrent) const;

    bool m_deleteFilesDefault = false;
    bool m_deleteFilesDefaultLoaded = false;
    // --- end T4.3 ------------------------------------------------------------------------
    // --- end T4.7 ----------------------------------------------------------------------------

    // --- T4.4: palettes ---------------------------------------------------------------------
    // Jump (`ctrl+k`), category, tags, sort and columns are all `Kit/Palette` over data this
    // block hands them. None of it is view state (that stays in the QML palettes and in
    // `TorrentTable`); this is only the parts that need the client, the models App already
    // owns, or `StateFile` (the columns/sort round trip, keyed by server id).
public:
    /// The jump palette's rows: every torrent whose name or tracker host matches `query`
    /// (case-insensitive substring-or-subsequence per whitespace-separated word, empty query
    /// matches everything), or whose v1/v2 infohash *starts with* it (a hex-only query, no
    /// subsequence: 40 hex characters match almost any subsequence). Newest match first is
    /// NOT guaranteed — the
    /// library's own order is kept. Capped at `limit` rows; `jumpMatchCount()` is the true
    /// count. Each row is `{key: hash, title: name, meta: stateText, detail: "<category> ·
    /// <sizeText> · <progressText or "ratio X.X">"}` (spec §4 Fig. 12).
    Q_INVOKABLE QVariantList jumpMatches(const QString &query, int limit = 50) const;
    /// The true number of matches `jumpMatches()` would find without the cap.
    Q_INVOKABLE int jumpMatchCount(const QString &query) const;

    /// POST torrents/createCategory with no save path (Fig. 13's "new name creates it").
    Q_INVOKABLE void createCategory(const QString &name);
    /// The category palette's `create "x"` on torrents: set the category only once the server
    /// has created it (two parallel requests could set it first and get a 409). Both
    /// failures reach the footer.
    Q_INVOKABLE void createAndApplyCategory(const QStringList &hashes, const QString &name);
    /// POST torrents/setCategory. A no-op in demo mode beyond a log line.
    Q_INVOKABLE void applyCategory(const QStringList &hashes, const QString &name);

    /// POST torrents/createTags with one tag.
    Q_INVOKABLE void createTag(const QString &name);
    /// torrents/addTags for `added`, torrents/removeTags for `removed`. A no-op in demo mode
    /// beyond a log line.
    Q_INVOKABLE void
    applyTags(const QStringList &hashes, const QStringList &added, const QStringList &removed);
    /// The tags of one torrent, split the way `torrentRow()`'s `tagsText` joins them, for the
    /// tag palette's per-row `checked` state.
    Q_INVOKABLE QStringList tagsOf(const QString &hash) const;

    /// The key `saveTableState()`/`tableState()` persist under: the chosen server's id, or
    /// `"demo"` under `--demo`, or an empty string with no server (nothing persists then).
    Q_INVOKABLE QString tableStateKey() const;
    /// Writes a server's own table state (`sortRole`, `sortOrder`, the folds) under
    /// `"tables"."<key>"` of `state.json`; the columns and the details' sizes are the
    /// layout's (DECISIONS C49 LY7 a), so the keys that held them before v0.27 are never
    /// written (#288 build call 6, v0.28.0). A no-op when `tableStateKey()` is empty.
    Q_INVOKABLE void saveTableState(const QString &key, const QVariantMap &state);
    /// The map `saveTableState()` wrote for `key`, or an empty map.
    Q_INVOKABLE QVariantMap tableState(const QString &key) const;

    /// docs/30 D7 (#61): the action ids of the last five commands run from the command
    /// palette, newest first, from `"commands"."recent"` of `state.json`.
    Q_INVOKABLE QStringList recentCommands() const;
    /// Puts `id` at the front of `recentCommands()`, dropping an older copy and the sixth.
    Q_INVOKABLE void noteCommandRun(const QString &id);

Q_SIGNALS:
    /// The jump palette's `tab` (Fig. 12's "tab actions"): jump to `hash`, then open the
    /// actions menu on it. `MainView`'s `Connections` block answers it.
    void showActionsRequested(const QString &hash);
    /// T4.3's `C`/`t` (or the AddSheet's chips) ask App for the category/tag picker; this
    /// block's `Connections { target: App }` in MainView opens `CategoryPalette`/`TagPalette`
    /// on `hashes` in response.

private:
    // --- end T4.4 ------------------------------------------------------------------------
    // --- T4.2: add flow ---------------------------------------------------------------------
    // Everything the add sheet (spec §3 Fig. 5) and the duplicate sheet (Fig. 10) need from
    // App: local parsing of what the user pasted, dropped, picked or handed over on the
    // command line, the duplicate test, and the POST itself. Same arrangement as the blocks
    // above: one block at the end of the class and one at the end of App.cpp.
    /// The add sheet's file picker (docs/11 D1): the files of the `.torrent` the sheet shows,
    /// filled by `loadAddFiles(token)`.
    Q_PROPERTY(omaseed::core::AddFilesModel *addFiles READ addFiles CONSTANT)
    /// #390: the same for the add window's sheet, which can be open beside the main window's.
    Q_PROPERTY(omaseed::core::AddFilesModel *windowAddFiles READ windowAddFiles CONSTANT)
    /// docs/29 (#44): the lookup of the magnet or link the add sheet shows (its Files row).
    Q_PROPERTY(omaseed::core::MetadataLookup *addLookup READ addLookup NOTIFY addLookupChanged)
    /// #408: the same for the add window's sheet: each is on its own torrent's.
    Q_PROPERTY(omaseed::core::MetadataLookup *windowAddLookup READ windowAddLookup NOTIFY
                   windowAddLookupChanged)
    /// #193: an add pressed while the server was still being asked for that magnet's files waits
    /// for the answer (see AddLookups); the sheet's Files row says so.
    Q_PROPERTY(bool addWaitsForList READ addWaitsForList NOTIFY addWaitsForListChanged)

public:
    omaseed::core::AddFilesModel *addFiles() const { return m_addFiles; }
    omaseed::core::AddFilesModel *windowAddFiles() const { return m_windowAddFiles; }
    omaseed::core::MetadataLookup *addLookup() const;
    omaseed::core::MetadataLookup *windowAddLookup() const;
    bool addWaitsForList() const;

    /// docs/29 D1: asks the current server for the metadata of the magnet or link in
    /// `addable` (parseAddable's map), on its own client so the session keeps the answer.
    /// A magnet whose trackers the library's private torrents announce to is not asked
    /// about (D7, F5). The same magnet again changes nothing. On the 200, `metadataFetched`.
    /// `files` says which sheet asks, as its own model (`addFiles` when not given).
    Q_INVOKABLE void lookUpMetadata(const QVariantMap &addable,
                                    omaseed::core::AddFilesModel *files = nullptr);
    /// The server may be looking up the magnet `addable` right now: an add of it has to wait
    /// (#193).
    bool isLookedUp(const QVariantMap &addable) const;
    /// The sheet of `files` let go of the source: polling stops, qBittorrent goes on (D6 a). The
    /// other sheet's lookup goes on, of the same magnet too (#408).
    Q_INVOKABLE void stopMetadataLookup(omaseed::core::AddFilesModel *files = nullptr);
    /// A test seam: `ms` >= 0 freezes the lookup's clock there (and lets it read it), < 0
    /// gives it the real clock back. The QML tests walk the board's timings with it.
    Q_INVOKABLE void setLookupTestClock(double ms);
    /// `OMASEED_DEMO_ADD=magnet`: a magnet of the demo .torrent, which a demo lookup answers
    /// with that torrent's files. Empty outside demo mode.
    Q_INVOKABLE QString demoMagnet() const;

    /// Shows the files of the parsed `.torrent` behind `token` in `files` (`addFiles` when not
    /// given), every one at "normal"; empties it when the token names nothing (a magnet, a
    /// URL, a stale parse).
    Q_INVOKABLE void loadAddFiles(const QString &token,
                                  omaseed::core::AddFilesModel *files = nullptr);
    /// #390: the parses the open sheet of `files` still shows, a batch's every row; they are kept
    /// for its add, however many. An empty list once it closes.
    Q_INVOKABLE void holdTorrentFiles(omaseed::core::AddFilesModel *files,
                                      const QStringList &tokens);
    /// #67: where the add sheet would put the files of the `.torrent` behind `where.token`
    /// (`savePath`, `autoTMM`, `category`, `contentLayout`, as the add request has them), so
    /// `files` refuses a rename onto something already on disk there. Sees nothing unless
    /// this machine reads the server's disks (#29), as the library's renames (#64).
    Q_INVOKABLE void setAddFilesWhere(const QVariantMap &where,
                                      omaseed::core::AddFilesModel *files = nullptr);
    /// DECISIONS C47 I6: tree · flat for one window's file pane, `scope` "add" (both add
    /// sheets' trees) or "details" (details' files). A real run (start()) keeps each in state.json.
    Q_INVOKABLE void setFilesView(const QString &scope, bool flat);

    /// What one line of "magnet / http(s) URL / .torrent path / info hash" is, as the sheet
    /// draws it:
    ///   kind         "magnet" | "url" | "file" | "none"
    ///   bareHash     a magnet that was typed as a bare info hash (#147); `value` is the
    ///                magnet it stands for
    ///   valid        bool, false when nothing recognisable was in `text`
    ///   pending      bool, true while a .torrent is still being read and hashed
    ///   name         the parsed name, or a URL's last path segment
    ///   sizeText     "2.34 GB", empty when the source does not say
    ///   totalSize    the same in bytes, absent when the source does not say
    ///   trackers     a `.torrent`'s announce URLs, or a magnet's `tr=`, deduplicated
    ///   isPrivate    a `.torrent` carries the private flag (always false for a magnet)
    ///   infoHashV1 / infoHashV2   lowercase hex, empty when unknown
    ///   v2Only       a `.torrent` with no v1 metadata; its infoHashV1 names nothing
    ///   value        what goes to the server (the magnet, the URL, the file path)
    ///   token        the key `addTorrent` uses to find a picked file's bytes again
    ///   fileCount    a `.torrent`'s number of files (0 for a magnet or a URL)
    ///   error        why `valid` is false
    /// A magnet and a URL are answered in the return value. A `.torrent` is read and hashed
    /// on a worker thread (plan §4: never on the GUI thread) and answered a second time
    /// through `addableParsed`; the returned map has `pending: true` until then.
    Q_INVOKABLE QVariantMap parseAddable(const QString &text);

    /// `ctrl+o` in the add sheet: the file chooser for one `.torrent`. Uses
    /// QFileDialog::getOpenFileContent, so no widget window of our own is ever mapped and
    /// the XDG portal serves the dialog under Wayland. The chosen file is parsed like any
    /// other and reported through `addableParsed` (with `source: "file"`).
    Q_INVOKABLE void pickTorrentFile();
    /// #40: the same chooser for several `.torrent` files at once (QFileDialog's portal
    /// picker, multi-select); their paths, or an empty list when it was cancelled.
    Q_INVOKABLE QStringList pickTorrentFiles();
    /// #40: every source in a pasted or dropped text, in order: one per line, links side by
    /// side on one line, and magnets glued together (a single-line field drops the line
    /// breaks between them). Each is what `parseAddable` takes.
    Q_INVOKABLE QStringList splitAddables(const QString &text) const;

    /// Fig. 10's test: the library row either infohash already occupies (`torrentRow`'s
    /// fields), or an empty map. Both hashes are matched against the maindata `infohash_v1`/
    /// `infohash_v2` fields as well as the key (see `TorrentFile::torrentIdFor`).
    Q_INVOKABLE QVariantMap findDuplicate(const QString &hashV1, const QString &hashV2) const;

    /// DECISIONS C57 AX6–AX8 (board 68 §6): the category the library's torrents on the
    /// source's tracker hosts agree on (core::CategoryGuess), as `{category, matching, total,
    /// host, labelled, text}`, or an empty map. `trackers` are the source's announce URLs (a
    /// magnet's `tr=`), `hash` its own infohash, never counted. Nothing on an engine with no
    /// one-per-torrent group (Transmission's labels are tags in kind, K14), nothing for a
    /// category the server no longer has. On Deluge it is the label (`labelled`, K27).
    Q_INVOKABLE QVariantMap guessCategory(const QStringList &trackers, const QString &hash) const;

    /// docs/25 §2 (#26): Fig. 10 asks which of the duplicate source's `urls` the torrent
    /// `hash` lacks. Answered through `duplicateTrackersLoaded` once `torrents/trackers` has
    /// come back (core::TrackerMerge decides what counts as the same tracker).
    Q_INVOKABLE void loadDuplicateTrackers(const QString &hash, const QStringList &urls);
    /// Fig. 10's `merge N trackers`: adds `urls` to `hash`, then `trackersMerged`.
    Q_INVOKABLE void mergeTrackers(const QString &hash, const QStringList &urls);

    /// docs/25 §3 (#27): looks in the library for the files of the `.torrent` parsed under
    /// `token`, already on disk under another (complete) torrent: same total size first, then
    /// every file's path and size through `torrents/files` (core::LibraryMatch, exact matches
    /// only). Answered through `filesMatchFound`; an empty list when there is none.
    Q_INVOKABLE void findFilesMatch(const QString &token);

    /// Adds what the sheet holds: `parseAddable`'s map plus `category`, `tags` (list),
    /// `savePath`, `autoTMM`, `contentLayout` ("Original" | "Subfolder" | "NoSubfolder"),
    /// `upLimitKb` (KB/s, 0 or absent = unlimited), `sequentialDownload`, `skipChecking` and
    /// `stopped`, plus `rename` (the torrent's name; empty keeps its own), `dlLimitKb`,
    /// `firstLastPiecePrio` and, for a `.torrent`, `filePriorities` (one per file id,
    /// `addFiles.priorityList()`). qBittorrent takes no file priorities on a file upload, so
    /// when any of them is not "normal" the torrent is added stopped, the priorities are set
    /// with `torrents/filePrio`, and it is started unless `stopped` asked otherwise.
    /// Answers with `addFinished`; on success the new hash, once the next sync
    /// brings it, also travels as `addLanded` so the table's cursor lands on it.
    /// In demo mode nothing is sent: the add is logged and reported as a success.
    ///
    /// #40, the sheet's batch: a request with `items` (a list of `parseAddable` maps) adds
    /// all of them in one `torrents/add` under the request's options (no rename, no file
    /// choices), and answers one `addFinished` with the first one's hash.
    ///
    /// Board 54 W5 (#219): a request with `notifyAdded: true` (the add window's) asks for
    /// `notifyAdded` on every torrent qBittorrent took, a batch's each, once it answers OK.
    ///
    /// #390: a request's `ask`, a number from `newAddAsk()`, comes back with its `addFinished`.
    Q_INVOKABLE void addTorrent(const QVariantMap &request);
    Q_INVOKABLE int newAddAsk() { return ++m_lastAddAsk; }

    /// `OMASEED_DEMO_ADD`: the text a `--demo` run drops into the sheet when it opens, so
    /// Fig. 5 and Fig. 10 can be screenshot reproducibly. Empty everywhere else.
    Q_INVOKABLE QString demoAddText() const;
    /// The example `.torrent` behind `OMASEED_DEMO_ADD=torrent` (DemoData::demoTorrentBytes),
    /// written once into a private temporary directory of this process; its path. Empty
    /// outside demo mode.
    Q_INVOKABLE QString demoTorrentPath() const;

    /// The add sheet's "in Downloads" (manual box M7): the newest `.torrent` files in
    /// `downloadsFolder` (core::TorrentFolderScan, at most five), filled by `scanDownloads()`.
    /// Each entry: `path`, `name`, `sizeText`, `ageText` (the file's time, as
    /// Format::relativeTime words it), `infoHashV1`, `infoHashV2`, and `inLibrary` (the
    /// library already holds that infohash: `findDuplicate`).
    Q_PROPERTY(
        QVariantList downloadsTorrents READ downloadsTorrents NOTIFY downloadsTorrentsChanged)
    /// Where `scanDownloads` looks: the user's Downloads (QStandardPaths::DownloadLocation)
    /// until something is written here. A test seam: nothing in the app writes it. A demo run
    /// lists nothing unless it is set, so no real file name lands in a screenshot.
    Q_PROPERTY(QString downloadsFolder READ downloadsFolder WRITE setDownloadsFolder NOTIFY
                   downloadsFolderChanged)
    Q_PROPERTY(int freeSpaceRevision READ freeSpaceRevision NOTIFY freeSpaceChanged)

public:
    QVariantList downloadsTorrents() const { return m_downloadsTorrents; }
    QString downloadsFolder() const;
    void setDownloadsFolder(const QString &folder);

    /// Reads `downloadsFolder` on the thread pool (the files are parsed and hashed) and
    /// answers through `downloadsTorrents`. The sheet calls it each time it opens; a scan
    /// overtaken by a newer one is dropped. Each entry's `inLibrary` then follows the library
    /// as torrents come and go, without another scan.
    Q_INVOKABLE void scanDownloads();

    /// docs/25 §4 (#29): how much room Save to has, for the add sheet's line under it.
    ///   source        "default" (the server's own `free_space_on_disk`), "local" (read on
    ///                 this machine, core::FreeSpaceProbe) or "unknown"
    ///   bytesFree     the room, 0 when unknown
    ///   bytesTotal    the drive's size for "local", 0 otherwise
    ///   where         the mount point for "local", "" otherwise
    ///   defaultFree   the server's own figure, for scale when the answer is unknown
    /// `freeSpaceRevision` moves whenever any of it may have changed.
    Q_INVOKABLE QVariantMap freeSpaceFor(const QString &savePath) const;
    int freeSpaceRevision() const { return m_freeSpaceRevision; }

    /// DECISIONS C47 I8–I12 (on #271's facts): the room of one add through the server's temp
    /// folder, for the add sheet's two lines. Read again on `freeSpaceRevision`, which also
    /// moves when the downloads in progress change what they still take (I10).
    ///   hasTemp        the add goes through a temp folder (the server's, or the category's
    ///                  under autoTMM, I12)
    ///   switchable     the add can skip it (EngineFeatures::tempFolderPerAdd, I9)
    ///   useTemp        it does (`useTemp`, or always when not switchable)
    ///   tempPath       the temp folder ("" without one); savePath where it ends (Save to, or
    ///                  the server's default: Deluge's move_completed_path while that is on)
    ///   tempRule       "session" | "own" | "none": where the first line's folder comes from
    ///   temp, save     freeSpaceFor's keys for each folder plus `path`, `promised` (bytes the
    ///                  downloads in progress on that drive still take) and `promisedCount`;
    ///                  temp's free is only what this machine reads (#271 (3))
    ///   sameDrive      both read here, on one drive: the move is a rename
    ///   preallocates   the server takes a torrent's room at once: nothing promised (I10)
    ///   engine         "qbittorrent" | "transmission" | "deluge"
    Q_INVOKABLE QVariantMap roomFor(const QString &savePath,
                                    const QString &category,
                                    bool autoTMM,
                                    bool useTemp) const;

    /// Builds the client's options from the sheet's payload; the bar widget's add builds its
    /// own through it too, so both meet the server's temp folder the same way (#278).
    omaseed::core::AddOptions addOptionsFrom(const QVariantMap &request) const;
    /// #405: an add that went in, and what the engine sets after it that wasn't (its limits, its
    /// label): the footer says it, as a failed step after the add (`failAfterAdd`). Nothing when
    /// all of it was. `request` is the add's, for the torrents' names.
    void sayAddUnset(const omaseed::core::AddResult &added, const QVariantMap &request);
    /// Why the add of `torrent` ("" when it has no name) failed, in ErrorWords' words; an add cut
    /// off by a switch may be on the server (#403). The sheet's and the bar widget's (#419).
    omaseed::core::ErrorWords::Text addFailureWords(const omaseed::core::ApiError &error,
                                                    const QString &torrent) const;

    /// docs/DECISIONS.md C35: the one entry for an add from outside the window (a hand-off,
    /// this process's own URIs, the shared menu's add, the Status bus's OpenAddSheet). Asks
    /// AddRoute where it opens: `main` emits `addRequested` (no URIs) or, through `openUris`,
    /// `addUrisRequested`; `window` emits `addWindowRequested`. `raiseRequested` goes first,
    /// only when the route says the main window comes up (first run, a launch's own URIs).
    /// Adds made inside the window never come here.
    void requestAdd(const QStringList &uris, omaseed::app::AddSource source);
    /// The main window's focus, from `QWindow::activeChanged` (main.cpp): C35 W2's "had focus
    /// just before" is read from it, with when it last lost focus.
    void setMainWindowActive(bool active);
    /// A test seam: the steady clock `requestAdd` and `setMainWindowActive` read, in ms.
    void setAddClock(std::function<qint64()> clock) { m_addClock = std::move(clock); }

    /// The add sheet in the main window, for these URIs: re-emitted as `addUrisRequested`
    /// with file:// URIs made paths. `requestAdd`'s `main` route.
    void openUris(const QStringList &uris);

Q_SIGNALS:
    void freeSpaceChanged();
    /// The second half of `parseAddable` for a `.torrent`, and the whole answer of
    /// `pickTorrentFile()`. Same map, with `pending: false`.
    void addableParsed(QVariantMap result);
    /// `openUris` reached QML: the first one opens the sheet, the rest queue behind it.
    void addUrisRequested(QStringList uris);
    /// docs/DECISIONS.md C35 W1: an add from outside opens in the add window, where the user
    /// is, with these URIs (file:// URIs made paths), or the blank sheet when empty.
    void addWindowRequested(QStringList uris);
    /// `ok` false: `message` is what the sheet prints in red while staying open. `ok` true:
    /// `hash` is the new torrent's infohash, or empty when the source did not say. `ask` is the
    /// request's (#390): two sheets listen, and one may hold another torrent by now. 0: none.
    void addFinished(bool ok, QString message, QString hash, int ask);
    /// docs/29 F2: the lookup's 200, as the addable it completes: `value` is the source the
    /// sheet holds, now with `token` (its files, for loadAddFiles and findFilesMatch, as a
    /// parsed .torrent's), `fileCount`, `totalSize`, `sizeText`, the info-hashes and `name`.
    /// `files` is the model of the sheet it is for (#408).
    void metadataFetched(QVariantMap addable, omaseed::core::AddFilesModel *files);
    void addLookupChanged();
    void windowAddLookupChanged();
    void addWaitsForListChanged();
    void downloadsTorrentsChanged();
    void downloadsFolderChanged();

private:
    /// A `.torrent`'s bytes, kept between the parse and the POST because the portal's file
    /// chooser hands over content, not a path. Keyed by the map's `token`.
    struct PendingTorrentFile
    {
        QString fileName;
        QByteArray bytes;
        /// The parsed file list, for `loadAddFiles`, and the id qBittorrent will key it by.
        QList<omaseed::core::TorrentFileEntry> files;
        QString torrentId;
        /// For the files match (docs/25 §3): the torrent's name and whether it is a folder.
        QString name;
        bool multiFile = false;
        qint64 pieceLength = 0;
        /// `files` in the numbers of an engine that counts padding (C73).
        omaseed::core::FileNumbers numbers;
    };

    /// Reads `path` (when `bytes` is empty) and parses the .torrent on the global thread pool
    /// — bencode and both info-hashes, never on the GUI thread (plan §4 T4.2) — then emits
    /// `addableParsed` back here and remembers the bytes under `token`.
    void parseTorrentInBackground(const QString &token,
                                  const QString &fileName,
                                  const QString &value,
                                  const QString &path,
                                  const QByteArray &bytes);
    /// The addable map for a parsed (or failed) .torrent. Pure: no App state.
    static QVariantMap torrentFileMap(const QString &token,
                                      const QString &fileName,
                                      const QString &value,
                                      const omaseed::core::TorrentFile &parsed,
                                      const QString &error);

    /// Keeps a parsed file for addTorrent, dropping the oldest past a fixed number, so files
    /// parsed and then abandoned do not pile up for the life of the process. One a sheet holds
    /// (holdTorrentFiles) stays, and isn't counted.
    void rememberTorrentFile(const QString &token, const PendingTorrentFile &file);
    void trimTorrentFiles();
    /// The tokens each sheet holds, by its files.
    QHash<const omaseed::core::AddFilesModel *, QSet<QString>> m_heldTorrentFiles;
    void forgetTorrentFile(const QString &token);
    /// `addFinished` for `request`, with its `ask`.
    void
    finishAdd(const QVariantMap &request, bool ok, const QString &message, const QString &hash);
    int m_lastAddAsk = 0;
    /// #40: addTorrent's batch half.
    void addBatch(const QVariantMap &request);
    /// W5 (#219): `notifyAdded` for each of `ids` when `request` asked for it.
    void noticeAdds(const QVariantMap &request, const QStringList &ids);

public:
    /// The thread that ran the most recent .torrent parse, so a test can check it was not the
    /// GUI thread.
    static QThread *lastTorrentParseThread();
    /// How many parsed .torrent files are held for a later add (bounded).
    int pendingTorrentFileCount() const;

private:
    /// After a stopped add: `torrents/filePrio` for each group of `priorities`, then
    /// `torrents/start` unless `keepStopped`, then `addFinished`. A just-added torrent can
    /// take a moment to exist on an older server, so a 404/409 is retried for a few seconds.
    void applyAddFilePriorities(const QString &id,
                                const QVariantList &priorities,
                                bool keepStopped,
                                const omaseed::core::ServerSession &session,
                                int attempt = 0);
    /// After a stopped add, before the priorities (manual box M18): reads `torrents/files`
    /// once to learn the root folder the server puts in front of the paths (`anchor` is a
    /// file id and its metainfo path), then sends each of `renames` in order through
    /// `torrents/renameFile` / `torrents/renameFolder`, then goes on to
    /// `applyAddFilePriorities`. A failed rename stops there: the torrent stays stopped and
    /// `addFinished` says the names were not applied. A 404/409 or an empty file list (the
    /// metadata not loaded yet) is retried for a few seconds, as the priorities are.
    void applyAddRenames(const QString &id,
                         const QVariantList &renames,
                         const QVariantMap &anchor,
                         const QVariantList &priorities,
                         bool keepStopped,
                         const omaseed::core::ServerSession &session,
                         int attempt = 0);
    /// #64: what the details torrent's renames would land on, on disk. Sees nothing (and so
    /// refuses nothing) unless `hash` is the details torrent and this machine reads the
    /// server's disks: FreeSpaceProbe's calibration (#29), through the path map when there
    /// is one.
    omaseed::core::RenameDisk renameDisk(const QString &hash) const;
    QString m_demoDiskFolder;
    /// Sends `moves[at]` of a renameTorrentFiles() run and the rest after it. `serverId` is
    /// the server it was sent to, whose rename record takes the run (DECISIONS C38 R3).
    /// `watchId` is the run's rename watch (ProblemLog::watchRename), for C38 R3's take-back.
    /// It ends with `session` (DECISIONS C70). `waited`: how long, in ms, `moves[at]` has waited
    /// for a name an earlier one gives up (#396).
    void sendFileRename(const QString &serverId,
                        const QString &hash,
                        const QList<std::pair<QString, QString>> &moves,
                        int at,
                        int watchId,
                        const omaseed::core::ServerSession &session,
                        int waited = 0);
    /// Sends `renames[at]` (paths prefixed with `root`) and the rest after it. `waited` is
    /// sendFileRename's.
    void sendAddRename(const QString &id,
                       const QVariantList &renames,
                       int at,
                       const QString &root,
                       const QVariantList &priorities,
                       bool keepStopped,
                       const omaseed::core::ServerSession &session,
                       int waited = 0);

    /// Makes m_addLookups and wires it to the client, the server's state and the demo.
    void setUpMetadataLookup();
    /// The 200 for the sheet of `files`: kept like a parsed .torrent's, then `metadataFetched`.
    void takeFetchedMetadata(omaseed::core::AddFilesModel *files);
    AddLookups::Sheet lookupSheet(const omaseed::core::AddFilesModel *files) const;
    /// Tells the lookups whether the server is signed in and which Web API it speaks.
    void updateLookupServer();
    /// The library's private tracker hosts, read from the torrents and the tracker model.
    QString privateTrackerOf(const QStringList &trackers) const;
    /// The same hosts, once, for a search's many results (C26 SR3).
    core::PrivateTrackers libraryPrivateTrackers() const;
    /// #44: torrents/add answered 400 to `filePriorities`: the session that fetched the
    /// metadata was replaced (a re-login). Asks for the metadata once more (quick: the peers
    /// are known) and adds again; failing that, adds the magnet to stop once its metadata is in
    /// and sets the priorities then, as for a .torrent (docs/29 §6, "Session swapped").
    void retryUrlAdd(const QVariantMap &request,
                     const omaseed::core::AddOptions &options,
                     const QString &torrentId,
                     const omaseed::core::ServerSession &session);
    /// A magnet or link is in: its renames (M18) and then its start, or the priorities a
    /// fallback add could not send (`laterPriorities`), then `addFinished`.
    void afterUrlAdd(const omaseed::core::AddResult &added,
                     const QVariantMap &request,
                     const QString &torrentId,
                     const QVariantList &laterPriorities,
                     const omaseed::core::ServerSession &session);
    /// docs/29, #193, #408: what each sheet has looked up, and the adds that wait for it.
    AddLookups *m_addLookups = nullptr;

    /// Waits up to 10 s for `hash` to turn up in the model, then asks for the cursor.
    void watchForAddedHash(const QString &hash);

    QHash<QString, PendingTorrentFile> m_pendingTorrentFiles;
    core::FreeSpaceProbe m_freeSpace;
    int m_freeSpaceRevision = 0;
    QStringList m_pendingTorrentOrder; ///< tokens of m_pendingTorrentFiles, oldest first
    mutable std::unique_ptr<QTemporaryDir> m_demoTempDir;
    mutable QString m_demoTorrentPath;
    QString m_awaitedAddHash;
    QTimer *m_addWatchTimer = nullptr;
    QMetaObject::Connection m_addWatch;
    int m_nextAddableToken = 0;
    omaseed::core::AddFilesModel *m_addFiles = new omaseed::core::AddFilesModel(this);
    omaseed::core::AddFilesModel *m_windowAddFiles = new omaseed::core::AddFilesModel(this);
    /// #67: what the add sheet's renames would land on, for the add `where` describes (see
    /// setAddFilesWhere()), and the torrent's root folder in the save path ("" without one).
    std::pair<omaseed::core::RenameDisk, QString> addRenameDisk(const QVariantMap &where) const;
    /// #67: the new name of the first of `request`'s file renames that something already
    /// holds on disk, or "".
    QString addRenameTaken(const QVariantMap &request) const;
    QVariantList m_downloadsTorrents;
    /// Each entry's `inLibrary` read again: the library moved since the scan (#20).
    void refreshDownloadsInLibrary();
    QString m_downloadsFolder; ///< empty: QStandardPaths::DownloadLocation
    int m_downloadsScan = 0;   ///< the newest scan's number; older answers are dropped
    // --- end T4.2 ------------------------------------------------------------------------

    // --- T4.6: first run -------------------------------------------------------------------
    // Everything `Views/FirstRunPage.qml` (spec v2 §5 Fig. 15) needs from App: whether the
    // page should show at all, the async local-server detection `ServerDetector` performs,
    // and the "install qbittorrent-nox here" step's command text and `pkexec` run. Adding a
    // server, testing it and making it the default are already T4.5's `addServer`/
    // `testServer`/`setDefaultServer` above; this block only adds what is new for first run.
public:
    /// True while the server store is empty — nothing was ever configured, so MainView shows
    /// the first-run page instead of `EmptyState`. Independent of the environment-variable
    /// fallback (`OMASEED_SERVER_URL`): an env-only session still has an empty store and
    /// would show first run again next time it runs without the env set, which is correct.
    Q_PROPERTY(bool firstRunNeeded READ firstRunNeeded NOTIFY serverChanged)
    bool firstRunNeeded() const { return m_servers->count() == 0; }

    /// Why `servers.json` could not be read at start (corrupt, or from a newer build); empty
    /// otherwise. First run then shows although the user has servers: this says why. The
    /// unreadable file is never overwritten: it is moved aside as soon as it fails to load.
    Q_PROPERTY(QString serversLoadError READ serversLoadError NOTIFY serverChanged)
    QString serversLoadError() const { return m_servers->loadError(); }
    /// Where that unreadable file is kept (`servers.json.unreadable-<timestamp>`, or
    /// `servers.json` itself if it could not be moved); empty when servers.json loaded. The
    /// first-run page names it (review Q9).
    Q_PROPERTY(QString serversKeptPath READ serversKeptPath NOTIFY serverChanged)
    QString serversKeptPath() const { return m_servers->keptPath(); }

    /// The directory that holds the API keys and passwords in plain (0600) files while no
    /// keychain answered, so Settings › Servers can say so (review Q10); empty while the
    /// keychain is in use, before the backend is known, and in a demo. Reading it never
    /// starts the keychain probe.
    Q_PROPERTY(QString plainSecretsPath READ plainSecretsPath NOTIFY plainSecretsPathChanged)
    QString plainSecretsPath() const;

    /// Starts `ServerDetector` (TCP probes of 127.0.0.1:8080, 9091 and 8112 — connect-and-close
    /// only, never an HTTP request — plus a `docker ps` and a `pgrep` check, C25 K1). Answers with
    /// `serversDetected()`, always exactly once. Safe to call again while a previous run is
    /// still in flight; only the last one's answer is emitted.
    Q_INVOKABLE void detectServers();

    /// The exact shell commands the install step's copyable field shows, one per line: the
    /// package (`sudo pacman -S …`: text for the user to run in their own terminal, never
    /// run by the app), then enabling the per-user template unit qbittorrent-nox ships
    /// (`qbittorrent-nox@.service`, `pacman -Ql qbittorrent-nox | grep service`).
    Q_INVOKABLE QString installCommandsText() const;
    /// Runs `pkexec pacman -S --noconfirm qbittorrent-nox` — never `sudo` from inside the
    /// app. Answers with `installFinished()`. Does not enable the service: that needs a user
    /// systemd instance the installer cannot assume is the one running this session.
    Q_INVOKABLE void runInstallWithPkexec();
    /// What runInstallWithPkexec runs, with the command left open so a test can drive the
    /// failure paths (a crash, a missing program) with something harmless. Always exactly
    /// one `installFinished()` per call.
    void runInstall(const QString &program, const QStringList &arguments);

Q_SIGNALS:
    /// One `detectServers()` answer: each candidate is `{kind: "port"|"docker"|"process",
    /// url, label, detail, engine, engineName}` per `ServerDetector::DetectedServer`, one per
    /// engine found (C25 K2), qBittorrent, Transmission, Deluge. `anotherRunning` is true
    /// when more than one qBittorrent process runs here, though at most one is a candidate
    /// (Q26: the done screen says the other can be added in Settings › Servers).
    void serversDetected(QVariantList candidates, bool anotherRunning);
    /// One `runInstallWithPkexec()` answer.
    void installFinished(bool ok, QString message);
    void plainSecretsPathChanged();

private:
    QPointer<omaseed::core::ServerDetector> m_serverDetector;
    QPointer<QProcess> m_installProcess;
    // --- end T4.6 ------------------------------------------------------------------------

    // --- T5.5 Q14: share-limit action ------------------------------------------------------
public:
    /// True once the connected server's Web API is known to be 2.15.1 or newer (the version
    /// the `shareLimitAction` field and the `share_limit_action` row appeared in), so the
    /// Limits sheet can show its "when the limit is reached" row. Follows
    /// `globalState.apiVersion`; false while the version is still unknown. The demo library
    /// reports 2.15.1, so the row shows there too.
    Q_PROPERTY(bool supportsShareLimitAction READ supportsShareLimitAction NOTIFY
                   supportsShareLimitActionChanged)
    bool supportsShareLimitAction() const;

Q_SIGNALS:
    void supportsShareLimitActionChanged();
    /// Every `setLimits()` call as it was received, before the demo guard and the API-version
    /// decision — the QML tests' view of what the Limits sheet converted its fields into.
    void limitsRequested(QStringList hashes,
                         qint64 dl,
                         qint64 ul,
                         double ratio,
                         qint64 seedingMinutes,
                         QString shareLimitAction,
                         qint64 inactiveSeedingMinutes);
    // --- end T5.5 Q14 ----------------------------------------------------------------------

    // --- docs/08 §3: the hero's ⋯ menu -----------------------------------------------------
public:
    /// Fetch the server's four global limits (bytes/s, 0 = none); they arrive through
    /// `globalLimitsLoaded`. The demo answers with its own figures.
    Q_INVOKABLE void requestGlobalLimits();
    /// Write the global limits through app/setPreferences. -1 leaves a value as it is, 0 lifts
    /// it; only the values that are not -1 are sent.
    Q_INVOKABLE void setGlobalLimits(qint64 dl, qint64 up, qint64 altDl, qint64 altUp);

    /// docs/16: qBittorrent's own settings for the server the app is on. Emptied on a switch,
    /// read when the server connects and whenever Settings asks.
    Q_PROPERTY(omaseed::core::ServerPreferences *serverPrefs READ serverPrefs CONSTANT)
    omaseed::core::ServerPreferences *serverPrefs() const { return m_prefs; }
    /// docs/31 (DECISIONS.md C4): the alternative limits named from the two sets (burst,
    /// turtle, alt-speed), until when they last and whether a hand toggle set them, for the
    /// server the app is on. The preferences are read again whenever they flip (D13).
    Q_PROPERTY(omaseed::core::AltSpeed *altSpeed READ altSpeed CONSTANT)
    omaseed::core::AltSpeed *altSpeed() const { return m_altSpeed; }
    /// DECISIONS C32 D8 a: turtle and burst, two presets for the one alternative set, for the
    /// server the app is on.
    Q_PROPERTY(omaseed::core::AltPresets *altPresets READ altPresets CONSTANT)
    omaseed::core::AltPresets *altPresets() const { return m_altPresets; }
    /// DECISIONS C36 M10: what Pause Torrents stopped, per server, until Resume Torrents.
    omaseed::core::PauseHold *pauseHold() const { return m_pauseHold; }

private:
    /// A change the server took may move omaseed's own way in (docs/16 §3): the Web UI's
    /// port or HTTPS switch changes the saved URL, and its login changes a cookie server's
    /// saved username and password.
    void followServerPreferences(const QVariantMap &changes, const QVariantMap &before);
    /// The current server as it has changed itself. One that servers.json can't take is said and
    /// followed all the same: the old way in is gone (DECISIONS C77 SV3).
    void followServer(const QVariantMap &fields, const QString &secret);
    /// A new Web UI API key: a server signed in with a key keeps working with the new one.
    void followRotatedApiKey(const QString &key);
    /// Whether a Web UI answers at `base` in its scheme: any HTTP answer, or (https) a
    /// certificate shown, trusted or not. Tries `attempts` times, half a second apart, while
    /// qBittorrent restarts its Web UI; `done(false)` when it never did.
    void probeWebUi(const QUrl &base, std::function<void(bool)> done, int attempts);
    omaseed::core::ServerPreferences *m_prefs = nullptr;
    omaseed::core::AltSpeed *m_altSpeed = nullptr;
    omaseed::core::AltPresets *m_altPresets = nullptr;
    /// C36 M9: the pick made outside the window whose landing (AltPresets::picked) sends a
    /// notice; "" for none. A pick from the window clears it.
    QString m_altNoticeFor;
    /// C36 M9: true while the window's mark menu fires a row, so the shared menu's
    /// `triggered` knows the pick is the window's, not the tray's or the widget's.
    bool m_appMenuInside = false;
    omaseed::core::PauseHold *m_pauseHold = nullptr;
    QNetworkAccessManager *m_probeNam = nullptr;

public:
    /// The URL the saved server should have after `changes` (docs/16 §3), or the same URL
    /// when nothing in them moves it. Only a URL on the Web UI's own port follows a port
    /// change: one behind a reverse proxy does not.
    static QUrl
    urlAfterPreferences(const QUrl &url, const QVariantMap &changes, const QVariantMap &before);

Q_SIGNALS:
    /// A Web UI change the app did not follow, in words: HTTPS turned on that qBittorrent
    /// could not start (no certificate), so it stays on HTTP and so does the saved server.
    void webUiNotFollowed(const QString &why);
    void globalLimitsLoaded(qint64 dl, qint64 up, qint64 altDl, qint64 altUp);
    /// Every `setGlobalLimits()` call as received, before the demo guard (for the QML tests).
    void globalLimitsRequested(qint64 dl, qint64 up, qint64 altDl, qint64 altUp);
    // --- end docs/08 §3 ---------------------------------------------------------------------

    // --- N1: the Files tab's actions --------------------------------------------------------
    // Everything the Files tab does to one file or folder of the torrent the pane shows. The
    // priority itself still goes through setFilePriority() above. `relativePath` is always a
    // row's path inside the torrent (TorrentFilesModel::pathAt).
public:
    /// The file's path on this machine: the server's path (TorrentFilesModel::serverPathOf)
    /// through the server's path map. Empty for an unknown torrent.
    Q_INVOKABLE QString torrentFileLocalPath(const QString &hash,
                                             const QString &relativePath) const;
    /// `O` / a double click: open the file with the desktop's default application.
    Q_INVOKABLE void openTorrentFile(const QString &hash, const QString &relativePath);
    /// `o`: show the file (or folder) in the file manager.
    Q_INVOKABLE void revealTorrentFile(const QString &hash, const QString &relativePath);
    /// `r`: rename one file or folder to `newName` (a name, not a path) inside its own
    /// folder, through torrents/renameFile or torrents/renameFolder. Where this machine sees
    /// the server's disks, a new name that something the torrent does not own already holds
    /// is refused before it is sent (#64): `actionFailed`, as qBittorrent's own refusal of a
    /// name another of the torrent's files has.
    Q_INVOKABLE void renameTorrentFile(const QString &hash,
                                       const QString &oldPath,
                                       const QString &newName,
                                       bool folder);
    /// The rename sheet's preview (#11, docs/18): `paths` are the files to rename in the
    /// tab's order, `options` `{find, replace, regex, everyMatch, matchCase,
    /// includeExtension}`. Answers `{rows: [{path, name, newName, status, marks}], error,
    /// changed, collisions, invalid, canRun}`; `status` is "unchanged", "changed", "collides"
    /// or "invalid", `marks` `[[start, length]…]` in newName. The details torrent's other
    /// files count for collisions, and so does a file it does not own already on disk at a
    /// new path, where this machine sees the server's disks (#64).
    Q_INVOKABLE QVariantMap planFileRenames(const QStringList &paths,
                                            const QVariantMap &options) const;
    /// Runs that plan for the details torrent: one torrents/renameFile per changed file, in
    /// an order where each target is free, stopping at the first refusal. Answers with
    /// `torrentFilesRenamed`.
    Q_INVOKABLE void
    renameTorrentFiles(const QString &hash, const QStringList &paths, const QVariantMap &options);
    /// A test seam (#64): in demo mode, the folder on this machine the details torrent's files
    /// are read under, so the rename guard has a disk to look at. Nothing in the app calls
    /// it; outside demo mode the folder comes from the server (renameDisk()).
    Q_INVOKABLE void setDemoDiskFolder(const QString &folder) { m_demoDiskFolder = folder; }
    /// qBittorrent's "by shown file order": `groups` is TorrentFilesModel::shownOrderGroups(),
    /// one torrents/filePrio call per group.
    Q_INVOKABLE void setFilePriorityGroups(const QString &hash, const QVariantList &groups);

Q_SIGNALS:
    /// Every rename as asked, before the demo guard (for the QML tests).
    void torrentFileRenameRequested(QString hash, QString oldPath, QString newPath, bool folder);
    /// A renameTorrentFiles() run ended: `done` of `total` renamed; on a refusal `failedPath`
    /// is the file qBittorrent refused and `error` says why (both empty when all went).
    void torrentFilesRenamed(QString hash, int done, int total, QString failedPath, QString error);
    // --- end N1 -----------------------------------------------------------------------------

    // --- #2: trusted certificates -------------------------------------------------------------
    // Trust on first use (docs/DECISIONS.md Q27): a server whose certificate the system does
    // not trust is refused with ApiError::Kind::Certificate, the server sheet and first run
    // show the certificate's fingerprint, and "trust this certificate" saves it with the
    // server (CertificatePin). Only that exact certificate is accepted afterwards.
public:
    /// The id of the server the engine is on; empty without one (or from the environment).
    Q_PROPERTY(QString serverId READ serverId NOTIFY serverChanged)
    QString serverId() const;

    /// Saves `sha256` as the certificate trusted for server `id` (empty forgets it) and, when
    /// that is the server the engine is on, reconnects with it. False for an unknown id or a
    /// value that is not a SHA-256.
    Q_INVOKABLE bool trustCertificate(const QString &id, const QString &sha256);
    /// A fingerprint as people compare it: "AB:CD:…" (CertificatePin::displayText).
    Q_INVOKABLE static QString certificateText(const QString &sha256);
    /// True when `lastError` (GlobalState::lastError) is a refused certificate.
    Q_INVOKABLE static bool isCertificateError(const QString &lastError);

Q_SIGNALS:
    /// A `testServer()` met a certificate the system does not trust; sent just before its
    /// `serverTested()`. `sha256` is the certificate shown, `pinned` the one trusted for the
    /// server so far (empty for none: a different one means the certificate changed).
    void serverCertificateRefused(const QString &id, const QString &sha256, const QString &pinned);
    /// The engine's server refused its certificate (once per loss): the views offer it to be
    /// reviewed and trusted on the server sheet.
    void certificateRefused(const QString &id);
    // --- end #2 ---------------------------------------------------------------------------------

    // --- #14: the bar widget's heartbeat ------------------------------------------------------
    // docs/20 Q7: while the companion bar widget runs (WidgetHeartbeat), the tray icon mode
    // "auto" hides the tray icon, so the bar shows one omaseed mark, not two.
public:
    /// main.cpp's heartbeat watcher. Not owned; none (tests, demos) means "no widget".
    void attachWidgetHeartbeat(omaseed::integration::WidgetHeartbeat *heartbeat);
    /// True while the bar widget's heartbeat is fresh.
    Q_PROPERTY(bool barWidgetRunning READ barWidgetRunning NOTIFY barWidgetRunningChanged)
    bool barWidgetRunning() const;

Q_SIGNALS:
    void barWidgetRunningChanged();

private:
    /// The tray icon shown or hidden for `trayIconMode` and the heartbeat.
    void applyTrayIconVisibility();
    QPointer<omaseed::integration::WidgetHeartbeat> m_widgetHeartbeat;
    // --- end #14 --------------------------------------------------------------------------------

    // --- #12: the bar widget's status file ------------------------------------------------------
public:
    /// main.cpp's StatusWriter (plugin/STATUS.md): App gives it the engine, the server's
    /// preferences, the server it is on, why that server is lost, completions, the path map
    /// and the duplicate test, then starts it. Not owned.
    void attachStatusWriter(omaseed::integration::StatusWriter *writer);

private:
    void updateStatusServer();
    /// DECISIONS C67 WT10: what the status file's `arriving` lists after the downloads (the
    /// move and the failures' rechecks), `ask` and `skin`.
    void updateStatusJobs();
    void updateStatusAsk();
    void updateStatusSkin();
    QPointer<omaseed::integration::StatusWriter> m_statusWriter;
    // --- end #12 --------------------------------------------------------------------------------

    // --- #17: the bar widget is part of the install (ruled 2026-10-02) -----------------------
public:
    /// First run's "bar" step and Settings › Appearance's switch: links the packaged widget
    /// into the shell's plugins folder and puts it in the bar. main.cpp gives it the source
    /// tree's plugin/ in a development build.
    Q_PROPERTY(omaseed::integration::BarWidget *barWidget READ barWidget CONSTANT)
    omaseed::integration::BarWidget *barWidget() const { return m_barWidget; }

private:
    omaseed::integration::BarWidget *m_barWidget =
        new omaseed::integration::BarWidget(QString(), this);
    // --- end #17 --------------------------------------------------------------------------------

    // --- #286: the skill linked into the agents' folders (DECISIONS C48 AS8 a) ------------------
public:
    /// Settings › General's Agents row: whether the skill is linked and where, and its link
    /// the skill and unlink, as `omaseed skill status|link|unlink` (SkillLinker). Reads nothing
    /// until Settings opens; main.cpp gives it the source tree's skill in a development build.
    Q_PROPERTY(omaseed::integration::AgentSkill *agentSkill READ agentSkill CONSTANT)
    omaseed::integration::AgentSkill *agentSkill() const { return m_agentSkill; }

private:
    omaseed::integration::AgentSkill *m_agentSkill =
        new omaseed::integration::AgentSkill(QString(), this);
    // --- end #286 -------------------------------------------------------------------------------

    // --- #291: what an agent may do (DECISIONS C50 GT3, GT8) -----------------------------------
    // The gate in state.json's "agents" section, read the first time it is asked. Only the
    // Agents row writes it: first run and the package never change it (GT3), and a demo's
    // writes stay in memory like every other section's.
public:
    /// "on" (default) or "off" (GT8): off, every read and `do` answer not-allowed.
    Q_PROPERTY(QString agentReads READ agentReads WRITE setAgentReads NOTIFY agentsChanged)
    /// "off" (default) · "ask" · "allow".
    Q_PROPERTY(QString agentFixes READ agentFixes WRITE setAgentFixes NOTIFY agentsChanged)
    /// "off" (default) · "ask"; an "allow" is taken as ask (GT3).
    Q_PROPERTY(QString agentMoves READ agentMoves WRITE setAgentMoves NOTIFY agentsChanged)
    /// "off" (default) · "ask"; an "allow" is taken as ask (GT1, GT3).
    Q_PROPERTY(QString agentRemove READ agentRemove WRITE setAgentRemove NOTIFY agentsChanged)
    /// C53 DF2: delete, a torrent with its files. "off" (default) · "ask"; "allow" is ask.
    Q_PROPERTY(QString agentDelete READ agentDelete WRITE setAgentDelete NOTIFY agentsChanged)
    /// C54 QD3: queueing, the one named setting. "off" (default) · "ask"; "allow" is ask.
    Q_PROPERTY(QString agentQueueing READ agentQueueing WRITE setAgentQueueing NOTIFY agentsChanged)
    /// The row's last line (C45 V18): {text ("last: … · today 15:20"), what (as saved), at};
    /// empty until something was done through `do`.
    Q_PROPERTY(QVariantMap agentLast READ agentLast NOTIFY agentsChanged)
    /// C50 GT6 (#295): what an agent removed and omaseed keeps to add back, newest first, for
    /// the Agents row's add back… and its sheet: {id, hash, name, savePath, server, here (the
    /// server on show: only there can it come back, Q12), removed ("today 15:20"), until}.
    Q_PROPERTY(QVariantList removedKept READ removedKept NOTIFY removedKeptChanged)
    QString agentReads() const { return agentGate().readsLevel(); }
    QString agentFixes() const;
    QString agentMoves() const;
    QString agentRemove() const;
    QString agentDelete() const;
    QString agentQueueing() const;
    QVariantMap agentLast() const;
    QVariantList removedKept() const;
    /// Reads the removed folder again (a keep, an add back, a prune, a remove refused).
    void refreshRemovedKept();
    void setAgentReads(const QString &level);
    void setAgentFixes(const QString &level);
    void setAgentMoves(const QString &level);
    void setAgentRemove(const QString &level);
    void setAgentDelete(const QString &level);
    void setAgentQueueing(const QString &level);
    /// What the last act through `do` was (C45 V18), saved with the gate.
    void setAgentLast(const QString &text, const QDateTime &at);
    const omaseed::core::AgentGate &agentGate() const;

    // --- #292: the fixes an agent runs through `do` (C45 V14, V15) ----------------------------
    /// An act asked through `do`: who asked (S4 says it in the strip, the journal and the last
    /// line), and what to call once the server has answered, with the strip's outcome.
    struct AgentAct
    {
        /// The word the agent asked ("recheck", "start-here"); "" for the window's own act.
        QString word;
        omaseed::core::AgentOrigin origin;
        std::function<void(const omaseed::core::ActionOutcome &)> answered;
        /// #295 (C50 GT6): a remove's kept entries, hash → RemovedKeep id; the ones the server
        /// didn't remove are forgotten once it has answered.
        QHash<QString, QString> kept;
        /// #304: a plan's line (AgentDoPlan.cpp, its id): no strip, journal line or last line
        /// of its own; the outcome waits for the plan's one (noteAgentPlan).
        int plan = 0;
    };
    /// C45 V18: an agent's act that went to the server, said in the journal (`qInfo`) and
    /// saved as the row's last line. `subject` is the torrent's name, "3 torrents" or the
    /// server. Nothing for the window's own act (`act.word` empty).
    void noteAgentAct(const AgentAct &act,
                      const QString &subject,
                      const omaseed::core::ActionOutcome &outcome);
    /// An agent's `do` refused before anything ran, by the gate (not-allowed, never) or in the
    /// ask window (refused, no answer; `subject` then names what it asked about): the
    /// journal's line and the last line, so the person sees an agent tried.
    void noteAgentRefusal(const QString &word,
                          const QString &how,
                          const omaseed::core::AgentOrigin &origin,
                          const QString &subject = QString());
    /// #304 (C50 GT4): a plan ran. One strip for every line's outcome kept under `plan`,
    /// the journal's plan line ("agent: plan on 27 torrents (18 locate, 9 remove), allowed in
    /// the window (…)") and then `torrentLines` (one per torrent, by name), and the row's
    /// last line "plan · `subject`[ · `result`]". `line` is the strip's own line ("Done: 27
    /// of 27 · 18 rechecking").
    void noteAgentPlan(int plan,
                       const omaseed::core::AgentOrigin &origin,
                       const QString &subject,
                       const QString &journalSubject,
                       const QString &result,
                       const QStringList &torrentLines,
                       const QString &line);
    /// pauseTorrents/resumeTorrents' answer: `act.answered`, and for an agent the strip and
    /// the note first.
    std::function<void(const omaseed::core::ActionOutcome &)> holdAnswered(const AgentAct &act);
    /// retryTorrents, recheck, reannounce as the window runs them, and `act.answered` once the
    /// server answered. False when nothing was sent (a demo, no server): `answered` isn't
    /// called then.
    bool retryTorrents(const QStringList &hashes, const AgentAct &act);
    bool recheck(const QStringList &hashes, const AgentAct &act);
    bool reannounce(const QStringList &hashes, const AgentAct &act);
    /// #294 (C50 GT2): `do locate`: re-points `hashes` at `path` (EngineClient::pointAt, nothing
    /// moved), then rechecks them; answered once they are pointed, or at the first refusal. One
    /// that ran is stopped first and starts once its files are read whole (C88 PE1); with
    /// `fills` ("download the rest there") every one starts, whatever the check reads.
    bool
    locate(const QStringList &hashes, const QString &path, const AgentAct &act, bool fills = false);
    /// `hash` is stopped for its check and starts once its files are read whole.
    bool startsOnceWhole(const QString &hash) const;
    /// #295 (C50 GT1): `do remove`: the torrents only, never their files (no deleteFiles here
    /// at all), each already kept (`act.kept`). False when nothing was sent.
    bool removeForAgent(const QStringList &hashes, const AgentAct &act);
    /// What checkDelete's `done` gets: the check of a delete's folders.
    using DeleteChecked = std::function<void(const core::DeleteKeeps &)>;
    /// What a delete omaseed made itself of some torrents' files gets: the check it acted on,
    /// and what it removed.
    using DeleteOwnDone =
        std::function<void(const core::DeleteKeeps &, const core::DeleteKeeps::Deleted &)>;
    /// C53: the torrents and their files, for good (the checks are AgentDo's). C56 RF2: the
    /// files of a torrent whose folder holds others omaseed deletes itself (deleteWithFiles);
    /// `own` then says what it removed, before `act.answered`.
    bool deleteForAgent(const QStringList &hashes,
                        const AgentAct &act,
                        const DeleteOwnDone &own = nullptr);
    /// C54 QD3: `do queueing`, `changes` (app/preferences' keys) written through the window's
    /// own ServerPreferences::apply, answered once the server has and the values are read back.
    /// `said` is the outcome ("Queueing on, 15 downloads at a time, on home"): the strip, the
    /// journal and the row's last line. False when nothing was sent.
    bool queueingForAgent(const QVariantMap &changes, const QString &said, const AgentAct &act);
    /// What this machine sees of the server's disks (`localPathFor`), for `do locate`'s find.
    const omaseed::core::FreeSpaceProbe &freeSpaceProbe() const { return m_freeSpace; }
    /// C56 RF7 (#325): whether the server takes an incomplete torrent's full size at once
    /// (core::IncomingRoom::preallocates on its preferences); `known` false when they don't say.
    bool preallocatesForMoves(bool *known = nullptr) const;
    /// C56 RF7: the room already promised on `drive` (a mount point): what the running move and
    /// the moves queued behind it still write there, and (unless the server pre-allocates)
    /// what downloads in progress there still take (C47 I10).
    qint64 promisedRoomOn(const QString &drive, bool preallocates) const;
    /// dismissFailure for each of `hashes`; answered at once (nothing goes to the server).
    bool dismissFailures(const QStringList &hashes, const AgentAct &act);
    /// C36 M10's hold, as the window's: answered when PauseHold says it ended, with action
    /// "pause"/"resume", the count in `target` and an error in `cause`. False when PauseHold
    /// can't send it (nothing held to resume, one on its way).
    bool pauseTorrents(const AgentAct &act);
    bool resumeTorrents(const AgentAct &act);
    /// C54 QD1: `do stop` and `do start`, the window's own (start goes through the queue).
    bool startTorrents(const QStringList &hashes, const AgentAct &act);
    bool stopTorrents(const QStringList &hashes, const AgentAct &act);
    /// C54 QD2: `do top|bottom|up|down`. Top and bottom go one torrent at a time, each after
    /// the last answered, so the queue ends in the order given (the first first).
    bool queueMove(const QString &where, const QStringList &hashes, const AgentAct &act);
    /// Whether the window's `p` would start the torrent (stopped, or stopped by its error).
    bool stoppedNow(const QString &hash) const;

    // --- #293: the ask (C45 V17) ---------------------------------------------------------------
    /// The one ask an agent's `do` may have open; the `omaseed · agent` window draws it.
    Q_PROPERTY(omaseed::app::AgentAsk *agentAsk READ agentAsk CONSTANT)
    AgentAsk *agentAsk() const { return m_agentAsk; }
    /// #385, DECISIONS C70: what works in steps holds this and stops once it is over().
    omaseed::core::ServerSession serverSession() const { return m_sessions.current(); }

Q_SIGNALS:
    void agentsChanged();
    void removedKeptChanged();

private:
    void setAgentLevel(omaseed::core::AgentGate::Kind kind, const QString &level);
    void saveAgentGate();
    mutable omaseed::core::AgentGate m_agentGate;
    mutable bool m_agentGateLoaded = false;
    AgentAsk *m_agentAsk = new AgentAsk(this);
    // --- end #291 -------------------------------------------------------------------------------

    // --- #24: the seed console (docs/22) -------------------------------------------------------
    // The ledger keeps what the server gave and took over time (one file per server); the
    // console works out every block of the seed console from it and the library.
public:
    Q_PROPERTY(omaseed::core::SeedConsole *console READ console CONSTANT)
    omaseed::core::SeedConsole *console() const { return m_console; }
    omaseed::core::SeedLedger *ledger() const { return m_ledger.get(); }

Q_SIGNALS:
    /// #24 T7: something worth a moment in the floating bar's spot: `kind` "milestone"
    /// (paid back, 2×, 5×) or "lastSeed" (you just became a torrent's only seed).
    void seedNotice(const QString &kind,
                    const QString &hash,
                    const QString &title,
                    const QString &detail);

private:
    /// Opens the ledger of the server the engine is about to poll (memory only in demo mode).
    void openLedger();
    /// One poll into the ledger: the server's totals, the torrents that moved, this second's
    /// speeds. Only the poll's diff is walked (#36); the whole library after a full update.
    void feedLedger();
    /// T7 for one torrent as it is now, with the seeds it had at the last poll (`before`, 0
    /// unknown): keeps `m_lastSwarm`, and says "now the only seed" when it went down to one.
    void checkLastSeed(const omaseed::core::Torrent &t, int before, bool announce);
    std::unique_ptr<omaseed::core::SeedLedger> m_ledger =
        std::make_unique<omaseed::core::SeedLedger>();
    omaseed::core::SeedConsole *m_console = new omaseed::core::SeedConsole(this);
    QString m_ledgerKey;
    bool m_ledgerDemoDone = false;
    /// Seeds in the swarm per complete torrent at the last poll, for "now the only seed".
    QHash<QString, int> m_lastSwarm;
    /// TorrentModel::revision() when the last poll was fed: the next one follows on from it,
    /// or the whole library is walked again.
    quint64 m_fedRevision = 0;
    bool m_fed = false;
    // --- end #24 --------------------------------------------------------------------------------

    // --- #31: omaseed's own backup (docs/24 §3, §5) ---------------------------------------------
    // Settings › Backup: back up to a file, restore from one, and the automatic copies. The
    // file work is OmaseedBackup's; App flushes and closes the ledger around it, reloads what
    // it keeps in memory after a restore, and runs AutoBackup's check once an hour.
public:
    /// "off", "weekly" (the default, D3 a) or "daily". Kept in state.json's "backup" section.
    Q_PROPERTY(
        QString autoBackupMode READ autoBackupMode WRITE setAutoBackupMode NOTIFY backupChanged)
    QString autoBackupMode() const;
    void setAutoBackupMode(const QString &mode);
    /// "Sunday 21:04", "3 Oct 21:04" when older than a week, empty before the first copy.
    Q_PROPERTY(QString lastBackupText READ lastBackupText NOTIFY backupChanged)
    QString lastBackupText() const;
    /// What a backup would hold, for the row: "Settings, 2 servers and the seed history since
    /// 12 Mar 2026: about 4.2 MB."
    Q_PROPERTY(QString backupSummary READ backupSummary NOTIFY backupChanged)
    QString backupSummary() const;
    /// `~/.local/share/omaseed/backups`, as the row prints it (home as ~).
    Q_PROPERTY(QString backupsDirText READ backupsDirText CONSTANT)
    QString backupsDirText() const;

    /// The portal's save dialog, proposing `~/omaseed-<date>.omaseed`. Empty when cancelled.
    Q_INVOKABLE QString pickBackupSavePath() const;
    /// Writes a backup to `path`. Empty on success, otherwise why it failed.
    Q_INVOKABLE QString backUpTo(const QString &path);
    /// The portal's open dialog, starting in the backups folder. Empty when cancelled.
    Q_INVOKABLE QString pickBackupFile() const;
    /// Reads a backup for the restore sheet: `{ok, error, title, sub, safety, parts: [{key,
    /// label, side, detail, checked, enabled, needsServers}]}`. A part's key is "settings",
    /// "servers" or "history:<server id in the backup>". Nothing changes yet.
    Q_INVOKABLE QVariantMap readBackup(const QString &path);
    /// Restores the backup readBackup() last read: `choice` = `{settings, servers, history:
    /// [ids]}`. Answers `{ok, text}`.
    Q_INVOKABLE QVariantMap restoreBackup(const QVariantMap &choice);
    Q_INVOKABLE void openBackupsFolder() const;
    /// Re-reads what the Backup pane prints (the summary, the last copy) when it is shown, and
    /// the connected server's qBittorrent settings, which a backup made now would carry.
    Q_INVOKABLE void refreshBackupInfo();

Q_SIGNALS:
    void backupChanged();
    /// A restore replaced the settings, the table layouts among them (#34): the window shows
    /// the restored layout now, not at the next start. MainView answers it.
    void tableStatesRestored();

private:
    omaseed::core::OmaseedBackup::Sources backupSources() const;
    void reloadAfterRestore();
    omaseed::core::AutoBackup *m_autoBackup = new omaseed::core::AutoBackup(this);
    QTimer *m_autoBackupTimer = new QTimer(this);
    std::optional<omaseed::core::OmaseedBackup::Contents> m_pendingRestore;
    QString m_pendingRestorePath;
    // --- end #31 --------------------------------------------------------------------------------

    // --- #32: a qBittorrent's settings, exported and imported (docs/24 §4–§6) -----------------
    // Settings › qBittorrent › Backup acts on the server the app is on. The file and the diff
    // are QbtSettingsExport's and QbtSettingsImport's; App reads the server, keeps the last
    // export of each server for omaseed's own backups (`qbittorrent/<server id>.json`, D3 a)
    // and runs the import with its own ServerPreferences, so the panes show it at once.
public:
    /// "Preferences, 4 categories, 7 tags, 2 RSS feeds and 5 rules. Passwords are left out."
    Q_PROPERTY(QString qbtExportSummary READ qbtExportSummary NOTIFY qbtBackupChanged)
    QString qbtExportSummary() const;
    /// An export, a read for the import sheet or an import is on its way.
    Q_PROPERTY(bool qbtBackupBusy READ qbtBackupBusy NOTIFY qbtBackupChanged)
    bool qbtBackupBusy() const { return m_qbtBusy > 0; }

    /// Counts the server's RSS feeds and rules for the summary (the pane, when it shows).
    Q_INVOKABLE void refreshQbtBackupInfo();
    /// The portal's save dialog, proposing `~/qbittorrent-<server>-<date>.json`. Empty when
    /// cancelled.
    Q_INVOKABLE QString pickQbtExportPath() const;
    /// Board 51 D5 a, "export log…": where to save the log's lines as shown, through the
    /// portal's chooser as the other exports ("qbittorrent-log-public-2026-10-26.txt" in the
    /// home folder proposed); "" when cancelled. `App.logLines.writeShown()` writes it.
    Q_INVOKABLE QString pickLogExportPath() const;
    /// Reads the server's settings and writes them to `path`; `qbtExportFinished` says how it
    /// went.
    Q_INVOKABLE void exportQbtSettings(const QString &path);
    /// The portal's open dialog: a settings export, or an omaseed backup holding one.
    Q_INVOKABLE QString pickQbtImportFile() const;
    /// Reads `path` and the server, then hands the import sheet its rows through
    /// `qbtImportRead`: `{ok, error, title, sub, rows: [{key, kind: "pref" | "categories" |
    /// "tagsRss" | "folders", group, now, from, checked}], notes, secrets, changeCount}`.
    /// Answers "" when the read is on its way, otherwise why the file is refused.
    Q_INVOKABLE QString readQbtSettings(const QString &path);
    /// Imports what readQbtSettings last read: `choice` = `{keys: [...], categories, tagsRss,
    /// folders}`. `qbtImportFinished` says what it did.
    Q_INVOKABLE void applyQbtImport(const QVariantMap &choice);
    /// docs/34 D6 a: server `id`'s settings, read through a client of their own (the app stays
    /// on the server it is on), then the server the app is on, and the import sheet's rows
    /// through `qbtImportRead`, as a file's would be. When `id` can't be read, its settings as
    /// omaseed last kept them (QbtSettingsFetch::newestSaved), and the sheet says so. Answers ""
    /// when the read is on its way, otherwise why it can't start.
    Q_INVOKABLE QString copyQbtSettingsFrom(const QString &id);
    /// docs/34 D3 a: each server other than the one the app is on, probed quietly (no
    /// `serverTested`) so the server list's dots and counts are fresh.
    Q_INVOKABLE void probeOtherServers();

Q_SIGNALS:
    void qbtBackupChanged();
    void qbtExportFinished(const QString &text, bool ok);
    void qbtImportRead(const QVariantMap &info);
    void qbtImportFinished(const QString &text, bool ok);

private:
    /// Where the import sheet's settings came from (docs/34 D2 a, D6 a): a file, or another
    /// server read just now, or omaseed's last copy of it when it could not be read.
    struct QbtImportSource
    {
        enum class Kind { File, Server, Saved } kind = Kind::File;
        QString path;            ///< Kind::File: the file
        bool fromBackup = false; ///< Kind::File: an omaseed backup holding the settings
        QString server;          ///< Kind::Server, Saved: the other server's name
        QString why;             ///< Kind::Saved: why it could not be read
    };
    /// The secret `server` signs in with, read from the keyring, then `run(secret)`.
    void withStoredSecret(const omaseed::core::Server &server,
                          std::function<void(const QString &)> run);
    /// Reads the server the app is on and opens the import sheet on `m_importFile`.
    void readQbtImportHere(const QbtImportSource &source);
    /// The server's settings, read afresh (in a demo: its offline preferences and models).
    void collectQbtSettings(std::function<void(std::optional<omaseed::core::QbtSettingsSnapshot>,
                                               const QString &)> done);
    /// AutoBackup's check: the server's settings first, then the copy (D3 a).
    void runAutoBackupIfDue();
    /// Each server's latest settings for omaseed's backups: this session's exports over the
    /// ones the newest automatic copy holds.
    QList<omaseed::core::TarArchive::Entry> qbtBackupExtras() const;
    QVariantMap qbtImportInfo(const QbtImportSource &source);
    QPointer<omaseed::core::QbtSettingsFetch> m_qbtFetch;
    QHash<QString, QByteArray> m_qbtSnapshots;
    std::optional<omaseed::core::QbtSettingsSnapshot> m_importFile;
    std::optional<omaseed::core::QbtSettingsSnapshot> m_importHere;
    int m_qbtRssFeeds = -1;
    int m_qbtRssRules = -1;
    int m_qbtBusy = 0;
    bool m_autoBackupReading = false;
    // --- end #32 --------------------------------------------------------------------------------

    // --- #33: a qBittorrent's torrents, exported and imported (docs/24 §4, §5, §7) -----------
    // Settings › qBittorrent › Backup's second group, on the server the app is on. The file,
    // the plan and the runs are core's TorrentsBackup, TorrentsExport and TorrentsImport; App
    // reads the server, hands the import sheet its rows, keeps one run at a time and says how
    // far it got. The methods live in AppTorrentsBackup.cpp.
public:
    /// "312 torrents with their save paths, categories, tags and limits. The 2.4 TB of files
    /// stay where they are. 3 magnets without metadata go in as links."
    Q_PROPERTY(
        QString torrentsExportSummary READ torrentsExportSummary NOTIFY torrentsBackupChanged)
    QString torrentsExportSummary() const;
    /// What runs: "export", "read" (the import sheet's), "import", or "".
    Q_PROPERTY(
        QString torrentsBackupRunning READ torrentsBackupRunning NOTIFY torrentsBackupChanged)
    QString torrentsBackupRunning() const { return m_torrentsRunning; }
    /// How far it got: "exporting 120 of 312…", "adding 40 of 299…", "checking files: 12 of
    /// 296…"; "" when nothing runs.
    Q_PROPERTY(
        QString torrentsBackupProgress READ torrentsBackupProgress NOTIFY torrentsBackupChanged)
    QString torrentsBackupProgress() const { return m_torrentsProgress; }

    /// The portal's save dialog, proposing `~/torrents-<server>-<date>.omaseed-torrents`.
    Q_INVOKABLE QString pickTorrentsExportPath() const;
    /// Writes every torrent of the server to `path`; `torrentsExportFinished` says how it went.
    /// `nameBack` (a Transmission's alone, DECISIONS C66 PB2: the pane's "name unfinished files
    /// back"): the torrents `torrentsPartialCount` counts are checked first with "Add .part to
    /// unfinished files" held off, so Transmission names their files back from NAME.part; the
    /// result says what became of the setting (PB4).
    Q_INVOKABLE void exportTorrents(const QString &path, bool nameBack = false);
    /// The portal's open dialog for a torrents export.
    Q_INVOKABLE QString pickTorrentsImportFile() const;
    /// Reads `path` and what the server has, then hands the sheet its rows through
    /// `torrentsImportRead`: `{ok, error, title, sub, plan: [{key, label, verb, count,
    /// sizeText, dim}], paths: [{from, to, source}], created, importCount, check}`, and for a
    /// file another engine wrote (docs/57 §5, DECISIONS C40 X4, X5) `crossing` true with
    /// `engine` (its name, which `sub` then ends with), `namesTitle` and
    /// `names: [{name, kind, to, left}]` (each source name and what it becomes),
    /// `lostTitle`, `losses` (`[{text, mark}]`, one counted line per thing the server can't
    /// keep) and `kept` (the one line when it keeps everything). "" when the read is on its
    /// way, otherwise why the file is refused.
    Q_INVOKABLE QString readTorrentsImport(const QString &path);
    /// The "!" line for `rows` ([{from, to}]): how many save paths none of them covers.
    Q_INVOKABLE QString torrentsImportPathsNote(const QVariantList &rows) const;
    /// The can't-be-kept lines for `rows` ([{from, to}]), `[{text, mark}]` (mark "red" or
    /// "yellow"), recounted as the rows change: a hybrid's padding is written only where
    /// this machine sees its folder (DECISIONS C62 XC2 b; #349). Undefined with no file read.
    /// A line may also carry `toggle`, the `choice` key a switch at its end sets (on by
    /// default): `"keepNames"` on the line of the torrents a Transmission with "Add .part to
    /// unfinished files" on would rename (DECISIONS C64).
    Q_INVOKABLE QVariant torrentsImportLosses(const QVariantList &rows) const;
    /// Imports what readTorrentsImport last read: `choice` = `{rows: [{from, to}], check,
    /// keepNames}`. `keepNames` (default true) holds a Transmission's "Add .part to unfinished
    /// files" off while the import checks, only when the sheet showed its line (DECISIONS
    /// C64). `torrentsImportFinished` says what it did.
    Q_INVOKABLE void applyTorrentsImport(const QVariantMap &choice);
    /// Stops the export or import on its way. What an import added stays; running the same
    /// file again finishes it.
    Q_INVOKABLE void cancelTorrentsBackup();
    /// docs/DECISIONS.md C40 X7: the links an import added to the Transmission or Deluge the
    /// app is on, finished from its journal once their details have arrived (their file choices and
    /// renames, their check). Looked at after a connect and then on a poll, never more often
    /// than `setLinksInterval` (a minute), but at once when a Deluge's link has its details (it
    /// downloads from then on, #409), and never while an export or import runs; one
    /// outcome strip says how many were finished. First, a Transmission's "Add .part to
    /// unfinished files" a cut-off import left off is put back once nothing checks, and a
    /// strip says so (DECISIONS C64).
    void finishImportedLinks();
    /// finishImportedLinks' second half: the links waiting in `journal`, finished.
    void finishLinksIn(const QString &journal);
    /// The links a Deluge's `journal` keeps whose details aren't in the list yet.
    void awaitLinkDetails(const QString &journal);
    /// How long between two looks at the journal's links; a test shortens it.
    void setLinksInterval(std::chrono::milliseconds interval) { m_linksInterval = interval; }
    /// How often a Transmission export's name-back checks are polled (C66 PB2); 0 keeps the
    /// exporter's own. A test shortens it.
    void setExportPollMs(int ms) { m_exportPollMs = ms; }

    // docs/DECISIONS.md C50 GT6 (#295): a torrent an agent removes is kept 30 days to add back
    // (core/RemovedKeep). `do remove` and the Agents row's add back… use these.
    /// Keeps `hash` of the server on show in the removed folder: a one-torrent export by the
    /// engine's own exporter, as Backup's. `done(id, error)`: the kept entry's id, or why not
    /// ("" id): not connected, not on the server, or its .torrent out of reach (a Transmission
    /// or Deluge whose disk this machine doesn't see: Q11, the remove is then refused).
    void keepRemoved(const QString &hash,
                     const std::function<void(const QString &id, const QString &error)> &done);
    /// Adds kept torrent `id` back to the server on show by the engine's own importer: stopped,
    /// unchecked, at the save path it had. Forgets the entry once it is in. `done(error)`: ""
    /// when added; why not otherwise (another server's: switch to it first, Q12; on the
    /// server already; an export or import running).
    void addBackRemoved(const QString &id, const std::function<void(const QString &error)> &done);
    /// The window's add back (the outcome strip's, the removed sheet's): kept torrents `ids`
    /// added back one after another, the strip saying how it went ("2 added back · stopped").
    Q_INVOKABLE void addBack(const QStringList &ids);

    // A Transmission and a Deluge keep their .torrent files on their own disk, not in their
    // API (docs/57 §4, docs/DECISIONS.md C40 X3; #88): whether this machine can read them,
    // asked when Settings › ENGINE › Backup shows and after a folder is given. A Deluge may
    // not tell where they are: the answer is then "unreadable" at once, with no folder.
    /// "asking", "readable", "unreadable"; "" before the first answer, and on an engine
    /// that sends its .torrent files itself.
    Q_PROPERTY(QString torrentFilesReach READ torrentFilesReach NOTIFY torrentFilesChanged)
    QString torrentFilesReach() const { return m_torrentFilesReach; }
    /// Where the export reads them, the home folder as `~`: the folder given for this server
    /// while it holds them, else the daemon's own, in its words.
    Q_PROPERTY(QString torrentFilesFolder READ torrentFilesFolder NOTIFY torrentFilesChanged)
    QString torrentFilesFolder() const;
    /// The daemon's folder, as the daemon says it.
    Q_PROPERTY(
        QString torrentFilesDaemonFolder READ torrentFilesDaemonFolder NOTIFY torrentFilesChanged)
    QString torrentFilesDaemonFolder() const { return m_torrentFilesDaemonFolder; }
    /// The folder remembered for this server (servers.json's `torrentsFolder`); "" for none.
    Q_PROPERTY(
        QString torrentFilesRemembered READ torrentFilesRemembered NOTIFY torrentFilesChanged)
    QString torrentFilesRemembered() const { return m_server.torrentsFolder; }
    /// "That folder doesn't hold NAME's .torrent files.", after a folder that wasn't theirs;
    /// "" otherwise.
    Q_PROPERTY(QString torrentFilesNote READ torrentFilesNote NOTIFY torrentFilesChanged)
    QString torrentFilesNote() const { return m_torrentFilesNote; }
    /// Asks the daemon where its .torrent files are and tries them from here; on a
    /// Transmission, counts the torrents that would leave with .part names too
    /// (refreshTorrentsPartial).
    Q_INVOKABLE void refreshTorrentFilesReach();
    /// DECISIONS C66 PB1, a Transmission's alone (0 elsewhere): the torrents an export would
    /// write with unfinished files named NAME.part (TransmissionTorrentsExport::partialFiles):
    /// those short of 100 %, or, where this machine sees every short one's folder, those with
    /// a .part file. Asked with refreshTorrentFilesReach() and again after an export.
    Q_PROPERTY(int torrentsPartialCount READ torrentsPartialCount NOTIFY torrentsPartialChanged)
    int torrentsPartialCount() const { return m_torrentsPartialCount; }
    /// The count is of torrents with a .part file found on disk, not of short ones.
    Q_PROPERTY(
        bool torrentsPartialDisksSeen READ torrentsPartialDisksSeen NOTIFY torrentsPartialChanged)
    bool torrentsPartialDisksSeen() const { return m_torrentsPartialDisksSeen; }
    /// The daemon's "Add .part to unfinished files" (`rename_partial_files`) at the last count.
    Q_PROPERTY(
        bool torrentsPartialSetting READ torrentsPartialSetting NOTIFY torrentsPartialChanged)
    bool torrentsPartialSetting() const { return m_torrentsPartialSetting; }
    /// Counts them again; clears the count on any engine but Transmission, or away.
    void refreshTorrentsPartial();
    /// "their folder…": the portal's folder chooser, then useTorrentFilesFolder().
    Q_INVOKABLE void pickTorrentFilesFolder();
    /// Checks `folder` against the daemon's torrents: theirs, it is remembered for this
    /// server and the files read from it; not theirs, `torrentFilesNote` says so and
    /// nothing is kept.
    Q_INVOKABLE void useTorrentFilesFolder(const QString &folder);

Q_SIGNALS:
    void torrentFilesChanged();
    void torrentsPartialChanged();
    void torrentsBackupChanged();
    void torrentsExportFinished(const QString &text, bool ok);
    void torrentsImportRead(const QVariantMap &info);
    void torrentsImportFinished(const QString &text, bool ok);

private:
    void setTorrentsRunning(const QString &what, const QString &progress = QString());
    /// The words after an import (docs/24 §7; docs/DECISIONS.md C40 X5, X7, X8): `name`
    /// and `engine` the server it went into, `total` what the plan was to send, `source` the saved
    /// server the file came from ("" for none).
    QString torrentsImportResult(const omaseed::core::TorrentsImportPlan::Outcome &outcome,
                                 const QString &name,
                                 omaseed::core::EngineKind engine,
                                 int total,
                                 const QString &source) const;
    QList<omaseed::core::TorrentsImport::PathRow> torrentsRows(const QVariantList &rows) const;
    QVariantMap torrentsImportInfo();
    /// What the server has now for an import's plan: every id, category and tag, read afresh.
    void readServerHere(const std::function<void(const omaseed::core::TorrentsImport::Here &here,
                                                 const QString &error)> &done);
    omaseed::core::TorrentsImport::Plan
    torrentsPlanHere(const omaseed::core::TorrentsBackup::Contents &contents,
                     const omaseed::core::TorrentsImport::Here &here) const;
    QPointer<omaseed::core::TorrentsExport> m_torrentsExport;
    QPointer<omaseed::core::TransmissionTorrentsExport> m_transmissionExport;
    QPointer<omaseed::core::DelugeTorrentsExport> m_delugeExport;
    void setTorrentFilesReach(const QString &reach, const QString &note = QString());
    void rememberTorrentsFolder(const QString &folder);
    /// Asks the engine the app is on (a Transmission or a Deluge) whether its .torrent files
    /// are read from here, under `folder` when given: `then(valid, readable, daemonFolder)`.
    void askTorrentFilesReach(const QString &folder,
                              std::function<void(bool, bool, const QString &)> then);
    QString m_torrentFilesReach;
    QString m_torrentFilesDaemonFolder;
    QString m_torrentFilesNote;
    /// The folder the last reach found the files under; "" for where the daemon says.
    QString m_torrentFilesFrom;
    int m_torrentFilesAsk = 0; ///< the ask on its way; an older one's answer is dropped
    /// C66 PB1: the last count of torrents that would leave with .part names.
    int m_torrentsPartialCount = 0;
    bool m_torrentsPartialDisksSeen = false;
    bool m_torrentsPartialSetting = false;
    int m_torrentsPartialAsk = 0; ///< the count on its way; an older one's answer is dropped
    int m_exportPollMs = 0;       ///< setExportPollMs
    /// The words after an export's name-back run (C66 PB4), "" when there was none to say.
    QString torrentsExportNames(const omaseed::core::TorrentsExport::Outcome &outcome,
                                bool nameBack,
                                int partial) const;
    QPointer<omaseed::core::TorrentsImport> m_torrentsImport;
    QPointer<omaseed::core::TransmissionTorrentsImport> m_transmissionImport;
    /// The run finishing imported links (C40 X7), while one is on its way.
    QPointer<omaseed::core::TransmissionTorrentsImport> m_linksFinisher;
    QPointer<omaseed::core::DelugeTorrentsImport> m_delugeImport;
    QPointer<omaseed::core::DelugeTorrentsImport> m_delugeLinksFinisher;
    QPointer<omaseed::core::TorrentsImport> m_qbtLinksFinisher;
    QElapsedTimer m_linksAsked; ///< when the journal's links were last looked at
    std::chrono::milliseconds m_linksInterval = std::chrono::minutes(1);
    QSet<QString> m_linksAwaited; ///< awaitLinkDetails()
    std::optional<omaseed::core::TorrentsBackup::Contents> m_torrentsFile;
    omaseed::core::TorrentsImport::Plan m_torrentsPlan;
    /// Each .torrent's shape in the file read, by record id (C62 XC1, XC2, XC4): only into a
    /// Transmission from another engine's file.
    omaseed::core::LibraryCrossing::Shapes m_torrentsShapes;
    /// DECISIONS C64: the Transmission read for the import has "Add .part to unfinished
    /// files" on, or a journal of ours holds it off (it is on for the people who use it).
    bool m_torrentsPartialNames = false;
    /// What the server can't keep of the file read, for `rows` (C62, C64).
    QList<omaseed::core::LibraryCrossing::Loss>
    torrentsCrossingLosses(const QVariantList &rows) const;
    QString m_torrentsRunning;
    QString m_torrentsProgress;
    int m_torrentsRead = 0; ///< which read is the latest, so a slow one never opens the sheet
    // --- end #33 --------------------------------------------------------------------------------

    // --- #28: data shared between torrents --------------------------------------------------
    // docs/26: the delete confirm, the location sheet and a category change ask before they
    // take files from under another torrent that uses the same data (core::SharedData). The
    // methods live in AppSharedData.cpp.
public:
    /// `hashes` against the library: `{sharing: [{hash, name, sharers: [{hash, name, tracker,
    /// stateText, ratioText, missingFiles}]}], outside: [hash], insideCount, insideSize,
    /// diskSize, diskSizeWithOutside, keptSize, pending, unread: [hash]}`. `sharing` lists the
    /// selected torrents with sharers outside `hashes`; `inside*` the ones that share among
    /// themselves; `keptSize` is what of `diskSize` the ones in `outside` use too. The
    /// file lists a no-root torrent needs are fetched in the background, and where the library's
    /// folders really are is read on a worker (#397, core::FilePlaces; `pending` until both are
    /// in), and `sharedFilesLoaded` says when a new call would answer differently. `unread`: the
    /// torrents whose lists were needed and the server didn't give (#376): then the answer isn't
    /// known, and nothing may be deleted or moved on it. `fresh` forgets what was read before.
    Q_INVOKABLE QVariantMap sharedData(const QStringList &hashes, bool fresh = false);
    /// The same as if the torrents of `placed` (hash → save path) were already there: what an
    /// agent's plan leaves for a later line (#389). A move under way counts by itself, at both its
    /// ends (filesAlsoAt).
    QVariantMap sharedDataPlaced(const QStringList &hashes,
                                 const QHash<QString, QString> &placed,
                                 bool fresh = false);
    /// #376: `actionFailed` for a change that would move files and that sharedData couldn't
    /// settle (`unread`): nothing was sent.
    Q_INVOKABLE void refuseUnread(const QString &action);
    /// The file list (torrents/files names) a `sharedData` call read for `hash`, "" when it
    /// read none: a no-root sharer's, for C56 RF4's per-file look.
    QStringList sharedFilesOf(const QString &hash) const { return m_sharedFiles.value(hash); }
    /// Whether a file list asked for is still to come, and how many were answered so far, a refusal
    /// included: a caller that waits for many sees them coming in.
    bool awaitsSharedLists() const { return !m_sharedFilesInFlight.isEmpty(); }
    quint64 sharedListsIn() const { return m_sharedListsIn; }
    /// C56 RF5 (#341): the file lists (hash → torrents/files names) of `hashes` known so far,
    /// the same cache sharedData fills; the missing ones are fetched in the background and
    /// `*pending` is set until `sharedFilesLoaded` brings them.
    QHash<QString, QStringList> fileListsOf(const QStringList &hashes, bool *pending);
    /// Of `hashes`, the ones setting `category` would move on disk: automatic management on,
    /// and another category now.
    Q_INVOKABLE QStringList movedByCategory(const QStringList &hashes,
                                            const QString &category) const;
    /// #65: of `hashes`, the ones turning automatic management on would move on disk: off
    /// now, and not already complete in the folder their category gives them.
    Q_INVOKABLE QStringList movedByAutoManagement(const QStringList &hashes) const;
    /// #65: "move both" for automatic management. Sets each torrent of `categories` (hash →
    /// category) to its category first, then turns automatic management on for `hashes`,
    /// so the sharers land in the same folder. Nothing is turned on when a category was
    /// refused.
    Q_INVOKABLE void setAutoManagementWithCategories(const QStringList &hashes,
                                                     const QVariantMap &categories);
    /// The folder on the server automatic management puts a torrent of `category` in, as
    /// qBittorrent resolves it; "" while the default save path is not known.
    QString autoManagedFolder(const QString &category) const;
    /// Demo mode only (the QML tests, screenshots): merges `torrents` (hash → maindata keys)
    /// into the fictional library.
    Q_INVOKABLE void patchDemoTorrents(const QVariantMap &torrents);
    /// Demo mode only (the QML tests): the file lists (hash → torrents/files names) a no-root
    /// torrent's check "fetches", answered on a later turn of the event loop as a server's
    /// reply would be. An empty list takes a hash's away.
    Q_INVOKABLE void patchDemoFiles(const QVariantMap &files);
    /// Demo mode only (the QML tests): the demo server's preferences with `values` set and
    /// the keys in `removed` gone, as another qBittorrent version reports them.
    Q_INVOKABLE void patchDemoPrefs(const QVariantMap &values, const QStringList &removed);

Q_SIGNALS:
    void sharedFilesLoaded();

private:
    /// fileUsers() with the torrents of `placed` (hash → save path) there already.
    QList<core::OwnershipTorrent> placedUsers(const QHash<QString, QString> &placed) const;
    /// Reads where the library's folders are (#397) when they aren't known, or when the files of
    /// `hashes` must be looked for across a pool; true while that is awaited. Their own lists
    /// that couldn't be read go in `unread`. `library`: placedUsers(), then otherUsers().
    bool readSharedPlaces(const QStringList &hashes,
                          const QList<core::OwnershipTorrent> &library,
                          QStringList *unread);
    core::FilePlaces m_sharedPlaces;
    QSet<QString> m_sharedPlacesFor; ///< the torrents whose files were looked for across a pool
    bool m_sharedPlacesBusy = false;
    quint64 m_sharedPlacesRead = 0; ///< which read is the latest
    QHash<QString, QStringList> m_sharedFiles;
    QHash<QString, QList<qint64>> m_sharedFileSizes; ///< each file's bytes, in m_sharedFiles' order
    QSet<QString> m_sharedUnread; ///< lists the server didn't give (#376), until `fresh`
    QSet<QString> m_sharedFilesInFlight;
    quint64 m_sharedListsIn = 0;
    QHash<QString, QStringList> m_demoSharedFiles;
    /// Fetches the file lists of `hashes` not yet in m_sharedFiles; true while any is awaited.
    bool fetchSharedFiles(const QStringList &hashes);
    // --- end #28 ----------------------------------------------------------------------------

    // --- #69, #72: servers in any state ------------------------------------------------------
    // docs/33 (DECISIONS C12): with two servers or more a way to the others is always on
    // screen, whatever state the current one is in. What omaseed saw last on each server
    // (D5), the one switch everything calls (D2–D4, D14), the refused sign-in as its own state
    // (D9) and ErrorWords' words for the window (D23). The methods live in AppServers.cpp.
public:
    /// The one switch: the rail, the server palette, `:`, the add sheet and Settings all
    /// call it. Moves the app onto `id` (setDefaultServer under it); never switches by
    /// itself (D8). True when it moved, or was already there.
    Q_INVOKABLE bool switchServer(const QString &id);
    /// D9: the server refused the sign-in. No automatic retry until the login changes or
    /// someone asks for one; the hero says "sign-in refused", not "unreachable". Also true on
    /// a server of another engine (C28), which is never asked anything.
    Q_PROPERTY(bool serverRefused READ serverRefused NOTIFY serverStateChanged)
    bool serverRefused() const
    {
        return m_serverRefused || m_serverVersionRefused || serverOtherEngine();
    }
    /// DECISIONS C28, C25 K9: the current server runs an engine this build doesn't drive (a
    /// Deluge until E6, or one a newer build recorded): listed, never connected to, its
    /// problem ErrorWords::forEngine's.
    bool serverOtherEngine() const
    {
        return m_hasServer && !omaseed::core::isEngineDriven(m_server.engine);
    }
    /// docs/35 N6: the engine declared the server lost (or refused), and it hasn't answered
    /// since. Not while a switch waits for the keychain: the window shows no loss for that.
    Q_PROPERTY(bool serverLost READ isServerLost NOTIFY serverStateChanged)
    /// D8, D9 (ErrorWords, D23): the current server's problem as `{headline, line, details,
    /// kind, sentence}`, empty while it answers. It takes GlobalState's `lastError`,
    /// `retryInSeconds` and `silentSeconds` so a binding follows them: one retry figure for
    /// the window and the desktop notice, and a timeout's silence (docs/44 W1).
    Q_INVOKABLE QVariantMap serverProblem(const QString &lastError,
                                          int retryInSeconds,
                                          int silentSeconds = -1) const;
    /// docs/44 D11: the server is lost on a timeout: there, but not answering (yellow), not
    /// unreachable (red).
    Q_PROPERTY(bool serverWaiting READ serverWaiting NOTIFY serverStateChanged)
    bool serverWaiting() const;
    /// #201 F4: on the way to a server (a switch or the launch) until its first answer or a
    /// failure: the rail's dot and the status line's read "connecting", neutral, not red.
    Q_PROPERTY(bool serverConnecting READ serverConnecting NOTIFY serverStateChanged)
    /// D23: what the read-only guard says when it stops `key`: "private is unreachable: p
    /// waits until it answers".
    Q_INVOKABLE QString guardNote(const QString &key) const;
    /// docs/33 N5, docs/35 N7: a server sheet's failed test in ErrorWords' words, from what
    /// `serverTested()` said (`error`, and `errorDetail`, the raw error under a refused
    /// sign-in): `{headline, line, details, kind}`. `fields` are the sheet's (`url`, `name`,
    /// `authMode`), for the address and the name.
    /// `info` is serverTested's: a refused version or engine (K8, K9) and an unrecognised
    /// answer are said in the test's own words, red, with what to do.
    Q_INVOKABLE QVariantMap serverTestProblem(const QVariantMap &fields,
                                              const QString &error,
                                              const QString &errorDetail,
                                              const QVariantMap &info = QVariantMap()) const;
    /// S1, the server palette: one row per server in Settings' order, the current one first
    /// with "on it now" and its live figures, the others with what was seen last (D5):
    /// `[{key: id, title, meta, detail, current, state}]`.
    Q_PROPERTY(QVariantList serverRows READ serverRows NOTIFY serverRowsChanged)
    QVariantList serverRows() const;
    /// D6: the other server with the most torrents last seen: `{id, name, count}`, empty
    /// when none has a count.
    Q_PROPERTY(QVariantMap busiestOtherServer READ busiestOtherServer NOTIFY serverRowsChanged)
    QVariantMap busiestOtherServer() const;
    /// D17: the rail's servers block folded to one line, app-wide (not per server, as the
    /// filter groups are). Open the first time.
    Q_PROPERTY(bool serversFolded READ serversFolded WRITE setServersFolded NOTIFY settingsChanged)
    bool serversFolded() const;
    void setServersFolded(bool folded);
    /// Demo mode only (the QML tests): an empty library, Fig. 22, on the demo server.
    Q_INVOKABLE void loadEmptyDemo();
    /// D15 (docs/33 N3): the last add the server refused or never took, in ErrorWords' words
    /// (`{headline, line, details, kind, sentence}`); its `sentence` is the message
    /// `addFinished` carried. A batch taken in part adds `linksIn`: the links in it, by `value`,
    /// that went in, where the server says (#405).
    Q_PROPERTY(QVariantMap addFailure READ addFailure NOTIFY addFailureChanged)
    QVariantMap addFailure() const { return m_addFailure; }
    /// docs/35 N8: the last action the server refused, in ErrorWords' words; the footer's
    /// sentence is its `sentence`, and its "details" open the band with the rest.
    Q_PROPERTY(QVariantMap actionFailure READ actionFailure NOTIFY actionFailureChanged)
    QVariantMap actionFailure() const { return m_actionFailure; }
    /// DECISIONS C18 D1–D3 (board 45 §2): what a quick action on torrents came to, for the
    /// strip in the selection bar's place and the rows' marks. Every action on torrents from
    /// the table says it there (D2), not in the footer.
    Q_PROPERTY(omaseed::core::ActionOutcomes *outcomes READ outcomes CONSTANT)
    omaseed::core::ActionOutcomes *outcomes() const { return m_outcomes; }

Q_SIGNALS:
    void serverStateChanged();
    void serverRowsChanged();
    void addFailureChanged();
    void actionFailureChanged();

private:
    /// An add the API refused: `addFailure` in words, then `addFinished(false, sentence)`.
    void failAdd(const omaseed::core::ApiError &error, const QVariantMap &request);
    /// A batch the server took in part (#380): `addFailure` in words, then `addFinished(false,
    /// sentence)`.
    void failAddInPart(const omaseed::core::AddResult &added, const QVariantMap &request);
    /// An add its server's switch ended (#385, DECISIONS C70): before it was sent, or `sent` and
    /// not answered yet, when it may be on the server all the same (#403).
    void failAddLeft(const QVariantMap &request, bool sent = false);
    /// What a step after the add was doing (DECISIONS C20, #124).
    enum class AddStep { Names, Choices, Start };
    /// A step after qBittorrent took the add (its file names, file choices or start) failed.
    /// The sheet closed on the add's OK, so the footer says it, as other actions' failures:
    /// `actionFailure` in words naming the torrent, then `actionFailed`. `line` overrides the
    /// line ErrorWords gives `error`.
    void failAfterAdd(const QString &id,
                      AddStep step,
                      const QString &line,
                      const omaseed::core::ApiError &error = {});
    /// The adds whose names, file choices or start are still being sent: their names, by id.
    QHash<QString, QString> m_addsInFollowUp;
    QVariantMap m_addFailure;
    /// Reads state.json's `servers` section into the list (D5).
    void loadLastSeen();
    /// The current server answered: its count and the time, at most once a minute unless
    /// the count moved.
    void rememberSeen();
    /// The current server's last try failed.
    void rememberFailure(const omaseed::core::ApiError &error);
    /// The list's `state` and live count for the server the app is on.
    void updateServerState();
    /// Connects what the block follows; the constructor calls it once.
    void setUpServers();
    /// The desktop notice for a lost server, in the window's words (D22, D23).
    void notifyServerLost(const omaseed::core::ApiError &error, int retrySeconds);
    /// The words a subject needs: the server's name, address, auth mode and certificate.
    omaseed::core::ErrorWords::Subject errorSubject() const;
    /// D23: an action's failure as one plain sentence for the footer; `torrent` and `folder`
    /// say what it was about when the request does not. Its words stay in `actionFailure`.
    QString actionFailureText(const omaseed::core::ApiError &error,
                              const QString &torrent = QString(),
                              const QString &folder = QString());
    QVariantMap m_actionFailure;
    omaseed::core::ActionOutcomes *m_outcomes = new omaseed::core::ActionOutcomes(this);
    /// C18 D2: the answer to a table action on `hashes`, for `Reply::then`. Once `calls`
    /// answers are in (limits takes up to three requests), the strip says how it went, in
    /// ErrorWords' words when one failed. The torrent's name is read now, while it is still
    /// in the list (a delete).
    /// `agent` (#292: an agent's `do`): the strip says "by an agent" (C45 V18), the act is
    /// noted (noteAgentAct), and its `answered` is called with the outcome after the strip.
    /// `keptFor`: ActionOutcome::keptFor.
    std::function<void(const omaseed::core::Result<omaseed::core::Done> &)>
    tableAnswer(const QString &action,
                const QStringList &hashes,
                const QString &target = QString(),
                int calls = 1,
                std::optional<AgentAct> agent = std::nullopt,
                const QString &keptFor = QString());
    /// queueMove's top or bottom: `order.at(at)` alone, then the next once it answered.
    void queueEach(
        const QStringList &order,
        qsizetype at,
        bool top,
        const std::function<void(const omaseed::core::Result<omaseed::core::Done> &)> &answer);

    QList<omaseed::core::RemovedKeep::Entry> m_removedKept;
    /// #304: each running plan's outcomes so far, by its id (AgentAct::plan).
    QHash<int, QList<omaseed::core::ActionOutcome>> m_agentPlans;
    /// addBack's run, one kept torrent after another.
    struct AddingBack;
    void addBackNext(const std::shared_ptr<AddingBack> &run);

    bool m_serverRefused = false;
    /// C25 K8: the server's engine answered with a version omaseed refuses (SyncEngine's
    /// versionRefused); polling stopped until a retry or a switch.
    bool m_serverVersionRefused = false;
    /// What `serverLost` last said, so it notifies only when it moves.
    bool m_lostShown = false;
    /// docs/44 D11: the latest failure while lost was a timeout; "answered again" after it.
    bool m_lostWaiting = false;
    bool m_serversFolded = false;
    omaseed::core::ApiError m_serverError;
    QDateTime m_seenAt;
    int m_seenCount = -1;
    QTimer *m_seenSave = nullptr;
    // --- end #69, #72 -----------------------------------------------------------------------

    // --- #73: one menu for the tray and the bar widget ----------------------------------------
    // docs/33 §11 (D10, D24, D25; DECISIONS C13). The tray and the widget's ⋯ show one menu,
    // built here once (integration::BarMenu): the servers with two or more, alternative
    // limits, pause or resume torrents (C36 M10), add, settings, quit. Settings › Appearance
    // offers the tray and the widget as one choice. The methods live in AppBarMenu.cpp.
public:
    /// The shared menu. The tray builds its QMenu from it, the status file writes it as
    /// `servers` and `menu`, and the widget's Invoke and SwitchServer come back to it.
    omaseed::integration::BarMenu *barMenu() const { return m_barMenu; }
    /// D25: "In the bar": "widget" (the widget, the tray icon hidden while it runs), "tray"
    /// (the tray icon only), "both" or "none". Read from whether the widget is in the bar and
    /// from `trayIconMode`; writing it sets both. While the widget goes in or out, the choice
    /// asked for.
    Q_PROPERTY(QString inTheBar READ inTheBar WRITE setInTheBar NOTIFY inTheBarChanged)
    QString inTheBar() const;
    void setInTheBar(const QString &choice);
    /// The choice a widget in the bar (or not) and a tray icon mode read as (DECISIONS C13).
    static QString inTheBarFor(bool widgetInBar, const QString &trayIconMode);
    /// The window's mark menu (DECISIONS C24 H9, C13's third place): the same rows, in the
    /// same order, as the tray and the widget, `[{id, label, kind, checked, enabled, detail,
    /// urgent, state}]`. `label` is the tray's lower-case words; `state` is a server row's
    /// (status.json's `servers` state), "" for the others.
    Q_PROPERTY(QVariantList appMenuRows READ appMenuRows NOTIFY appMenuRowsChanged)
    QVariantList appMenuRows() const;
    /// A row of it picked in the window: the tray's and the widget's `invoke`. False for an
    /// unknown id, a disabled row, a caption or a separator.
    Q_INVOKABLE bool invokeAppMenu(const QString &id);

Q_SIGNALS:
    void inTheBarChanged();
    void appMenuRowsChanged();
    /// main.cpp brings the main window up: `requestAdd` when its route says so (first run,
    /// a launch's own URIs; C35), a move's or a creation's notice, a move's ask before quit.
    void raiseRequested();
    /// The menu's "quit": main.cpp quits, queued, so a D-Bus caller still gets its answer.
    void quitRequested();

private:
    /// Connects the menu to the app; the constructor calls it once.
    void setUpBarMenu();
    /// The servers, the alternative limits and whether the server answers, into the menu.
    void updateBarMenu();
    omaseed::integration::BarMenu *m_barMenu = new omaseed::integration::BarMenu(this);
    /// While the widget goes in or out of the bar: the choice that asked for it.
    QString m_inTheBarWanted;
    // --- end #73 ------------------------------------------------------------------------------

    // --- #216: In the Omarchy menu ------------------------------------------------------------
    // Board 53 §6 (DECISIONS C36 M11–M15). Settings › Appearance's switch adds omaseed's block
    // (Trigger › Torrents) to Omarchy's menu file and takes it away; the file is watched, so a
    // hand edit moves the switch. Off until asked: nothing writes the file unless the switch is
    // turned on. While the block is there, it is written again when the server list changes
    // (M11). The methods live in AppOmarchyMenu.cpp.
public:
    /// On while the file holds omaseed's block. Writing true adds the block (replacing the old
    /// first-page row, M13), false removes it; neither is tried while `omarchyMenuOffered` is
    /// false.
    Q_PROPERTY(
        bool inOmarchyMenu READ inOmarchyMenu WRITE setInOmarchyMenu NOTIFY omarchyMenuChanged)
    bool inOmarchyMenu() const;
    void setInOmarchyMenu(bool on);
    /// What the file holds, OmarchyMenuFile::State in lower camel case: "noBlock", "block",
    /// "oldRow", "usersRow", "noSafePlace", "noFile" or "noMenu".
    Q_PROPERTY(QString omarchyMenuState READ omarchyMenuState NOTIFY omarchyMenuChanged)
    QString omarchyMenuState() const;
    /// Whether the switch can move: false for "usersRow", "noSafePlace" and "noMenu" (the row
    /// dimmed, M14, M15).
    Q_PROPERTY(bool omarchyMenuOffered READ omarchyMenuOffered NOTIFY omarchyMenuChanged)
    bool omarchyMenuOffered() const;
    /// Why, for "usersRow" and "noSafePlace" (OmarchyMenuFile's detail: "line 12 uses
    /// trigger.torrents"), or the last add or remove that failed; empty otherwise.
    Q_PROPERTY(QString omarchyMenuReason READ omarchyMenuReason NOTIFY omarchyMenuChanged)
    QString omarchyMenuReason() const;
    /// The menu's file as the row names it, `~/` for the home folder.
    Q_PROPERTY(QString omarchyMenuFile READ omarchyMenuFile NOTIFY omarchyMenuChanged)
    QString omarchyMenuFile() const;
    /// A test seam: the menu's file and Omarchy's own menu (whose presence is "Omarchy's menu
    /// installed"), in place of OmarchyMenuFile's defaults. Read and watched at once.
    Q_INVOKABLE void setOmarchyMenuPaths(const QString &userFile, const QString &omarchyMenu);
    /// The block's servers, from the server list, in its order.
    QList<omaseed::core::OmarchyMenuBlock::Server> omarchyMenuServers() const;

Q_SIGNALS:
    void omarchyMenuChanged();

private:
    void setUpOmarchyMenu();
    /// Reads the file's state afresh and watches the file and its folder again (an atomic
    /// replace drops a watched file).
    void readOmarchyMenu();
    /// M11: while the block is there, writes it again when its text for today's servers
    /// differs from the file's.
    void followOmarchyMenuServers();
    omaseed::core::OmarchyMenuFile m_omarchyMenu;
    omaseed::core::OmarchyMenuFile::State m_omarchyMenuState =
        omaseed::core::OmarchyMenuFile::State::NoMenu;
    QString m_omarchyMenuDetail;
    QString m_omarchyMenuError;
    /// The block's text last found in the file (or written there); cleared on every read.
    QByteArray m_omarchyMenuBlockSeen;
    QFileSystemWatcher *m_omarchyMenuWatcher = nullptr;
    /// Watcher events gathered into one read.
    QTimer *m_omarchyMenuRead = nullptr;
    // --- end #216 -----------------------------------------------------------------------------

    // --- #97: moving a folder -----------------------------------------------------------------
    // Board 42 (DECISIONS C15). MoveController has the rail's folders, the move sheet and the
    // job for the server the window is on; App gives it the engine, the free-space probe, the
    // low-disk threshold and the notice, and asks it before a quit (M13, J5).
public:
    Q_PROPERTY(omaseed::app::MoveController *move READ move CONSTANT)
    MoveController *move() const { return m_move; }
    /// The window's quit (ctrl+q, the palette): false when a move is running and the window
    /// must ask first (J5); then moveQuitAsked() has gone out.
    Q_INVOKABLE bool quitAllowed();
    /// J5's "pause and quit": the job is saved paused-for-quit, then the app quits.
    Q_INVOKABLE void pauseMoveAndQuit();
    /// #128: a quit nobody can be asked about (SIGTERM, SIGINT, SIGHUP, `omaseed --quit`):
    /// the tray's quit, with a running move paused as J5's "pause and quit" would (it starts
    /// again at the next launch). `why` goes to the log.
    void quitFromOutside(const QString &why);

Q_SIGNALS:
    /// A quit came while a folder moves: the window shows J5's confirm.
    void moveQuitAsked();
    /// The move's notice was clicked: the window shows the job (its band, "show").
    void moveShowRequested();

private:
    void setUpMove();
    void updateMoveServer();
    MoveController *m_move = nullptr;
    // --- end #97 ------------------------------------------------------------------------------

    // --- #118: skipped files that still take space --------------------------------------------
    // Board 44 §2 (DECISIONS C17 D1–D4). The Files tab reads what the details torrent's skipped
    // files hold on this machine's disk when it opens and after a priority change, never on a
    // poll; "Free the space…" plans and runs the deletes, and a hybrid's or a v2-only torrent's
    // leftovers (C29), or a hybrid in libtorrent's torrent_inconsistent_hashes, are freed by
    // adding it again. AppSkipped.cpp.
public:
    /// The details torrent's reading: `{hash, seen, held, heldText, holding, band, where,
    /// fileSystem, partlyWritten, busy, step}`. `seen` false is D4 (a server whose disks this
    /// machine can't see); `band` is D2; `busy` while a free or an add-again runs.
    Q_PROPERTY(QVariantMap skippedOnDisk READ skippedOnDiskMap NOTIFY skippedOnDiskChanged)
    QVariantMap skippedOnDiskMap() const;
    /// The Files tab, or facts (whose size line says what they hold, C30 F17), is the one on
    /// show: the skipped files are read now, and after every priority change while it shows.
    Q_INVOKABLE void setFilesTabActive(bool active);
    /// Reads the details torrent's skipped files again (after a free, or on demand).
    Q_INVOKABLE void refreshSkippedOnDisk();
    /// F2's sheet: reads the files, pieces and open files now and answers with
    /// `freeSkippedPlanned(plan)`: `{hash, name, folder, hybrid, version ("v1", "v2" or
    /// "hybrid", C29), running, freed, freedText, deletes, recheck, leftWithPieces, leftText,
    /// allText (freed and left together, C30 F15),
    /// kept, items: [{name, holdsText, verdict, openBy}], more, error}`. `verdict` is "delete",
    /// "open", "pieces", "shared" or "outside".
    Q_INVOKABLE void planFreeSkipped(const QString &hash);
    /// D3: stop, delete, start (and a recheck on a v1-only torrent whose files with pieces
    /// went; C29: on a v2-only torrent, as on a hybrid, those files stay). Answers with
    /// `skippedSpaceFreed({hash, ok, error, deleted, freedText, kept, rechecked})`.
    Q_INVOKABLE void freeSkippedSpace(const QString &hash);
    /// D3's "add it again": remove `hash` keeping its files, add it back stopped with the same
    /// selection, names, category, tags and limits, start it if it was started. With
    /// `freeLeftovers`, the files a free would delete and the leftovers with pieces (a
    /// hybrid's or a v2-only torrent's, C29) go while it is away, by a plan made now (C30 F16,
    /// #389), never the sheet's. Answers with
    /// `torrentAddedAgain({hash, ok, error, name, deleted})`; when it was removed and didn't come
    /// back, the outcome strip offers the copy kept for it (C69 AA2).
    Q_INVOKABLE void addTorrentAgain(const QString &hash, bool freeLeftovers);

Q_SIGNALS:
    void skippedOnDiskChanged();
    void freeSkippedPlanned(QVariantMap plan);
    void skippedSpaceFreed(QVariantMap outcome);
    void torrentAddedAgain(QVariantMap outcome);

private:
    void setUpSkipped();
    /// What the free and the plan need about `torrent` on this machine.
    core::FreeSkippedJob::Input freeInputFor(const core::Torrent &torrent) const;
    core::SkippedOnDisk::LocalPathOf localPathOfFiles(const core::Torrent &torrent) const;
    /// Reads `hash`'s files, pieces and open files now and answers `done` with
    /// planFreeSkipped()'s map and the plan it says.
    void makeFreePlan(
        const QString &hash,
        const std::function<void(const QVariantMap &, const omaseed::core::FreePlan &)> &done);
    /// addTorrentAgain()'s run, `leftovers` (by file id) deleted while it is away.
    void startAddAgain(omaseed::core::QbtEngine *engine,
                       const QString &hash,
                       const QString &name,
                       const QMap<int, QString> &leftovers);
    /// The same once it is known whether it ran (C88 RU 1).
    void runAddAgain(omaseed::core::QbtEngine *engine,
                     const QString &hash,
                     const QString &name,
                     const QMap<int, QString> &leftovers,
                     const omaseed::core::SyncEngine::Ran &ran);
    void addAgainFailed(const QString &hash, const QString &name, const QString &error);
    /// The torrent startAddAgain() has in hand, if it ran: a Pause and a resume leave it alone.
    QStringList m_addingAgain;
    /// The stopped torrent "Free the space…" has in hand, which it may start for a moment: a Pause
    /// doesn't hold it.
    QString m_freeingStopped;
    /// #180: the file list just came in; while the Files tab shows, reads the disk again if
    /// m_skippedAfterRefresh asks, or if its priorities are not m_skippedPriorities.
    void readSkippedIfDue();
    /// A torrents/files array's priorities by file id (its `index`, else its place).
    static QHash<int, int> serverPrioritiesOf(const QList<core::ContentFile> &files);
    core::SkippedOnDisk *m_skipped = nullptr;
    bool m_filesTabActive = false;
    /// Read again once the next file list has come in (the tab opened before it, a new
    /// torrent, a free).
    bool m_skippedAfterRefresh = false;
    /// The server's priorities the last reading was taken with (serverPrioritiesOf).
    QHash<int, int> m_skippedPriorities;
    QString m_skippedStep; ///< the running free's or add-again's step, "" when none
    // --- end #118 -----------------------------------------------------------------------------

    // --- #119: a big selection waits ----------------------------------------------------------
    // Board 44 §3 (DECISIONS C17 D5–D7, which change N1): setFilePriority() holds back a change
    // that wants more than 1 GiB, or the whole torrent, for 3 s with Undo and Send now; the
    // rows change at once. Leaving the torrent, closing the pane or quitting sends it.
public:
    /// `{waiting, hash, files, bytesText, changed, deadlineMs, windowMs}`: `files` newly wanted
    /// (their `bytesText`), `changed` every file the net change touches, `deadlineMs` when it
    /// is sent (ms since the epoch).
    Q_PROPERTY(QVariantMap heldSelection READ heldSelectionMap NOTIFY heldSelectionChanged)
    QVariantMap heldSelectionMap() const;
    /// `u`: the rows go back to what the server has, and nothing is sent.
    Q_INVOKABLE void undoHeldSelection();
    /// `enter`, and every way of leaving: the net change goes now.
    Q_INVOKABLE void sendHeldSelection();
    /// C17 D8: what `added` newly wanted bytes cost on torrent `hash`'s disk: `{fileSystem,
    /// allocates, free, freeText, short, text}`; `short` when the driver allocates in full and
    /// they don't fit. Empty where this machine can't read the disk.
    QVariantMap tickRoom(const QString &hash, qint64 added) const;
    /// The window's length; only the tests shorten it.
    void setSelectionHoldWindow(int ms) { m_hold->setWindowMs(ms); }

Q_SIGNALS:
    void heldSelectionChanged();
    /// Every torrents/filePrio as sent, after the hold (for the tests).
    void filePrioritySent(QString hash, QList<int> ids, int priority);

private:
    void sendFilePriority(const QString &hash, const QList<int> &ids, int priority);
    /// #386: the BEP-47 padding after each file of the details torrent, on an engine that counts
    /// it: it fills the file's last piece, which Transmission would still download for it, so it
    /// is sent with the file (DECISIONS C73). No row and no count has it (C85 RC8).
    QHash<int, QList<int>> paddingAfterFiles() const;
    static QList<int> withPadding(const QList<int> &ids, const QHash<int, QList<int>> &padding);
    QHash<int, QList<int>> m_heldPadding; ///< the held torrent's, for when its change is sent
    core::SelectionHold *m_hold = new core::SelectionHold(this);
    // --- end #119 -----------------------------------------------------------------------------

    // --- #167: the title bar's sentence ---------------------------------------------------------
    // Board 46 `titleBar()` (DECISIONS C24 H5): under the title, one sentence for the scope the
    // rail picked, from core/ScopeSentence over TorrentFilterModel::scopeFacts() (the rail's
    // filters, not the filter's words). A folder's is MoveController::folderLine(); a move's
    // "show", the seed console's and the log's are the window's (they know its faces).
    // AppScope.cpp.
public:
    Q_PROPERTY(QString scopeSentence READ scopeSentence NOTIFY scopeSentenceChanged)
    QString scopeSentence() const { return m_scopeSentence; }
    /// The sentences the window words from what it knows (core/ScopeSentence's): a lost
    /// server's, the log's, the seed console's, a move's torrents on show from its band or
    /// from the move sheet.
    Q_INVOKABLE QString lostSentence(const QString &listTime, const QString &headline) const;
    Q_INVOKABLE QString logSentence(const QString &server,
                                    int lines,
                                    const QString &since,
                                    int warnings = 0,
                                    int critical = 0,
                                    bool following = false) const;
    Q_INVOKABLE QString seedSentence(const QString &upSpeed,
                                     const QString &today,
                                     const QString &scope) const;
    Q_INVOKABLE QString moveJobSentence(int torrents, int withServer) const;
    Q_INVOKABLE QString moveSheetSentence(int torrents) const;

Q_SIGNALS:
    void scopeSentenceChanged();

private:
    void setUpScope();
    void updateScopeSentence();
    QString m_scopeSentence;
    // --- end #167 -----------------------------------------------------------------------------

    // --- #168: the library's displays -------------------------------------------------------
    // Board 46 H3–H4 (DECISIONS C24): rows grouped under the questions, the table, or space
    // (board 51 D12 a, C32: a size map by folder, in the shelves' place), remembered per
    // scope (core/LibraryDisplays) in state.json's `displays`, and `filtered`'s grouping set
    // to match. AppLibrary.cpp.
public:
    /// The display the rail's scope shows now: "rows", "table" or "space". A move's
    /// torrents on show (C15 M10) are always the table (#168 assumed 5).
    Q_PROPERTY(QString display READ display NOTIFY displayChanged)
    QString display() const { return m_display; }
    /// The scope's key (LibraryDisplays::scopeKey) the display is remembered under.
    Q_PROPERTY(QString displayScope READ displayScope NOTIFY displayChanged)
    QString displayScope() const { return m_displayScope; }
    /// The display tool's pick: `display` for the scope shown now (the library's is every
    /// scope's that has none of its own); "overview", the shelves' old name, is space. A
    /// move's show changes nothing.
    Q_INVOKABLE void setDisplay(const QString &display);
    /// What `scopeKey` shows.
    Q_INVOKABLE QString displayFor(const QString &scopeKey) const;
    /// A test seam: forget every scope's pick and start the library on the display a new
    /// (false) or an existing (true) install gets, as if this build read state.json first now.
    Q_INVOKABLE void resetDisplays(bool existingInstall);

    /// DECISIONS C58 SB1: what Space groups by, "folder", "drive" or "tracker": one choice
    /// for the window, kept in state.json's `displays` beside them.
    Q_PROPERTY(QString spaceBy READ spaceBy NOTIFY spaceByChanged)
    QString spaceBy() const { return m_displays.spaceBy(); }
    Q_INVOKABLE void setSpaceBy(const QString &by);
    /// `b` in Space: folder, drive, tracker, folder.
    Q_INVOKABLE void cycleSpaceBy();
    /// DECISIONS C58 SB3: how Space paints its blocks, "state" or "health": one choice for the
    /// window, kept in state.json's `displays` beside spaceBy.
    Q_PROPERTY(QString spacePaint READ spacePaint NOTIFY spacePaintChanged)
    QString spacePaint() const { return m_displays.spacePaint(); }
    Q_INVOKABLE void setSpacePaint(const QString &paint);
    /// `B` in Space: state, health, state.
    Q_INVOKABLE void flipSpacePaint();
    /// By drive before the first reading of the drives has landed (SpaceDrives): Space
    /// groups by folder meanwhile, and its line says "reading drives…".
    Q_PROPERTY(bool spaceDrivesReading READ spaceDrivesReading NOTIFY spaceByChanged)
    bool spaceDrivesReading() const;
    /// SB8's drives as SpaceDrives::drives reads them (step 3 draws them).
    Q_PROPERTY(QVariantList spaceDrives READ spaceDrivesList NOTIFY spaceByChanged)
    QVariantList spaceDrivesList() const;
    SpaceDrives *spaceDrives() const { return m_spaceDrives; }

Q_SIGNALS:
    void displayChanged();
    void spaceByChanged();
    void spacePaintChanged();

private:
    void setUpLibraryDisplays();
    /// m_displays from state.json, or this run's first choice (H4).
    void readDisplays();
    void updateDisplay();
    void saveDisplays();
    /// Writes the displays when this run decided them and has not written them yet: the first
    /// write to state.json takes them along (writeStateSection()).
    void saveDisplaysFirst();
    /// The model's grouping for spaceBy (folder until the drives are read), and whether
    /// SpaceDrives reads: only while Space shows by drive.
    void applySpaceBy();
    /// What SpaceDrives reads: each save folder after the path map, and the torrents.
    SpaceDrivesInput spaceDrivesInput() const;
    SpaceDrives *m_spaceDrives = nullptr;
    QString m_spaceDrivesServerId; ///< the server the drives were read for
    core::LibraryDisplays m_displays;
    bool m_displaysUnsaved = false;
    QString m_display = QStringLiteral("rows");
    QString m_displayScope = core::LibraryDisplays::libraryKey();
    // --- end #168 -----------------------------------------------------------------------------
    // --- #145: search ------------------------------------------------------------------------
    // Board 48 (DECISIONS C26): search through the server's own search plugins, a view in the
    // rail (C24 H16). core/SearchSession asks, core/SearchModel lists, core/SearchPlugins is
    // Settings › qBittorrent › Search plugins. Each server's last search is kept for the
    // session (SR12); the jobs a search started are deleted when it is replaced and on quit.
    // AppSearch.cpp.
public:
    Q_PROPERTY(omaseed::core::SearchSession *search READ search CONSTANT)
    Q_PROPERTY(omaseed::core::SearchModel *searchResults READ searchResults CONSTANT)
    Q_PROPERTY(omaseed::core::SearchPlugins *searchPlugins READ searchPlugins CONSTANT)
    /// The server has search plugins to offer: a qBittorrent (C25 K30), or the demo.
    Q_PROPERTY(bool searchOffered READ searchOffered NOTIFY serverChanged)
    /// SR10: the server is this computer and sees its folders (no path map, #194), so a
    /// plugin file here reaches it (Server::readsThisComputersFiles).
    Q_PROPERTY(bool searchServerLocal READ searchServerLocal NOTIFY serverChanged)
    core::SearchSession *search() const { return m_search; }
    core::SearchModel *searchResults() const { return m_searchModel; }
    core::SearchPlugins *searchPlugins() const { return m_searchPlugins; }
    bool searchOffered() const;
    bool searchServerLocal() const;

    /// enter in the field (SR14): asks `plugins` (names; empty: every plugin that is on) for
    /// `pattern` in `category` ("all" or a type's id). Replaces the last search.
    Q_INVOKABLE void startSearch(const QString &pattern,
                                 const QString &category = QStringLiteral("all"),
                                 const QStringList &plugins = {});
    /// DECISIONS C34 D21 a, the field's "× esc" (or esc in it): the words and the results
    /// go together, every plugin still asking stops (its job deleted, SR13), and the view is
    /// the face before search. This server's kept search (SR12) goes too.
    Q_INVOKABLE void clearSearch();
    /// The plugins' list again (the view or the pane opened).
    Q_INVOKABLE void refreshSearchPlugins();
    /// SR9: what add… hands the add sheet for row `key`: `{text, downloader, fromLine, key,
    /// libraryHash}`; `fromLine` is "from search · plugin a and plugin c · a magnet with 5
    /// trackers" (the sheet's head adds the name and size).
    Q_INVOKABLE QVariantMap searchAddable(const QString &key) const;
    /// The add sheet sent row `key`'s torrent: the row says "added" (SR7).
    Q_INVOKABLE void searchAdded(const QString &key);
    /// SR2's "turn it off…": the plugin off, its row in the pane saying why.
    Q_INVOKABLE void turnOffSearchPlugin(const QString &name);
    /// SR10's browse…: a search plugin file on this computer (the portal's picker); its path,
    /// or "" when cancelled.
    Q_INVOKABLE QString pickSearchPluginFile();
    /// Test seam: the session's poll, deadline and how many jobs run at once.
    Q_INVOKABLE void setSearchTimings(int pollMs, int deadlineMs, int maxRunning);
    /// The demo's search (board 48's invented plugins and rows), for the QML tests and
    /// `--demo` shots: `stage` "none" (no plugins), "off" (all off), "idle" (all on, nothing
    /// asked yet), "nopython", "asking" (nothing yet), "one" (plugin a answered), "done" (plugin
    /// b failed).
    Q_INVOKABLE void loadDemoSearch(const QString &stage);

private:
    void setUpSearch();
    void switchSearchServer();
    void shutdownSearch();
    core::SearchModel::LibraryMatch searchLibraryMatch(const core::SearchRow &row) const;
    void rebuildSearchIndex();
    core::SearchSession *m_search = nullptr;
    core::SearchModel *m_searchModel = nullptr;
    core::SearchPlugins *m_searchPlugins = nullptr;
    QString m_searchServerId;
    QHash<QString, core::SearchSession::Snapshot> m_searchKept;
    QHash<QString, QList<int>> m_searchLeftJobs;
    /// Counts startSearch() and clearSearch() calls: a start still waiting for the plugins'
    /// list is dropped once a clear (or a newer start) has come after it.
    quint64 m_searchAsk = 0;
    QTimer *m_searchMarksTimer = nullptr;
    /// The library by hash ({hash, words}) and by folded name and size ({name}).
    QHash<QString, core::SearchModel::LibraryMatch> m_searchByHash;
    QHash<QString, QString> m_searchByNameSize;
    // --- end #145 -----------------------------------------------------------------------------
    // --- #146: create a torrent from a folder ---------------------------------------------------
    // Board 49 (DECISIONS C27): the server's qBittorrent hashes a folder (core/CreateJob); a
    // public torrent then seeds from where its files are and its magnet is on the clipboard, a
    // private one is saved as "NAME [HOST].torrent" in Downloads and remembered (core/MadeHere)
    // for the round trip. The sheet's lists come from the library (core/CreateTrackers); the
    // band is the move's (C24 H14); a quick one, or a cancel, is the outcome strip. A passkey
    // never reaches QML, a log line or state.json (C27 CR5). AppCreate.cpp.
public:
    /// This server can create: a qBittorrent with Web API 2.10.4 or later (C27: no create
    /// entry otherwise), or the demo.
    Q_PROPERTY(bool createOffered READ createOffered NOTIFY createChanged)
    /// The creation's band: `{kind (accent, green, yellow, red), glyph, headline, line,
    /// progress (0–1 or -1), actions [{id, text}], file {path, name, sizeText} (a private
    /// one's saved .torrent, to drag)}`; {} for none.
    Q_PROPERTY(QVariantMap createBand READ createBand NOTIFY createChanged)
    /// The band shows: a creation that has run 3 s (CR13), or its summary until closed.
    Q_PROPERTY(bool createShown READ createShown NOTIFY createChanged)
    /// The name of the creation running on this server, "" for none: one at a time (CR13).
    Q_PROPERTY(QString createRunning READ createRunning NOTIFY createChanged)
    bool createOffered() const;
    QVariantMap createBand() const { return m_createBand; }
    bool createShown() const { return !m_createBand.isEmpty(); }
    QString createRunning() const;

    /// What the sheet offers on this server: `publicTrackers` [{url, count}] (the library's top
    /// 3, CR4), `lastTrackers` (the last public creation's), `privateHosts` [{host, count,
    /// newestName, newestText, masked, otherKeys}] (CR5: the announce URL only as
    /// AnnounceMask shows it), `forWhom` ("anyone" or "private", per server), `host` (the last
    /// private one), `seesDisks` (this machine reads the server's folders), `downloads`.
    Q_INVOKABLE QVariantMap createSheet() const;
    /// Reads `path` before anything is hashed (CR17): on this machine when it sees the
    /// server's disks, else through qBittorrent (app/getDirectoryContent). Answered through
    /// `createFolderChecked(path, check)`, `check` = `{state (ok, missing, unreadable, empty,
    /// hidden, unknown), isFile, sized, files, bytes, hidden, hiddenNames, line, blocking}`.
    Q_INVOKABLE void checkCreateFolder(const QString &path, bool ignoreDotfiles);
    /// The piece size's list for `bytes` in `files` files (board 49 §5): [{size, text,
    /// countText, torrentText, automatic}].
    Q_INVOKABLE QVariantList createPieceRows(double bytes, int files) const;
    /// "512 KiB", "1 MiB": a piece size's words.
    Q_INVOKABLE QString pieceSizeText(double bytes) const;
    /// Browse on a server whose disks omaseed can't see (C27 CR3, C16 L13): `path`'s entries
    /// as qBittorrent lists them (names only), through `serverFolderListed(path, entries,
    /// found)`.
    Q_INVOKABLE void listServerFolder(const QString &path);
    /// CR6: the source tag for private `host`: the last typed for it on this server, else the
    /// newest torrent's from that host (its .torrent read through torrents/export). Answered
    /// through `createSourceLoaded(host, source)`.
    Q_INVOKABLE void loadCreateSource(const QString &host);
    /// CR5: `url` as the sheet may show it (AnnounceMask).
    Q_INVOKABLE QString maskAnnounce(const QString &url) const;
    /// The folder a drop holds, as the server writes it (CR1: a dropped folder opens Create);
    /// "" when the drop is not one folder (or one file) of this machine's.
    Q_INVOKABLE QString droppedFolder(const QList<QUrl> &urls) const;
    /// Starts a creation: `folder`, `forWhom` ("anyone" | "private"), `trackers` (public),
    /// `host` and `announce` (private: a pasted URL, used for this creation only; empty takes
    /// the library's newest for the host), `format`, `pieceSize` (0 automatic), `source`,
    /// `comment`, `webSeeds`, `ignoreDotfiles`, `category`, `totalBytes`, `files`. False when
    /// one already runs on this server or nothing can be sent.
    Q_INVOKABLE bool startCreate(const QVariantMap &request);
    /// A band or strip action: cancel, copyMagnet, saveTorrent, show, showFile, copyPath,
    /// again, close.
    Q_INVOKABLE void createAction(const QString &id);
    /// Test seam: the status poll's interval and how long before the band shows (CR13's 3 s).
    Q_INVOKABLE void setCreateTimings(int pollMs, int bandMs);
    /// The round trip (CR8, CR9, board 49 §4) for the `.torrent` parsed under `token`: `{kind
    /// ("made": the file saved here itself; "same": the site's copy, the same info hash;
    /// "files": another hash, every file matching), name, folder, host, madeText ("made here
    /// today 14:20"), savePath and layout (where the files are), check (false: seed mode),
    /// madeHash and madeName (the made one, when it is in the library)}`; {} for none.
    Q_INVOKABLE QVariantMap madeHereFor(const QString &token) const;

Q_SIGNALS:
    void createChanged();
    void createFolderChecked(const QString &path, const QVariantMap &check);
    void serverFolderListed(const QString &path, const QStringList &entries, bool found);
    void createSourceLoaded(const QString &host, const QString &source);
    /// "create again…" / "try again": the sheet opens on these choices again.
    void createAgainRequested(const QVariantMap &request);

private:
    void setUpCreate();
    void switchCreateServer();
    void resumeStoredCreate();
    void createJobChanged();
    void createJobFinished();
    void updateCreateBand();
    void finishPrivateCreate();
    QString saveCreatedTorrent(const QString &fileName, QString *error) const;
    core::CreateTrackers createTrackers() const;
    QJsonObject createState() const;
    void writeCreateState(const QJsonObject &server);
    core::MadeHere madeHere() const;
    void writeMadeHere(const core::MadeHere &made);
    /// The records the `.torrent` in `bytes` matches go: the site's copy was added.
    void forgetMadeHere(const QByteArray &bytes);
    core::CreateJob *m_createJob = nullptr;
    QTimer *m_createBandTimer = nullptr;
    QVariantMap m_createBand;
    /// The request the job runs, as the sheet sent it (no announce URL: it is in the job).
    QVariantMap m_createRequest;
    /// The server the job belongs to.
    QString m_createServerId;
    /// The band showed for this job (it ran past CR13's 3 s).
    bool m_createBandShown = false;
    /// The summary's facts once it ended: the saved file's path, the magnet, the made id.
    QString m_createSavedPath;
    QString m_createMagnet;
    QString m_createHash;
    QString m_createSaveError;
    int m_createBandMs = 3000;
    // --- end #146 -----------------------------------------------------------------------------

    // --- #236/#248: the story's record (C38, C43) ----------------------------------------------
    // What the story tells that no engine keeps (boards 56 and 58): omaseed's own renames (C38
    // R1, R3) and filing edits (C43 Y2, Y3), the torrent names seen changed in a poll (R4), one
    // StoryRecord per server,
    // saved beside the move history in state.json's "moves" (R9, C18 D8): moves.<server
    // id>.renames, the key C38 gave it (C43 Y10). Names given in the add sheet never come here
    // (R8). A file rename the log says failed takes its line back (R3, C2 D2). AppStory.cpp.
public:
    /// Moves when the story's record changes (a rename written, another server's loaded): the
    /// details' story reads torrentStory() again.
    Q_PROPERTY(int storyRevision READ storyRevision NOTIFY storyChanged)
    int storyRevision() const { return m_storyRevision; }
    /// The current server's record (tests read it; the story reads it through torrentStory()).
    const core::StoryRecord &storyRecord() const { return m_story; }
    /// The line omaseed's last rename of `hash` landed in this session, 0 for none: the seam
    /// for C38 R3's take-back (`storyRecord().remove(hash, id)`, through takeBackRename()).
    int lastRenameLineOf(const QString &hash) const { return m_renameLineOf.value(hash); }
    /// C43 Y6: the last-move block's "moved since outside omaseed": `hash`'s story has a place
    /// line (moved outside, or by the server; landed or not) newer than its last move's end.
    Q_INVOKABLE bool placeMovedSinceLastMove(const QString &hash) const;

Q_SIGNALS:
    void storyChanged();

private:
    void setUpStory();
    /// The server the record belongs to: the engine's, none in demo mode or first run.
    QString storyServerId() const;
    /// Loads the record of the server the window is on now (C18's "server's state").
    void loadStory();
    void saveStory();
    /// R9: after a full sync, the torrents that left the server leave the record.
    void pruneStory();
    /// One rename of omaseed's, answered OK by `serverId` (captured when it was sent, so an
    /// answer that lands after a server switch writes nothing). Returns the id of the line it is
    /// in now (StoryRecord::record), 0 when it left none.
    /// `folded`: the line it folded into, as it was before (StoryRecord::record).
    int recordRename(const QString &serverId,
                     core::StoryEntry rename,
                     std::optional<core::StoryEntry> *folded = nullptr);
    /// C38 R3: a rename the log says failed takes its line back, or its part of it: `folded`,
    /// the line as it was before it, stays (#396). True when there was one.
    bool takeBackRename(const QString &hash, int id, const std::optional<core::StoryEntry> &folded);
    /// Writes `entry` as it is (its `by` kept): recordRename()'s and recordSeenRename()'s.
    int writeEntry(const QString &serverId,
                   const core::StoryEntry &entry,
                   std::optional<core::StoryEntry> *folded = nullptr);
    /// C38 R4: SyncEngine::torrentRenamed. Not omaseed's own (its echo, below), it is an
    /// Elsewhere line timed now, with R7's disk on an engine that renames the folder too.
    void recordSeenRename(const QString &hash, const QString &was, const QString &now);
    /// C43 Y2–Y8: SyncEngine::torrentsEdited. omaseed's own edits (their notes, its move job)
    /// are no line; the rest is an Elsewhere line, or a Server place line (automatic
    /// management, a Deluge label's folder), all timed by the one poll that saw them.
    void recordSeenEdits(const QList<omaseed::core::SeenEdit> &edits);
    /// The main session's call for #248 step D: on Deluge, a label taken off an unfinished
    /// torrent sends its save path back to where it downloads; nothing moved, and the
    /// category line already tells it. hash → when (ms since the epoch) a label-off was seen.
    QHash<QString, qint64> m_labelOffSeenAt;

    /// R4's echo: omaseed's own torrent rename shows up in a poll too. Each rename sent is noted
    /// (noteSentRename(), a token back); refused, it is dropped; answered OK, it stays for
    /// kEchoSeconds. A name seen changed to a noted one, pending or answered within that, is
    /// that rename (isEchoOfSentRename() takes the note), not a second line.
    /// C43 Y2, Y3, Y8: omaseed's own category and tag edits are noted the same way.
    static constexpr int kEchoSeconds = 60;
    struct SentEdit
    {
        int token = 0;
        QString name;           ///< a rename's new name; a category edit's category ("" none)
        QStringList tagged;     ///< a tag edit's names put on (only those it hadn't)
        QStringList untagged;   ///< and taken off (only those it had)
        QElapsedTimer answered; ///< invalid while the request is pending
    };
    using SentEdits = QHash<QString, QList<SentEdit>>; ///< hash → its notes
    int noteSent(SentEdits &notes, const QString &hash, SentEdit edit);
    /// Refused: the note goes; OK: it starts its kEchoSeconds.
    static void settleSent(SentEdits &notes, const QString &hash, int token, bool ok);
    /// Drops `hash`'s notes answered more than kEchoSeconds ago.
    static void dropStaleSent(SentEdits &notes, const QString &hash);
    int noteSentRename(const QString &hash, const QString &name);
    void settleSentRename(const QString &hash, int token, bool ok);
    bool isEchoOfSentRename(const QString &hash, const QString &name);
    SentEdits m_sentRenames;
    SentEdits m_sentCategories;
    SentEdits m_sentTags;
    int m_nextSentEdit = 1;

    /// C43 Y2, Y3: every filing edit omaseed sends goes through these two (the add sheet's
    /// never: C38 R8). Each caller keeps its own `answer` (the strip, or a log line), called
    /// first. On the server's OK, one line per torrent, by Omaseed, timed at the OK.
    using EditAnswer = std::function<void(const omaseed::core::Result<omaseed::core::Done> &)>;
    /// The category (Deluge's label, kept lower case: C25 K15) `name` on `hashes`. A torrent
    /// already in it is no line.
    void sendCategory(const QStringList &hashes, const QString &name, EditAnswer answer);
    /// `added` put on and `removed` taken off `hashes`, one request each (only the non-empty).
    /// Per torrent only the tags it didn't have are tagged and only those it had untagged; once
    /// both answers are in, one line with the parts whose request went OK.
    void sendTags(const QStringList &hashes,
                  const QStringList &added,
                  const QStringList &removed,
                  EditAnswer addAnswer,
                  EditAnswer removeAnswer);
    /// The echo checks a poll's edits ask (step D of #248). True when `now` is the category of
    /// a note on `hash`, pending or answered within kEchoSeconds: the note is taken.
    bool isEchoOfSentCategory(const QString &hash, const QString &now);
    /// Takes from `tagged` and `untagged` the names `hash`'s pending or recent tag notes put
    /// on or took off (from the notes too). True when any was taken.
    bool takeEchoOfSentTags(const QString &hash, QStringList *tagged, QStringList *untagged);
    /// Writes `entries` (each its `by` kept) to `serverId`'s record, saved once.
    void writeEntries(const QString &serverId, const QList<core::StoryEntry> &entries);

    /// R3's take-back: a file or folder rename's log watch (ProblemLog::watchRename's id) →
    /// the run it watches and the line that run landed in. A failure is the run's when the
    /// file the log names is one of the run's (inside the folder, for a folder). It may be
    /// read before the OK lands: it waits for the line. Kept as long as the watch reads (2 ×
    /// 30 s, to be safe).
    struct RenameWatchRun
    {
        QString hash;
        QList<std::pair<QString, QString>> moves; ///< from → to, paths inside the torrent
        bool folder = false;
        int line = 0;
        std::optional<core::StoryEntry> folded; ///< the line it folded into, as it was before
        bool failed = false;
        bool takenBack = false; ///< over; kept to know its names from another run's
        QElapsedTimer age;
    };
    /// A watch began for this run (`watchId` 0: none, nothing kept).
    void noteRenameWatch(int watchId,
                         const QString &hash,
                         const QList<std::pair<QString, QString>> &moves,
                         bool folder);
    /// The run of watch `watchId` was recorded into `line` (0: no line), folded into `folded`.
    void settleRenameWatch(int watchId,
                           int line,
                           const std::optional<core::StoryEntry> &folded = std::nullopt);
    void onRenameWatchFailed(int watchId, const QString &hash, const QStringList &files);
    QHash<int, RenameWatchRun> m_renameWatchRuns;
    /// R3: a run of file renames (from → to, the paths inside the torrent) is one line: a File
    /// for one, Files with the count and folders for several. `done` of `moves` went.
    int recordFileRun(const QString &serverId,
                      const QString &hash,
                      const QList<std::pair<QString, QString>> &moves,
                      int done,
                      std::optional<core::StoryEntry> *folded = nullptr);
    core::StoryRecord m_story;
    QString m_storyServerId;
    int m_storyRevision = 0;
    /// hash → the id of the line its last recorded rename landed in (the take-back's seam).
    QHash<QString, int> m_renameLineOf;
    /// #297 (C50 GT2): "server\nhash" → when omaseed re-pointed it (do locate). The poll that
    /// sees the save path change is the locate's line, not an outside move, for a minute (as
    /// MoveController::ownsMoveOf is for a move).
    QHash<QString, QDateTime> m_locatedAt;
    /// Records a locate's line ("Located in FOLDER · nothing moved · by an agent") for each
    /// of `was`'s torrents (hash → its save path before).
    void recordLocated(const QHash<QString, QString> &was, const QString &path, bool byAgent);
    bool locatedLately(const QString &hash) const;

    // --- #415, #418: started only once read whole (AppChecked.cpp; DECISIONS C88 PE1) ---
    omaseed::core::CheckedStart *m_checkedStart = nullptr;
    void setupCheckedStart();
    QSet<QString> m_stoppedUnder; ///< TorrentModel::stopsUnder() as last written
    /// SyncEngine::askRan(), with those omaseed stopped itself, and Transmission's that lost their
    /// files.
    void askWhichRan(
        const QStringList &hashes,
        const std::function<void(const omaseed::core::Result<omaseed::core::SyncEngine::Ran> &)>
            &done);
    /// Stops `hashes` but those `stopped` already, points them at `path` ("": where they are) and
    /// hands them to m_checkedStart, which holds them already. `pointed` is called with the
    /// re-point taken.
    void checkStopped(
        const QStringList &hashes,
        const QStringList &stopped,
        const QString &path,
        const std::function<void()> &pointed,
        const std::function<void(const omaseed::core::Result<omaseed::core::Done> &)> &answer);
    /// Rechecks `failed`, in error or missing their files: they are stopped first, and those that
    /// ran are started once whole (C88 PE3).
    void recheckFailed(
        const QStringList &failed,
        const std::function<void(const omaseed::core::Result<omaseed::core::Done> &)> &answer);
    /// A person stopped `hashes`: a check under way doesn't end in their start.
    void staysStopped(const QStringList &hashes);
    /// A person started `hashes`: a check under way ends in their start. To be told what the server
    /// answered: started, they leave the pause that holds them.
    [[nodiscard]] std::function<void(const omaseed::core::Result<omaseed::core::Done> &)>
    runsAgain(const QStringList &hashes);
    /// The server `id`, called `name`, was removed with torrents omaseed was to start: said.
    void sayLeftStopped(const QString &id, const QString &name);
    /// A check that didn't read `hash` whole, in its story and in the footer.
    void sayStaysStopped(const QString &hash, bool failed, int percent);
    // --- end #236/#248 -------------------------------------------------------------------------

    // --- #275: the room (AppRoom.cpp; DECISIONS C47 I8–I12) ------------------------------------
public:
    /// Tests read the disks through `reader` instead of this machine's (FreeSpace's seam).
    void setStorageReaderForTests(core::StorageReader reader);

private:
    /// The engine an add goes to: the server's, qBittorrent for the demo.
    core::EngineKind addEngine() const;
    /// The add's temp folder into `options` (C47 I9, #271 (1), (4), #277): the request's
    /// `useTemp` false sends it straight to Save to; Deluge with move_completed on gets its
    /// three fields so it ends in Save to.
    void applyTempFolder(core::AddOptions &options, const QVariantMap &request) const;
    /// Moves `freeSpaceRevision` when the downloads in progress change what they promise.
    void followPromisedRoom();
    quint64 m_promisedSignature = 0;

    // --- #346: a delete with files keeps what isn't its torrents' (AppDelete.cpp; C56 RF2) ----
public:
    /// Reads the file lists a look under `hashes`' root folders needs, then, off the main
    /// thread, what is in those folders that isn't theirs (core::DeleteKeeps::check); `done`
    /// on the main thread, unless `context` is gone by then.
    void checkDelete(const QStringList &hashes, QObject *context, DeleteChecked done);
    /// The window's confirm: checkDelete, then `deleteFoldersChecked` with its line ("" when
    /// nothing in the folders is in question).
    Q_INVOKABLE void checkDeleteFolders(const QStringList &hashes);
    /// The probe's localPathFor (C14 E11) as it is now, safe to call on a worker.
    core::FileOwnership::LocalFor ownershipLocalFor() const;
    /// What a server path is called here, to compare it with another server's files
    /// (FileOwnership's `nameFor`): also while this server's disks, seen before, aren't seen
    /// (disksSeenOnce).
    core::FileOwnership::LocalFor ownershipNameFor() const;
    /// Where torrents' files are besides their save paths, for fileUsers(): the move under way
    /// (MoveJob::filesAlsoAt).
    QHash<QString, QStringList> filesAlsoAt() const;

Q_SIGNALS:
    /// checkDeleteFolders' answer: "Also in their folders: 1 file not in any torrent (x.srt,
    /// 112 KB): kept.", or that a folder couldn't be checked.
    void deleteFoldersChecked(const QStringList &hashes, const QString &line);

private:
    /// The window's and an agent's delete with files: checks the folders again, sends the
    /// engine's delete with files for the torrents whose folders hold only theirs (or weren't
    /// checked), and for the rest the engine's remove without files, then deletes their own
    /// files itself and `own` is called before `act`'s answer.
    void deleteWithFiles(const QStringList &hashes,
                         std::optional<AgentAct> act,
                         DeleteOwnDone own = nullptr);
    // --- end #346 ------------------------------------------------------------------------------

    // --- #400: files another saved server uses (AppOtherServers.cpp; DECISIONS C85 RC1) --------
public:
    /// The other saved servers' torrents as last seen, where they are on this machine, for
    /// fileUsers(); none where this machine never saw the current server's disks (disksSeenOnce).
    QList<core::OwnershipTorrent> otherUsers() const;
    /// This machine sees the current server's disks, or did at this address. A reading taken a
    /// moment apart from the server's own (just after a large delete) says for a while that it
    /// doesn't.
    bool disksSeenOnce() const;
    /// The saved servers that may use `paths` (the current server's: the content of what is
    /// deleted, the folder moved and what is loose in it) though nothing says whether.
    QList<core::OtherLibraries::Unsure> unsureServers(const QStringList &paths) const;
    /// unsureServers in one line (OtherLibraries::unsureText).
    QString unsureText(const QStringList &paths) const;
    /// What a delete of `hashes` with their files keeps for other saved servers, as the window and
    /// an agent's answer say it: `{torrents: [{hash, name, servers: [name]}], servers, size,
    /// pending, unread, unsure}`. `servers` in words ("attic and loft"); `size` the bytes of
    /// their files a torrent there uses, each once; `unsure` the line about the servers that can't
    /// be ruled out. Ask sharedData first: it reads where the folders are. `pending` and `unread`
    /// as there. One still in the incomplete folder is the engine's to delete, so isn't in it.
    Q_INVOKABLE QVariantMap sharedElsewhere(const QStringList &hashes);
    /// The same with torrents already at their `placed` folders, as sharedDataPlaced.
    QVariantMap sharedElsewherePlaced(const QStringList &hashes,
                                      const QHash<QString, QString> &placed);
    /// When a saved server's list was last known to be so; invalid without one.
    QDateTime otherListAt(const QString &serverId) const;

private:
    void setUpOtherServers();
    /// The current server's list into its file, when it changed.
    void keepLibrary();
    /// The same before the server is left, and what was read of it forgotten.
    void leaveLibrary();
    /// Asks the file lists of torrents with no folder of their own as soon as they show, so that
    /// one added just before the server is left has its list.
    void lookForRootless();
    void askRootlessOf(const core::Torrent &torrent);
    void askRootless();
    std::unique_ptr<core::OtherLibraries> m_otherLibraries;
    bool m_libraryKept = false; ///< the current server's, in this session
    bool m_librarySeen = false; ///< with its disks seen here
    /// The file lists of torrents with no folder of their own, read once a session.
    QHash<QString, QStringList> m_rootlessLists;
    QSet<QString> m_rootlessAsked;
    QStringList m_rootlessQueue;
    int m_rootlessInFlight = 0;
    bool m_rootlessKeep = false; ///< the file waits for the lists on their way
    QString m_disksSeenAt;       ///< OtherLibraries::address() of the server whose disks were seen
    // --- end #400 ------------------------------------------------------------------------------

    // --- #328: when the drive is the bottleneck (AppDrives.cpp; DECISIONS C60 BZ1, BZ4) --------
    /// The hard disks and SSDs under the active torrents' folders, as DriveRead::drives.
    Q_PROPERTY(QVariantList drives READ drives NOTIFY drivesChanged)
    /// The saturated drive the status line names, as DriveRead::slowDrive; empty when none.
    Q_PROPERTY(QVariantMap slowDrive READ slowDrive NOTIFY drivesChanged)

public:
    QVariantList drives() const { return m_driveRead->drives(); }
    QVariantMap slowDrive() const { return m_driveRead->slowDrive(); }
    DriveRead *driveRead() const { return m_driveRead; }
    /// The current server's queueing (C54 QD4) in each engine's settings: qBittorrent's
    /// queueing_enabled and max_active_*, Transmission's download queue, Deluge's active
    /// downloading (it always queues). Empty while the server isn't answering.
    std::optional<core::AgentAnswers::QueueingNow> queueingNow() const;

Q_SIGNALS:
    void drivesChanged();

private:
    void setUpDrives();
    /// What is active on which folder of this machine now (BZ1), for one read.
    DriveInput driveInput() const;
    /// Reads while a server is current and omaseed sees its disks.
    void followDrives();
    /// C60 BZ7: the default save folder's drive into a timeout's words, when BZ2 calls it
    /// saturated (ErrorWords::Subject::busyFolder); nothing otherwise.
    void addBusyDrive(core::ErrorWords::Subject &subject) const;
    DriveRead *m_driveRead = nullptr;
    QString m_drivesServerId; ///< the server the drives were read for
    // --- end #328 ------------------------------------------------------------------------------

    // --- #288: the layout in force (AppLayout.cpp; DECISIONS C49, board 66) --------------------
    /// The layout the window is drawn with, every key resolved; `App.layout.edit(key, value)`
    /// changes one key of it (LayoutInForce).
    Q_PROPERTY(omaseed::app::LayoutInForce *layout READ layout CONSTANT)
    /// The layout chosen (state.json's `appearance.layout`, C49 design point 4): "omarchy", a
    /// user layout's name (kept while its folder is gone, as a skin's), or the name the
    /// migration will write. OMASEED_LAYOUT wins over it for a run without changing it.
    Q_PROPERTY(QString layoutChoice READ layoutChoice WRITE setLayoutChoice NOTIFY settingsChanged)
    /// The person's layouts (`layouts/` in omaseed's config folder, C49 LY1 a), sorted, the
    /// built-in not among them: each `{name, description, reads, reason, dropped}`.
    Q_PROPERTY(QVariantList userLayouts READ userLayoutsList NOTIFY userLayoutsChanged)

public:
    LayoutInForce *layout() const { return m_layout; }
    QString layoutChoice() const;
    void setLayoutChoice(const QString &name);
    QVariantList userLayoutsList() const;
    core::UserLayouts *userLayouts() const { return m_userLayouts; }
    /// Makes the layouts folder and opens it in the file manager.
    Q_INVOKABLE void openLayoutsFolder() const;
    /// Opens the drawn layout's layout.json; the folder for omarchy, which is never on disk.
    Q_INVOKABLE void openLayoutFile() const;
    /// One key of the layout in force set (LayoutInForce::set): the file's, after cloning
    /// omarchy into `mine` on the first edit (LY3 a); in memory only while pinned or a demo.
    core::LayoutWrite editLayout(const QString &key, const QJsonValue &value);

Q_SIGNALS:
    void userLayoutsChanged();

private:
    void setUpLayout();
    /// The choice read again from state.json, the migration readied when it has none (C49
    /// LY12 a; a restore of a backup from before layouts too, #288 build call 7).
    void readLayoutChoice();
    /// The layout drawn read again: the pinned one, the migration's, or the choice's.
    void redrawLayout();
    /// The layout the choice draws, the pin aside.
    core::Layout chosenLayout() const;
    /// Writes the migration's layout and chooses it, once, on a real run's first write
    /// (start(), writeStateSection(), the first edit); never for a demo or a pinned run.
    void writeMigratedLayout();
    /// The library's display (`library.display`) into the displays, unless OMASEED_DISPLAY
    /// pins them for the run.
    void applyLayoutDisplay();
    /// Edits held in memory: OMASEED_LAYOUT set, or a demo (APP-16).
    bool layoutHeld() const { return !m_layoutPin.isEmpty() || m_demoMode; }
    core::UserLayouts *m_userLayouts = nullptr;
    LayoutInForce *m_layout = nullptr;
    QString m_layoutChoice; ///< appearance.layout; "" while none is saved
    QString m_layoutPin;    ///< OMASEED_LAYOUT
    /// The migration's keys while they are not written yet (fileKeys), and the name they take.
    QJsonObject m_layoutMigrated;
    QString m_layoutMigratedName;
    // --- end #288 ------------------------------------------------------------------------------
};

} // namespace omaseed::app
