#include "ui/app/App.hpp"

#include "core/AltPickWords.hpp"
#include "core/BackupFormat.hpp"
#include "core/CategoryGuess.hpp"
#include "core/CertificatePin.hpp"
#include "core/FilesViewState.hpp"
#include "core/Format.hpp"
#include "core/LibraryMatch.hpp"
#include "core/MagnetLink.hpp"
#include "core/MetadataLookup.hpp"
#include "core/PartialCopies.hpp"
#include "core/PathMap.hpp"
#include "core/PeerInput.hpp"
#include "core/PrivateTrackers.hpp"
#include "core/ProblemLog.hpp"
#include "core/ProgramCheck.hpp"
#include "core/RemovedKeep.hpp"
#include "core/RenamePlan.hpp"
#include "core/ServerLog.hpp"
#include "core/SharedData.hpp"
#include "core/StateFile.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentFolderScan.hpp"
#include "core/TorrentStory.hpp"
#include "core/TrackerMerge.hpp"
#include "core/Version.hpp"
#include "core/WeeklyRecap.hpp"
#include "core/engines/EngineRecognizer.hpp"
#include "core/engines/deluge/DelugeEngine.hpp"
#include "core/engines/deluge/DelugeTorrentsImport.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/QbtSettingsImport.hpp"
#include "core/engines/qbt/QbtTranslate.hpp"
#include "core/engines/transmission/TransmissionEngine.hpp"
#include "core/engines/transmission/TransmissionTorrentsImport.hpp"
#include "integration/Autostart.hpp"
#include "integration/Notifier.hpp"
#include "integration/SkinReader.hpp"
#include "integration/StatusWriter.hpp"
#include "integration/ThemeReader.hpp"
#include "integration/UserSkins.hpp"
#include "integration/WidgetHeartbeat.hpp"
#include "integration/Xdg.hpp"
#include "ui/app/DemoData.hpp"

#include <QClipboard>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcessEnvironment>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QtGlobal>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>

using namespace omaseed::core;
using omaseed::integration::Tray;

namespace omaseed::app {

namespace {

App *s_defaultInstance = nullptr;

/// docs/30 D7: how many commands the command palette lists first with nothing typed.
constexpr qsizetype kRecentCommands = 5;
/// How long a chained rename waits for the name an earlier one of its run gives up (#396).
constexpr int kNameFreeWaitMs = 30 * 1000;

/// The portal places a chooser as a dialog of the window that asked only when it is told
/// which window that is; without it Hyprland tiles the chooser beside us (Strata's does).
/// Qt's static pickers take a QWidget parent, which a Quick window is not, so the dialog's
/// own window is made transient for ours instead, and Qt hands that to the portal.
void makeTransientFor(QFileDialog &dialog, QWindow *window)
{
    if (!window)
        return;
    dialog.winId();
    dialog.windowHandle()->setTransientParent(window);
}

QStringList runPicker(QFileDialog &dialog, QWindow *window)
{
    makeTransientFor(dialog, window);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles() : QStringList();
}

QString env(const char *name)
{
    return QProcessEnvironment::systemEnvironment().value(QString::fromLatin1(name));
}

/// "127.0.0.1:8081" — what the hero prints next to the server's name.
QString hostPort(const QUrl &url)
{
    if (!url.isValid() || url.host().isEmpty())
        return QString();
    return url.port() > 0 ? QStringLiteral("%1:%2").arg(url.host()).arg(url.port()) : url.host();
}

/// `path` with the home folder written as `~`.
QString tildePath(const QString &path)
{
    const QString home = QDir::homePath();
    return path.startsWith(home + QLatin1Char('/')) ? QStringLiteral("~") + path.mid(home.size())
                                                    : path;
}

} // namespace

App::App(QObject *parent)
    : QObject(parent)
    , m_engine(new SyncEngine(this))
    , m_filtered(new TorrentFilterModel(this))
    , m_servers(new ServerStore(this))
    , m_secrets(new SecretStore(SecretStore::defaultServiceName(), this))
{
    m_qbt = new QbtEngine(this);
    m_client = m_qbt;
    m_engine->setClient(m_client);
    // qBittorrent's preferences only: on another engine they stay empty (never reloaded).
    m_prefs = new ServerPreferences(m_qbt, this);
    // Before setUpMetadataLookup(): the lookup reads the features when the version moves.
    connect(m_engine->globalState(), &GlobalState::apiVersionChanged, this, &App::updateFeatures);
    updateFeatures();
    setUpMetadataLookup();
    m_altSpeed = new AltSpeed(this);
    m_altSpeed->setGlobalState(m_engine->globalState());
    m_altSpeed->setPreferences(m_prefs);
    // C32 D8 a: turtle and burst; burst ends (turtle written back) on quit, and a burst a
    // crash left running is ended at its time once its server answers.
    m_altPresets = new AltPresets(this);
    m_altPresets->setClient(m_client);
    m_altPresets->setPreferences(m_prefs);
    m_altPresets->setGlobalState(m_engine->globalState());
    m_altSpeed->setPresets(m_altPresets);
    connect(this, &App::serverLeft, m_altPresets, &AltPresets::leaveServer);
    m_altPresets->setStore(StateFile::readSection(QStringLiteral("altPresets")));
    connect(m_altPresets, &AltPresets::storeChanged, this, [this]() {
        writeStateSection(QStringLiteral("altPresets"), m_altPresets->store());
    });
    // C36 M9: a pick made outside the window says what it put in force, once it has.
    connect(m_altPresets,
            &AltPresets::picked,
            this,
            [this](const QString &kind, qint64 dl, qint64 up, int minutes) {
                if (m_altNoticeFor != kind)
                    return;
                m_altNoticeFor.clear();
                if (m_notifier.isNull() || m_demoMode || !m_hasServer)
                    return;
                const AltPickWords::Notice words = AltPickWords::notice(kind, dl, up, minutes);
                m_notifier->notifyAltSpeed(m_server.id, words.summary, words.body);
            });
    connect(m_altPresets,
            &AltPresets::pickFailed,
            this,
            [this](const QString &kind, const ApiError &error) {
                if (m_altNoticeFor == kind)
                    m_altNoticeFor.clear();
                reportActionResult(kind, Result<Done>(error));
            });
    if (QCoreApplication::instance() != nullptr)
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this]() {
            m_altPresets->endBurstAndWait(2000);
        });
    // DECISIONS C36 M10: what Pause Torrents stopped, per server, kept across restarts.
    m_pauseHold = new PauseHold(this);
    m_pauseHold->setClient(m_client);
    m_pauseHold->setStore(StateFile::readSection(QStringLiteral("pauseHold")));
    connect(m_pauseHold, &PauseHold::storeChanged, this, [this]() {
        writeStateSection(QStringLiteral("pauseHold"), m_pauseHold->store());
    });
    // DECISIONS C39: the bar widget's and the tray's resume is a start omaseed sends.
    connect(m_pauseHold, &PauseHold::starting, this, [this](const QStringList &hashes) {
        m_engine->problems()->noteStarted(hashes);
    });
    connect(this, &App::serverLeft, m_pauseHold, &PauseHold::leaveServer);
    connect(m_pauseHold, &PauseHold::paused, this, [this](int, const QString &error) {
        if (!error.isEmpty())
            qWarning().noquote() << QStringLiteral("pause torrents failed: %1").arg(error);
        m_engine->readErrorStops();
    });
    connect(m_pauseHold, &PauseHold::resumed, this, [this](int, int, const QString &error) {
        if (!error.isEmpty())
            qWarning().noquote() << QStringLiteral("resume torrents failed: %1").arg(error);
        m_engine->readErrorStops();
    });
    m_filtered->setSourceModel(m_engine->torrents());
    // A tracker row lists what the rail counts for it: every torrent on that host.
    m_filtered->setTrackerModel(m_engine->trackers());
    // DECISIONS C24 H2: "landed today" turns over at the same midnight as the counts.
    m_filtered->setDay(m_engine->day());
    // The add sheet's "in library" follows the library, not the moment of the last scan: a
    // torrent added from the bar widget while the sheet is up is marked at the next sync.
    // `updated` comes after the model's own bookkeeping (rowsRemoved comes before it).
    connect(m_engine->torrents(), &TorrentModel::updated, this, &App::refreshDownloadsInLibrary);

    // Here rather than in start(): demo and QML-test Apps never call start(), and their
    // `serverCount`/`firstRunNeeded` bindings must follow the store all the same.
    connect(m_servers, &ServerStore::changed, this, &App::serverChanged);
    // Settings › Servers warns while secrets go to a plain file (review Q10).
    connect(m_secrets, &SecretStore::backendResolved, this, &App::plainSecretsPathChanged);

    // The hero, the footer and the tray all read GlobalState and FilterCounts, so the tray
    // only has to be told when either of them moved.
    connect(m_engine->globalState(), &GlobalState::connectedChanged, this, &App::updateTray);
    // docs/16: the hero reads the listening port and anonymous mode, so the preferences are
    // read as soon as a server answers, and again whenever it comes back.
    // C25 K20: on Transmission they are its session's speed keys and turtle clock.
    connect(m_engine->globalState(), &GlobalState::connectedChanged, this, [this]() {
        if (!m_demoMode && m_hasServer && (qbtEngine() || m_prefs->isSession()) &&
            m_engine->globalState()->connected())
            m_prefs->reload();
    });
    // docs/31 D13: the other set and the schedule live only in the preferences, so they are
    // read again each time the alternative limits flip (a few times a day): a set or a schedule
    // changed in qBittorrent's Web UI shows the next time it switches.
    connect(m_engine->globalState(), &GlobalState::useAltSpeedLimitsChanged, this, [this]() {
        if (!m_demoMode && m_hasServer && (qbtEngine() || m_prefs->isSession()) &&
            m_engine->globalState()->connected())
            m_prefs->reload();
    });
    connect(m_prefs, &ServerPreferences::posted, this, &App::followServerPreferences);
    connect(m_prefs, &ServerPreferences::apiKeyRotated, this, &App::followRotatedApiKey);
    connect(
        m_engine->globalState(), &GlobalState::useAltSpeedLimitsChanged, this, &App::updateTray);
    connect(m_altSpeed, &AltSpeed::changed, this, &App::updateTray);
    connect(m_engine->globalState(), &GlobalState::dlInfoSpeedChanged, this, &App::updateTray);
    connect(m_engine->globalState(), &GlobalState::upInfoSpeedChanged, this, &App::updateTray);
    connect(m_engine->globalState(), &GlobalState::freeSpaceOnDiskChanged, this, &App::updateTray);
    // docs/25 §4: the add sheet's free line follows the server's figure, its default save
    // path (a preference) and the path map.
    connect(
        m_engine->globalState(), &GlobalState::freeSpaceOnDiskChanged, this, &App::updateFreeSpace);
    connect(m_prefs, &ServerPreferences::valuesChanged, this, &App::updateFreeSpace);
    connect(this, &App::serverChanged, this, &App::updateFreeSpace);
    // C50 GT6, Q12: a kept torrent comes back only to the server on show.
    connect(this, &App::serverChanged, this, &App::removedKeptChanged);
    // C47 I10: the add's lines take what downloads in progress still promise from free.
    connect(m_engine->torrents(), &TorrentModel::updated, this, &App::followPromisedRoom);
    // C47 I12: a category's temp folder or save path moved while the sheet is open.
    const auto categoriesMoved = [this]() {
        ++m_freeSpaceRevision;
        Q_EMIT freeSpaceChanged();
    };
    connect(m_engine->categories(), &QAbstractItemModel::dataChanged, this, categoriesMoved);
    connect(m_engine->categories(), &QAbstractItemModel::modelReset, this, categoriesMoved);
    connect(this, &App::serverChanged, this, [this]() {
        // The demo's presets are its own, in its state (they write nothing to a server).
        m_altPresets->setServer(!m_hasServer ? QString()
                                : m_demoMode ? QStringLiteral("demo")
                                             : m_server.id);
        // The demo has no torrents to stop: its menu's pause does nothing.
        m_pauseHold->setServer(m_demoMode || !m_hasServer ? QString() : m_server.id);
    });
    connect(this, &App::settingsChanged, this, &App::updateFreeSpace);
    connect(m_engine->globalState(), &GlobalState::serverNameChanged, this, &App::updateTray);
    connect(m_engine->counts(), &FilterCounts::changed, this, &App::updateTray);
    // T5.5 Q14: `supportsShareLimitAction` is derived from the feature record, nothing else.
    connect(this, &App::featuresChanged, this, &App::supportsShareLimitActionChanged);

    connect(m_engine, &SyncEngine::firstSyncFinished, this, [this]() {
        if (m_demoMode)
            return; // the demo has no server to name; applyDemoData() logs its own line
        const GlobalState *state = m_engine->globalState();
        qInfo().noquote() << QStringLiteral("first sync: %1 torrents · %2 %3 · API %4")
                                 .arg(m_engine->torrents()->count())
                                 .arg(engineDisplayName(m_server.engine),
                                      state->serverVersion(),
                                      state->apiVersion());
    });
    connect(m_engine, &SyncEngine::serverLost, this, [this](const ApiError &error) {
        m_serverLost = true;
        setServerConnecting(false); // #201 F4: a real failure, now red
        // docs/44 D11: a timeout is a server there but silent, not a lost one.
        qWarning().noquote() << (error.kind() == ApiError::Kind::Timeout
                                     ? QStringLiteral("server isn't answering: %1")
                                     : QStringLiteral("server lost: %1"))
                                    .arg(error.toString());
        updateTray();
        if (error.kind() == ApiError::Kind::Certificate && !serverId().isEmpty())
            Q_EMIT certificateRefused(serverId());
    });
    connect(m_engine, &SyncEngine::serverBack, this, [this]() {
        m_serverLost = false;
        qInfo().noquote() << QStringLiteral("server back");
        updateTray();
    });
    connect(m_engine, &SyncEngine::authRequired, this, [this](const ApiError &error) {
        m_serverLost = true;
        setServerConnecting(false);
        qWarning().noquote() << QStringLiteral("authentication required: %1").arg(error.toString());
        updateTray();
    });
    // serverBack only follows serverLost; after authRequired (a retry, a fixed password) the
    // first good sync is what says the server is back.
    connect(m_engine, &SyncEngine::synced, this, [this]() {
        setServerConnecting(false); // #201 F4: it answered
        if (!m_serverLost)
            return;
        m_serverLost = false;
        updateTray();
    });
    // #322: the details pane asks nothing of a server the engine has lost (or no longer
    // polls), and catches up on the first good sync. Its last numbers stay on screen.
    const auto detailsOff = [this]() { m_details->setServerReachable(false); };
    connect(m_engine, &SyncEngine::serverLost, this, detailsOff);
    connect(m_engine, &SyncEngine::authRequired, this, detailsOff);
    connect(m_engine, &SyncEngine::versionRefused, this, detailsOff);
    connect(m_engine, &SyncEngine::runningChanged, this, [this, detailsOff]() {
        if (!m_engine->isRunning())
            detailsOff();
    });
    connect(m_engine, &SyncEngine::synced, this, [this]() { m_details->setServerReachable(true); });

    // docs/32 (#55): what qBittorrent's log says beyond errors. The footer hears about a
    // failure omaseed asked for; the HTTP sources tab gets the lines about the torrent it
    // shows; the export note follows the newest failed copy; dismissals go to state.json.
    ProblemLog *problems = m_engine->problems();
    connect(problems, &ProblemLog::watchedFailure, this, &App::loggedFailure);
    const auto pushWebSeedLines = [this]() {
        m_details->webSeeds()->setLogLines(m_engine->problems()->webSeedLines(m_details->hash()));
    };
    connect(m_details, &TorrentDetails::hashChanged, this, pushWebSeedLines);
    connect(problems, &ProblemLog::logLinesChanged, this, pushWebSeedLines);
    connect(problems, &ProblemLog::logLinesChanged, this, &App::exportFailureChanged);
    connect(problems, &ProblemLog::dismissedChanged, this, &App::saveDismissedFailures);

    // docs/32 §6 (#56): the log face lists the server's log through its own filter, whose
    // levels each server keeps.
    m_logLines = new LogFilterModel(this);
    m_logLines->setLog(m_engine->serverLog());
    connect(m_logLines, &LogFilterModel::levelsChanged, this, &App::saveLogLevels);

    // #24: every poll goes into the ledger; the console reads it and the library.
    m_console->setSources(m_engine->torrents(),
                          m_filtered,
                          m_engine->trackers(),
                          m_engine->globalState(),
                          m_ledger.get());
    connect(m_engine, &SyncEngine::synced, this, &App::feedLedger);

    // #31: the automatic copies. The hourly check starts with start(), so demos and tests
    // never write one.
    m_autoBackup->setSources(backupSources());
    m_autoBackup->setMode(
        stateSection(QStringLiteral("backup")).value(QStringLiteral("mode")).toString());
    m_autoBackup->setBeforeCopy([this] {
        if (m_ledger->isOpen())
            m_ledger->flush(QDateTime::currentSecsSinceEpoch());
    });
    connect(m_autoBackup, &AutoBackup::copied, this, &App::backupChanged);
    connect(m_autoBackup, &AutoBackup::failed, this, [this](const QString &message) {
        qWarning().noquote() << QStringLiteral("automatic backup: %1").arg(message);
        Q_EMIT actionFailed(tr("Automatic backup"), message);
    });
    m_autoBackupTimer->setInterval(std::chrono::hours(1));
    connect(m_autoBackupTimer, &QTimer::timeout, this, &App::runAutoBackupIfDue);
    // #32: the export summary counts the server's categories and tags.
    connect(m_engine->categories(), &CategoryModel::countChanged, this, &App::qbtBackupChanged);
    connect(m_engine->tags(), &TagModel::countChanged, this, &App::qbtBackupChanged);
    // #33: the torrents export summary counts the library.
    connect(m_engine->torrents(), &TorrentModel::countChanged, this, &App::torrentsBackupChanged);
    // #88 (C40 X7): an import's links are finished from the journal on a poll, calmly.
    connect(m_engine, &SyncEngine::synced, this, &App::finishImportedLinks);
    connect(this, &App::serverChanged, this, [this] {
        m_qbtRssFeeds = m_qbtRssRules = -1;
        Q_EMIT qbtBackupChanged();
        // docs/34 D2 a: the torrents rows name the server, and so does the file they propose.
        Q_EMIT torrentsBackupChanged();
    });

    // docs/33 (#69, #72): last seen per server, the refused sign-in, the palette's rows.
    setUpServers();
    // docs/33 §11 (#73): the one menu of the tray and the bar widget.
    setUpBarMenu();
    // Board 53 §6 (#216): the switch for Trigger › Torrents in Omarchy's menu.
    setUpOmarchyMenu();
    setUpMove();
    // #328 (C60 BZ1): the drives under the active torrents, read every 5 s.
    setUpDrives();
    // #236/#248 (C38 R9, C43): the story's record, per server, beside the move history.
    setUpStory();
    setUpSkipped();
    setUpScope();
    setUpLibraryDisplays();
    // #288: after the displays, so the layout's library display is the library's (C49).
    setUpLayout();
    setUpSearch();
    setUpCreate();
}

App::~App()
{
    if (s_defaultInstance == this)
        s_defaultInstance = nullptr;
    m_engine->stop();
    m_ledger->close();
}

void App::setDefaultInstance(App *instance)
{
    s_defaultInstance = instance;
}

App *App::createForEngine(QQmlEngine *engine)
{
    if (s_defaultInstance != nullptr) {
        QQmlEngine::setObjectOwnership(s_defaultInstance, QQmlEngine::CppOwnership);
        return s_defaultInstance;
    }
    // Nobody wired one up (a QML test, qmllint's runtime twin, a tool): give the engine an
    // idle one. It has every model, no server, and never polls.
    return new App(engine);
}

// --- models ------------------------------------------------------------------------------

TorrentModel *App::torrents() const
{
    return m_engine->torrents();
}

FilterCounts *App::counts() const
{
    return m_engine->counts();
}

CategoryModel *App::categories() const
{
    return m_engine->categories();
}

TagModel *App::tags() const
{
    return m_engine->tags();
}

TrackerModel *App::trackers() const
{
    return m_engine->trackers();
}

GlobalState *App::globalState() const
{
    return m_engine->globalState();
}

// --- the chosen server -------------------------------------------------------------------

QString App::serverName() const
{
    return m_server.name;
}

QString App::serverUrlText() const
{
    return hostPort(m_server.url);
}

QString App::serverEngineName() const
{
    if (!m_hasServer && !m_demoMode)
        return {};
    if (m_server.engine != EngineKind::Unknown)
        return engineDisplayName(m_server.engine);
    return m_server.engineName();
}

QString App::plainSecretsPath() const
{
    if (m_demoMode || m_secrets->knownBackend() != SecretStore::Backend::File)
        return {};
    return SecretStore::fileBackendDir();
}

int App::serverCount() const
{
    return m_servers->count();
}

// --- lifecycle ---------------------------------------------------------------------------

void App::start()
{
    if (m_demoMode)
        return;

    // #394: a state.json that can't be used is never replaced (DECISIONS C77); said once the
    // window is up, and only once while it stays in place.
    StateFile::setUnusableListener([app = QPointer<App>(this), said = false](
                                       const QString &kept, const QString &reason) mutable {
        if (app.isNull() || (kept.isEmpty() && said))
            return;
        said = said || kept.isEmpty();
        const QString line =
            kept.isEmpty()
                ? tr("Your state.json could not be read (%1). It stays as it is, and changes to "
                     "the settings are not saved.")
                      .arg(reason)
                : tr("Your state.json could not be read. It was kept as %1.").arg(tildePath(kept));
        QTimer::singleShot(0, app, [app, line]() { Q_EMIT app->actionFailed(QString(), line); });
    });

    // #9: a real run keeps the Files tab's per-torrent filter and hide-skipped in state.json
    // (demos and QML tests never call start(), so they never write it).
    m_details->setRememberViewState(true);
    // DECISIONS C47 I6: and the add's tree · flat, kept apart from details'.
    setFilesView(QStringLiteral("add"),
                 FilesViewState::view(QStringLiteral("add")) == QLatin1String("flat"));
    connect(m_addFiles->tree(), &TorrentFilesModel::flatChanged, this, [this]() {
        FilesViewState::setView(QStringLiteral("add"),
                                m_addFiles->tree()->flat() ? QStringLiteral("flat")
                                                           : QStringLiteral("tree"));
    });
    // DECISIONS C24 H4: a real run writes the display it decided (or was told) at once.
    saveDisplaysFirst();
    // C49 LY12 a: and the layout the migration made of what state.json arranged.
    writeMigratedLayout();
    // DECISIONS C50 GT6: what an agent removed is kept 30 days to add back, then goes.
    if (const int pruned = RemovedKeep::prune(QDateTime::currentDateTimeUtc()); pruned > 0)
        qInfo().noquote() << QStringLiteral("removed: %1 kept for over %2 days deleted")
                                 .arg(pruned)
                                 .arg(RemovedKeep::kDays);
    refreshRemovedKept();

    // #31: a copy when one is due, a minute in (the ledger has its first polls by then), then
    // a check every hour.
    m_autoBackupTimer->start();
    QTimer::singleShot(std::chrono::minutes(1), this, &App::runAutoBackupIfDue);

    if (!m_servers->load())
        qWarning().noquote() << QStringLiteral("servers: %1; it is kept as %2")
                                    .arg(m_servers->loadError(), m_servers->keptPath());

    if (m_servers->count() > 0) {
        configureFromStore();
    } else if (!configureFromEnvironment()) {
        qInfo().noquote() << QStringLiteral(
            "server: none configured; add one in settings (OMASEED_SERVER_URL overrides)");
        Q_EMIT serverChanged();
        updateTray();
        return;
    }

    Q_EMIT serverChanged();
    updateTray();
}

void App::configureFromStore()
{
    const std::optional<Server> chosen =
        m_servers->defaultServer()
            ? m_servers->defaultServer()
            : (m_servers->count() == 1 ? std::optional<Server>(m_servers->servers().constFirst())
                                       : std::nullopt);
    if (!chosen) {
        qInfo().noquote() << QStringLiteral("server: %1 configured, none of them default")
                                 .arg(m_servers->count());
        return;
    }

    qInfo().noquote() << QStringLiteral("server: %1 (%2)")
                             .arg(chosen->url.toString(QUrl::RemoveUserInfo), chosen->name);
    applyServer(*chosen);
}

bool App::configureFromEnvironment()
{
    const QString urlText = env("OMASEED_SERVER_URL");
    if (urlText.isEmpty())
        return false;

    const QUrl url(urlText);
    if (!url.isValid() || url.host().isEmpty()) {
        qWarning().noquote()
            << QStringLiteral("OMASEED_SERVER_URL is not a usable URL: %1").arg(urlText);
        return false;
    }

    Server server;
    server.id = QStringLiteral("environment");
    server.url = url;
    const QString name = env("OMASEED_SERVER_NAME");
    server.name = name.isEmpty() ? url.host() : name;
    // C14 E4, E6: "transmission" or "deluge" (qBittorrent when unset). One this build doesn't
    // drive is not used.
    const QString engineText = env("OMASEED_SERVER_ENGINE");
    if (!engineText.isEmpty()) {
        bool known = false;
        server.engine = engineKindFromString(engineText, &known);
        if (!known || !isEngineDriven(server.engine)) {
            qWarning().noquote()
                << QStringLiteral("OMASEED_SERVER_ENGINE: can't drive %1").arg(engineText);
            return false;
        }
    }
    useClientFor(server.engine);

    const QString apiKey = env("OMASEED_API_KEY");
    const QString username = env("OMASEED_USERNAME");
    const QString password = env("OMASEED_PASSWORD");
    if (!apiKey.isEmpty()) {
        server.authMode = AuthMode::ApiKey;
        m_client->setApiKey(apiKey);
    } else if (server.engine == EngineKind::Deluge && !password.isEmpty()) {
        // C25 K7: deluge-web's one password; a user name is ignored.
        server.authMode = AuthMode::Password;
        m_client->setCredentials(QString(), password);
    } else if (!username.isEmpty()) {
        server.authMode = AuthMode::Cookie;
        server.username = username;
        m_client->setCredentials(username, password);
    } else {
        server.authMode = AuthMode::None;
    }

    qInfo().noquote()
        << QStringLiteral("server: %1 (from environment)").arg(url.toString(QUrl::RemoveUserInfo));

    m_server = server;
    m_hasServer = true;
    m_client->setBaseUrl(url);
    m_engine->globalState()->setServerName(server.name);
    startEngine();
    return true;
}

void App::beginServerSession()
{
    m_sessions.next();
    m_agentAsk->withdraw();
    // An import sheet's plan is for that server (#385). A run, or a read for the sheet, still on
    // its way lets go of its file as it ends.
    if (m_torrentsRunning != QLatin1String("import") && m_torrentsRunning != QLatin1String("read"))
        m_torrentsFile.reset();
    m_importFile.reset();
    m_importHere.reset();
    Q_EMIT serverLeft();
}

void App::applyServer(const Server &server)
{
    // A keychain read for the previous server may still be on its way; its answer must not
    // put that server's secret on a client now pointed at this one.
    const ServerSession session = m_sessions.current();
    // What was learnt of the last server's .torrent files is not this one's (C40 X3).
    if (m_server.id != server.id) {
        ++m_torrentFilesAsk;
        m_torrentFilesFrom.clear();
        m_torrentFilesDaemonFolder.clear();
        setTorrentFilesReach(QString());
        // Nor are the links a look was finishing (C40 X7); the next server's are looked at
        // once it answers.
        if (m_linksFinisher)
            m_linksFinisher->cancel();
        if (m_delugeLinksFinisher)
            m_delugeLinksFinisher->cancel();
        if (m_qbtLinksFinisher)
            m_qbtLinksFinisher->cancel();
        m_linksAsked.invalidate();
    }
    m_server = server;
    m_hasServer = true;
    // C14 E4: the engine the server speaks. An engine this build doesn't drive keeps the one
    // it has, pointed nowhere (below).
    if (isEngineDriven(server.engine))
        useClientFor(server.engine);
    // C25 K10: the daemon the step picked, connected again when deluge-web has none.
    if (server.engine == EngineKind::Deluge && m_deluge != nullptr)
        m_deluge->setDaemon(server.daemon);
    // clearAuth() and a new base URL also cancel everything still queued, in flight or
    // backing off for the previous server (EngineClient::cancelAll).
    m_client->clearAuth();
    m_client->setPinnedCertificate(server.certificateSha256);
    m_prefs->reset();
    m_engine->globalState()->setServerName(server.name);

    // DECISIONS C28, C25 K9: a server of an engine this build can't drive (one a newer build
    // recorded) is listed, never asked anything: the client points
    // nowhere, the engine stays stopped, and the window says why in ErrorWords::forEngine's
    // words (serverProblem).
    if (!isEngineDriven(server.engine)) {
        qInfo().noquote() << QStringLiteral("server: %1 runs %2; not connecting")
                                 .arg(server.name,
                                      server.engine == EngineKind::Unknown
                                          ? QStringLiteral("an unknown engine")
                                          : engineDisplayName(server.engine));
        m_client->setBaseUrl(QUrl());
        m_serverLost = true;
        setServerConnecting(false);
        Q_EMIT serverStateChanged();
        return;
    }
    // #201 F4: until it answers or fails, the dots say "connecting", not "down".
    if (!m_demoMode)
        setServerConnecting(true);
    m_client->setBaseUrl(server.url);

    // The secret is a keychain round trip, so the engine starts in the callback: polling
    // before the key is set would spend one request on a guaranteed 403.
    switch (server.authMode) {
    case AuthMode::ApiKey: {
        auto *job = m_secrets->secret(server.id, SecretStore::Kind::ApiKey, this);
        connect(job,
                &SecretStoreJob::finished,
                this,
                [this, session](bool ok, const QString &value, const QString &error) {
                    if (session.over())
                        return; // another server (or none) took over meanwhile
                    if (ok && !value.isEmpty())
                        m_client->setApiKey(value);
                    else
                        qWarning().noquote()
                            << QStringLiteral("no API key for this server: %1").arg(error);
                    startEngine();
                });
        break;
    }
    case AuthMode::Cookie:
    case AuthMode::Password: {
        auto *job = m_secrets->secret(server.id, SecretStore::Kind::Password, this);
        // C25 K7: deluge-web's one password has no user name.
        const QString username =
            server.authMode == AuthMode::Password ? QString() : server.username;
        connect(job,
                &SecretStoreJob::finished,
                this,
                [this, username, session](bool ok, const QString &value, const QString &error) {
                    if (session.over())
                        return; // another server (or none) took over meanwhile
                    if (ok)
                        m_client->setCredentials(username, value);
                    else
                        qWarning().noquote()
                            << QStringLiteral("no password for this server: %1").arg(error);
                    startEngine();
                });
        break;
    }
    case AuthMode::None:
        startEngine();
        break;
    }
}

void App::useClientFor(EngineKind kind)
{
    EngineClient *wanted = m_qbt;
    if (kind == EngineKind::Transmission) {
        if (m_transmission == nullptr)
            m_transmission = new TransmissionEngine(this);
        wanted = m_transmission;
    } else if (kind == EngineKind::Deluge) {
        if (m_deluge == nullptr) {
            m_deluge = new DelugeEngine(this);
            // C25 K13–K15: the Label plugin turned on or off changes what Deluge can do.
            connect(m_deluge, &DelugeEngine::labelPluginChanged, this, &App::updateFeatures);
        }
        wanted = m_deluge;
    }
    if (wanted == m_client)
        return;
    // The one left behind forgets its server: nothing of it may keep running.
    m_client->clearAuth();
    m_client->setPinnedCertificate(QString());
    m_client->setBaseUrl(QUrl());
    m_client = wanted;
    // Every holder of the client (SyncEngine starts over with it: rid, models, probe).
    m_engine->setClient(m_client);
    m_altPresets->setClient(m_client);
    // C25 K20: turtle, its clock and the presets read Transmission's or Deluge's session
    // where qBittorrent's preferences would be (Deluge's has no alternative limits).
    m_prefs->setSession(kind == EngineKind::Qbittorrent ? nullptr : m_client);
    m_pauseHold->setClient(m_client);
    // C36 M10 on Transmission: its stop lands a moment after the answer (#85), so a resume
    // right after a pause waits for it rather than skip what still reads running. Deluge's
    // pause is libtorrent's, which lands as late (assumed, #87).
    m_pauseHold->setSettleMs(kind == EngineKind::Qbittorrent ? 0 : 5000);
    m_details->setClient(nullptr); // selectTorrent hands it the new one
    qInfo().noquote() << QStringLiteral("engine: %1").arg(engineDisplayName(kind));
    // C25 K31: a port test said of the other server says nothing of this one.
    ++m_portTestId;
    if (!m_portTest.isEmpty()) {
        m_portTest.clear();
        Q_EMIT portTestChanged();
    }
    updateFeatures();
}

void App::testPort(int port)
{
    const quint64 id = ++m_portTestId;
    const auto say = [this, port](const QString &state, const QString &text) {
        m_portTest = {{QStringLiteral("state"), state},
                      {QStringLiteral("port"), port},
                      {QStringLiteral("text"), text}};
        Q_EMIT portTestChanged();
    };
    say(QStringLiteral("testing"), tr("testing port %1…").arg(port));
    m_client->testPort()->then(this, [this, id, port, say](const Result<bool> &result) {
        if (id != m_portTestId)
            return;
        if (result.isError()) {
            // Transmission's own words, without the method and its "Couldn't test port".
            QString why = result.error().message();
            for (const QString &lead :
                 {QStringLiteral("port_test: "), QStringLiteral("Couldn't test port: ")}) {
                if (why.startsWith(lead))
                    why = why.mid(lead.size());
            }
            say(QStringLiteral("failed"), tr("couldn't test port %1: %2").arg(port).arg(why));
        } else if (result.value()) {
            say(QStringLiteral("open"), tr("port %1 is open: peers can reach it").arg(port));
        } else {
            say(QStringLiteral("closed"),
                tr("port %1 is closed: peers can't reach it from outside").arg(port));
        }
    });
}

void App::startEngine()
{
    if (m_demoMode || !m_hasServer || serverOtherEngine())
        return;
    openLedger();
    loadDismissedFailures();
    loadLogLevels();
    m_engine->start();
}

// --- docs/32 (#55): failures only qBittorrent's log knows ---------------------------------------

void App::loadDismissedFailures()
{
    const QJsonArray keys = stateSection(QStringLiteral("failures"))
                                .value(m_server.id)
                                .toObject()
                                .value(QStringLiteral("dismissed"))
                                .toArray();
    QStringList list;
    for (const QJsonValue &key : keys)
        list << key.toString();
    m_engine->problems()->setDismissed(list);
}

void App::saveDismissedFailures()
{
    if (!m_hasServer || m_server.id.isEmpty())
        return;
    QJsonObject section = stateSection(QStringLiteral("failures"));
    const QStringList keys = m_engine->problems()->dismissed();
    if (keys.isEmpty())
        section.remove(m_server.id);
    else
        section.insert(
            m_server.id,
            QJsonObject{{QStringLiteral("dismissed"), QJsonArray::fromStringList(keys)}});
    writeStateSection(QStringLiteral("failures"), section);
}

// --- docs/32 §6 (#56): the log face ---------------------------------------------------------

ServerLog *App::serverLog() const
{
    return m_engine->serverLog();
}

void App::loadLogLevels()
{
    const QJsonValue levels = stateSection(QStringLiteral("log"))
                                  .value(m_server.id)
                                  .toObject()
                                  .value(QStringLiteral("levels"));
    m_loadingLogLevels = true;
    m_logLines->setLevels(levels.isDouble() ? levels.toInt() : 15);
    m_loadingLogLevels = false;
}

void App::saveLogLevels()
{
    if (m_loadingLogLevels || m_demoMode || !m_hasServer || m_server.id.isEmpty())
        return;
    QJsonObject section = stateSection(QStringLiteral("log"));
    if (m_logLines->levels() == 15)
        section.remove(m_server.id);
    else
        section.insert(m_server.id, QJsonObject{{QStringLiteral("levels"), m_logLines->levels()}});
    writeStateSection(QStringLiteral("log"), section);
}

void App::dismissFailure(const QString &hash)
{
    m_engine->problems()->dismiss(hash);
}

bool App::dismissFailures(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || m_demoMode || !m_hasServer)
        return false;
    for (const QString &hash : hashes)
        dismissFailure(hash);
    ActionOutcome outcome;
    outcome.action = QStringLiteral("dismiss");
    outcome.hashes = hashes;
    if (hashes.size() == 1)
        outcome.name = m_engine->torrents()->torrent(hashes.constFirst()).name;
    // C45 V18: the window's own dismiss says nothing; an agent's puts the strip up.
    if (!act.word.isEmpty()) {
        outcome.byAgent = true;
        if (act.plan == 0) // #304: a plan's says it once
            m_outcomes->report(outcome);
        noteAgentAct(act,
                     outcome.name.isEmpty() ? tr("%n torrents", "", int(hashes.size()))
                                            : outcome.name,
                     outcome);
    }
    if (act.answered)
        act.answered(outcome);
    return true;
}

QVariantMap App::exportFailure() const
{
    QVariantMap failure = m_engine->problems()->exportFailure();
    if (failure.isEmpty())
        return failure;
    failure.insert(QStringLiteral("loggedAtText"),
                   Format::relativeTime(failure.value(QStringLiteral("at")).toDateTime()));
    failure.remove(QStringLiteral("at"));
    return failure;
}

void App::startDemo(int rows, bool seedServer)
{
    applyDemoData(DemoData::maindata(rows));
    if (!seedServer)
        return;

    if (!m_servers->byId(m_server.id))
        m_servers->add(m_server);
    m_servers->setDefault(m_server.id);
    // As if the demo server had been tested: "v5.2.3 · 16 torrents" on its row.
    m_serverList->setProbeResult(m_server.id,
                                 true,
                                 QStringLiteral("5.2.3"),
                                 QStringLiteral("2.15.1"),
                                 m_engine->torrents()->count(),
                                 3,
                                 QString());
}

void App::applyDemoData(const QJsonObject &maindata)
{
    m_engine->stop();

    const bool wasDemo = m_demoMode;
    m_demoMode = true;
    // A demo never persists: servers added, edited or removed in its Settings stay in memory.
    m_servers->setPersistent(false);

    // The hero's server line in spec §1 Fig. 1; nothing behind it is real.
    m_server = Server();
    m_server.id = QStringLiteral("demo");
    m_server.name = QStringLiteral("home");
    m_server.url = QUrl(QStringLiteral("http://demo.example.org"));
    m_server.authMode = AuthMode::None;
    // True on purpose: there is a (fictional) library to draw, so the views show the table
    // and not the first-run page. `demoMode` is what tells them not to touch the network.
    m_hasServer = true;
    m_prefs->setOffline(DemoData::preferences());

    GlobalState *state = m_engine->globalState();
    state->setServerName(m_server.name);
    state->setServerVersions(QStringLiteral("5.2.3"), QStringLiteral("2.15.1"));
    state->setConnected(true);
    state->setLastSyncTime(QDateTime::currentDateTime());

    m_engine->applyDemoData(QbtTranslate::syncDelta(maindata));
    // The demo's log goes with its library, not with every fictional diff a test applies.
    if (maindata.value(QStringLiteral("full_update")).toBool()) {
        // A new demo is a new server's log: nothing dismissed yet (docs/32 D4).
        m_engine->problems()->setDismissed({});
        m_engine->problems()->applyEntries(QbtTranslate::log(DemoData::problemLog(maindata)));
        // docs/32 §6 (#56): the log face's lines, as if read from the top.
        m_engine->serverLog()->applyEntries(DemoData::serverLog(maindata));
    }

    qInfo().noquote() << QStringLiteral("demo: %1 fictional torrents, no server")
                             .arg(m_engine->torrents()->count());

    if (!wasDemo) {
        Q_EMIT demoModeChanged();
        Q_EMIT plainSecretsPathChanged();
    }
    Q_EMIT serverChanged();
    updateTray();
}

// --- actions -----------------------------------------------------------------------------

void App::retryNow()
{
    // C28: nothing to retry on a server of another engine.
    if (m_demoMode || !m_hasServer || serverOtherEngine())
        return;
    // A retry the user asked for is one deliberate attempt: after a refused login (the ban
    // expired, the password was fixed on the server) it may log in again (review REG-2).
    m_client->allowLoginAgain();
    if (m_engine->isRunning())
        m_engine->retryNow();
    else
        m_engine->start();
}

void App::setVisible(bool visible)
{
    m_engine->setVisible(visible);
    m_mainShown = visible;
    updateMainActive();
}

void App::toggleAltSpeed(bool outside)
{
    if (m_demoMode || !m_hasServer)
        return;
    // What the toggle picks: off while the alternative limits are on, else the last pick.
    const QString kind = m_altPresets->current() == QLatin1String("off") ? m_altPresets->lastPick()
                                                                         : QStringLiteral("off");
    if (m_altPresets->toggle()) {
        m_altNoticeFor = outside ? kind : QString();
        return;
    }
    // Before the presets can act (no server id yet): the engine's own toggle, as before, and
    // no notice (C36 M9 speaks for the presets' picks).
    m_client->toggleAltSpeed()->then(
        this, [](const Result<Done> &result) {
            if (result.isError())
                qWarning().noquote()
                    << QStringLiteral("alt-speed toggle failed: %1").arg(result.error().toString());
        });
}

bool App::pickAltSpeed(const QString &kind, bool outside)
{
    if (m_demoMode || !m_hasServer)
        return false;
    if (m_altPresets->pick(kind)) {
        m_altNoticeFor = outside ? kind : QString();
        return true;
    }
    qWarning().noquote() << QStringLiteral("alt-speed: %1 can't be picked yet").arg(kind);
    return false;
}

bool App::pickAltSpeedFor(const QString &kind, int minutes, bool outside)
{
    if (m_demoMode || !m_hasServer)
        return false;
    // The notice is armed first: moving a running burst's end lands at once.
    const QString before = m_altNoticeFor;
    m_altNoticeFor = outside ? kind : QString();
    if (m_altPresets->pickFor(kind, minutes))
        return true;
    m_altNoticeFor = before;
    qWarning().noquote()
        << QStringLiteral("alt-speed: %1 for %2 min can't be picked yet").arg(kind).arg(minutes);
    return false;
}

void App::pauseTorrents()
{
    pauseTorrents(AgentAct());
}

void App::resumeTorrents()
{
    resumeTorrents(AgentAct());
}

namespace {

/// #292: `answered` once, with `outcome(count, error)`, when `hold` next ends what it sent.
template<typename Signal, typename Make>
void answerOnce(PauseHold *hold,
                QObject *context,
                Signal signal,
                const std::function<void(const ActionOutcome &)> &answered,
                Make make)
{
    if (!answered)
        return;
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection =
        QObject::connect(hold, signal, context, [connection, answered, make](auto... args) {
            QObject::disconnect(*connection);
            answered(make(args...));
        });
}

/// The act for tableAnswer: only an agent's (`word` set) says "by an agent".
std::optional<App::AgentAct> agentOrNone(const App::AgentAct &act)
{
    if (act.word.isEmpty())
        return std::nullopt;
    return act;
}

ActionOutcome holdOutcome(const QString &action, int count, const QString &error)
{
    ActionOutcome outcome;
    outcome.action = action;
    outcome.target = QString::number(count);
    outcome.cause = error;
    return outcome;
}

} // namespace

std::function<void(const ActionOutcome &)> App::holdAnswered(const AgentAct &act)
{
    if (act.word.isEmpty())
        return act.answered;
    // C45 V18: the hold has no strip of its own; an agent's puts one up, with its count.
    // #385: named now; an answer a switch cancels comes once m_server is the next one.
    return [this, act, server = m_server.name](const ActionOutcome &outcome) {
        const bool paused = outcome.action == QLatin1String("pause");
        const bool failed = !outcome.cause.isEmpty();
        const QString count = outcome.target;
        QString headline;
        if (failed)
            headline =
                paused ? tr("%1 didn't pause").arg(server) : tr("%1 didn't resume").arg(server);
        else if (paused && count == QLatin1String("0"))
            headline = tr("Nothing was running: nothing paused");
        else
            headline = paused ? tr("%1 paused").arg(count) : tr("%1 resumed").arg(count);
        if (act.plan == 0) // #304: a plan's says it once
            m_outcomes->reportWords({
                {QStringLiteral("kind"),
                 failed ? QStringLiteral("failed") : QStringLiteral("done")},
                {QStringLiteral("mark"), failed ? QStringLiteral("✕") : QStringLiteral("✓")},
                {QStringLiteral("headline"), headline},
                {QStringLiteral("line"), outcome.cause},
                {QStringLiteral("agent"), ActionOutcome::byAnAgent()},
            });
        noteAgentAct(act, server, outcome);
        if (act.answered)
            act.answered(outcome);
    };
}

bool App::pauseTorrents(const AgentAct &act)
{
    if (m_demoMode || !m_hasServer)
        return false;
    // C36 M10: never `hashes=all`; PauseHold stops exactly what runs and remembers it.
    if (m_pauseHold->busy()) {
        qWarning().noquote() << QStringLiteral("pause torrents: not sent (one on its way)");
        return false;
    }
    if (!m_pauseHold->pause())
        return false;
    // PauseHold answers later (its list of what runs comes first): listen once it is sent.
    answerOnce(
        m_pauseHold, this, &PauseHold::paused, holdAnswered(act), [](int count, QString error) {
            return holdOutcome(QStringLiteral("pause"), count, error);
        });
    return true;
}

bool App::resumeTorrents(const AgentAct &act)
{
    if (m_demoMode || !m_hasServer)
        return false;
    if (m_pauseHold->busy() || !m_pauseHold->held()) {
        qWarning().noquote() << QStringLiteral("resume torrents: not sent (nothing held, or one "
                                               "on its way)");
        return false;
    }
    if (!m_pauseHold->resume())
        return false;
    answerOnce(m_pauseHold,
               this,
               &PauseHold::resumed,
               holdAnswered(act),
               [](int count, int, QString error) {
                   return holdOutcome(QStringLiteral("resume"), count, error);
               });
    return true;
}

// --- the tray ----------------------------------------------------------------------------

Tray::State
App::trayStateFor(bool connected, bool serverLost, int errored, int downloading, bool altSpeed)
{
    if (!connected || serverLost)
        return Tray::Disconnected;
    if (errored > 0)
        return Tray::Error;
    if (altSpeed)
        return Tray::AltSpeed;
    if (downloading > 0)
        return Tray::Downloading;
    return Tray::Idle;
}

void App::setDialogParent(QWindow *window)
{
    m_dialogParent = window;
}

void App::attachTray(Tray *tray)
{
    m_tray = tray;
    if (tray == nullptr)
        return;

    // docs/33 §11 (D10): the tray's rows under "show omaseed" and the figures are the shared
    // menu's, which App answers (AppBarMenu.cpp).
    tray->setMenuModel(m_barMenu);
    tray->setJobLine(m_move->trayLine());

    // The Tray shows its icon when it is built; a saved "never" has to be applied here, not
    // only when the setting changes.
    loadSettings();
    applyTrayIconVisibility();

    updateTray();
}

void App::updateTray()
{
    updateBarMenu();
    if (m_tray.isNull())
        return;

    const GlobalState *state = m_engine->globalState();
    const FilterCounts *filterCounts = m_engine->counts();

    m_tray->setState(trayStateFor(state->connected(),
                                  m_serverLost,
                                  filterCounts->errored(),
                                  filterCounts->downloading(),
                                  state->useAltSpeedLimits()));
    // docs/31 T1 (D14): the icon's mark follows the word; the menu's row is the shared
    // menu's (updateBarMenu).
    m_tray->setAltKind(m_altSpeed->kind());
    updateTrayNumbers();
}

void App::updateTrayNumbers()
{
    const GlobalState *state = m_engine->globalState();
    const FilterCounts *filterCounts = m_engine->counts();

    m_tray->setDownloadingCount(filterCounts->downloading());
    m_tray->setTooltip(state->serverName(),
                       state->dlSpeedText(),
                       state->upSpeedText(),
                       filterCounts->downloading(),
                       filterCounts->seeding());
    m_tray->setStats(state->dlSpeedText(),
                     state->upSpeedText(),
                     filterCounts->downloading(),
                     filterCounts->seeding(),
                     state->freeSpaceText());
}

// --- T3.4: details -------------------------------------------------------------------------
//
// The details pane of spec §2. `App.details` is the controller; the table's cursor calls
// selectTorrent(), `i` calls setDetailsVisible(), and the pane tells App which tab is on
// show so peers are only polled while somebody is looking at them.

void App::selectTorrent(const QString &hash)
{
    if (hash.isEmpty()) {
        m_details->setHash(QString());
        return;
    }

    if (m_demoMode) {
        // No server: the pane is filled from the same fictional library the table draws.
        // The torrent row still carries what torrents/properties lacks (limits, magnet).
        m_details->setTorrentModel(m_engine->torrents());
        m_details->applyDemo(
            QbtTranslate::details(DemoData::details(m_engine->torrents()->torrent(hash))));
        return;
    }

    m_details->setTorrentModel(m_engine->torrents());
    m_details->setClient(m_hasServer ? m_client : nullptr);
    m_details->setHash(hash);
}

void App::setDetailsVisible(bool visible)
{
    // C17 D5: closing the pane sends what waits.
    if (!visible)
        sendHeldSelection();
    m_details->setVisible(visible);
}

void App::setPeersTabActive(bool active)
{
    m_details->setPeersActive(active);
}

void App::setGeneralTabActive(bool active)
{
    m_details->setGeneralActive(active);
}

void App::setWebSeedsTabActive(bool active)
{
    m_details->setWebSeedsActive(active);
}

void App::setFilePriority(const QString &hash, const QVariantList &asked, int priority)
{
    if (hash.isEmpty() || asked.isEmpty())
        return;
    const QVariantList fileIndexes = m_details->hash() == hash ? withPadding(asked) : asked;
    // DECISIONS C19 T1: what a skipped file was, so ticking it again brings that back.
    if (priority == int(FilePriority::Skip) && m_details->hash() == hash) {
        const QHash<int, int> current = m_details->files()->priorityByFileIndex();
        QHash<int, int> &before = m_beforeSkip[hash];
        for (const QVariant &value : fileIndexes) {
            const int was = current.value(value.toInt(), int(FilePriority::Skip));
            if (was != int(FilePriority::Skip))
                before.insert(value.toInt(), was);
        }
    }
    QList<int> ids;
    ids.reserve(fileIndexes.size());
    for (const QVariant &value : fileIndexes) {
        bool ok = false;
        const int id = value.toInt(&ok);
        if (ok)
            ids.append(id);
    }
    // C17 D5: another torrent's held change goes before this one's.
    if (m_hold->waiting() && m_hold->hash() != hash)
        sendHeldSelection();
    const bool onShow = m_details->hash() == hash;
    const QHash<int, int> before =
        onShow ? m_details->files()->priorityByFileIndex() : QHash<int, int>();
    const QHash<int, qint64> sizes =
        onShow ? m_details->files()->sizeByFileIndex() : QHash<int, qint64>();
    // C17 D8: the room check at the tick, on a disk where every ticked file takes its full
    // size at once. DECISIONS C28 (#159): one that doesn't fit always waits, in D5's band,
    // which says it in red, so it can be undone before anything is written.
    qint64 room = -1;
    if (onShow && !m_demoMode && m_hasServer && priority != int(FilePriority::Skip)) {
        const QVariantMap tick =
            tickRoom(hash, SelectionHold::widening(before, sizes, ids, priority));
        if (tick.value(QStringLiteral("allocates")).toBool())
            room = tick.value(QStringLiteral("free")).toLongLong();
    }
    // D5–D7: a widening of more than 1 GiB, or of the whole torrent, waits 3 s (the tick
    // itself makes libtorrent create the files, #116); a change made while one waits joins it.
    const bool hold =
        onShow && !m_demoMode && m_hasServer && !ids.isEmpty() &&
        (m_hold->waiting() || SelectionHold::mustWait(before, sizes, ids, priority, room));
    // N1: the rows change at once, before the server answers (and instead of it in demo
    // mode, where there is none); the next poll confirms or corrects them.
    if (onShow)
        m_details->files()->setLocalPriority(fileIndexes, priority);
    if (m_demoMode || !m_hasServer || ids.isEmpty())
        return;
    if (hold) {
        m_hold->add(hash, ids, priority, before, sizes);
        return;
    }
    sendFilePriority(hash, ids, priority);
}

QVariantList App::withPadding(const QVariantList &fileIndexes) const
{
    if (!m_features.countsPadding)
        return fileIndexes;
    QSet<int> given;
    for (const QVariant &value : fileIndexes)
        given.insert(value.toInt());
    QVariantList out = fileIndexes;
    const QList<ContentFile> &files = m_details->files()->files();
    bool follows = false; // the padding goes with the file before it
    for (qsizetype at = 0; at < files.size(); ++at) {
        const int index = files.at(at).index.value_or(int(at));
        if (!FileNumbers::isPadding(files.at(at).path, files.at(at).size))
            follows = given.contains(index);
        else if (follows && !given.contains(index))
            out.append(index);
    }
    return out;
}

void App::sendFilePriority(const QString &hash, const QList<int> &ids, int priority)
{
    Q_EMIT filePrioritySent(hash, ids, priority);
    m_client->setFilePriority(hash, ids, FilePriority(priority))
        ->then(this, [this](const Result<Done> &result) {
            if (result.isError()) {
                qWarning().noquote() << QStringLiteral("set file priority failed: %1")
                                            .arg(result.error().toString());
                Q_EMIT actionFailed(QString(), actionFailureText(result.error()));
            }
            // The file list is polled every 2 s anyway, but the pane should not look stuck
            // for a whole tick after a key press, nor keep a local change the server refused.
            m_details->refreshNow();
        });
}

QVariantMap App::torrentRow(const QString &hash) const
{
    QVariantMap row;
    if (hash.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return row;

    const Torrent &torrent = m_engine->torrents()->torrent(hash);
    row.insert(QStringLiteral("hash"), torrent.hash);
    row.insert(QStringLiteral("name"), torrent.name);
    row.insert(QStringLiteral("category"), torrent.category);
    row.insert(QStringLiteral("tagsText"), torrent.tags.join(QStringLiteral(" · ")));
    row.insert(QStringLiteral("addedOnText"), Format::added(torrent.addedOn));
    // DECISIONS C24 H6: facts' Added row, "today 10:41" (its key says "added").
    row.insert(QStringLiteral("addedText"),
               torrent.addedOn.isValid() ? Format::relativeTime(torrent.addedOn) : QString());
    // T4.3: the raw byte count, for the delete/location sheets' "N on disk" line — every
    // other field above is already text, this is the one a caller sums across a selection.
    row.insert(QStringLiteral("size"), torrent.size);
    row.insert(QStringLiteral("savePath"), torrent.savePath);
    // C25 K28: the rename sheet names what a rename on disk changes.
    row.insert(QStringLiteral("contentPath"), torrent.contentPath);
    row.insert(QStringLiteral("magnetUri"), torrent.magnetUri);
    row.insert(QStringLiteral("infohashV1"), torrent.infohashV1);
    row.insert(QStringLiteral("isPrivate"), torrent.isPrivate);
    // docs/25 §2: before its metadata arrives a torrent reads as public whatever it is, so
    // Fig. 10 offers no merge until it is known.
    row.insert(QStringLiteral("hasMetadata"),
               torrent.totalSize >= 0 && torrent.status.phase != TorrentPhase::Metadata);
    row.insert(QStringLiteral("dlLimit"), torrent.dlLimit);
    row.insert(QStringLiteral("upLimit"), torrent.upLimit);
    // The Limits sheet's encoding: -2 the server's default, -1 none.
    row.insert(QStringLiteral("ratioLimit"), torrent.ratioLimit.code());
    row.insert(QStringLiteral("seedingTimeLimit"), torrent.seedingTimeLimit.code());
    row.insert(QStringLiteral("inactiveSeedingTimeLimit"), torrent.inactiveSeedingTimeLimit.code());
    row.insert(QStringLiteral("shareLimitAction"), torrent.shareLimitAction);
    row.insert(QStringLiteral("sizeText"), Format::size(torrent.size));
    row.insert(QStringLiteral("progressText"), Format::percent(torrent.progress));
    // #189: the fraction itself, so the story's pieces line can tell when the wanted progress
    // and the pieces' share part ways (skipped files) and say what its percent counts.
    row.insert(QStringLiteral("progress"), torrent.progress);
    row.insert(QStringLiteral("ratioText"), Format::ratio(torrent.ratio));
    row.insert(QStringLiteral("etaLongText"),
               torrent.hasEta() ? Format::eta(torrent.eta) : QStringLiteral("—"));
    // docs/17 M10.1: the folded pane's strip reads the table's own words for these.
    row.insert(QStringLiteral("etaText"),
               torrent.hasEta() ? Format::etaShort(torrent.eta) : QStringLiteral("—"));
    row.insert(QStringLiteral("dlspeedText"), Format::speed(torrent.dlspeed));
    row.insert(QStringLiteral("upspeedText"), Format::speed(torrent.upspeed));
    row.insert(QStringLiteral("stateText"), torrent.stateText());
    row.insert(QStringLiteral("stateRole"), torrent.stateRole());
    row.insert(QStringLiteral("hasTrackerError"), torrent.hasTrackerError);
    // docs/28: why it is in error, from the server's log (ProblemLog); empty otherwise.
    row.insert(QStringLiteral("problem"), m_engine->torrents()->problem(hash));
    // docs/32: a move, rename or part file that failed while it kept working; empty otherwise.
    row.insert(QStringLiteral("failure"), m_engine->torrents()->failure(hash));
    // T4.3: exactly the check `stopStart()` makes, so the actions menu's "start"/"stop" row
    // and the delete sheet agree with what a bulk stop/start would actually do.
    row.insert(QStringLiteral("stopped"), startsOnToggle(torrent));
    // DECISIONS C20 (#142): in error and stopped, as qBittorrent's `stopped` filter says.
    row.insert(QStringLiteral("errorStopped"), errorStopped(hash));
    // docs/12 G4: General's Options group and the actions menu's four option rows.
    row.insert(QStringLiteral("seqDl"), torrent.seqDl);
    row.insert(QStringLiteral("firstLastPiecePrio"), torrent.firstLastPiecePrio);
    row.insert(QStringLiteral("superSeeding"), torrent.superSeeding);
    row.insert(QStringLiteral("autoTmm"), torrent.autoTmm);
    // DECISIONS C24 H6: the details' head says the rows display's fact and sentence.
    const RowWords words = m_filtered->wordsOfHash(hash);
    row.insert(QStringLiteral("rowFact"), words.fact);
    row.insert(QStringLiteral("rowCaption"), words.caption);
    row.insert(QStringLiteral("rowSentence"), words.sentence);
    row.insert(QStringLiteral("hashVersion"),
               torrent.isHybrid()   ? QStringLiteral("hybrid")
               : torrent.isV2Only() ? QStringLiteral("v2")
                                    : QStringLiteral("v1"));
    return row;
}

QVariantList App::torrentStory(const QString &hash) const
{
    if (hash.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return {};
    StoryInput input;
    input.torrent = m_engine->torrents()->torrent(hash);
    input.now = QDateTime::currentDateTime();
    input.categories = m_features.categories;
    input.categoriesAreLabels = m_features.categoriesAreLabels;
    input.tagsAreLabels = m_features.tagsAreLabels; // DECISIONS C43 Y3: Transmission's words
    // C18 D8: the moves the history keeps for it, whatever moved with it.
    for (const MoveRecord &record : m_move->history().records()) {
        if (!record.from.contains(hash) || !record.finishedAt.isValid())
            continue;
        StoryMove move{record.finishedAt,
                       record.to.value(hash),
                       int(record.from.size()) - 1,
                       record.kind == QLatin1String("folder") ? record.title : QString(),
                       record.by == QLatin1String("agent")}; // C45 V18
        // DECISIONS C61 FT8 (#330's B2): a copy used, its check and its source copy's fate.
        if (const auto copy = record.usedCopy.constFind(hash); copy != record.usedCopy.cend()) {
            move.usedCopy = true;
            move.from = record.from.value(hash);
            move.checkedPercent = copy->checkedPercent;
            move.checkingAt = copy->checkingAt;
            move.keptAsAsked = copy->keptAsAsked;
            move.sharedWith = copy->sharedWith;
            move.filesDeleted = copy->filesDeleted;
            move.bytesDeleted = copy->bytesDeleted;
            move.keptFiles = copy->keptFiles;
            move.stayed = copy->stayed;
            move.refused = copy->refused;
        }
        input.moves.append(move);
    }
    // C61 FT5, FT8: a copy there being checked now, or one that checked short.
    if (const MoveController::CopyShort copy = m_move->copyShortOf(hash); !copy.isEmpty()) {
        input.copy = {copy.to, copy.from, copy.checkingAt, copy.at, copy.percent, copy.stuck};
    } else if (const MoveController::NotMoved checking = m_move->checkingOf(hash);
               !checking.to.isEmpty()) {
        input.copy.to = checking.to;
        input.copy.checkingAt = checking.at;
    }
    const QVariantMap problem = m_engine->torrents()->problem(hash);
    input.problem = problem.value(QStringLiteral("headline")).toString();
    input.problemAt = problem.value(QStringLiteral("loggedAt")).toDateTime();
    input.problemEngine = problem.value(QStringLiteral("engine")).toString();
    input.problemPaused = m_features.pausesOnError;
    const QVariantMap failure = m_engine->torrents()->failure(hash);
    input.failure = failure.value(QStringLiteral("headline")).toString();
    input.failureAt = failure.value(QStringLiteral("loggedAt")).toDateTime();
    // C25 (Deluge, #244): a move the engine dropped without a word.
    const MoveController::NotMoved notMoved = m_move->notMovedOf(hash);
    input.notMovedTo = notMoved.to;
    input.notMovedAt = notMoved.at;
    input.notMovedEngine = engineDisplayName(m_server.engine);
    // DECISIONS C38, C43: what the server's story record keeps for it, newest first.
    input.entries = m_story.recordsFor(hash);
    QVariantList out;
    for (const StoryEvent &event : TorrentStory::events(input))
        out.append(QVariantMap{{QStringLiteral("time"), event.time},
                               {QStringLiteral("kind"), TorrentStory::kindName(event.kind)},
                               {QStringLiteral("title"), event.title},
                               {QStringLiteral("detail"), event.detail}});
    return out;
}

QString App::demoTab() const
{
    return env("OMASEED_DEMO_TAB");
}

// --- end T3.4 ------------------------------------------------------------------------------

// --- T3.5: the keymap's actions -------------------------------------------------------------

void App::requestTorrentAction(const QString &action, const QStringList &hashes)
{
    Q_EMIT torrentActionRequested(action, hashes);
}

QString App::sizeText(qint64 bytes) const
{
    return Format::size(bytes);
}

QString App::limitShortText(qint64 bytesPerSecond)
{
    if (bytesPerSecond <= 0)
        return QStringLiteral("∞");
    return Format::speedCompact(bytesPerSecond);
}

QVariantMap App::speedParts(qint64 bytesPerSecond, qint64 capBytesPerSecond)
{
    const Format::SpeedParts parts = Format::speedParts(bytesPerSecond, capBytesPerSecond);
    return {{QStringLiteral("value"), parts.value},
            {QStringLiteral("cap"), parts.cap},
            {QStringLiteral("unit"), parts.unit}};
}

QString App::speedShortText(qint64 bytesPerSecond)
{
    return Format::speedCompact(bytesPerSecond);
}

// --- end T3.5 -------------------------------------------------------------------------------

// --- T4.7: notifications ---------------------------------------------------------------------
//
// SyncEngine already decides *when* something is notice-worthy (one torrentCompleted per
// torrent, diskAlmostFull/serverLost/serverBack each exactly once per crossing); this block
// only turns those events into the words Notifier sends and answers what the shell reports
// back. There is no tracker-error notice (spec §6 Fig. 20): Q16 dropped it, so a failing
// tracker shows only as the Trackers tab badge and the rail filter.

void App::attachNotifier(omaseed::integration::Notifier *notifier)
{
    m_notifier = notifier;
    loadNotificationToggles();
    if (notifier == nullptr)
        return;

    connect(m_engine,
            &SyncEngine::torrentCompleted,
            this,
            [this](const QString &hash,
                   const QString &name,
                   qint64 sizeBytes,
                   const QString &category,
                   const QString &contentPath) {
                if (m_notifier.isNull() || !m_notifyCompletedEnabled)
                    return;
                const QString localPath = mapContentPathToLocal(contentPath);
                const bool hasFolder = !localPath.isEmpty() && QFileInfo::exists(localPath);
                m_completedContentPaths.insert(hash, localPath);
                m_notifier->notifyCompleted(
                    hash, name, Format::size(sizeBytes), category, hasFolder);
            });

    // docs/28 N1: once per entry into error, after the log has been read, with its reason.
    connect(m_engine->problems(),
            &ProblemLog::torrentErrored,
            this,
            [this](const QString &hash, const QString &name, const TorrentProblem &problem) {
                if (m_notifier.isNull() || !m_notifyErroredEnabled)
                    return;
                m_notifier->notifyErrored(hash, name, problem.headline, problem.detail);
            });

    connect(m_engine, &SyncEngine::diskAlmostFull, this, [this](qint64 freeBytes) {
        if (m_notifier.isNull() || !m_notifyDiskFullEnabled)
            return;
        m_notifier->notifyDiskAlmostFull(m_server.id, Format::size(freeBytes));
    });

    connect(m_engine, &SyncEngine::serverLost, this, [this](const ApiError &error) {
        const int retrySeconds = m_engine->globalState()->retryInSeconds();
        // A hidden start (at login) gives its server a while to come up before saying so.
        if (m_quietStart.isActive()) {
            m_heldLoss = std::make_pair(error, retrySeconds);
            return;
        }
        if (m_notifier.isNull() || !m_notifyServerLostEnabled)
            return;
        notifyServerLost(error, retrySeconds);
    });

    connect(m_engine, &SyncEngine::serverBack, this, [this]() {
        // Back before the quiet start ran out: nobody was told it was gone.
        if (m_heldLoss) {
            m_heldLoss.reset();
            return;
        }
        if (m_notifier.isNull() || !m_notifyServerLostEnabled)
            return;
        // docs/44 §6: after a timeout the server didn't come back, it answered again.
        m_notifier->notifyServerBack(m_server.id, m_server.name, m_lostWaiting);
    });

    // The first good sync ends the quiet start: from then on a loss is news.
    connect(m_engine, &SyncEngine::synced, this, [this]() { m_quietStart.stop(); });
    // Still away when the quiet start runs out: say so now, and "back" when it is.
    m_quietStart.setSingleShot(true);
    connect(&m_quietStart, &QTimer::timeout, this, [this]() {
        if (!m_heldLoss)
            return;
        const auto [error, retrySeconds] = *m_heldLoss;
        m_heldLoss.reset();
        if (m_notifier.isNull() || !m_notifyServerLostEnabled)
            return;
        notifyServerLost(error, retrySeconds);
    });

    // #24 T8: every sync asks whether the weekly recap is due; most answers are one date
    // compare.
    connect(m_engine, &SyncEngine::synced, this, &App::checkWeeklyRecap);
    // Board 54 W5: an add's row comes with a sync after qBittorrent's OK.
    connect(m_engine, &SyncEngine::synced, this, &App::flushAddedNotices);

    connect(notifier,
            &omaseed::integration::Notifier::actionInvoked,
            this,
            &App::onNotifierActionInvoked);
    // A closed "completed" notice can no longer ask for its folder: drop its path (the
    // action, if any, arrives before the close), so the map does not grow for ever.
    connect(notifier,
            &omaseed::integration::Notifier::noticeClosed,
            this,
            [this](const QString &eventClass, const QString &subjectId) {
                if (eventClass == QLatin1String("completed"))
                    m_completedContentPaths.remove(subjectId);
            });
}

void App::attachXdg(omaseed::integration::Xdg *xdg)
{
    m_xdg = xdg;
}

QVariantMap App::notificationsEnabled() const
{
    // QML reads this before main.cpp attaches the notifier, so the file is read on demand
    // here too (the same lazy load the T4.5 getters do with loadSettings()).
    const_cast<App *>(this)->loadNotificationToggles();
    QVariantMap map;
    map.insert(QStringLiteral("completed"), m_notifyCompletedEnabled);
    map.insert(QStringLiteral("added"), m_notifyAddedEnabled);
    map.insert(QStringLiteral("serverLost"), m_notifyServerLostEnabled);
    map.insert(QStringLiteral("diskFull"), m_notifyDiskFullEnabled);
    map.insert(QStringLiteral("errored"), m_notifyErroredEnabled);
    map.insert(QStringLiteral("weekly"), m_notifyWeeklyEnabled);
    return map;
}

void App::setNotificationEnabled(const QString &key, bool enabled)
{
    loadNotificationToggles();
    bool *flag = nullptr;
    if (key == QStringLiteral("completed"))
        flag = &m_notifyCompletedEnabled;
    else if (key == QStringLiteral("added"))
        flag = &m_notifyAddedEnabled;
    else if (key == QStringLiteral("serverLost"))
        flag = &m_notifyServerLostEnabled;
    else if (key == QStringLiteral("diskFull"))
        flag = &m_notifyDiskFullEnabled;
    else if (key == QStringLiteral("errored"))
        flag = &m_notifyErroredEnabled;
    else if (key == QStringLiteral("weekly"))
        flag = &m_notifyWeeklyEnabled;
    else
        return;

    if (*flag == enabled)
        return;
    *flag = enabled;
    saveNotificationToggles();
    Q_EMIT notificationsEnabledChanged();
}

int App::lowDiskThresholdGiB() const
{
    const_cast<App *>(this)->loadNotificationToggles();
    return m_lowDiskThresholdGiB;
}

void App::setLowDiskThresholdGiB(int gib)
{
    loadNotificationToggles();
    const int clamped = qMax(1, gib);
    if (clamped == m_lowDiskThresholdGiB)
        return;
    m_lowDiskThresholdGiB = clamped;
    saveNotificationToggles();
    applyLowDiskThreshold();
    Q_EMIT lowDiskThresholdGiBChanged();
}

void App::loadNotificationToggles()
{
    if (m_notificationTogglesLoaded)
        return;
    m_notificationTogglesLoaded = true;

    const QJsonObject section = stateSection(QStringLiteral("notifications"));
    m_notifyCompletedEnabled = section.value(QStringLiteral("completed")).toBool(true);
    m_notifyAddedEnabled = section.value(QStringLiteral("added")).toBool(true);
    m_notifyServerLostEnabled = section.value(QStringLiteral("serverLost")).toBool(true);
    m_notifyDiskFullEnabled = section.value(QStringLiteral("diskFull")).toBool(true);
    m_notifyErroredEnabled = section.value(QStringLiteral("errored")).toBool(true);
    m_notifyWeeklyEnabled = section.value(QStringLiteral("weekly")).toBool(false);
    m_weeklyRecapSent =
        QDate::fromString(section.value(QStringLiteral("weeklyRecapSent")).toString(), Qt::ISODate);
    m_lowDiskThresholdGiB = qMax(1, section.value(QStringLiteral("lowDiskThresholdGiB")).toInt(2));
    applyLowDiskThreshold();
}

void App::saveNotificationToggles()
{
    QJsonObject section;
    section.insert(QStringLiteral("completed"), m_notifyCompletedEnabled);
    section.insert(QStringLiteral("added"), m_notifyAddedEnabled);
    section.insert(QStringLiteral("serverLost"), m_notifyServerLostEnabled);
    section.insert(QStringLiteral("diskFull"), m_notifyDiskFullEnabled);
    section.insert(QStringLiteral("errored"), m_notifyErroredEnabled);
    section.insert(QStringLiteral("weekly"), m_notifyWeeklyEnabled);
    if (m_weeklyRecapSent.isValid())
        section.insert(QStringLiteral("weeklyRecapSent"), m_weeklyRecapSent.toString(Qt::ISODate));
    section.insert(QStringLiteral("lowDiskThresholdGiB"), m_lowDiskThresholdGiB);
    writeStateSection(QStringLiteral("notifications"), section);
}

void App::applyLowDiskThreshold()
{
    m_engine->setLowDiskThreshold(qint64(m_lowDiskThresholdGiB) * 1024 * 1024 * 1024);
}

QString App::mapContentPathToLocal(const QString &remotePath) const
{
    if (remotePath.isEmpty())
        return QString();
    if (!pathMapEnabled())
        return remotePath;
    return serverPathMap().toLocal(remotePath);
}

PathMap App::serverPathMap() const
{
    PathMap map;
    for (const PathMapping &mapping : m_server.pathMap)
        map.addMapping(mapping.remote, mapping.local);
    return map;
}

void App::updateFreeSpace()
{
    const QString savePath = m_prefs->value(QStringLiteral("save_path")).toString();
    const bool sawDisks = m_freeSpace.seesServerDisks();
    m_freeSpace.setServer(
        savePath, m_engine->globalState()->freeSpaceOnDisk(), serverPathMap(), pathMapEnabled());
    ++m_freeSpaceRevision;
    Q_EMIT freeSpaceChanged();
    // C66 PB1: the Backup pane's .part count reads the disks only where omaseed sees them, and
    // that is known once the daemon's free space has been read: a count asked before then
    // (the pane opened at start) is asked again when it changes.
    if (m_torrentsPartialAsk > 0 && m_freeSpace.seesServerDisks() != sawDisks &&
        transmissionEngine() != nullptr)
        refreshTorrentsPartial();
}

QVariantMap App::freeSpaceFor(const QString &savePath) const
{
    const FreeSpaceProbe::Answer answer = m_freeSpace.answer(savePath);
    QString source = QStringLiteral("unknown");
    if (answer.source == FreeSpaceProbe::Source::Default)
        source = QStringLiteral("default");
    else if (answer.source == FreeSpaceProbe::Source::Local)
        source = QStringLiteral("local");
    return {
        {QStringLiteral("source"), source},
        {QStringLiteral("bytesFree"), answer.bytesFree},
        {QStringLiteral("bytesTotal"), answer.bytesTotal},
        {QStringLiteral("where"), answer.where},
        {QStringLiteral("defaultFree"), m_engine->globalState()->freeSpaceOnDisk()},
        // DECISIONS C17 D8–D9: the driver, where this machine reads it.
        {QStringLiteral("fileSystem"), answer.fileSystem},
        {QStringLiteral("allocatesInFull"), FileSystems::allocatesInFull(answer.fileSystem)},
        {QStringLiteral("fat32"), FileSystems::isFat32(answer.fileSystem)},
    };
}

QString App::serverHostPortText() const
{
    return hostPort(m_server.url);
}

QString App::errorReasonText(const QString &text)
{
    // A client error reads "network: GET sync/maindata: Connection refused": the kind, the
    // request that failed, then the reason. Fig. 21's notice and Fig. 23's banner both print
    // only the reason ("connection refused"), so everything before the last ": " goes.
    QString reason = text;
    const qsizetype colon = reason.lastIndexOf(QStringLiteral(": "));
    if (colon >= 0)
        reason = reason.mid(colon + 2);
    if (!reason.isEmpty())
        reason.replace(0, 1, reason.at(0).toLower());
    return reason;
}

QString App::lostReasonText(const QString &lastError) const
{
    // GlobalState keeps only ApiError::toString(), which starts with the kind's name.
    if (isCertificateError(lastError))
        return certificateRefusedText(m_server.certificateSha256);
    const bool unauthorized = lastError.startsWith(QLatin1String("unauthorized"));
    const bool forbidden = lastError.startsWith(QLatin1String("forbidden"));
    if (unauthorized || forbidden) {
        const ApiError error(forbidden ? ApiError::Kind::Forbidden : ApiError::Kind::Unauthorized,
                             lastError);
        const QString words = credentialRefusedText(error, m_server.authMode);
        if (!words.isEmpty())
            return words;
    }
    return errorReasonText(lastError);
}

QString App::serverLostReasonText(const ApiError &error)
{
    const QString reason = errorReasonText(error.message());
    return reason.isEmpty() ? errorReasonText(error.toString()) : reason;
}

void App::onNotifierActionInvoked(const QString &eventClass,
                                  const QString &subjectId,
                                  const QString &actionKey)
{
    // Board 54 W5: "Torrent added" shows the torrent as Download complete's "show" does.
    if (eventClass == QStringLiteral("errored") || eventClass == QStringLiteral("added")) {
        if (actionKey == QStringLiteral("show"))
            Q_EMIT showTorrentRequested(subjectId);
        return;
    }

    if (eventClass == QStringLiteral("completed")) {
        if (actionKey == QStringLiteral("open-folder")) {
            const QString path = m_completedContentPaths.value(subjectId);
            if (!path.isEmpty() && !m_xdg.isNull())
                m_xdg->showInFileManager(path);
        } else if (actionKey == QStringLiteral("show")) {
            Q_EMIT showTorrentRequested(subjectId);
        }
        return;
    }

    if (eventClass == QStringLiteral("server") || eventClass == QStringLiteral("disk")) {
        if (actionKey == QStringLiteral("settings"))
            Q_EMIT openSettings();
        return;
    }

    // Board 42 E2: the move's notice shows the window on the job.
    if (eventClass == QStringLiteral("move")) {
        Q_EMIT raiseRequested();
        Q_EMIT moveShowRequested();
        return;
    }

    // #146: a creation's notice brings the window back on its band; C36 M9's speed notice too.
    if (eventClass == QStringLiteral("create") || eventClass == QStringLiteral("speed")) {
        Q_EMIT raiseRequested();
        return;
    }

    // #24 T8: the weekly recap opens the console on the week it told.
    if (eventClass == QStringLiteral("recap") && actionKey == QStringLiteral("console"))
        Q_EMIT showConsoleRequested(QStringLiteral("7d"));
}

void App::notifyAdded(const QString &hash)
{
    loadNotificationToggles();
    if (hash.isEmpty() || m_notifier.isNull() || !m_notifyAddedEnabled)
        return;
    if (m_addedNoticesWaiting.contains(hash) || sendAddedNotice(hash))
        return;
    m_addedNoticesWaiting.insert(hash, QDeadlineTimer(m_addedNoticeWait));
}

bool App::sendAddedNotice(const QString &hash)
{
    const TorrentModel *torrents = m_engine->torrents();
    if (torrents->indexOfHash(hash) < 0)
        return false;
    const Torrent &t = torrents->torrent(hash);
    // A magnet before its metadata has no size yet: left out, never "0 B".
    const QString sizeText = t.size > 0 ? Format::size(t.size) : QString();
    m_notifier->notifyAdded(hash, t.name, sizeText, t.category);
    return true;
}

void App::flushAddedNotices()
{
    if (m_addedNoticesWaiting.isEmpty())
        return;
    if (m_notifier.isNull() || !m_notifyAddedEnabled) {
        m_addedNoticesWaiting.clear();
        return;
    }
    for (auto it = m_addedNoticesWaiting.begin(); it != m_addedNoticesWaiting.end();) {
        if (it.value().hasExpired() || sendAddedNotice(it.key()))
            it = m_addedNoticesWaiting.erase(it);
        else
            ++it;
    }
}

void App::checkWeeklyRecap()
{
    if (m_notifier.isNull() || m_demoMode)
        return;
    loadNotificationToggles();
    if (!m_notifyWeeklyEnabled)
        return;
    const QDateTime now = m_recapClock ? m_recapClock() : QDateTime::currentDateTime();
    // Dev only: one recap as soon as there is something to tell, whatever the day.
    const bool forced = !m_recapForced && !env("OMASEED_RECAP_DUE").isEmpty();
    if (!forced && !WeeklyRecap::due(now, m_weeklyRecapSent))
        return;
    if (m_ledger->start() == 0)
        return; // nothing polled yet in this run or any before it

    const TorrentModel *torrents = m_engine->torrents();
    QList<const Torrent *> library;
    library.reserve(torrents->count());
    for (int i = 0; i < torrents->count(); ++i)
        library.append(&torrents->torrentAt(i));
    const GlobalState *state = m_engine->globalState();
    // The console's all time: an engine that keeps none has what the ledger booked (#396).
    const SeedLedger::Totals own =
        m_features.allTimeTotals
            ? SeedLedger::Totals{state->allTimeUpload(), state->allTimeDownload()}
            : m_ledger->totals();
    // What is still buffered counts too: the ledger's queries add it.
    const WeeklyRecap recap = WeeklyRecap::compute(
        *m_ledger, library, now.date(), own.up, own.down, m_console->rareSeeds());
    if (forced) {
        m_recapForced = true;
    } else {
        // Asked once a Sunday: a week that gave nothing is not asked again until the next.
        m_weeklyRecapSent = now.date();
        saveNotificationToggles();
    }
    if (recap.worthSending())
        m_notifier->notifyWeeklyRecap(m_server.id, recap.summary(), recap.body());
}

// --- end T4.7 ----------------------------------------------------------------------------------

// --- T4.4: palettes ------------------------------------------------------------------------

namespace {

/// The jump palette's query, read once for the whole library (#314: it was split with a regex
/// and lowered for every torrent, and every torrent's tracker URL parsed, on each keystroke).
struct JumpQuery
{
    /// Its whitespace-separated words, lowered.
    QStringList words;
    /// The query as a hash prefix (lowered hex, one word), or "" when it can't be one.
    QString hexPrefix;
    /// Each tracker URL's host, as torrents share a handful of them.
    mutable QHash<QString, QString> hosts;

    explicit JumpQuery(const QString &query)
    {
        static const QRegularExpression spaces(QStringLiteral("\\s+"));
        words = query.toLower().split(spaces, Qt::SkipEmptyParts);
        // A hash is 40 (v1) or 64 (v2) hex characters, so a subsequence match on it is almost
        // free: "fed" finds an f, then an e, then a d somewhere in nearly every hash in the
        // library (spec §4 Fig. 12 promises "also matches hash", not "matches noise"). Only a
        // prefix counts, which is how a hash is ever typed or pasted-and-trimmed.
        const QString word = query.trimmed().toLower();
        const bool hex = !word.isEmpty() && std::all_of(word.cbegin(), word.cend(), [](QChar ch) {
            return (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ||
                   (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'));
        });
        if (hex)
            hexPrefix = word;
    }

    /// The same rule as `Kit/Fuzzy.qml`'s `match()`, here because the jump palette searches
    /// the whole library (App.torrents), not something a QML delegate can hand a JS array of
    /// in one binding: every word is either a substring of `text` or hits it as a
    /// subsequence, case-insensitive.
    bool matches(const QString &text) const
    {
        const QString haystack = text.toLower();
        for (const QString &word : words) {
            if (haystack.contains(word))
                continue;
            qsizetype at = 0;
            for (const QChar ch : word) {
                at = haystack.indexOf(ch, at);
                if (at < 0)
                    return false;
                ++at;
            }
        }
        return true;
    }

    bool hashStartsWith(const QString &hash) const
    {
        return !hexPrefix.isEmpty() && !hash.isEmpty() && hash.toLower().startsWith(hexPrefix);
    }

    /// The jump palette's whole per-torrent test: name and tracker fuzzy, hash by prefix.
    bool matches(const Torrent &torrent) const
    {
        if (matches(torrent.name) || hashStartsWith(torrent.infohashV1) ||
            hashStartsWith(torrent.infohashV2))
            return true;
        auto host = hosts.constFind(torrent.tracker);
        if (host == hosts.cend())
            host = hosts.insert(torrent.tracker, torrent.trackerHostKey());
        return matches(*host);
    }
};

} // namespace

QVariantList App::jumpMatches(const QString &query, int limit) const
{
    QVariantList rows;
    const JumpQuery jump(query);
    const TorrentModel *model = m_engine->torrents();
    for (int i = 0; i < model->count() && rows.size() < limit; ++i) {
        const Torrent &torrent = model->torrentAt(i);
        if (!jump.matches(torrent))
            continue;

        const QString category =
            torrent.category.isEmpty() ? QStringLiteral("none") : torrent.category;
        const QString third = torrent.progress >= 1.0
                                  ? QStringLiteral("ratio %1").arg(Format::ratio(torrent.ratio))
                                  : Format::percent(torrent.progress);
        QVariantMap row;
        row.insert(QStringLiteral("key"), torrent.hash);
        row.insert(QStringLiteral("title"), torrent.name);
        row.insert(QStringLiteral("meta"), torrent.stateText());
        row.insert(QStringLiteral("detail"),
                   QStringLiteral("%1 · %2 · %3").arg(category, Format::size(torrent.size), third));
        rows.append(row);
    }
    return rows;
}

int App::jumpMatchCount(const QString &query) const
{
    const JumpQuery jump(query);
    const TorrentModel *model = m_engine->torrents();
    int total = 0;
    for (int i = 0; i < model->count(); ++i) {
        if (jump.matches(model->torrentAt(i)))
            ++total;
    }
    return total;
}

void App::createCategory(const QString &name)
{
    if (name.isEmpty())
        return;
    if (m_demoMode || !m_hasServer) {
        qInfo().noquote() << QStringLiteral("demo: create category %1").arg(name);
        return;
    }
    m_client->createCategory(name)->then(this, [name](const Result<Done> &result) {
        if (result.isError())
            qWarning().noquote() << QStringLiteral("create category %1 failed: %2")
                                        .arg(name, result.error().toString());
    });
}

void App::createAndApplyCategory(const QStringList &hashes, const QString &name)
{
    if (name.isEmpty())
        return;
    if (m_demoMode || !m_hasServer) {
        qInfo().noquote() << QStringLiteral("demo: create category %1 on %2 torrents")
                                 .arg(name)
                                 .arg(hashes.size());
        return;
    }
    m_client->createCategory(name)->then(this, [this, hashes, name](const Result<Done> &result) {
        // 409 is "it exists already", which is what the set needs anyway.
        if (result.isError() && result.error().kind() != ApiError::Kind::Conflict) {
            reportActionResult(QStringLiteral("category"), result);
            return;
        }
        if (hashes.isEmpty() || !m_hasServer)
            return;
        // DECISIONS C43 Y2: a line per torrent at the OK (sendCategory).
        sendCategory(hashes,
                     name,
                     m_features.categoriesAreLabels
                         ? tableAnswer(QStringLiteral("label"), hashes, name.trimmed().toLower())
                         : tableAnswer(QStringLiteral("category"), hashes, name));
    });
}

void App::applyCategory(const QStringList &hashes, const QString &name)
{
    if (hashes.isEmpty())
        return;
    if (m_demoMode || !m_hasServer) {
        qInfo().noquote()
            << QStringLiteral("demo: set category %1 on %2 torrents").arg(name).arg(hashes.size());
        return;
    }
    // DECISIONS C43 Y2: a line per torrent at the OK (sendCategory).
    sendCategory(hashes, name, [name](const Result<Done> &result) {
        if (result.isError())
            qWarning().noquote() << QStringLiteral("set category %1 failed: %2")
                                        .arg(name, result.error().toString());
    });
}

void App::createTag(const QString &name)
{
    if (name.isEmpty())
        return;
    if (m_demoMode || !m_hasServer) {
        qInfo().noquote() << QStringLiteral("demo: create tag %1").arg(name);
        return;
    }
    m_client->createTags({name})->then(this, [name](const Result<Done> &result) {
        if (result.isError())
            qWarning().noquote()
                << QStringLiteral("create tag %1 failed: %2").arg(name, result.error().toString());
    });
}

void App::applyTags(const QStringList &hashes, const QStringList &added, const QStringList &removed)
{
    if (hashes.isEmpty() || (added.isEmpty() && removed.isEmpty()))
        return;
    if (m_demoMode || !m_hasServer) {
        qInfo().noquote() << QStringLiteral("demo: +%1 tags -%2 tags on %3 torrents")
                                 .arg(added.size())
                                 .arg(removed.size())
                                 .arg(hashes.size());
        return;
    }
    // DECISIONS C43 Y3: both at once are one line per torrent (sendTags).
    sendTags(
        hashes,
        added,
        removed,
        [](const Result<Done> &result) {
            if (result.isError())
                qWarning().noquote()
                    << QStringLiteral("add tags failed: %1").arg(result.error().toString());
        },
        [](const Result<Done> &result) {
            if (result.isError())
                qWarning().noquote()
                    << QStringLiteral("remove tags failed: %1").arg(result.error().toString());
        });
}

QStringList App::tagsOf(const QString &hash) const
{
    const TorrentModel *model = m_engine->torrents();
    if (hash.isEmpty() || model->indexOfHash(hash) < 0)
        return {};
    const QStringList tags = model->torrent(hash).tags;
    QStringList trimmed;
    trimmed.reserve(tags.size());
    for (const QString &tag : tags) {
        const QString value = tag.trimmed();
        if (!value.isEmpty())
            trimmed.append(value);
    }
    return trimmed;
}

QString App::tableStateKey() const
{
    if (m_demoMode)
        return QStringLiteral("demo");
    if (!m_hasServer || m_server.id.isEmpty())
        return QString();
    return m_server.id;
}

void App::saveTableState(const QString &key, const QVariantMap &state)
{
    if (key.isEmpty())
        return;
    // DECISIONS C49 LY7 a: the columns, their order and widths and the details' sizes are the
    // layout's, one for every server; a server keeps its sort and its folds. #288 build call
    // 6: the keys that held them before v0.27 are never written from v0.28.0 (only the
    // migration reads them), and this server's entry, rewritten whole, loses them.
    QJsonObject entry = QJsonObject::fromVariantMap(state);
    for (const char *old :
         {"columns", "columnOrder", "columnWidths", "detailsWidth", "detailsHeight"})
        entry.remove(QLatin1String(old));
    QJsonObject section = stateSection(QStringLiteral("tables"));
    section.insert(key, entry);
    writeStateSection(QStringLiteral("tables"), section);
}

QVariantMap App::tableState(const QString &key) const
{
    if (key.isEmpty())
        return {};
    const QJsonObject section = stateSection(QStringLiteral("tables"));
    return section.value(key).toObject().toVariantMap();
}

QStringList App::recentCommands() const
{
    const QJsonArray ids =
        stateSection(QStringLiteral("commands")).value(QStringLiteral("recent")).toArray();
    QStringList recent;
    for (const QJsonValue &id : ids) {
        if (id.isString() && !id.toString().isEmpty() && recent.size() < kRecentCommands)
            recent.append(id.toString());
    }
    return recent;
}

void App::noteCommandRun(const QString &id)
{
    if (id.isEmpty())
        return;
    QStringList recent = recentCommands();
    recent.removeAll(id);
    recent.prepend(id);
    while (recent.size() > kRecentCommands)
        recent.removeLast();
    QJsonObject section = stateSection(QStringLiteral("commands"));
    section.insert(QStringLiteral("recent"), QJsonArray::fromStringList(recent));
    writeStateSection(QStringLiteral("commands"), section);
}

// --- end T4.4 --------------------------------------------------------------------------------
// --- T4.2: add flow -----------------------------------------------------------------------------
// The add sheet's whole server-facing half (spec §3 Fig. 5 and Fig. 10). Parsing is local and
// never blocks the GUI thread for a .torrent; the add goes through the engine's addUrls / addFile;
// the duplicate test reads the model that is already in memory.

namespace {

/// The last path segment of an http(s) URL, percent-decoded: what Fig. 5's subtitle shows for
/// a URL, since nothing is parsed for one until the server has fetched it.
QString urlDisplayName(const QString &text)
{
    const QUrl url(text);
    const QString path = url.path();
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    const QString last = slash >= 0 ? path.mid(slash + 1) : path;
    return last.isEmpty() ? url.host() : QUrl::fromPercentEncoding(last.toUtf8());
}

ContentLayout contentLayoutFrom(const QString &name)
{
    if (name == QLatin1String("Subfolder"))
        return ContentLayout::Subfolder;
    if (name == QLatin1String("NoSubfolder"))
        return ContentLayout::NoSubfolder;
    return ContentLayout::Original;
}

} // namespace

namespace {

/// DECISIONS C47 I15: the facts About this torrent shows that every source knows: the trackers
/// (their count, and each host once, in order) and the hash (its kind, and the one shown: v1,
/// else v2). `hasV1` says whether the torrent has v1 metadata, which a v2-only one lacks even
/// with an SHA-1 of its info bytes.
QVariantMap aboutBasics(const QStringList &trackers,
                        const QString &infoHashV1,
                        const QString &infoHashV2,
                        bool hasV1)
{
    QStringList hosts;
    for (const QString &tracker : trackers) {
        const QString host = QUrl(tracker).host();
        const QString shown = host.isEmpty() ? tracker : host;
        if (!shown.isEmpty() && !hosts.contains(shown))
            hosts.append(shown);
    }
    const bool hasV2 = !infoHashV2.isEmpty();
    const QString kind = !hasV2  ? QStringLiteral("v1")
                         : hasV1 ? QStringLiteral("hybrid")
                                 : QStringLiteral("v2");
    return QVariantMap{
        {QStringLiteral("trackers"), hosts},
        {QStringLiteral("trackerCount"), int(trackers.size())},
        {QStringLiteral("hashKind"), kind},
        {QStringLiteral("infoHash"), hasV1 || !hasV2 ? infoHashV1 : infoHashV2},
    };
}

/// The pieces row's facts: "1 624 × 8 MiB" (Format::pieceLayout, as details says it).
void addAboutPieces(QVariantMap &about, qint64 pieceCount, qint64 pieceLength)
{
    if (pieceCount <= 0 || pieceLength <= 0)
        return;
    about[QStringLiteral("pieceCount")] = pieceCount;
    about[QStringLiteral("pieceLength")] = pieceLength;
    about[QStringLiteral("piecesText")] = Format::pieceLayout(int(pieceCount), pieceLength);
}

} // namespace

QVariantMap App::parseAddable(const QString &textIn)
{
    const QString text = textIn.trimmed();

    QVariantMap map{
        {QStringLiteral("kind"), QStringLiteral("none")},
        {QStringLiteral("valid"), false},
        {QStringLiteral("pending"), false},
        {QStringLiteral("name"), QString()},
        {QStringLiteral("sizeText"), QString()},
        {QStringLiteral("infoHashV1"), QString()},
        {QStringLiteral("infoHashV2"), QString()},
        {QStringLiteral("value"), text},
        {QStringLiteral("token"), QString()},
        {QStringLiteral("error"), QString()},
    };
    if (text.isEmpty())
        return map;

    const integration::Addable addable =
        integration::Xdg::parseAddable(text, integration::Xdg::BareHash::Take);
    switch (addable.kind) {
    case integration::Addable::Kind::Magnet:
    case integration::Addable::Kind::InfoHash: {
        // #147: a bare info hash is added as the magnet it stands for, and says so.
        const bool bareHash = addable.kind == integration::Addable::Kind::InfoHash;
        const MagnetLink link =
            bareHash ? MagnetLink::fromInfoHash(addable.value) : MagnetLink::parse(addable.value);
        map[QStringLiteral("kind")] = QStringLiteral("magnet");
        map[QStringLiteral("value")] = bareHash ? link.toString() : addable.value;
        map[QStringLiteral("bareHash")] = bareHash;
        if (!link.isValid()) {
            map[QStringLiteral("error")] = tr("this magnet link carries no info hash");
            return map;
        }
        map[QStringLiteral("valid")] = true;
        map[QStringLiteral("infoHashV1")] = link.infoHashV1;
        map[QStringLiteral("infoHashV2")] = link.infoHashV2;
        // Nothing but a v2 hash names it with that hash.
        map[QStringLiteral("name")] = !link.displayName.isEmpty()  ? link.displayName
                                      : !link.infoHashV1.isEmpty() ? link.infoHashV1
                                                                   : link.infoHashV2;
        if (link.exactLength > 0) {
            map[QStringLiteral("sizeText")] = Format::size(link.exactLength);
            map[QStringLiteral("totalSize")] = link.exactLength;
        }
        map[QStringLiteral("trackers")] = link.trackers;
        map[QStringLiteral("isPrivate")] = false;
        // DECISIONS C47 I15: a magnet's About is its link's trackers and hash until the list
        // arrives; whether it is private is not known yet, so that row is left out.
        map[QStringLiteral("about")] = aboutBasics(
            link.trackers, link.infoHashV1, link.infoHashV2, !link.infoHashV1.isEmpty());
        return map;
    }
    case integration::Addable::Kind::HttpUrl:
        map[QStringLiteral("kind")] = QStringLiteral("url");
        map[QStringLiteral("valid")] = true;
        map[QStringLiteral("value")] = addable.value;
        map[QStringLiteral("name")] = urlDisplayName(addable.value);
        return map;
    case integration::Addable::Kind::TorrentFile: {
        const QString token =
            QStringLiteral("file-%1").arg(++m_nextAddableToken, 4, 10, QLatin1Char('0'));
        map[QStringLiteral("kind")] = QStringLiteral("file");
        map[QStringLiteral("value")] = addable.value;
        map[QStringLiteral("token")] = token;
        map[QStringLiteral("pending")] = true;
        map[QStringLiteral("name")] = QFileInfo(addable.value).fileName();
        // Read and parsed off the GUI thread; a file that cannot be read comes back through
        // addableParsed with its error, like one that does not parse.
        parseTorrentInBackground(
            token, QFileInfo(addable.value).fileName(), addable.value, addable.value, QByteArray());
        return map;
    }
    case integration::Addable::Kind::None:
        break;
    }

    map[QStringLiteral("error")] = tr("not a magnet link, a URL or a .torrent file");
    return map;
}

QVariantMap App::torrentFileMap(const QString &token,
                                const QString &fileName,
                                const QString &value,
                                const TorrentFile &parsed,
                                const QString &error)
{
    QVariantMap map{
        {QStringLiteral("kind"), QStringLiteral("file")},
        {QStringLiteral("valid"), false},
        {QStringLiteral("pending"), false},
        {QStringLiteral("name"), fileName},
        {QStringLiteral("sizeText"), QString()},
        {QStringLiteral("infoHashV1"), QString()},
        {QStringLiteral("infoHashV2"), QString()},
        {QStringLiteral("value"), value},
        {QStringLiteral("token"), token},
        {QStringLiteral("error"), QString()},
        {QStringLiteral("fileCount"), 0},
    };

    if (!parsed.isValid()) {
        map[QStringLiteral("error")] = error.isEmpty() ? tr("this file is not a .torrent") : error;
        return map;
    }
    map[QStringLiteral("valid")] = true;
    map[QStringLiteral("name")] = parsed.name;
    map[QStringLiteral("sizeText")] = Format::size(parsed.totalSize);
    map[QStringLiteral("totalSize")] = parsed.totalSize;
    map[QStringLiteral("trackers")] = parsed.trackers();
    map[QStringLiteral("isPrivate")] = parsed.isPrivate;
    map[QStringLiteral("infoHashV1")] = parsed.infoHashV1;
    map[QStringLiteral("infoHashV2")] = parsed.infoHashV2;
    // Its v1 hash above is only the info's SHA-1, which finds nothing.
    map[QStringLiteral("v2Only")] = parsed.isV2Only();
    map[QStringLiteral("fileCount")] = int(parsed.files.size());
    // DECISIONS C57 AX11: a batch row marks "a program inside" when AX2 would speak, every
    // file ticked as the add window opens them (AX4).
    map[QStringLiteral("programInside")] =
        ProgramCheck::check(
            parsed.files, FileKinds::classify(parsed.files), QList<bool>(parsed.files.size(), true))
            .speaks;

    // DECISIONS C47 I15: everything a .torrent says about itself. A fact it leaves out has no
    // key (its row is left out); the comment is always there, empty for "none".
    QVariantMap about =
        aboutBasics(parsed.trackers(), parsed.infoHashV1, parsed.infoHashV2, parsed.hasV1());
    about[QStringLiteral("isPrivate")] = parsed.isPrivate;
    if (!parsed.createdBy.isEmpty())
        about[QStringLiteral("createdBy")] = parsed.createdBy;
    if (parsed.creationDate > 0) {
        about[QStringLiteral("creationDate")] = parsed.creationDate;
        about[QStringLiteral("createdOn")] =
            Format::relativeTime(QDateTime::fromSecsSinceEpoch(parsed.creationDate));
    }
    about[QStringLiteral("comment")] = parsed.comment;
    addAboutPieces(about, parsed.pieceCount, parsed.pieceLength);
    map[QStringLiteral("about")] = about;
    return map;
}

namespace {

/// Bigger than any real .torrent (qBittorrent itself refuses past 100 MiB); a guard against
/// reading a huge file someone named `.torrent` into memory.
constexpr qint64 kMaxTorrentFileBytes = 100 * 1024 * 1024;

/// How many parsed .torrent files are kept once no sheet holds them.
constexpr int kMaxPendingTorrentFiles = 64;

std::atomic<QThread *> s_lastTorrentParseThread{nullptr};

} // namespace

void App::rememberTorrentFile(const QString &token, const PendingTorrentFile &file)
{
    m_pendingTorrentFiles.insert(token, file);
    m_pendingTorrentOrder.removeAll(token);
    m_pendingTorrentOrder.append(token);
    trimTorrentFiles();
}

void App::holdTorrentFiles(AddFilesModel *files, const QStringList &tokens)
{
    const qsizetype held = m_heldTorrentFiles.value(files).size();
    m_heldTorrentFiles.insert(files, QSet<QString>(tokens.cbegin(), tokens.cend()));
    if (tokens.size() < held)
        trimTorrentFiles();
}

void App::trimTorrentFiles()
{
    // Every parse (typed, dropped, picked, then abandoned) used to stay for the life of the
    // process. Only the most recent ones do, and what an open sheet holds: a batch of several
    // hundred lost its first ones (#390).
    qsizetype loose = 0;
    for (qsizetype i = m_pendingTorrentOrder.size() - 1; i >= 0; --i) {
        const QString token = m_pendingTorrentOrder.at(i);
        const bool held =
            std::any_of(m_heldTorrentFiles.cbegin(),
                        m_heldTorrentFiles.cend(),
                        [&token](const QSet<QString> &of) { return of.contains(token); });
        if (!held && ++loose > kMaxPendingTorrentFiles) {
            m_pendingTorrentFiles.remove(token);
            m_pendingTorrentOrder.removeAt(i);
        }
    }
}

void App::forgetTorrentFile(const QString &token)
{
    m_pendingTorrentFiles.remove(token);
    m_pendingTorrentOrder.removeAll(token);
}

int App::pendingTorrentFileCount() const
{
    return m_pendingTorrentFiles.size();
}

QThread *App::lastTorrentParseThread()
{
    return s_lastTorrentParseThread.load();
}

void App::parseTorrentInBackground(const QString &token,
                                   const QString &fileName,
                                   const QString &value,
                                   const QString &path,
                                   const QByteArray &bytesIn)
{
    // Reading, bencode and the SHA-1/SHA-256 of the info dict all run on the pool (plan §4
    // T4.2). QThreadPool rather than QtConcurrent so omaseed-app keeps its current link line.
    // The worker touches nothing of App's: it hops back through the application object,
    // which outlives every App, and only there is the QPointer to App read.
    QPointer<App> self(this);
    QThreadPool::globalInstance()->start([self, token, fileName, value, path, bytesIn]() {
        QByteArray bytes = bytesIn;
        QString error;
        TorrentFile parsed;
        if (!path.isEmpty()) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                error = tr("cannot read %1").arg(path);
            else if (file.size() > kMaxTorrentFileBytes)
                error = tr("%1 is too large to be a .torrent").arg(path);
            else
                bytes = file.readAll();
        }
        if (error.isEmpty())
            parsed = TorrentFile::parse(bytes, &error);
        s_lastTorrentParseThread.store(QThread::currentThread());

        QCoreApplication *application = QCoreApplication::instance();
        if (!application)
            return;
        QMetaObject::invokeMethod(
            application,
            [self, token, fileName, value, bytes, parsed, error]() {
                if (self.isNull())
                    return;
                const QVariantMap map = torrentFileMap(token, fileName, value, parsed, error);
                if (parsed.isValid())
                    self->rememberTorrentFile(token,
                                              PendingTorrentFile{fileName,
                                                                 bytes,
                                                                 parsed.files,
                                                                 parsed.torrentId(),
                                                                 parsed.name,
                                                                 parsed.multiFile,
                                                                 parsed.pieceLength,
                                                                 parsed.numbers});
                Q_EMIT self->addableParsed(map);
            },
            Qt::QueuedConnection);
    });
}

void App::pickTorrentFile()
{
    // The portal's chooser, not a widget window of ours: main() selects Qt's
    // xdgdesktopportal platform theme, which serves QFileDialog's static pickers.
    QFileDialog::getOpenFileContent(
        tr("Torrent files (*.torrent);;All files (*)"),
        [this](const QString &fileName, const QByteArray &bytes) {
            if (fileName.isEmpty())
                return; // cancelled
            const QString token =
                QStringLiteral("file-%1").arg(++m_nextAddableToken, 4, 10, QLatin1Char('0'));
            parseTorrentInBackground(token, fileName, fileName, QString(), bytes);
        });
}

QStringList App::pickTorrentFiles()
{
    QFileDialog dialog(
        nullptr, tr("Choose torrents"), QString(), tr("Torrent files (*.torrent);;All files (*)"));
    dialog.setFileMode(QFileDialog::ExistingFiles);
    return runPicker(dialog, m_dialogParent);
}

QStringList App::splitAddables(const QString &text) const
{
    // A magnet glued to the one before it ("…&dn=a" + "magnet:?xt=…") starts a new one.
    static const QRegularExpression glued(QStringLiteral("(?<=\\S)(?=magnet:\\?)"),
                                          QRegularExpression::CaseInsensitiveOption);
    QString spaced = text;
    spaced.replace(glued, QStringLiteral(" "));
    QStringList sources;
    for (const integration::Addable &addable :
         integration::Xdg::parseAddableList(spaced, integration::Xdg::BareHash::Take))
        sources.append(addable.value);
    return sources;
}

QVariantMap App::findDuplicate(const QString &hashV1, const QString &hashV2) const
{
    const auto lower = [](const QString &hash) { return hash.trimmed().toLower(); };
    const QString v1 = lower(hashV1);
    const QString v2 = lower(hashV2);
    if (v1.isEmpty() && v2.isEmpty())
        return QVariantMap();

    TorrentModel *model = torrents();
    for (const QString &candidate : {v1, v2}) {
        if (!candidate.isEmpty() && model->indexOfHash(candidate) >= 0)
            return torrentRow(candidate);
    }
    // A torrent with a v2 hash is keyed by that hash cut to 40 characters, not by its v1 hash,
    // so anything the key misses is looked up in the rows' own infohash fields.
    const QString id = TorrentFile::torrentIdFor(v1, v2);
    if (model->indexOfHash(id) >= 0)
        return torrentRow(id);
    // Read from the rows themselves: a batch asks this for every torrent it holds each time one
    // of them is read, and a role at a time held the window for seconds (#390).
    const auto is = [](const QString &a, const QString &b) {
        return !b.isEmpty() && a.size() == b.size() && a.compare(b, Qt::CaseInsensitive) == 0;
    };
    for (int row = 0; row < model->count(); ++row) {
        const Torrent &torrent = model->torrentAt(row);
        if (is(torrent.infohashV1, v1) || is(torrent.infohashV2, v1) ||
            is(torrent.infohashV1, v2) || is(torrent.infohashV2, v2))
            return torrentRow(torrent.hash);
    }
    return QVariantMap();
}

AddOptions App::addOptionsFrom(const QVariantMap &request) const
{
    AddOptions options;

    const QString category = request.value(QStringLiteral("category")).toString();
    if (!category.isEmpty())
        options.category = category;

    const QStringList tags = request.value(QStringLiteral("tags")).toStringList();
    if (!tags.isEmpty())
        options.tags = tags;

    const QString savePath = request.value(QStringLiteral("savePath")).toString();
    if (!savePath.isEmpty())
        options.savePath = savePath;

    if (request.contains(QStringLiteral("autoTMM")))
        options.autoManagement = request.value(QStringLiteral("autoTMM")).toBool();

    if (request.value(QStringLiteral("stopped")).toBool())
        options.stopped = true;
    if (request.value(QStringLiteral("skipChecking")).toBool())
        options.skipChecking = true; // the engine spells it for its version (seedMode, 2.16)
    if (request.value(QStringLiteral("sequentialDownload")).toBool())
        options.sequentialDownload = true;

    const QString layout = request.value(QStringLiteral("contentLayout")).toString();
    if (!layout.isEmpty())
        options.contentLayout = contentLayoutFrom(layout);

    const qint64 upLimitKb = request.value(QStringLiteral("upLimitKb")).toLongLong();
    if (upLimitKb > 0)
        options.upLimit = upLimitKb * 1024;
    const qint64 dlLimitKb = request.value(QStringLiteral("dlLimitKb")).toLongLong();
    if (dlLimitKb > 0)
        options.dlLimit = dlLimitKb * 1024;

    const QString rename = request.value(QStringLiteral("rename")).toString().trimmed();
    if (!rename.isEmpty() && rename != request.value(QStringLiteral("name")).toString())
        options.rename = rename;

    if (request.value(QStringLiteral("firstLastPiecePrio")).toBool())
        options.firstLastPiece = true;

    // DECISIONS C26 SR9: a search result's link to a .torrent is fetched through its plugin.
    const QString downloader = request.value(QStringLiteral("downloader")).toString();
    if (!downloader.isEmpty() &&
        request.value(QStringLiteral("kind")).toString() == QLatin1String("url"))
        options.downloader = downloader;

    // DECISIONS C47 I9: past the server's temp folder, or (Deluge) through it to Save to.
    applyTempFolder(options, request);
    return options;
}

namespace {

/// `request` with what goes on after its add in the engine's own numbers (#386, DECISIONS C73):
/// its file choices and the file its renames start from. The sheet leaves the padding out.
QVariantMap inEngineNumbers(QVariantMap request, const FileNumbers &numbers)
{
    if (!numbers.padded())
        return request;
    const QString choices = QStringLiteral("filePriorities");
    if (request.contains(choices))
        request[choices] = numbers.toListed(request.value(choices).toList());
    QVariantMap anchor = request.value(QStringLiteral("renameAnchor")).toMap();
    if (!anchor.isEmpty()) {
        const QString index = QStringLiteral("index");
        anchor[index] = numbers.toListed(anchor.value(index).toInt());
        request[QStringLiteral("renameAnchor")] = anchor;
    }
    return request;
}

} // namespace

void App::addTorrent(const QVariantMap &request)
{
    if (request.contains(QStringLiteral("items"))) {
        addBatch(request);
        return;
    }
    // #146 (C27 CR9): the site's copy replaces the torrent made here, which goes first, its
    // files kept.
    const QString replaceHash = request.value(QStringLiteral("replaceHash")).toString();
    if (!replaceHash.isEmpty() && !m_demoMode && m_hasServer) {
        QVariantMap next = request;
        next.remove(QStringLiteral("replaceHash"));
        m_client->remove({replaceHash}, false)
            ->then(this, [this, next](const Result<Done> &result) {
                if (result.isError()) {
                    failAdd(result.error(), next);
                    return;
                }
                addTorrent(next);
            });
        return;
    }
    const QString kind = request.value(QStringLiteral("kind")).toString();
    const QString value = request.value(QStringLiteral("value")).toString();
    const QString token = request.value(QStringLiteral("token")).toString();
    // The key the new row will have in maindata, which is what the cursor and QML look for.
    const QString hash =
        TorrentFile::torrentIdFor(request.value(QStringLiteral("infoHashV1")).toString(),
                                  request.value(QStringLiteral("infoHashV2")).toString());

    if (kind != QLatin1String("magnet") && kind != QLatin1String("url") &&
        kind != QLatin1String("file")) {
        finishAdd(request, false, tr("nothing to add"), QString());
        return;
    }

    // A parsed .torrent, or a magnet or link whose metadata the lookup brought (docs/29 F2):
    // the sheet then has a file list, its choices and its renames.
    const bool isFile = kind == QLatin1String("file");
    const bool hasList = !token.isEmpty();

    // #67: the sheet refused such a name when it was typed, but Save to may have changed
    // since. qBittorrent would replace the file without a word (#64).
    if (hasList) {
        const QString taken = addRenameTaken(request);
        if (!taken.isEmpty()) {
            finishAdd(request, false, tr("%1 already exists on disk").arg(taken), QString());
            return;
        }
    }

    if (m_demoMode) {
        qInfo().noquote() << QStringLiteral("demo: would add %1 (%2)").arg(value, kind);
        finishAdd(request, true, QString(), hash);
        noticeAdds(request, {hash});
        return;
    }
    if (!m_hasServer) {
        finishAdd(request, false, tr("no server is configured"), QString());
        return;
    }

    if (!isFile && !hasList && holdAddForLookup(request))
        return;

    AddOptions options = addOptionsFrom(request);

    const QVariantList filePriorities =
        hasList ? request.value(QStringLiteral("filePriorities")).toList() : QVariantList();
    const bool customised = !AddFilesModel::priorityGroups(filePriorities).isEmpty();
    // M18: the Web API's add takes no per-file names; they go on afterwards, stopped.
    const QVariantList renames =
        hasList ? request.value(QStringLiteral("fileRenames")).toList() : QVariantList();
    // What the steps after the add need: their file numbers are the engine's.
    const QVariantMap after = inEngineNumbers(
        request,
        m_features.countsPadding ? m_pendingTorrentFiles.value(token).numbers : FileNumbers());
    const QVariantMap renameAnchor = after.value(QStringLiteral("renameAnchor")).toMap();
    const bool withRenames = !renames.isEmpty();
    const bool keepStopped = request.value(QStringLiteral("stopped")).toBool();
    // docs/11 D1: a file upload takes no file priorities ("Cannot specify filePriorities
    // when uploading torrent files", 5.2), so the choices go on afterwards, while the
    // torrent is still stopped and has not asked for a single piece. A magnet or link takes
    // them with the add itself, in the session that fetched its metadata (docs/29 §2).
    const bool withPriorities = isFile && customised;
    if (!isFile && customised) {
        for (const QVariant &priority : filePriorities)
            options.filePriorities.append(FilePriority(priority.toInt()));
    }
    if (withPriorities || withRenames)
        options.stopped = true;
    // D5 a: "add stopped" before its list is in stops it as soon as the list arrives, so the
    // files can be chosen in the Files tab before anything downloads. A plain stopped magnet
    // never connects, so it would never get there (T3).
    if (!isFile && !hasList && keepStopped &&
        request.value(QStringLiteral("untilMetadata")).toBool()) {
        options.stopped = false;
        options.stopCondition = StopCondition::MetadataReceived;
    }

    // #385 (DECISIONS C70): what follows the add, tries again included, is this server's.
    const ServerSession session = m_sessions.current();
    Reply<AddResult> *reply = nullptr;
    QString torrentId = hash;
    if (isFile) {
        const PendingTorrentFile file = m_pendingTorrentFiles.value(token);
        if (torrentId.isEmpty())
            torrentId = file.torrentId;
        if (file.bytes.isEmpty()) {
            finishAdd(request, false, tr("the .torrent was not read; pick it again"), QString());
            return;
        }
        reply = m_client->addFile(file.fileName, file.bytes, options);
    } else {
        if (torrentId.isEmpty() && hasList)
            torrentId = m_pendingTorrentFiles.value(token).torrentId;
        reply = m_client->addUrls(QStringList{value}, options);
    }

    reply->then(this, [=, this](const Result<AddResult> &result) {
        if (result.isError()) {
            // #44: 400 to the priorities is a session that is not the one that fetched the
            // metadata any more.
            if (!isFile && customised && result.error().httpStatus() == 400) {
                qInfo().noquote() << QStringLiteral("add: the file choices were refused (%1); "
                                                    "asking for the metadata again")
                                         .arg(result.error().toString());
                retryUrlAdd(after, options, torrentId, session);
                return;
            }
            qWarning().noquote() << QStringLiteral("add failed: %1").arg(result.error().toString());
            failAdd(result.error(), request);
            return;
        }
        // qBittorrent 4.x refuses the payload outright with a 200; 5.x answers 409 Conflict
        // instead, which arrives above as an error.
        if (result.value().refused) {
            finishAdd(request, false, tr("the server refused this torrent"), QString());
            return;
        }
        if (!isFile) {
            afterUrlAdd(result.value(), after, torrentId, {}, session);
            return;
        }
        // #146 (C27 CR7): the site's copy is in: the made-here record has done its work.
        if (request.value(QStringLiteral("forgetMade")).toBool())
            forgetMadeHere(m_pendingTorrentFiles.value(token).bytes);
        if (!token.isEmpty())
            forgetTorrentFile(token);
        watchForAddedHash(torrentId);
        // 5.x answers with the ids it added; an older server does not, and the metainfo's own
        // id stands in.
        const QStringList &added = result.value().addedIds;
        const QString id = added.isEmpty() ? torrentId : added.first();
        // DECISIONS C20 (#124): qBittorrent took it, so the sheet closes now; the names, file
        // choices and start below go on without it, and say in the footer if one fails.
        finishAdd(request, true, QString(), id);
        noticeAdds(request, {id});
        sayAddUnset(result.value(), request);
        if (!withPriorities && !withRenames)
            return;
        m_addsInFollowUp.insert(id, request.value(QStringLiteral("name")).toString());
        const QVariantList choices = after.value(QStringLiteral("filePriorities")).toList();
        if (withRenames)
            applyAddRenames(id, renames, renameAnchor, choices, keepStopped, session);
        else
            applyAddFilePriorities(id, choices, keepStopped, session);
    });
}

void App::addBatch(const QVariantMap &request)
{
    const QVariantList items = request.value(QStringLiteral("items")).toList();
    QList<AddFile> files;
    QStringList urls;
    QStringList tokens;
    QStringList ids;
    for (const QVariant &value : items) {
        const QVariantMap item = value.toMap();
        const QString kind = item.value(QStringLiteral("kind")).toString();
        QString id = TorrentFile::torrentIdFor(item.value(QStringLiteral("infoHashV1")).toString(),
                                               item.value(QStringLiteral("infoHashV2")).toString());
        if (kind == QLatin1String("file")) {
            const QString token = item.value(QStringLiteral("token")).toString();
            const PendingTorrentFile file = m_pendingTorrentFiles.value(token);
            if (file.bytes.isEmpty()) {
                finishAdd(request,
                          false,
                          tr("%1 was not read; pick it again")
                              .arg(item.value(QStringLiteral("name")).toString()),
                          QString());
                return;
            }
            files.append(AddFile{file.fileName, file.bytes});
            tokens.append(token);
            if (id.isEmpty())
                id = file.torrentId;
        } else if (kind == QLatin1String("magnet") || kind == QLatin1String("url")) {
            urls.append(item.value(QStringLiteral("value")).toString());
        } else {
            continue;
        }
        if (!id.isEmpty())
            ids.append(id);
    }
    if (files.isEmpty() && urls.isEmpty()) {
        finishAdd(request, false, tr("nothing to add"), QString());
        return;
    }
    const QString first = ids.value(0);
    if (m_demoMode) {
        qInfo().noquote() << QStringLiteral("demo: would add %1 torrents at once")
                                 .arg(files.size() + urls.size());
        finishAdd(request, true, QString(), first);
        noticeAdds(request, ids);
        return;
    }
    if (!m_hasServer) {
        finishAdd(request, false, tr("no server is configured"), QString());
        return;
    }

    AddOptions options = addOptionsFrom(request);
    options.rename.reset(); // one name cannot fit several torrents
    m_client->addMany(files, urls, options)->then(this, [=, this](const Result<AddResult> &result) {
        if (result.isError()) {
            qWarning().noquote()
                << QStringLiteral("batch add failed: %1").arg(result.error().toString());
            failAdd(result.error(), request);
            return;
        }
        if (result.value().refused) {
            finishAdd(request, false, tr("the server refused these torrents"), QString());
            return;
        }
        // #380: some in, some not. The sheet stays with everything it read: what went in is in
        // the library by the next poll, and its list leaves that out by itself.
        if (result.value().missing > 0) {
            failAddInPart(result.value(), request);
            noticeAdds(request, result.value().addedIds);
            sayAddUnset(result.value(), request);
            return;
        }
        for (const QString &token : tokens)
            forgetTorrentFile(token);
        if (!first.isEmpty())
            watchForAddedHash(first);
        finishAdd(request, true, QString(), first);
        // 5.x names every torrent it took, a link's too; an older server says "Ok." and the
        // metainfo's own ids stand in.
        const QStringList &taken = result.value().addedIds;
        noticeAdds(request, taken.isEmpty() ? ids : taken);
        sayAddUnset(result.value(), request);
    });
}

void App::finishAdd(const QVariantMap &request,
                    bool ok,
                    const QString &message,
                    const QString &hash)
{
    Q_EMIT addFinished(ok, message, hash, request.value(QStringLiteral("ask")).toInt());
}

void App::noticeAdds(const QVariantMap &request, const QStringList &ids)
{
    // Board 54 W5 (DECISIONS C35): only the add window asks; the main window's adds are seen
    // where they land.
    if (!request.value(QStringLiteral("notifyAdded")).toBool())
        return;
    for (const QString &id : ids)
        notifyAdded(id);
}

void App::applyAddRenames(const QString &id,
                          const QVariantList &renames,
                          const QVariantMap &anchor,
                          const QVariantList &priorities,
                          bool keepStopped,
                          const ServerSession &session,
                          int attempt)
{
    if (session.over()) {
        failAfterAdd(id, AddStep::Names, tr("the server was switched"));
        return;
    }
    if (id.isEmpty()) {
        failAfterAdd(id, AddStep::Names, tr("The server did not say which torrent it added."));
        return;
    }
    const auto retry = [=, this]() {
        QTimer::singleShot(250, this, [=, this]() {
            applyAddRenames(id, renames, anchor, priorities, keepStopped, session, attempt + 1);
        });
    };
    m_client->files(id)->then(this, [=, this](const Result<QList<ContentFile>> &result) {
        if (result.isError()) {
            const ApiError::Kind kind = result.error().kind();
            if ((kind == ApiError::Kind::NotFound || kind == ApiError::Kind::Conflict) &&
                attempt < 20) {
                retry();
                return;
            }
            failAfterAdd(id, AddStep::Names, QString(), result.error());
            return;
        }
        // No files yet: the server has not loaded the metadata. Same wait as a 409.
        if (result.value().isEmpty() && attempt < 20) {
            retry();
            return;
        }
        // The server's paths are the metainfo's with the torrent's root folder in front (or
        // none, with "no subfolder"): the anchor file tells which.
        const int index = anchor.value(QStringLiteral("index")).toInt();
        const QString path = anchor.value(QStringLiteral("path")).toString();
        QString served;
        for (const ContentFile &file : result.value()) {
            if (file.index == index) {
                served = file.path;
                break;
            }
        }
        const QString root = served.left(served.size() - path.size());
        if (path.isEmpty() || !served.endsWith(path) ||
            !(root.isEmpty() || root.endsWith(QLatin1Char('/')))) {
            qWarning().noquote()
                << QStringLiteral("add: renames: file %1 is %2 on the server").arg(path, served);
            failAfterAdd(
                id, AddStep::Names, tr("The server's file list did not match the .torrent."));
            return;
        }
        sendAddRename(id, renames, 0, root, priorities, keepStopped, session);
    });
}

void App::sendAddRename(const QString &id,
                        const QVariantList &renames,
                        int at,
                        const QString &root,
                        const QVariantList &priorities,
                        bool keepStopped,
                        const ServerSession &session,
                        int waited)
{
    if (session.over()) {
        failAfterAdd(id, AddStep::Names, tr("the server was switched"));
        return;
    }
    if (at >= renames.size()) {
        applyAddFilePriorities(id, priorities, keepStopped, session);
        return;
    }
    const QVariantMap rename = renames.at(at).toMap();
    const QString from = root + rename.value(QStringLiteral("from")).toString();
    const QString to = root + rename.value(QStringLiteral("to")).toString();
    Reply<Done> *reply = rename.value(QStringLiteral("kind")).toString() == QLatin1String("folder")
                             ? m_client->renameFolder(id, from, to)
                             : m_client->renameFile(id, from, to);
    reply->then(this, [=, this](const Result<Done> &result) {
        if (result.isError()) {
            QList<std::pair<QString, QString>> moves;
            for (const QVariant &value : renames) {
                const QVariantMap move = value.toMap();
                moves.append({root + move.value(QStringLiteral("from")).toString(),
                              root + move.value(QStringLiteral("to")).toString()});
            }
            const auto again = [=, this](int waitedNow) {
                sendAddRename(id, renames, at, root, priorities, keepStopped, session, waitedNow);
            };
            if (waitForRunsName(result.error(), moves, at, waited, again))
                return;
            qWarning().noquote() << QStringLiteral("add: rename %1 -> %2 failed: %3")
                                        .arg(from, to, result.error().toString());
            failAfterAdd(id, AddStep::Names, QString(), result.error());
            return;
        }
        sendAddRename(id, renames, at + 1, root, priorities, keepStopped, session);
    });
}

void App::applyAddFilePriorities(const QString &id,
                                 const QVariantList &priorities,
                                 bool keepStopped,
                                 const ServerSession &session,
                                 int attempt)
{
    if (session.over()) {
        failAfterAdd(id, AddStep::Choices, tr("the server was switched"));
        return;
    }
    if (id.isEmpty()) {
        failAfterAdd(id, AddStep::Choices, tr("The server did not say which torrent it added."));
        return;
    }

    const QMap<int, QList<int>> groups = AddFilesModel::priorityGroups(priorities);
    if (groups.isEmpty()) {
        // Every choice is on the server: start it, unless the user asked for it stopped.
        if (keepStopped) {
            m_addsInFollowUp.remove(id);
            return;
        }
        m_client->start(QStringList{id})->then(this, [this, id](const Result<Done> &started) {
            if (started.isError()) {
                failAfterAdd(id, AddStep::Start, QString(), started.error());
                return;
            }
            m_addsInFollowUp.remove(id);
        });
        return;
    }

    // One `torrents/filePrio` per priority, one after the other: each success marks its ids
    // "normal" (done) and goes round again with what is left.
    const int priority = groups.firstKey();
    const QList<int> ids = groups.first();
    m_client->setFilePriority(id, ids, FilePriority(priority))
        ->then(this, [=, this](const Result<Done> &result) {
            if (!result.isError()) {
                QVariantList rest = priorities;
                for (int at : ids)
                    rest[at] = int(FilePriority::Normal);
                applyAddFilePriorities(id, rest, keepStopped, session, attempt);
                return;
            }
            const ApiError::Kind kind = result.error().kind();
            // Not there yet (404) or its metadata not loaded yet (409): an older server adds
            // asynchronously. Try again after a short wait, for about five seconds.
            if ((kind == ApiError::Kind::NotFound || kind == ApiError::Kind::Conflict) &&
                attempt < 20) {
                QTimer::singleShot(250, this, [=, this]() {
                    applyAddFilePriorities(id, priorities, keepStopped, session, attempt + 1);
                });
                return;
            }
            qWarning().noquote()
                << QStringLiteral("add: file priorities failed: %1").arg(result.error().toString());
            failAfterAdd(id, AddStep::Choices, QString(), result.error());
        });
}

void App::failAfterAdd(const QString &id, AddStep step, const QString &line, const ApiError &error)
{
    // The torrent's name as the sheet had it, else as the library has it by now.
    QString name = m_addsInFollowUp.take(id);
    if (name.isEmpty() && !id.isEmpty() && torrents()->indexOfHash(id) >= 0)
        name = torrents()->torrent(id).name;
    if (name.isEmpty())
        name = tr("The torrent");
    ErrorWords::Text words;
    if (error.isError()) {
        ErrorWords::Subject subject = errorSubject();
        subject.torrent = name;
        words = ErrorWords::forRequest(error, subject);
    }
    switch (step) {
    case AddStep::Names:
        words.headline = tr("%1 was added stopped, but the new names were not applied").arg(name);
        break;
    case AddStep::Choices:
        words.headline =
            tr("%1 was added stopped, but the file choices were not applied").arg(name);
        break;
    case AddStep::Start:
        words.headline = tr("%1 was added with your file choices, but did not start").arg(name);
        break;
    }
    if (!line.isEmpty())
        words.line = line;
    else if (error.kind() == ApiError::Kind::Cancelled)
        words.line = tr("the server was switched");
    if (words.kind.isEmpty())
        words.kind = QStringLiteral("request");
    m_actionFailure = words.toMap();
    Q_EMIT actionFailureChanged();
    Q_EMIT actionFailed(QString(), words.sentence());
}

void App::loadAddFiles(const QString &token, AddFilesModel *files)
{
    if (files == nullptr)
        files = m_addFiles;
    const auto it = m_pendingTorrentFiles.constFind(token);
    if (token.isEmpty() || it == m_pendingTorrentFiles.constEnd()) {
        files->clear();
        return;
    }
    files->load(it->files);
}

std::pair<RenameDisk, QString> App::addRenameDisk(const QVariantMap &where) const
{
    const auto it =
        m_pendingTorrentFiles.constFind(where.value(QStringLiteral("token")).toString());
    if (it == m_pendingTorrentFiles.constEnd() || it->files.isEmpty())
        return {};

    // The torrent's folder in the save path, as qBittorrent lays the files out: a multi-file
    // torrent's own folder, one named after a single file (less its extension) with
    // "Subfolder", none with "No subfolder".
    const QString layout = where.value(QStringLiteral("contentLayout")).toString();
    QString root;
    if (layout != QLatin1String("NoSubfolder")) {
        if (it->multiFile) {
            root = it->name;
        } else if (layout == QLatin1String("Subfolder")) {
            const qsizetype dot = it->name.lastIndexOf(QLatin1Char('.'));
            root = dot > 0 ? it->name.left(dot) : it->name;
        }
    }
    QStringList own;
    own.reserve(it->files.size());
    for (const TorrentFileEntry &file : it->files)
        own.append(root.isEmpty() ? file.path : root + QLatin1Char('/') + file.path);

    if (m_demoMode)
        return {m_demoDiskFolder.isEmpty() ? RenameDisk() : RenameDisk(m_demoDiskFolder, own),
                root};
    // Where the add saves to: the category's folder under automatic management, else Save
    // to, else the server's default.
    QString server = where.value(QStringLiteral("autoTMM")).toBool()
                         ? autoManagedFolder(where.value(QStringLiteral("category")).toString())
                         : where.value(QStringLiteral("savePath")).toString();
    if (server.isEmpty())
        server = autoManagedFolder(QString());
    const QString local = server.isEmpty() ? QString() : m_freeSpace.localPathFor(server);
    return {local.isEmpty() ? RenameDisk() : RenameDisk(local, own), root};
}

void App::setAddFilesWhere(const QVariantMap &where, AddFilesModel *files)
{
    if (files == nullptr)
        files = m_addFiles;
    const auto [disk, root] = addRenameDisk(where);
    files->setRenameDisk(disk, root);
}

void App::setFilesView(const QString &scope, bool flat)
{
    // DECISIONS C47 I6: the model keeps it, and its flatChanged writes state.json on a real
    // run (start() for the add, TorrentDetails' rememberViewState for details).
    if (scope == QLatin1String("add")) {
        m_windowAddFiles->tree()->setFlat(flat);
        m_addFiles->tree()->setFlat(flat);
    } else if (scope == QLatin1String("details")) {
        m_details->files()->setFlat(flat);
    }
}

QString App::addRenameTaken(const QVariantMap &request) const
{
    const QVariantList renames = request.value(QStringLiteral("fileRenames")).toList();
    if (renames.isEmpty())
        return {};
    const auto [disk, root] = addRenameDisk(request);
    if (!disk.sees())
        return {};
    for (const QVariant &value : renames) {
        const QVariantMap rename = value.toMap();
        const QString to = rename.value(QStringLiteral("to")).toString();
        const QString onDisk = root.isEmpty() ? to : root + QLatin1Char('/') + to;
        const bool folder =
            rename.value(QStringLiteral("kind")).toString() == QLatin1String("folder");
        if (folder ? disk.folderTaken(onDisk) : disk.fileTaken(onDisk))
            return to.section(QLatin1Char('/'), -1);
    }
    return {};
}

void App::watchForAddedHash(const QString &hash)
{
    if (hash.isEmpty())
        return;

    QObject::disconnect(m_addWatch);
    m_awaitedAddHash = hash;

    if (!m_addWatchTimer) {
        m_addWatchTimer = new QTimer(this);
        m_addWatchTimer->setSingleShot(true);
        m_addWatchTimer->setInterval(10000);
        connect(m_addWatchTimer, &QTimer::timeout, this, [this]() {
            m_awaitedAddHash.clear();
            QObject::disconnect(m_addWatch);
        });
    }

    m_addWatch = connect(torrents(), &TorrentModel::updated, this, [this]() {
        if (m_awaitedAddHash.isEmpty() || torrents()->indexOfHash(m_awaitedAddHash) < 0)
            return;
        const QString found = m_awaitedAddHash;
        m_awaitedAddHash.clear();
        m_addWatchTimer->stop();
        QObject::disconnect(m_addWatch);
        Q_EMIT addLanded(found);
    });
    m_addWatchTimer->start();
}

// --- #44: a magnet's files before the add (docs/29) ---------------------------------------

namespace {

/// The demo .torrent's metadata as torrents/fetchMetadata answers it: paths under the
/// torrent's folder, as qBittorrent sends them.
QJsonObject demoMetadataBody(const TorrentFile &torrent)
{
    QJsonArray files;
    for (const TorrentFileEntry &file : torrent.files) {
        files.append(QJsonObject{
            {QStringLiteral("length"), file.size},
            {QStringLiteral("path"),
             torrent.multiFile ? torrent.name + QLatin1Char('/') + file.path : file.path},
        });
    }
    return QJsonObject{
        {QStringLiteral("hash"), torrent.torrentId()},
        {QStringLiteral("infohash_v1"), torrent.infoHashV1},
        {QStringLiteral("infohash_v2"), torrent.infoHashV2},
        {QStringLiteral("info"),
         QJsonObject{{QStringLiteral("name"), torrent.name},
                     {QStringLiteral("length"), torrent.totalSize},
                     {QStringLiteral("piece_length"), torrent.pieceLength},
                     {QStringLiteral("private"), torrent.isPrivate},
                     {QStringLiteral("files"), files}}},
        {QStringLiteral("trackers"), QJsonArray()},
    };
}

} // namespace

void App::setUpMetadataLookup()
{
    m_addLookup = new MetadataLookup(this);
    m_addLookup->setFetch([this](const QString &source) -> Reply<FetchedMetadata> * {
        if (!m_demoMode)
            return m_client->fetchMetadata(source, m_lookupDownloader);
        // Demo: the demo .torrent's magnet answers with its files, anything else looks for
        // ever, as a dead magnet does. Nothing leaves the process.
        auto *reply = new Reply<FetchedMetadata>(this);
        FetchedMetadata answer;
        const TorrentFile demo = TorrentFile::parse(DemoData::demoTorrentBytes());
        if (demo.isValid() && source.contains(demo.infoHashV1, Qt::CaseInsensitive)) {
            answer.ready = true;
            answer.metadata = QbtTranslate::metadata(demoMetadataBody(demo));
        }
        QTimer::singleShot(0, reply, [reply, answer]() { reply->complete(answer); });
        return reply;
    });
    // magnet-walk's test-only clock: F3 and F4 in seconds instead of a minute.
    const double scale = env("OMASEED_LOOKUP_CLOCK_SCALE").toDouble();
    if (scale > 0)
        m_addLookup->setClockScale(scale);
    connect(m_addLookup, &MetadataLookup::fetched, this, &App::takeFetchedMetadata);
    connect(m_addLookup, &MetadataLookup::changed, this, &App::releaseHeldAdds);
    connect(this, &App::serverLeft, this, &App::endHeldAdds);
    connect(
        m_engine->globalState(), &GlobalState::connectedChanged, this, &App::updateLookupServer);
    connect(
        m_engine->globalState(), &GlobalState::apiVersionChanged, this, &App::updateLookupServer);
    connect(m_engine, &SyncEngine::firstSyncFinished, this, &App::updateLookupServer);
}

void App::updateLookupServer()
{
    if (m_demoMode) {
        m_addLookup->setServer(true, true);
        return;
    }
    // F7: the version (D11), a signed-in session and the library first: a magnet handed over
    // before the first sync waits for all three, and is checked against the library's private
    // trackers (D7) only once that is known.
    const GlobalState *state = m_engine->globalState();
    // Deluge has no API version of its own (K26): its version is the one known.
    const bool versionKnown =
        !state->apiVersion().isEmpty() || (m_client != m_qbt && !state->serverVersion().isEmpty());
    const bool ready = m_hasServer && state->connected() && versionKnown && m_engine->rid() > 0;
    if (ready && m_addLookup->phase() == MetadataLookup::Phase::Waiting &&
        m_addLookup->kind() == QLatin1String("magnet")) {
        const QString host =
            privateTrackerOf(m_lookupAddable.value(QStringLiteral("trackers")).toStringList());
        if (!host.isEmpty()) {
            m_addLookup->startPrivate(m_addLookup->key(), m_addLookup->source(), host);
            return;
        }
    }
    m_addLookup->setServer(ready, m_features.fetchMetadata);
}

PrivateTrackers App::libraryPrivateTrackers() const
{
    PrivateTrackers library;
    TorrentModel *model = m_engine->torrents();
    for (int row = 0; row < model->count(); ++row) {
        const QString hash = model->data(model->index(row), TorrentModel::HashRole).toString();
        const Torrent &torrent = model->torrent(hash);
        if (torrent.isPrivate)
            library.addTorrent(true, {torrent.tracker});
    }
    // Every announce URL of every private torrent, not only the one it uses right now.
    const TrackerModel *groups = m_engine->trackers();
    for (int row = 0; row < groups->rowCount(); ++row) {
        const QModelIndex index = groups->index(row);
        const QStringList hashes = groups->data(index, TrackerModel::HashesRole).toStringList();
        const bool anyPrivate =
            std::any_of(hashes.cbegin(), hashes.cend(), [model](const QString &hash) {
                return model->indexOfHash(hash) >= 0 && model->torrent(hash).isPrivate;
            });
        if (anyPrivate)
            library.addTorrent(true, groups->data(index, TrackerModel::UrlsRole).toStringList());
    }
    return library;
}

QVariantMap App::guessCategory(const QStringList &trackers, const QString &hash) const
{
    // AX8: only the one-per-torrent group is guessed (qBittorrent's category, Deluge's label).
    if (!m_features.categories)
        return {};
    const QStringList hosts = CategoryGuess::hostsOf(trackers);
    if (hosts.isEmpty())
        return {}; // AX6: a bare hash has no trackers and no guess
    const QSet<QString> wanted(hosts.cbegin(), hosts.cend());

    // The library's rows the way TrackerModel groups them: one per host the source shares.
    TorrentModel *model = m_engine->torrents();
    const TrackerModel *groups = m_engine->trackers();
    QList<CategoryGuess::Row> rows;
    for (int row = 0; row < groups->rowCount(); ++row) {
        const QModelIndex index = groups->index(row);
        const QString host = groups->data(index, TrackerModel::HostRole).toString();
        if (!wanted.contains(host))
            continue;
        const QStringList hashes = groups->data(index, TrackerModel::HashesRole).toStringList();
        for (const QString &member : hashes) {
            if (model->indexOfHash(member) < 0)
                continue;
            rows.append({member, {host}, model->torrent(member).category});
        }
    }

    const CategoryGuess::Result guess = CategoryGuess::guess(hosts, hash, rows);
    if (!guess.isValid() || !m_engine->categories()->names().contains(guess.category))
        return {};
    const bool labelled = m_features.categoriesAreLabels;
    const QString text = labelled ? tr("guessed: %1 of your %2 torrents from %3 are labelled %4")
                                        .arg(guess.matching)
                                        .arg(guess.total)
                                        .arg(guess.host, guess.category)
                                  : tr("guessed: %1 of your %2 torrents from %3 are in %4")
                                        .arg(guess.matching)
                                        .arg(guess.total)
                                        .arg(guess.host, guess.category);
    return {{QStringLiteral("category"), guess.category},
            {QStringLiteral("matching"), guess.matching},
            {QStringLiteral("total"), guess.total},
            {QStringLiteral("host"), guess.host},
            {QStringLiteral("labelled"), labelled},
            {QStringLiteral("text"), text}};
}

QString App::privateTrackerOf(const QStringList &trackers) const
{
    if (trackers.isEmpty())
        return {};
    return libraryPrivateTrackers().match(trackers);
}

void App::lookUpMetadata(const QVariantMap &addable)
{
    const QString kind = addable.value(QStringLiteral("kind")).toString();
    const bool lookable = addable.value(QStringLiteral("valid")).toBool() &&
                          !addable.value(QStringLiteral("pending")).toBool() &&
                          (kind == QLatin1String("magnet") || kind == QLatin1String("url"));
    if (!lookable) {
        stopMetadataLookup();
        return;
    }
    // Its list is in already: nothing to ask.
    if (!addable.value(QStringLiteral("token")).toString().isEmpty())
        return;
    const QString value = addable.value(QStringLiteral("value")).toString();
    const QString key = lookupKeyOf(addable);
    if (key != lookupKeyOf(m_lookupAddable))
        m_lookupToken.clear();
    m_lookupAddable = addable;
    // #408: an add waits on the lookup of another magnet: this one's turn comes when it is out.
    // Asked without a list, it has none to keep (its field was typed in again).
    if (!m_addsAfterLookup.isEmpty() && key != m_addLookup->key()) {
        m_lookupToken.clear();
        return;
    }
    // The same magnet, its list already in (the field was read again, say, after a keystroke
    // past the hash): the same files under the same token, so the choices made stay.
    if (key == m_addLookup->key() && m_addLookup->phase() == MetadataLookup::Phase::Done) {
        QMetaObject::invokeMethod(this, &App::takeFetchedMetadata, Qt::QueuedConnection);
        return;
    }
    if (key != m_addLookup->key()) {
        m_lookupToken.clear();
        noteLookupLetGo();
    }
    // C26 SR9: a search result's link goes through its plugin.
    m_lookupDownloader = kind == QLatin1String("url")
                             ? addable.value(QStringLiteral("downloader")).toString()
                             : QString();
    if (kind == QLatin1String("magnet")) {
        const QString host =
            privateTrackerOf(addable.value(QStringLiteral("trackers")).toStringList());
        if (!host.isEmpty()) {
            m_addLookup->startPrivate(key, value, host);
            return;
        }
    }
    m_addLookup->start(key, value, kind);
    updateLookupServer();
}

void App::stopMetadataLookup(const QVariantMap &addable)
{
    // #408: the two add sheets share the lookup, and it is the other one's now.
    if (!addable.isEmpty() && lookupKeyOf(addable) != lookupKeyOf(m_lookupAddable))
        return;
    m_lookupToken.clear();
    m_lookupAddable.clear();
    // #193: an add pressed before the list waits on this lookup, and goes on after a close
    // as an add already out does (DECISIONS C20): the polls go on until it can go.
    if (!m_addsAfterLookup.isEmpty())
        return;
    noteLookupLetGo();
    m_addLookup->stop();
}

namespace {

/// The phases in which qBittorrent is looking the magnet up for us: asked, and not yet at
/// F4's "may never come".
bool lookupAsking(MetadataLookup::Phase phase)
{
    return phase == MetadataLookup::Phase::Quiet || phase == MetadataLookup::Phase::Fetching ||
           phase == MetadataLookup::Phase::Slow;
}

} // namespace

QString App::lookupKeyOf(const QVariantMap &addable)
{
    if (addable.value(QStringLiteral("kind")).toString() != QLatin1String("magnet"))
        return addable.value(QStringLiteral("value")).toString();
    return TorrentFile::torrentIdFor(addable.value(QStringLiteral("infoHashV1")).toString(),
                                     addable.value(QStringLiteral("infoHashV2")).toString());
}

void App::noteLookupLetGo()
{
    // F4's minute: past it a lookup is one of a magnet nobody seeds, which never answers.
    if (m_addLookup->kind() == QLatin1String("magnet") && lookupAsking(m_addLookup->phase()))
        m_lookupsLetGo.insert(m_addLookup->key(), QDeadlineTimer(std::chrono::minutes(1)));
}

void App::lookUpForHeldAdd(const QVariantMap &request)
{
    noteLookupLetGo();
    m_lookupDownloader.clear();
    m_addLookup->start(lookupKeyOf(request),
                       request.value(QStringLiteral("value")).toString(),
                       QStringLiteral("magnet"));
}

bool App::holdAddForLookup(const QVariantMap &request)
{
    if (request.value(QStringLiteral("kind")).toString() != QLatin1String("magnet"))
        return false;
    const QString key = lookupKeyOf(request);
    if (key.isEmpty())
        return false;
    const bool onShow = key == m_addLookup->key();
    if (onShow ? !lookupAsking(m_addLookup->phase())
               : m_lookupsLetGo.value(key, QDeadlineTimer(0)).hasExpired())
        return false;
    qInfo().noquote() << QStringLiteral("add: %1 waits for its file list first (#193)").arg(key);
    m_addsAfterLookup.append(request);
    Q_EMIT addWaitsForListChanged();
    if (m_addsAfterLookup.size() == 1 && !onShow)
        lookUpForHeldAdd(request);
    return true;
}

void App::releaseHeldAdds()
{
    const QString lookedUp = m_addLookup->key();
    const MetadataLookup::Phase phase = m_addLookup->phase();
    if (phase == MetadataLookup::Phase::Done)
        m_lookupsLetGo.remove(lookedUp);
    if (m_addsAfterLookup.isEmpty())
        return;
    const QString key = lookupKeyOf(m_addsAfterLookup.constFirst());
    const bool sameMagnet = key == lookedUp;
    if (sameMagnet && lookupAsking(phase))
        return;
    m_lookupsLetGo.remove(key); // no add of it waits twice
    QList<QVariantMap> requests;
    QList<QVariantMap> others;
    for (const QVariantMap &request : std::as_const(m_addsAfterLookup))
        (lookupKeyOf(request) == key ? requests : others).append(request);
    m_addsAfterLookup = others;
    Q_EMIT addWaitsForListChanged();
    qInfo().noquote() << QStringLiteral("add: %1 goes now, its lookup %2")
                             .arg(key,
                                  sameMagnet ? m_addLookup->phaseName()
                                             : QStringLiteral("let go of it"));
    for (QVariantMap &request : requests) {
        // D5's stop condition is for a list that is not in yet. It is in now: "add stopped" is a
        // plain stopped add.
        if (sameMagnet && phase == MetadataLookup::Phase::Done)
            request[QStringLiteral("untilMetadata")] = false;
        addTorrent(request);
    }
    // The next one that waits, then the magnet a sheet shows without its list; with neither,
    // nothing wants it.
    if (!m_addsAfterLookup.isEmpty())
        lookUpForHeldAdd(m_addsAfterLookup.constFirst());
    else if (!sameMagnet)
        return;
    else if (m_lookupAddable.isEmpty())
        m_addLookup->stop();
    else if (lookupKeyOf(m_lookupAddable) != key && m_lookupToken.isEmpty())
        lookUpMetadata(QVariantMap(m_lookupAddable));
}

void App::endHeldAdds()
{
    m_lookupsLetGo.clear();
    if (m_addsAfterLookup.isEmpty())
        return;
    const QList<QVariantMap> requests = std::exchange(m_addsAfterLookup, {});
    Q_EMIT addWaitsForListChanged();
    // The sheet closed meanwhile: nothing else wants the lookup. An open one follows the switch
    // (docs/33 D14), and so does its lookup.
    if (m_lookupAddable.isEmpty()) {
        m_addLookup->stop();
    } else if (lookupKeyOf(m_lookupAddable) != m_addLookup->key()) {
        m_addLookup->stop();
        // Once the next server is in place.
        QMetaObject::invokeMethod(
            this,
            [this]() {
                if (!m_lookupAddable.isEmpty() && m_lookupToken.isEmpty())
                    lookUpMetadata(QVariantMap(m_lookupAddable));
            },
            Qt::QueuedConnection);
    }
    for (const QVariantMap &request : requests)
        failAddLeft(request);
}

void App::setLookupTestClock(double ms)
{
    m_lookupTestNow = ms;
    if (ms < 0) {
        m_addLookup->setManualClock({});
        return;
    }
    m_addLookup->setManualClock([this]() { return qint64(m_lookupTestNow); });
    m_addLookup->wake();
}

QString App::demoMagnet() const
{
    if (!m_demoMode)
        return {};
    const TorrentFile demo = TorrentFile::parse(DemoData::demoTorrentBytes());
    if (!demo.isValid())
        return {};
    // No trackers: the demo library's private ones would turn it into F5.
    return QStringLiteral("magnet:?xt=urn:btih:%1&dn=%2")
        .arg(demo.infoHashV1, QString::fromLatin1(QUrl::toPercentEncoding(demo.name)));
}

void App::takeFetchedMetadata()
{
    if (m_addLookup->phase() != MetadataLookup::Phase::Done || m_lookupAddable.isEmpty() ||
        lookupKeyOf(m_lookupAddable) != m_addLookup->key()) // a held add's (#408)
        return;
    const MetadataLookup::Metadata &metadata = m_addLookup->metadata();
    if (m_lookupToken.isEmpty() || !m_pendingTorrentFiles.contains(m_lookupToken)) {
        m_lookupToken =
            QStringLiteral("meta-%1").arg(++m_nextAddableToken, 4, 10, QLatin1Char('0'));
        PendingTorrentFile file;
        file.fileName = metadata.name;
        file.files = metadata.files;
        file.torrentId = metadata.torrentId;
        file.name = metadata.name;
        file.multiFile = metadata.multiFile;
        file.pieceLength = metadata.pieceLength;
        file.numbers = metadata.numbers;
        rememberTorrentFile(m_lookupToken, file);
    }
    QVariantMap map = m_lookupAddable;
    map[QStringLiteral("token")] = m_lookupToken;
    map[QStringLiteral("valid")] = true;
    map[QStringLiteral("pending")] = false;
    map[QStringLiteral("name")] = metadata.name;
    map[QStringLiteral("fileCount")] = int(metadata.files.size());
    map[QStringLiteral("totalSize")] = metadata.totalSize;
    map[QStringLiteral("sizeText")] = Format::size(metadata.totalSize);
    map[QStringLiteral("isPrivate")] = metadata.isPrivate;
    if (!metadata.infoHashV1.isEmpty())
        map[QStringLiteral("infoHashV1")] = metadata.infoHashV1;
    if (!metadata.infoHashV2.isEmpty())
        map[QStringLiteral("infoHashV2")] = metadata.infoHashV2;
    // A link names no tracker until its .torrent is read; a magnet keeps its own `tr=`.
    if (map.value(QStringLiteral("trackers")).toStringList().isEmpty())
        map[QStringLiteral("trackers")] = metadata.trackers;
    // DECISIONS C47 I15: About again, from the metadata. The info dict says whether it is
    // private and its pieces; who made it, when and the comment sit outside it, so they stay
    // left out.
    const QString aboutV1 = map.value(QStringLiteral("infoHashV1")).toString();
    QVariantMap about = aboutBasics(map.value(QStringLiteral("trackers")).toStringList(),
                                    aboutV1,
                                    map.value(QStringLiteral("infoHashV2")).toString(),
                                    !aboutV1.isEmpty());
    about[QStringLiteral("isPrivate")] = metadata.isPrivate;
    if (metadata.pieceLength > 0)
        addAboutPieces(about,
                       (metadata.totalSize + metadata.pieceLength - 1) / metadata.pieceLength,
                       metadata.pieceLength);
    map[QStringLiteral("about")] = about;
    // #194: a search result's link has no hash until now; its row learns it, so one you
    // already have says "in your library" rather than "likely on disk".
    if (map.value(QStringLiteral("kind")).toString() == QLatin1String("url") && m_searchModel)
        m_searchModel->learnLinkHash(map.value(QStringLiteral("value")).toString(),
                                     metadata.infoHashV1,
                                     metadata.infoHashV2);
    Q_EMIT metadataFetched(map);
}

void App::afterUrlAdd(const AddResult &added,
                      const QVariantMap &request,
                      const QString &torrentId,
                      const QVariantList &laterPriorities,
                      const ServerSession &session)
{
    const QString token = request.value(QStringLiteral("token")).toString();
    if (!token.isEmpty())
        forgetTorrentFile(token);
    if (token == m_lookupToken)
        m_lookupToken.clear();
    watchForAddedHash(torrentId);
    const QString id = added.addedIds.isEmpty() ? torrentId : added.addedIds.first();
    const bool keepStopped = request.value(QStringLiteral("stopped")).toBool();
    const QVariantList renames =
        token.isEmpty() ? QVariantList() : request.value(QStringLiteral("fileRenames")).toList();
    // DECISIONS C20 (#124): taken, so the sheet closes; what follows says in the footer if it
    // fails.
    finishAdd(request, true, QString(), id);
    noticeAdds(request, {id});
    sayAddUnset(added, request);
    if (!renames.isEmpty() || !AddFilesModel::priorityGroups(laterPriorities).isEmpty())
        m_addsInFollowUp.insert(id, request.value(QStringLiteral("name")).toString());
    if (!renames.isEmpty()) {
        applyAddRenames(id,
                        renames,
                        request.value(QStringLiteral("renameAnchor")).toMap(),
                        laterPriorities,
                        keepStopped,
                        session);
        return;
    }
    if (!AddFilesModel::priorityGroups(laterPriorities).isEmpty())
        applyAddFilePriorities(id, laterPriorities, keepStopped, session);
}

void App::retryUrlAdd(const QVariantMap &request,
                      const AddOptions &options,
                      const QString &torrentId,
                      const ServerSession &session,
                      int attempt)
{
    // A fetch the switch dropped ends here too: it was no answer to fall back from.
    const auto left = [=, this]() {
        if (session.over())
            failAddLeft(request);
        return session.over();
    };
    if (left())
        return;
    const QString value = request.value(QStringLiteral("value")).toString();
    // The last way: added to stop once its metadata is in, the priorities set then.
    const auto fallback = [=, this]() {
        AddOptions untilMetadata = options;
        untilMetadata.filePriorities.clear();
        untilMetadata.stopped = false;
        untilMetadata.stopCondition = StopCondition::MetadataReceived;
        m_client->addUrls(QStringList{value}, untilMetadata)
            ->then(this, [=, this](const Result<AddResult> &result) {
                if (result.isError()) {
                    failAdd(result.error(), request);
                    return;
                }
                afterUrlAdd(result.value(),
                            request,
                            torrentId,
                            request.value(QStringLiteral("filePriorities")).toList(),
                            session);
            });
    };
    m_client->fetchMetadata(value, options.downloader.value_or(QString()))
        ->then(this, [=, this](const Result<FetchedMetadata> &fetched) {
            if (left())
                return;
            if (fetched.isError()) {
                fallback();
                return;
            }
            if (!fetched.value().ready) {
                // The swarm is known by now: a few seconds at most.
                if (attempt < 20) {
                    QTimer::singleShot(250, this, [=, this]() {
                        retryUrlAdd(request, options, torrentId, session, attempt + 1);
                    });
                } else {
                    fallback();
                }
                return;
            }
            m_client->addUrls(QStringList{value}, options)
                ->then(this, [=, this](const Result<AddResult> &result) {
                    if (result.isError()) {
                        // Dropped by a switch, it may be on the server all the same (C70 SS5).
                        if (session.over())
                            failAdd(result.error(), request);
                        else
                            fallback();
                        return;
                    }
                    afterUrlAdd(result.value(), request, torrentId, {}, session);
                });
        });
}

QString App::demoAddText() const
{
    if (!m_demoMode)
        return QString();
    const QString text = env("OMASEED_DEMO_ADD");
    // `torrent`: a real `.torrent` with a folder tree, so the file picker can be shown.
    if (text == QLatin1String("torrent"))
        return demoTorrentPath();
    // `magnet`: the same torrent as a magnet, which the demo lookup answers (docs/29 F2).
    if (text == QLatin1String("magnet"))
        return demoMagnet();
    return text;
}

QString App::demoTorrentPath() const
{
    if (!m_demoMode)
        return QString();
    // Written once, into a private directory of this process: a fixed name in the shared
    // /tmp could be a symlink another user planted, and the write would follow it.
    if (!m_demoTorrentPath.isEmpty() && QFile::exists(m_demoTorrentPath))
        return m_demoTorrentPath;
    if (!m_demoTempDir)
        m_demoTempDir = std::make_unique<QTemporaryDir>();
    if (!m_demoTempDir->isValid())
        return QString();
    const QString path = m_demoTempDir->filePath(QStringLiteral("Blender Open Movies.torrent"));
    QFile file(path);
    if (!file.open(QIODevice::NewOnly))
        return QString();
    file.write(DemoData::demoTorrentBytes());
    m_demoTorrentPath = path;
    return path;
}

QString App::downloadsFolder() const
{
    if (!m_downloadsFolder.isEmpty() || m_demoMode)
        return m_downloadsFolder;
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

void App::setDownloadsFolder(const QString &folder)
{
    if (folder == m_downloadsFolder)
        return;
    m_downloadsFolder = folder;
    Q_EMIT downloadsFolderChanged();
}

void App::scanDownloads()
{
    const int scan = ++m_downloadsScan;
    const QString folder = downloadsFolder();
    // Same arrangement as parseTorrentInBackground: the worker touches nothing of App's and
    // hops back through the application object.
    QPointer<App> self(this);
    QThreadPool::globalInstance()->start([self, scan, folder]() {
        const QList<FolderTorrent> found = TorrentFolderScan::scan(folder);
        QCoreApplication *application = QCoreApplication::instance();
        if (!application)
            return;
        QMetaObject::invokeMethod(
            application,
            [self, scan, found]() {
                if (self.isNull() || scan != self->m_downloadsScan)
                    return;
                QVariantList list;
                list.reserve(found.size());
                for (const FolderTorrent &torrent : found) {
                    const bool inLibrary =
                        !self->findDuplicate(torrent.infoHashV1, torrent.infoHashV2).isEmpty();
                    list.append(QVariantMap{
                        {QStringLiteral("path"), torrent.path},
                        {QStringLiteral("name"), torrent.name},
                        {QStringLiteral("sizeText"), Format::size(torrent.size)},
                        {QStringLiteral("ageText"), Format::relativeTime(torrent.modified)},
                        {QStringLiteral("infoHashV1"), torrent.infoHashV1},
                        {QStringLiteral("infoHashV2"), torrent.infoHashV2},
                        {QStringLiteral("inLibrary"), inLibrary},
                    });
                }
                self->m_downloadsTorrents = list;
                Q_EMIT self->downloadsTorrentsChanged();
            },
            Qt::QueuedConnection);
    });
}

void App::refreshDownloadsInLibrary()
{
    if (m_downloadsTorrents.isEmpty())
        return;
    bool moved = false;
    for (QVariant &value : m_downloadsTorrents) {
        QVariantMap entry = value.toMap();
        const bool inLibrary = !findDuplicate(entry.value(QStringLiteral("infoHashV1")).toString(),
                                              entry.value(QStringLiteral("infoHashV2")).toString())
                                    .isEmpty();
        if (entry.value(QStringLiteral("inLibrary")).toBool() == inLibrary)
            continue;
        entry.insert(QStringLiteral("inLibrary"), inLibrary);
        value = entry;
        moved = true;
    }
    if (moved)
        Q_EMIT downloadsTorrentsChanged();
}

namespace {

/// A file manager hands over file:// URIs (%U), percent-encoded; the sheet's field shows the
/// path as a person reads it, and the parse takes either.
QStringList readableUris(const QStringList &uris)
{
    QStringList readable;
    readable.reserve(uris.size());
    for (const QString &uri : uris) {
        const QUrl url(uri);
        readable.append(url.isLocalFile() ? url.toLocalFile() : uri);
    }
    return readable;
}

} // namespace

void App::openUris(const QStringList &uris)
{
    if (uris.isEmpty())
        return;
    Q_EMIT addUrisRequested(readableUris(uris));
}

qint64 App::addClockNow() const
{
    if (m_addClock)
        return m_addClock();
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void App::setMainWindowActive(bool active)
{
    m_mainFocused = active;
    updateMainActive();
}

void App::updateMainActive()
{
    const bool active = m_mainShown && m_mainFocused;
    if (m_mainActive && !active)
        m_mainInactiveSinceMs = addClockNow();
    m_mainActive = active;
}

void App::requestAdd(const QStringList &uris, AddSource source)
{
    const qint64 since = m_mainInactiveSinceMs < 0 ? -1 : addClockNow() - m_mainInactiveSinceMs;
    // C35 W6: first run is the test MainView latches its first-run page on.
    const bool firstRun = !m_hasServer && !m_demoMode;
    const AddRouting routing = routeAdd(source, firstRun, m_mainActive, since);
    const bool toMain = routing.route == AddRoute::Main;
    qInfo().noquote() << QStringLiteral("add from %1 (%2 source(s)): %3%4")
                             .arg(addSourceName(source))
                             .arg(uris.size())
                             .arg(toMain ? QStringLiteral("main window")
                                         : QStringLiteral("add window"),
                                  routing.raise ? QStringLiteral(", raised") : QString());
    if (routing.raise)
        Q_EMIT raiseRequested();
    if (!toMain)
        Q_EMIT addWindowRequested(readableUris(uris));
    else if (uris.isEmpty())
        Q_EMIT addRequested();
    else
        openUris(uris);
}
// --- end T4.2 -----------------------------------------------------------------------------------

// --- T4.3: torrent actions ----------------------------------------------------------------

int App::selectionHintsShown() const
{
    if (m_selectionHintsShown < 0) {
        const QJsonObject section = stateSection(QStringLiteral("hints"));
        const_cast<App *>(this)->m_selectionHintsShown =
            section.value(QStringLiteral("selectionMouse")).toInt(0);
    }
    return m_selectionHintsShown;
}

void App::setSelectionHintsShown(int count)
{
    count = std::max(0, count);
    if (count == selectionHintsShown())
        return;
    m_selectionHintsShown = count;
    QJsonObject section = stateSection(QStringLiteral("hints"));
    section.insert(QStringLiteral("selectionMouse"), count);
    writeStateSection(QStringLiteral("hints"), section);
    Q_EMIT selectionHintsShownChanged();
}

bool App::deleteFilesDefault() const
{
    const_cast<App *>(this)->loadDeleteFilesDefault();
    return m_deleteFilesDefault;
}

void App::setDeleteFilesDefault(bool value)
{
    loadDeleteFilesDefault();
    if (m_deleteFilesDefault == value)
        return;
    m_deleteFilesDefault = value;
    QJsonObject section;
    section.insert(QStringLiteral("value"), value);
    writeStateSection(QStringLiteral("deleteFiles"), section);
    Q_EMIT deleteFilesDefaultChanged();
}

void App::loadDeleteFilesDefault()
{
    if (m_deleteFilesDefaultLoaded)
        return;
    m_deleteFilesDefaultLoaded = true;
    const QJsonObject section = stateSection(QStringLiteral("deleteFiles"));
    m_deleteFilesDefault = section.value(QStringLiteral("value")).toBool(false);
}

bool App::startsOnToggle(const Torrent &torrent) const
{
    // DECISIONS C20 (#107, amending docs/28): an errored torrent is stopped, so `p`, the
    // actions menu and the selection bar agree, and a retry that would only fail again (a
    // full or damaged disk) can be ended. Once it is stopped (the engine says so, #142), `p`
    // starts it: the retry, as the error block's own "retry" does.
    return torrent.status.isStopped() ||
           (torrent.status.phase == TorrentPhase::Errored && errorStopped(torrent.hash));
}

bool App::errorStopped(const QString &hash) const
{
    return m_engine->torrents()->isErrorStopped(hash);
}

bool App::demoGuard(const QString &action, int count)
{
    if (!m_demoMode)
        return false;
    qInfo().noquote() << QStringLiteral("demo: %1 %2").arg(action).arg(count);
    return true;
}

void App::reportActionResult(const QString &action,
                             const Result<Done> &result,
                             const QStringList &hashes,
                             const QString &folder)
{
    if (!result.isError())
        return;
    // docs/33 D23: the footer says it in plain words (ErrorWords); the request and the API's
    // own text go to the log, the details' stand-in until board 35 draws them.
    qWarning().noquote() << QStringLiteral("%1 failed: %2").arg(action, result.error().toString());
    QString torrent;
    if (hashes.size() == 1)
        torrent = m_engine->torrents()->torrent(hashes.constFirst()).name;
    else if (hashes.size() > 1)
        torrent = tr("%n torrents", "", int(hashes.size()));
    Q_EMIT actionFailed(QString(), actionFailureText(result.error(), torrent, folder));
}

std::function<void(const Result<Done> &)> App::tableAnswer(const QString &action,
                                                           const QStringList &hashes,
                                                           const QString &target,
                                                           int calls,
                                                           std::optional<AgentAct> agent)
{
    struct Answers
    {
        int left = 1;
        std::optional<ApiError> error;
    };
    auto answers = std::make_shared<Answers>();
    answers->left = std::max(1, calls);
    const QString name =
        hashes.size() == 1 ? m_engine->torrents()->torrent(hashes.constFirst()).name : QString();
    return
        [this, answers, action, hashes, target, name, agent](const Result<Done> &result) {
            if (result.isError() && !answers->error)
                answers->error = result.error();
            if (--answers->left > 0)
                return;
            ActionOutcome outcome;
            outcome.action = action;
            outcome.hashes = hashes;
            outcome.name = name;
            outcome.target = target;
            if (answers->error) {
                qWarning().noquote()
                    << QStringLiteral("%1 failed: %2").arg(action, answers->error->toString());
                // docs/33 D23: ErrorWords' words; the API's own text goes to details.
                ErrorWords::Subject subject = errorSubject();
                subject.torrent = name.isEmpty() ? tr("%n torrents", "", int(hashes.size())) : name;
                const ErrorWords::Text words = ErrorWords::forRequest(*answers->error, subject);
                outcome.failedHashes = hashes;
                outcome.failedName = name;
                // The strip's line is ErrorWords' headline, what went wrong ("qBittorrent
                // can't write to /x", "private refused: …"); what to do leads the details.
                outcome.cause = words.headline;
                outcome.details = words.line.isEmpty()
                                      ? words.details
                                      : words.line + QStringLiteral("\n\n") + words.details;
            }
            outcome.byAgent = agent.has_value(); // C45 V18
            if (agent) {
                // C50 GT6: what the server refused to remove needs no way back. One whose answer
                // never came may be gone (#385, C70 SS5): it keeps it, in Settings' add back.
                const bool refused = answers->error && !answers->error->leavesUnknown();
                // The strip's add back takes the others back (GT6).
                for (const QString &hash : hashes) {
                    const QString id = agent->kept.value(hash);
                    if (id.isEmpty())
                        continue;
                    if (!outcome.failedHashes.contains(hash))
                        outcome.keptIds << id;
                    else if (refused)
                        RemovedKeep::forget(id);
                }
                if (!agent->kept.isEmpty())
                    refreshRemovedKept();
            }
            if (!agent || agent->plan == 0) // #304: a plan's says it once
                m_outcomes->report(outcome);
            if (agent) {
                noteAgentAct(*agent,
                             name.isEmpty() ? tr("%n torrents", "", int(hashes.size())) : name,
                             outcome);
                if (agent->answered)
                    agent->answered(outcome);
            }
        };
}

void App::stopStart(const QStringList &hashes)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("stopStart"), hashes.size()) || !m_hasServer)
        return;

    const int index = m_engine->torrents()->indexOfHash(hashes.constFirst());
    const bool stopped =
        index >= 0 && startsOnToggle(m_engine->torrents()->torrent(hashes.constFirst()));

    if (stopped)
        m_engine->problems()->noteStarted(hashes); // DECISIONS C39
    auto *reply = stopped ? m_client->start(hashes) : m_client->stop(hashes);
    // C18 D2: the strip says which way it went.
    auto answer = tableAnswer(stopped ? QStringLiteral("start") : QStringLiteral("stop"), hashes);
    reply->then(this, [this, answer](const Result<Done> &result) {
        answer(result);
        if (!result.isError())
            m_engine->readErrorStops(); // C20 (#142): an errored row says so before the next poll
    });
}

void App::startTorrents(const QStringList &hashes)
{
    startTorrents(hashes, AgentAct());
}

bool App::startTorrents(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("start"), hashes.size()) || !m_hasServer)
        return false;
    auto answer = tableAnswer(QStringLiteral("start"), hashes, QString(), 1, agentOrNone(act));
    m_engine->problems()->noteStarted(hashes); // DECISIONS C39
    m_client->start(hashes)->then(this, [this, answer](const Result<Done> &result) {
        answer(result);
        if (!result.isError())
            m_engine->readErrorStops();
    });
    return true;
}

void App::stopTorrents(const QStringList &hashes)
{
    stopTorrents(hashes, AgentAct());
}

bool App::stopTorrents(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("stop"), hashes.size()) || !m_hasServer)
        return false;
    auto answer = tableAnswer(QStringLiteral("stop"), hashes, QString(), 1, agentOrNone(act));
    m_client->stop(hashes)->then(this, [this, answer](const Result<Done> &result) {
        answer(result);
        if (!result.isError())
            m_engine->readErrorStops();
    });
    return true;
}

bool App::stoppedNow(const QString &hash) const
{
    const int row = m_engine->torrents()->indexOfHash(hash);
    return row >= 0 && startsOnToggle(m_engine->torrents()->torrentAt(row));
}

bool App::queueMove(const QString &where, const QStringList &hashes, const AgentAct &act)
{
    const bool top = where == QLatin1String("top");
    const bool bottom = where == QLatin1String("bottom");
    const bool up = where == QLatin1String("up");
    if (!top && !bottom && !up && where != QLatin1String("down"))
        return false;
    const QString action = top      ? QStringLiteral("queueTop")
                           : bottom ? QStringLiteral("queueBottom")
                           : up     ? QStringLiteral("queueUp")
                                    : QStringLiteral("queueDown");
    if (hashes.isEmpty() || demoGuard(action, hashes.size()) || !m_hasServer)
        return false;
    if (!top && !bottom) {
        auto *reply = up ? m_client->queueUp(hashes) : m_client->queueDown(hashes);
        reply->then(this, tableAnswer(action, hashes, QString(), 1, agentOrNone(act)));
        return true;
    }
    // C54 QD2: the order an engine gives several hashes in one call is its own, so each goes
    // alone, after the last answered. Each top lands at the head, pushing the others down, so
    // the last given goes first; each bottom lands at the end, so the first given goes first.
    QStringList order = hashes;
    if (top)
        std::reverse(order.begin(), order.end());
    queueEach(
        order, 0, top, tableAnswer(action, hashes, QString(), int(order.size()), agentOrNone(act)));
    return true;
}

void App::queueEach(const QStringList &order,
                    qsizetype at,
                    bool top,
                    const std::function<void(const Result<Done> &)> &answer)
{
    const QStringList one{order.at(at)};
    const ServerSession session = m_sessions.current();
    auto *reply = top ? m_client->queueTop(one) : m_client->queueBottom(one);
    reply->then(this, [this, order, at, top, answer, session](const Result<Done> &result) {
        answer(result);
        if (session.over()) {
            // #385, DECISIONS C70: the rest was this server's too; it ends as the last one did.
            for (qsizetype i = at + 1; i < order.size(); ++i)
                answer(result);
            return;
        }
        if (at + 1 < order.size())
            queueEach(order, at + 1, top, answer);
    });
}

void App::retryTorrents(const QStringList &hashes)
{
    retryTorrents(hashes, AgentAct());
}

bool App::retryTorrents(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("retry"), hashes.size()) || !m_hasServer)
        return false;
    auto answer = tableAnswer(QStringLiteral("retry"), hashes, QString(), 1, agentOrNone(act));
    m_engine->problems()->noteStarted(hashes); // DECISIONS C39
    m_client->start(hashes)->then(this, [this, answer](const Result<Done> &result) {
        answer(result);
        if (!result.isError())
            m_engine->readErrorStops();
    });
    return true;
}

void App::forceStart(const QStringList &hashes)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("forceStart"), hashes.size()) || !m_hasServer)
        return;
    auto answer = tableAnswer(QStringLiteral("forceStart"), hashes);
    m_engine->problems()->noteStarted(hashes); // DECISIONS C39
    m_client->setForceStart(hashes, true)->then(this, [this, answer](const Result<Done> &result) {
        answer(result);
        if (!result.isError())
            m_engine->readErrorStops(); // a forced start starts a stopped torrent
    });
}

void App::recheck(const QStringList &hashes)
{
    recheck(hashes, AgentAct());
}

bool App::recheck(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("recheck"), hashes.size()) || !m_hasServer)
        return false;
    // Board 44 §2: a hybrid that errors after this is libtorrent's hybrid error (C17 D3).
    m_engine->problems()->noteRechecked(hashes);
    m_client->recheck(hashes)->then(
        this, tableAnswer(QStringLiteral("recheck"), hashes, QString(), 1, agentOrNone(act)));
    return true;
}

bool App::locate(const QStringList &hashes, const QString &path, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("locate"), hashes.size()) || !m_hasServer)
        return false;
    // C50 GT2: nothing moves; the engine's progress after a re-point isn't to be read
    // (research/294-locate), so the recheck always follows, and says.
    auto answer = tableAnswer(QStringLiteral("locate"), hashes, path, 1, agentOrNone(act));
    // The story says it was located, not moved outside omaseed: the poll that sees the new
    // save path may come before pointAt's answer, so it is marked before it is sent.
    QHash<QString, QString> was;
    const QString server = storyServerId();
    for (const QString &hash : hashes) {
        was.insert(hash, m_engine->torrents()->torrent(hash).savePath);
        m_locatedAt.insert(server + QLatin1Char('\n') + hash, QDateTime::currentDateTimeUtc());
    }
    const bool byAgent = !act.word.isEmpty();
    const auto fail = [this, hashes, answer, server](const ApiError &error) {
        for (const QString &hash : hashes)
            m_locatedAt.remove(server + QLatin1Char('\n') + hash);
        answer(Result<Done>(error));
    };
    const auto point = [this, hashes, answer, was, path, byAgent, fail](const QStringList &start) {
        m_client->pointAt(hashes, path)
            ->then(this,
                   [this, hashes, answer, was, path, byAgent, fail, start](
                       const Result<Done> &result) {
                       if (result.isError()) {
                           fail(result.error());
                           return;
                       }
                       recordLocated(was, path, byAgent);
                       m_engine->problems()->noteRechecked(hashes);
                       if (start.isEmpty()) {
                           m_client->recheck(hashes)->then(this, answer);
                           return;
                       }
                       m_client->recheck(hashes)->then(
                           this, [this, answer, start](const Result<Done> &result) {
                               if (result.isError()) {
                                   answer(result);
                                   return;
                               }
                               m_engine->problems()->noteStarted(start); // DECISIONS C39
                               m_client->start(start)->then(this, answer);
                           });
                   });
    };
    // #415: qBittorrent's check of a torrent in error and not stopped never ends, until a start
    // clears the error: it then reads the files and runs, as one missing its files does. Stopped
    // first, it would stay stopped after (scripts/dev/research/415-point-in-error).
    QStringList errored;
    if (addEngine() == EngineKind::Qbittorrent)
        for (const QString &hash : hashes)
            if (m_engine->torrents()->torrent(hash).status.phase == TorrentPhase::Errored)
                errored << hash;
    if (errored.isEmpty()) {
        point({});
        return true;
    }
    // Its state says only "error"; one a person stopped is asked for, and stays stopped.
    m_client->stoppedAmong(errored)->then(
        this, [errored, point, fail](const Result<QStringList> &stopped) {
            if (stopped.isError()) {
                fail(stopped.error());
                return;
            }
            QStringList start = errored;
            start.removeIf([&](const QString &hash) { return stopped.value().contains(hash); });
            point(start);
        });
    return true;
}

bool App::removeForAgent(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("remove"), hashes.size()) || !m_hasServer)
        return false;
    // C50 GT1: the torrent only; a remove through `do` never deletes a file.
    m_client->remove(hashes, false)
        ->then(this, tableAnswer(QStringLiteral("remove"), hashes, QString(), 1, agentOrNone(act)));
    return true;
}

bool App::deleteForAgent(const QStringList &hashes, const AgentAct &act, const DeleteOwnDone &own)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("delete"), hashes.size()) || !m_hasServer)
        return false;
    // C53: the torrents and their files, as the window's delete with the files toggle on;
    // C56 RF2: by the same path, so what else is in their folders stays.
    deleteWithFiles(hashes, agentOrNone(act), own);
    return true;
}

void App::reannounce(const QStringList &hashes)
{
    reannounce(hashes, AgentAct());
}

bool App::reannounce(const QStringList &hashes, const AgentAct &act)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("reannounce"), hashes.size()) || !m_hasServer)
        return false;
    m_client->reannounce(hashes)->then(
        this, tableAnswer(QStringLiteral("reannounce"), hashes, QString(), 1, agentOrNone(act)));
    return true;
}

void App::removeTrackers(const QString &hash, const QStringList &urls)
{
    if (hash.isEmpty() || urls.isEmpty() ||
        demoGuard(QStringLiteral("remove tracker"), int(urls.size())) || !m_hasServer)
        return;
    m_client->removeTrackers(hash, urls)->then(this, [this, hash](const Result<Done> &result) {
        reportActionResult(QStringLiteral("remove tracker"), result);
        if (!result.isError() && m_details->hash() == hash)
            m_details->refreshNow();
    });
}

void App::addTrackers(const QString &hash, const QStringList &urls)
{
    if (hash.isEmpty() || urls.isEmpty() || demoGuard(QStringLiteral("add trackers"), 1) ||
        !m_hasServer)
        return;
    m_client->addTrackers(hash, urls)->then(this, [this, hash](const Result<Done> &result) {
        reportActionResult(QStringLiteral("add tracker"), result);
        if (!result.isError() && m_details->hash() == hash)
            m_details->refreshNow();
    });
}

void App::loadDuplicateTrackers(const QString &hash, const QStringList &urls)
{
    if (hash.isEmpty())
        return;
    if (m_demoMode || !m_hasServer) {
        // The demo library has no trackers to ask for: every URL would be new.
        Q_EMIT duplicateTrackersLoaded(hash, TrackerMerge::missing(urls, {}), {});
        return;
    }
    m_client->trackers(hash)->then(
        this, [this, hash, urls](const Result<QList<TrackerEntry>> &result) {
            if (result.isError()) {
                Q_EMIT actionFailed(QString(), actionFailureText(result.error()));
                return;
            }
            QStringList existing;
            for (const TrackerEntry &entry : result.value()) {
                if (!TrackerMerge::key(entry.url).isEmpty())
                    existing.append(entry.url);
            }
            Q_EMIT duplicateTrackersLoaded(hash, TrackerMerge::missing(urls, existing), existing);
        });
}

void App::mergeTrackers(const QString &hash, const QStringList &urls)
{
    if (hash.isEmpty() || urls.isEmpty())
        return;
    if (demoGuard(QStringLiteral("merge trackers"), int(urls.size()))) {
        Q_EMIT trackersMerged(hash, int(urls.size()));
        return;
    }
    if (!m_hasServer)
        return;
    m_client->addTrackers(hash, urls)->then(this, [this, hash, urls](const Result<Done> &result) {
        if (result.isError()) {
            Q_EMIT actionFailed(QString(), actionFailureText(result.error()));
            return;
        }
        if (m_details->hash() == hash)
            m_details->refreshNow();
        Q_EMIT trackersMerged(hash, int(urls.size()));
    });
}

namespace {

/// Two library torrents already sharing one folder are one copy, not two: keep one match per
/// folder, the one that needs no layout change when there is a choice.
QVariantList oneCopyEach(const QVariantList &matches)
{
    QVariantList kept;
    QHash<QString, qsizetype> byFolder;
    for (const QVariant &value : matches) {
        const QVariantMap match = value.toMap();
        const QString folder = match.value(QStringLiteral("contentPath")).toString();
        const auto seen = byFolder.constFind(folder);
        if (seen == byFolder.constEnd()) {
            byFolder.insert(folder, kept.size());
            kept.append(match);
        } else if (match.value(QStringLiteral("layout")) == QStringLiteral("Original") &&
                   kept.at(*seen).toMap().value(QStringLiteral("layout")) !=
                       QStringLiteral("Original")) {
            kept[*seen] = match;
        }
    }
    return kept;
}

} // namespace

void App::findFilesMatch(const QString &token)
{
    const auto pending = m_pendingTorrentFiles.constFind(token);
    if (pending == m_pendingTorrentFiles.constEnd() || pending->files.isEmpty() || m_demoMode ||
        !m_hasServer) {
        Q_EMIT filesMatchFound(token, {});
        return;
    }
    qint64 total = 0;
    for (const TorrentFileEntry &file : pending->files)
        total += file.size;

    // Step 1 (docs/25 §3): complete torrents of the same total size, still where they were.
    // The server's `total_size` counts BEP-47 pad files, which a hybrid or v2 torrent puts
    // between its files (at most a piece each), and the file list leaves out: allow for them.
    const qint64 padding =
        qint64(pending->files.size()) * std::max<qint64>(pending->pieceLength, 0);
    TorrentModel *model = m_engine->torrents();
    QStringList candidates;
    for (int row = 0; row < model->count(); ++row) {
        const QString hash = model->data(model->index(row), TorrentModel::HashRole).toString();
        const Torrent &torrent = model->torrent(hash);
        if (hash == pending->torrentId || torrent.totalSize < total ||
            torrent.totalSize > total + padding || torrent.progress < 1.0 ||
            torrent.status.phase == TorrentPhase::Missing ||
            torrent.status.phase == TorrentPhase::Errored ||
            torrent.status.phase == TorrentPhase::Moving)
            continue;
        candidates.append(hash);
    }
    if (candidates.isEmpty()) {
        Q_EMIT filesMatchFound(token, {});
        return;
    }

    // Step 2: each candidate's files, as the server has them on disk.
    struct Search
    {
        int waiting = 0;
        QVariantList seeding;
        QVariantList others;
    };
    auto search = std::make_shared<Search>();
    search->waiting = int(candidates.size());
    const QString name = pending->name;
    const bool multiFile = pending->multiFile;
    const QList<TorrentFileEntry> files = pending->files;
    for (const QString &hash : candidates) {
        m_client->files(hash)->then(this, [=, this](const Result<QList<ContentFile>> &result) {
            if (!result.isError() && m_engine->torrents()->indexOfHash(hash) >= 0) {
                const Torrent &torrent = m_engine->torrents()->torrent(hash);
                LibraryMatch::Candidate candidate{torrent.savePath, torrent.contentPath, {}};
                for (const ContentFile &file : result.value())
                    candidate.files.append({file.path, file.size});
                const LibraryMatch::Result found =
                    LibraryMatch::match(name, multiFile, files, candidate);
                if (found.exact) {
                    const bool seeding = !torrent.status.isStopped();
                    const QVariantMap match{
                        {QStringLiteral("hash"), hash},
                        {QStringLiteral("name"), torrent.name},
                        {QStringLiteral("tracker"), QUrl(torrent.tracker).host()},
                        {QStringLiteral("stateText"), torrent.stateText()},
                        {QStringLiteral("ratioText"), Format::ratio(torrent.ratio)},
                        {QStringLiteral("seeding"), seeding},
                        {QStringLiteral("savePath"), found.savePath},
                        {QStringLiteral("layout"), found.layout},
                        {QStringLiteral("fileCount"), int(files.size())},
                        {QStringLiteral("contentPath"), torrent.contentPath},
                    };
                    (seeding ? search->seeding : search->others).append(match);
                }
            }
            if (--search->waiting == 0)
                Q_EMIT filesMatchFound(token, oneCopyEach(search->seeding + search->others));
        });
    }
}

void App::addWebSeeds(const QString &hash, const QStringList &urls)
{
    if (hash.isEmpty() || urls.isEmpty() || demoGuard(QStringLiteral("add HTTP sources"), 1) ||
        !m_hasServer)
        return;
    m_client->addWebSeeds(hash, urls)->then(this, [this, hash](const Result<Done> &result) {
        reportActionResult(QStringLiteral("add HTTP source"), result);
        if (!result.isError() && m_details->hash() == hash)
            m_details->refreshWebSeeds();
    });
}

void App::removeWebSeeds(const QString &hash, const QStringList &urls)
{
    if (hash.isEmpty() || urls.isEmpty() ||
        demoGuard(QStringLiteral("remove HTTP source"), int(urls.size())) || !m_hasServer)
        return;
    m_client->removeWebSeeds(hash, urls)->then(this, [this, hash](const Result<Done> &result) {
        reportActionResult(QStringLiteral("remove HTTP source"), result);
        if (!result.isError() && m_details->hash() == hash)
            m_details->refreshWebSeeds();
    });
}

void App::addPeers(const QString &hash, const QStringList &peers)
{
    if (hash.isEmpty() || peers.isEmpty() || demoGuard(QStringLiteral("add peers"), 1) ||
        !m_hasServer)
        return;
    m_client->addPeers(QStringList{hash}, peers)
        ->then(this, [this, hash](const Result<Done> &result) {
            reportActionResult(QStringLiteral("add peer"), result);
            if (!result.isError() && m_details->hash() == hash)
                m_details->refreshNow();
        });
}

void App::banPeers(const QStringList &addresses)
{
    if (addresses.isEmpty() || demoGuard(QStringLiteral("ban peer"), int(addresses.size())) ||
        !m_hasServer)
        return;
    m_client->banPeers(addresses)->then(this, [this](const Result<Done> &result) {
        reportActionResult(QStringLiteral("ban"), result);
        if (!result.isError())
            m_details->refreshNow();
    });
}

namespace {

QVariantMap peerInputMap(const core::PeerInputResult &result)
{
    return QVariantMap{{QStringLiteral("entries"), result.entries},
                       {QStringLiteral("invalid"), result.invalid}};
}

} // namespace

QVariantMap App::checkTrackerUrls(const QString &text) const
{
    return peerInputMap(core::PeerInput::trackerUrls(text));
}

QVariantMap App::checkPeers(const QString &text) const
{
    return peerInputMap(core::PeerInput::peers(text));
}

QVariantMap App::checkWebSeedUrls(const QString &text) const
{
    return peerInputMap(core::PeerInput::webSeedUrls(text));
}

void App::setCategory(const QStringList &hashes, const QString &name)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("category"), hashes.size()) || !m_hasServer)
        return;
    // C25 K15: Deluge keeps its labels lower case; the strip says the name it kept. C43 Y2:
    // a line per torrent at the OK (sendCategory).
    sendCategory(hashes,
                 name,
                 m_features.categoriesAreLabels
                     ? tableAnswer(QStringLiteral("label"), hashes, name.trimmed().toLower())
                     : tableAnswer(QStringLiteral("category"), hashes, name));
}

void App::addTags(const QStringList &hashes, const QStringList &tags)
{
    if (hashes.isEmpty() || tags.isEmpty() || demoGuard(QStringLiteral("addTags"), hashes.size()) ||
        !m_hasServer)
        return;
    // C25 K14: the outcome strip says "labelled" where the engine calls them labels. C43 Y3:
    // a line per torrent at the OK (sendTags).
    sendTags(hashes,
             tags,
             {},
             tableAnswer(m_features.tagsAreLabels ? QStringLiteral("addLabels")
                                                  : QStringLiteral("addTags"),
                         hashes,
                         tags.join(QStringLiteral(", "))),
             {});
}

void App::removeTags(const QStringList &hashes, const QStringList &tags)
{
    if (hashes.isEmpty() || tags.isEmpty() ||
        demoGuard(QStringLiteral("removeTags"), hashes.size()) || !m_hasServer)
        return;
    // C43 Y3: a line per torrent at the OK (sendTags).
    sendTags(hashes,
             {},
             tags,
             {},
             tableAnswer(m_features.tagsAreLabels ? QStringLiteral("removeLabels")
                                                  : QStringLiteral("removeTags"),
                         hashes,
                         tags.join(QStringLiteral(", "))));
}

void App::setLocation(const QStringList &hashes, const QString &path)
{
    if (hashes.isEmpty() || path.isEmpty() ||
        demoGuard(QStringLiteral("location"), hashes.size()) || !m_hasServer)
        return;
    // DECISIONS C16 L1, L9: every move is a job (board 43): checked first, sent in waves, its
    // log read for its whole life. The torrents go into the one folder, as set location
    // always did.
    m_move->startSelection(hashes, path, QStringLiteral("oneFolder"));
}

void App::requestGlobalLimits()
{
    if (m_demoMode) {
        // The demo server's own alt limits (DemoData::serverState), no normal ones.
        Q_EMIT globalLimitsLoaded(0, 0, 1024 * 1024, 200 * 1024);
        return;
    }
    if (!m_hasServer)
        return;
    // C32 D8 a: while a burst runs the set holds burst's limits, and what is edited here is the
    // turtle kept aside (setGlobalLimits). One that ends before the answer leaves the turtle it
    // had.
    std::optional<std::pair<qint64, qint64>> turtle;
    if (m_altPresets->burstOn())
        turtle = {m_altPresets->turtleDl(), m_altPresets->turtleUp()};
    m_client->globalLimits()->then(this, [this, turtle](const Result<GlobalLimits> &result) {
        if (result.isError()) {
            Q_EMIT actionFailed(QString(), actionFailureText(result.error()));
            return;
        }
        const GlobalLimits &limits = result.value();
        qint64 altDl = limits.altDownload.value_or(0);
        qint64 altUp = limits.altUpload.value_or(0);
        if (m_altPresets->burstOn()) {
            altDl = m_altPresets->turtleDl();
            altUp = m_altPresets->turtleUp();
        } else if (turtle) {
            altDl = turtle->first;
            altUp = turtle->second;
        }
        Q_EMIT globalLimitsLoaded(
            limits.download.value_or(0), limits.upload.value_or(0), altDl, altUp);
    });
}

void App::setGlobalLimits(qint64 dl, qint64 up, qint64 altDl, qint64 altUp)
{
    Q_EMIT globalLimitsRequested(dl, up, altDl, altUp);
    if (demoGuard(QStringLiteral("globalLimits"), 1) || !m_hasServer)
        return;

    // A negative value leaves that limit as it is.
    const auto given = [](qint64 value) {
        return value >= 0 ? std::optional<qint64>(value) : std::nullopt;
    };
    GlobalLimits changes{given(dl), given(up), std::nullopt, std::nullopt};
    // C32 D8 a: while omaseed's burst holds the set, the alternative limits typed here are the
    // turtle's, saved to be written back when the burst ends.
    if (m_altPresets->burstOn()) {
        QVariantMap turtle;
        if (altDl >= 0)
            turtle.insert(QStringLiteral("alt_dl_limit"), altDl);
        if (altUp >= 0)
            turtle.insert(QStringLiteral("alt_up_limit"), altUp);
        m_altPresets->apply(turtle);
    } else {
        changes.altDownload = given(altDl);
        changes.altUpload = given(altUp);
    }
    if (changes == GlobalLimits())
        return;
    m_client->setGlobalLimits(changes)->then(this, [this](const Result<Done> &result) {
        reportActionResult(QStringLiteral("limits"), result);
        // The word follows the sets (docs/31 §3): read them back.
        if (!result.isError())
            m_prefs->reload();
    });
}

QUrl App::urlAfterPreferences(const QUrl &url,
                              const QVariantMap &changes,
                              const QVariantMap &before)
{
    QUrl moved = url;
    const QString portKey = QStringLiteral("web_ui_port");
    const QString httpsKey = QStringLiteral("use_https");
    const bool wasHttps = url.scheme() == QLatin1String("https");
    if (changes.contains(portKey)) {
        const int oldPort = before.value(portKey).toInt();
        const int newPort = changes.value(portKey).toInt();
        if (oldPort > 0 && newPort > 0 && url.port(wasHttps ? 443 : 80) == oldPort)
            moved.setPort(newPort);
    }
    if (changes.contains(httpsKey)) {
        const int port = moved.port(wasHttps ? 443 : 80);
        const int webUiPort = changes.value(portKey, before.value(portKey)).toInt();
        // Only a URL that talks to qBittorrent itself changes scheme; a proxy in front
        // keeps its own.
        if (webUiPort <= 0 || port == webUiPort)
            moved.setScheme(changes.value(httpsKey).toBool() ? QStringLiteral("https")
                                                             : QStringLiteral("http"));
    }
    return moved;
}

void App::followServerPreferences(const QVariantMap &changes, const QVariantMap &before)
{
    if (m_demoMode || !m_hasServer || m_server.id == QLatin1String("environment"))
        return;
    QVariantMap fields = m_serverList->serverMap(m_server.id);
    if (fields.isEmpty())
        return;
    bool loginTouched = false;
    QString secret;
    if (m_server.authMode == AuthMode::Cookie) {
        const QString userKey = QStringLiteral("web_ui_username");
        const QString passKey = QStringLiteral("web_ui_password");
        if (changes.contains(userKey) && changes.value(userKey).toString() != m_server.username) {
            fields.insert(QStringLiteral("username"), changes.value(userKey).toString());
            loginTouched = true;
        }
        if (changes.contains(passKey) && !changes.value(passKey).toString().isEmpty()) {
            secret = changes.value(passKey).toString();
            loginTouched = true;
        }
    }
    const QUrl url = urlAfterPreferences(m_server.url, changes, before);
    if (url == m_server.url && !loginTouched)
        return;

    const ServerSession session = m_sessions.current();
    const auto follow = [this, fields, secret, loginTouched, session](const QUrl &target) {
        if (session.over() || (target == m_server.url && !loginTouched))
            return;
        QVariantMap moved = fields;
        moved.insert(QStringLiteral("url"), target.toString());
        qInfo().noquote() << QStringLiteral("server: following its own Web UI change");
        followServer(moved, secret);
    };
    // qBittorrent moves its Web UI once it has answered; give it a moment before the next
    // request goes to the new place.
    if (url.scheme() == m_server.url.scheme()) {
        QTimer::singleShot(750, this, [follow, url]() { follow(url); });
        return;
    }
    // HTTPS turned on without a usable certificate and key: qBittorrent answers use_https
    // true and goes on in HTTP ("HTTPS setup failed, fallback to HTTP"). Only a scheme the
    // Web UI really speaks is followed, or the app would shut itself out.
    const QUrl stay = [&]() {
        QUrl kept = url;
        kept.setScheme(m_server.url.scheme());
        return kept;
    }();
    probeWebUi(
        url,
        [this, follow, url, stay, session](bool answers) {
            if (session.over())
                return;
            if (answers) {
                follow(url);
                return;
            }
            qWarning().noquote() << QStringLiteral(
                                        "server: the Web UI did not answer on %1; staying on %2")
                                        .arg(url.toString(QUrl::RemoveUserInfo),
                                             stay.toString(QUrl::RemoveUserInfo));
            Q_EMIT webUiNotFollowed(
                url.scheme() == QLatin1String("https")
                    ? tr("qBittorrent could not start HTTPS (it needs a certificate and a key) "
                         "and stays on HTTP, so omaseed does too")
                    : tr("the Web UI did not answer on %1, so omaseed stays on %2")
                          .arg(url.toString(QUrl::RemoveUserInfo),
                               stay.toString(QUrl::RemoveUserInfo)));
            // qBittorrent restarted its Web UI all the same, and the session went with it:
            // sign in again where it still is.
            if (stay == m_server.url)
                setDefaultServer(m_server.id);
            else
                follow(stay);
        },
        8);
}

void App::probeWebUi(const QUrl &base, std::function<void(bool)> done, int attempts)
{
    if (m_probeNam == nullptr)
        m_probeNam = new QNetworkAccessManager(this);
    // Any answer at the engine's own address will do, signed in or not.
    QNetworkRequest request(m_client->reachableUrl(base));
    // An HTTP server never answers a TLS hello, so a wrong scheme ends at this timeout.
    request.setTransferTimeout(1500);
    QNetworkReply *reply = m_probeNam->get(request);
    // A certificate shown is HTTPS up, trusted or not. A TLS failure without one is the
    // handshake meeting a plain HTTP server.
    auto certificateSeen = std::make_shared<bool>(false);
    connect(reply, &QNetworkReply::sslErrors, this, [certificateSeen](const QList<QSslError> &) {
        *certificateSeen = true;
    });
    connect(reply,
            &QNetworkReply::finished,
            this,
            [this, reply, base, done = std::move(done), attempts, certificateSeen]() mutable {
                reply->deleteLater();
                if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid() ||
                    *certificateSeen) {
                    done(true);
                    return;
                }
                if (attempts <= 1) {
                    done(false);
                    return;
                }
                QTimer::singleShot(
                    500, this, [this, base, done = std::move(done), attempts]() mutable {
                        probeWebUi(base, std::move(done), attempts - 1);
                    });
            });
}

void App::followRotatedApiKey(const QString &key)
{
    if (m_demoMode || !m_hasServer || m_server.authMode != AuthMode::ApiKey)
        return;
    const QVariantMap fields = m_serverList->serverMap(m_server.id);
    if (fields.isEmpty())
        return;
    m_client->setApiKey(key);
    followServer(fields, key);
}

void App::followServer(const QVariantMap &fields, const QString &secret)
{
    if (m_serverList->follow(fields, secret))
        setDefaultServer(m_server.id); // tries an unsaved one again, and says so
}

void App::setLimits(const QStringList &hashes,
                    qint64 dl,
                    qint64 ul,
                    double ratio,
                    qint64 seedingMinutes,
                    const QString &shareLimitAction,
                    qint64 inactiveSeedingMinutes)
{
    Q_EMIT limitsRequested(
        hashes, dl, ul, ratio, seedingMinutes, shareLimitAction, inactiveSeedingMinutes);
    if (hashes.isEmpty() || demoGuard(QStringLiteral("limits"), hashes.size()) || !m_hasServer)
        return;

    // C18 D2: one strip for the two or three requests.
    auto answer =
        tableAnswer(QStringLiteral("limits"), hashes, QString(), 1 + (dl != -1) + (ul != -1));
    if (dl != -1)
        m_client->setDownloadLimit(hashes, dl)->then(this, answer);
    if (ul != -1)
        m_client->setUploadLimit(hashes, ul)->then(this, answer);

    // The seeding times are in minutes; the caller (LimitsSheet) has already converted its
    // days field, and speaks the Limits sheet's codes (-2 the server's default, -1 none,
    // ShareLimits.hpp), which the engine spells its own way. The action (T5.5 Q14) travels
    // only when the server knows the field; a server still without a version answer gets the
    // field too, since 5.2.3 (the server this ships against) refuses the call without it.
    std::optional<QString> action;
    if (m_engine->globalState()->apiVersion().isEmpty() || m_features.shareLimitAction())
        action = shareLimitAction;
    m_client
        ->setShareLimits(hashes,
                         RatioLimit::fromCode(ratio),
                         MinutesLimit::fromCode(seedingMinutes),
                         MinutesLimit::fromCode(inactiveSeedingMinutes),
                         action)
        ->then(this, answer);
}

void App::rename(const QString &hash, const QString &name)
{
    if (hash.isEmpty() || name.isEmpty() || demoGuard(QStringLiteral("rename"), 1) || !m_hasServer)
        return;
    auto answer = tableAnswer(QStringLiteral("rename"), {hash}, name);
    // DECISIONS C38 R1: the story's line says the name it had when the rename was sent, once
    // the server answers OK; R7: on an engine that renames the folder on disk too (K28).
    StoryEntry rename;
    rename.hash = hash;
    rename.what = StoryEntry::What::Torrent;
    rename.was = m_engine->torrents()->torrent(hash).name;
    rename.now = name;
    rename.disk = m_features.renameOnDisk;
    // R4: the next poll shows this rename too, maybe before its OK lands; noted, it is no
    // second line.
    const int sent = noteSentRename(hash, name);
    m_client->rename(hash, name)
        ->then(
            this,
            [this, answer, rename, sent, serverId = storyServerId()](const Result<Done> &result) {
                answer(result);
                if (serverId == storyServerId())
                    settleSentRename(rename.hash, sent, !result.isError());
                if (result.isError())
                    return;
                StoryEntry done = rename;
                done.at = QDateTime::currentDateTimeUtc();
                recordRename(serverId, done);
                // #249: the strip and the story say it now; the row and the details' header
                // read the name from the polls, so one goes now rather than up to an
                // interval later.
                m_engine->pollSoon();
            });
}

void App::queueUp(const QStringList &hashes)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("queueUp"), hashes.size()) || !m_hasServer)
        return;
    m_client->queueUp(hashes)->then(this, tableAnswer(QStringLiteral("queueUp"), hashes));
}

void App::queueDown(const QStringList &hashes)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("queueDown"), hashes.size()) || !m_hasServer)
        return;
    m_client->queueDown(hashes)->then(this, tableAnswer(QStringLiteral("queueDown"), hashes));
}

// --- docs/12 G4: per-torrent options ----------------------------------------------------------
//
// Each call sets every hash to one value, so a mixed selection comes out uniform. The two
// toggle endpoints flip whatever they are given, so only the hashes not already at `on` go
// to any of them. In demo mode the fictional rows flip locally, through the same merge a sync
// diff takes, so the pane and the menu show the change. Against a server the change shows at
// once too (M12), as a pending value in the engine that the server's answer settles.

QStringList App::hashesNotAt(const QStringList &hashes,
                             bool on,
                             bool Torrent::*member,
                             TorrentField field) const
{
    QStringList wrong;
    const TorrentModel *torrents = m_engine->torrents();
    for (const QString &hash : hashes) {
        if (torrents->indexOfHash(hash) < 0)
            continue;
        const std::optional<TorrentPatch> pending = m_engine->pendingTorrentValue(hash, field);
        const bool current = pending ? pending->values.*member : torrents->torrent(hash).*member;
        if (current != on)
            wrong.append(hash);
    }
    return wrong;
}

void App::sendOption(const QStringList &hashes,
                     bool on,
                     bool Torrent::*member,
                     TorrentField field,
                     Reply<Done> *reply,
                     const QString &action)
{
    for (const QString &hash : hashes)
        m_engine->setPendingTorrentValue(TorrentPatch(hash).set(member, field, on));
    const QPointer<SyncEngine> engine(m_engine);
    auto answer = tableAnswer(action, hashes, on ? QStringLiteral("on") : QStringLiteral("off"));
    reply->then(this, [engine, hashes, field, answer](const Result<Done> &result) {
        if (engine) {
            for (const QString &hash : hashes)
                engine->settlePendingTorrentValue(hash, field, result.isError());
        }
        answer(result);
    });
}

void App::setSequentialDownload(const QStringList &hashes, bool on)
{
    const auto member = &Torrent::seqDl;
    const TorrentField field = TorrentField::SeqDl;
    const QString action = QStringLiteral("sequential");
    const QStringList flip = hashesNotAt(hashes, on, member, field);
    if (flip.isEmpty() || applyDemoOption(flip, member, field, on, action) || !m_hasServer)
        return;
    sendOption(flip, on, member, field, m_client->toggleSequentialDownload(flip), action);
}

void App::setFirstLastPiecePrio(const QStringList &hashes, bool on)
{
    const auto member = &Torrent::firstLastPiecePrio;
    const TorrentField field = TorrentField::FirstLastPiecePrio;
    const QString action = QStringLiteral("firstLast");
    const QStringList flip = hashesNotAt(hashes, on, member, field);
    if (flip.isEmpty() || applyDemoOption(flip, member, field, on, action) || !m_hasServer)
        return;
    sendOption(flip, on, member, field, m_client->toggleFirstLastPiece(flip), action);
}

void App::setSuperSeeding(const QStringList &hashes, bool on)
{
    const auto member = &Torrent::superSeeding;
    const TorrentField field = TorrentField::SuperSeeding;
    const QString action = QStringLiteral("superSeeding");
    const QStringList change = hashesNotAt(hashes, on, member, field);
    if (change.isEmpty() || applyDemoOption(change, member, field, on, action) || !m_hasServer)
        return;
    sendOption(change, on, member, field, m_client->setSuperSeeding(change, on), action);
}

void App::setAutoManagement(const QStringList &hashes, bool on)
{
    const auto member = &Torrent::autoTmm;
    const TorrentField field = TorrentField::AutoTmm;
    const QString action = QStringLiteral("autoManagement");
    const QStringList change = hashesNotAt(hashes, on, member, field);
    if (change.isEmpty() || applyDemoOption(change, member, field, on, action) || !m_hasServer)
        return;
    sendOption(change, on, member, field, m_client->setAutoManagement(change, on), action);
}

bool App::applyDemoOption(const QStringList &hashes,
                          bool Torrent::*member,
                          TorrentField field,
                          bool on,
                          const QString &action)
{
    if (!m_demoMode)
        return false;
    SyncDelta delta;
    for (const QString &hash : hashes)
        delta.torrents.append(TorrentPatch(hash).set(member, field, on));
    m_engine->applyDemoData(delta);
    qInfo().noquote() << QStringLiteral("demo: %1 %2 on %3").arg(action).arg(on).arg(hashes.size());
    return true;
}

void App::remove(const QStringList &hashes, bool deleteFiles)
{
    if (hashes.isEmpty() || demoGuard(QStringLiteral("delete"), hashes.size()) || !m_hasServer)
        return;
    if (deleteFiles) {
        // C56 RF2 (#346): what else is in their folders stays (AppDelete.cpp).
        deleteWithFiles(hashes, std::nullopt);
        return;
    }
    m_client->remove(hashes, false)->then(this, tableAnswer(QStringLiteral("delete"), hashes));
}

void App::copyToClipboard(const QString &text) const
{
    if (text.isEmpty())
        return;
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

void App::openFolder(const QString &hash)
{
    if (hash.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    // A torrent without metadata yet (a stopped magnet) has no content path; the save
    // folder is the next best thing to show.
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    const QString remote = torrent.contentPath.isEmpty() ? torrent.savePath : torrent.contentPath;
    QString local = mapContentPathToLocal(remote);
    if (local.isEmpty()) {
        qInfo().noquote() << QStringLiteral("open folder: no path known for %1").arg(hash);
        return;
    }
    // DECISIONS C52 S8 (#356): the daemon's path, where this machine can't see it, means
    // nothing to the file manager. Its save folder when that alone is here; else say so.
    if (!QFileInfo::exists(local)) {
        const QString save = mapContentPathToLocal(torrent.savePath);
        if (!save.isEmpty() && QFileInfo::exists(save)) {
            local = save;
        } else {
            const bool mapped = pathMapEnabled() && serverPathMap().covers(remote);
            qInfo().noquote()
                << QStringLiteral("open folder: %1 is not on this machine").arg(local);
            if (mapped)
                Q_EMIT actionFailed(QStringLiteral("open folder"),
                                    tr("%1 is not on this computer").arg(local));
            else
                Q_EMIT actionFailed(
                    QString(),
                    tr("omaseed can't see this server's disks: the folder is %1 on the server "
                       "· a path map in Settings › Servers makes it openable")
                        .arg(remote));
            return;
        }
    }
    if (m_xdg.isNull())
        return;
    qInfo().noquote() << QStringLiteral("open folder: %1").arg(local);
    m_xdg->showInFileManager(local);
}

void App::showBothFolders(const QString &hash)
{
    if (hash.isEmpty() || m_xdg.isNull() || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    const QString from = mapContentPathToLocal(torrent.contentPath);
    const QString to = mapContentPathToLocal(torrent.savePath);
    qInfo().noquote() << QStringLiteral("show both folders: %1 · %2").arg(from, to);
    if (!from.isEmpty())
        m_xdg->showInFileManager(from);
    if (!to.isEmpty())
        m_xdg->showInFileManager(to);
}

void App::downloadRestThere(const QString &hash)
{
    const MoveController::CopyShort copy = m_move->copyShortOf(hash);
    if (copy.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    if (locate({hash}, copy.to, AgentAct()))
        m_move->dismissCopyShort(hash);
}

void App::showBothCopies(const QString &hash)
{
    const MoveController::CopyShort copy = m_move->copyShortOf(hash);
    if (copy.isEmpty() || m_xdg.isNull() || m_engine->torrents()->indexOfHash(hash) < 0)
        return;
    // Its content below its save path, as it lies at the source and at the copy there.
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    const QString save = SharedData::normalize(torrent.savePath);
    const QString content = SharedData::normalize(torrent.contentPath);
    const QString below = content.startsWith(save + QLatin1Char('/'))
                              ? content.mid(save.size() + 1).section(QLatin1Char('/'), 0, 0)
                              : QString();
    const auto at = [&below](const QString &folder) {
        return below.isEmpty() ? folder : folder + QLatin1Char('/') + below;
    };
    const QString from = mapContentPathToLocal(at(save));
    const QString to = mapContentPathToLocal(at(copy.to));
    qInfo().noquote() << QStringLiteral("show both copies: %1 · %2").arg(from, to);
    if (!from.isEmpty())
        m_xdg->showInFileManager(from);
    if (!to.isEmpty())
        m_xdg->showInFileManager(to);
}

QString App::stuckMoveCopies(const QString &hash) const
{
    if (hash.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return {};
    const Torrent torrent = m_engine->torrents()->torrent(hash);
    if (!ProblemMatch::isStuckMove(torrent))
        return {};
    // The content as it would be in the destination: its path under the incomplete folder,
    // put under the save path.
    const QString from = SharedData::normalize(torrent.downloadPath);
    const QString content = SharedData::normalize(torrent.contentPath);
    const QString relative = content.mid(from.size() + 1);
    const QString there = SharedData::normalize(torrent.savePath) + QLatin1Char('/') + relative;
    const PartialCopies copies = PartialCopies::read(m_freeSpace.localPathFor(there));
    if (!copies.seen)
        return {};
    if (copies.files == 0)
        return tr("No partial copies are left in the destination.");
    return tr("Partial copies are left in %1: %2, %3.")
        .arg(there, tr("%n files", nullptr, copies.files), Format::size(copies.bytes));
}

QString App::pickDirectory(const QString &startDir) const
{
    QFileDialog dialog(nullptr, tr("Choose a location"), startDir);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly);
    return runPicker(dialog, m_dialogParent).value(0);
}

QString App::browseStartFor(const QString &serverPath) const
{
    if (!pathMapEnabled())
        return serverPath;
    const PathMap map = serverPathMap();
    return map.covers(serverPath) ? map.toLocal(serverPath) : serverPath;
}

QVariantMap App::serverPathForPick(const QString &localPath) const
{
    QVariantMap answer{{QStringLiteral("path"), localPath},
                       {QStringLiteral("local"), localPath},
                       {QStringLiteral("mapped"), false},
                       {QStringLiteral("outside"), false},
                       {QStringLiteral("mappings"), QString()}};
    const PathMap map = serverPathMap();
    if (localPath.isEmpty() || !pathMapEnabled() || map.count() == 0)
        return answer;
    QStringList pairs;
    for (const PathMap::Mapping &mapping : map.mappings())
        pairs.append(QStringLiteral("%1 → %2").arg(mapping.local, mapping.remote));
    answer.insert(QStringLiteral("mappings"), pairs.join(QStringLiteral(", ")));
    if (map.coversLocal(localPath)) {
        answer.insert(QStringLiteral("path"), map.toRemote(localPath));
        answer.insert(QStringLiteral("mapped"), true);
    } else {
        answer.insert(QStringLiteral("outside"), true);
    }
    return answer;
}

// --- end T4.3 ------------------------------------------------------------------------------

// --- T4.5: settings ------------------------------------------------------------------------
// The settings modal's half of App (spec v2 §5 Fig. 16, §3 Fig. 9). See the block at the end
// of App.hpp for what it adds and why it sits here rather than woven through the file.

void App::attachTheme(omaseed::integration::ThemeReader *reader)
{
    m_themeReader = reader;
    loadSettings();
    applyAppearance();
    if (reader && reader->userSkins())
        connect(reader->userSkins(),
                &omaseed::integration::UserSkins::changed,
                this,
                &App::userSkinsChanged,
                Qt::UniqueConnection);
    // C67 WT10: the status file names the skin in force.
    if (reader)
        connect(reader,
                &omaseed::integration::ThemeReader::skinChanged,
                this,
                &App::updateStatusSkin,
                Qt::UniqueConnection);
    Q_EMIT userSkinsChanged();
}

QString App::addServer(const QVariantMap &fields, const QString &secret)
{
    // A demo keeps its servers in memory (applyDemoData); their secrets stay out of the
    // keychain for the same reason.
    m_servers->clearSaveError();
    const QString id = m_serverList->add(fields, m_demoMode ? QString() : secret);
    if (id.isEmpty()) {
        sayServersNotSaved();
        return {};
    }
    qInfo().noquote() << QStringLiteral("server added: %1").arg(id);
    // The first server ever added is made default by the model, and there is no engine
    // running yet: move onto it so the table fills without a restart.
    if (!m_hasServer && m_servers->defaultId() == id) {
        setDefaultServer(id);
    } else {
        Q_EMIT serverChanged();
        // #201 F5: count what the new server holds, so the rail's row has a number at once
        // (ServerListModel::setProbeResult keeps it as last seen).
        const std::optional<Server> added = m_servers->byId(id);
        if (!m_demoMode && added && isEngineDriven(added->engine) && !m_probing.contains(id)) {
            m_probing.insert(id);
            if (!secret.isEmpty())
                runServerTest(*added, secret, false, added->engine);
            else
                withStoredSecret(*added, [this, server = *added](const QString &stored) {
                    runServerTest(server, stored, false, server.engine);
                });
        }
    }
    return id;
}

bool App::updateServer(const QVariantMap &fields, const QString &secret)
{
    m_servers->clearSaveError();
    if (!m_serverList->update(fields, m_demoMode ? QString() : secret)) {
        sayServersNotSaved();
        return false;
    }
    const QString id = fields.value(QStringLiteral("id")).toString();
    // Editing the server the engine is on has to reach the live client, or the change only
    // shows after a restart.
    if (m_hasServer && !m_demoMode && m_server.id == id)
        setDefaultServer(id);
    else
        Q_EMIT serverChanged();
    return true;
}

QString App::serversSaveError() const
{
    QString error = m_servers->saveError();
    return error.replace(QDir::homePath() + QLatin1Char('/'), QStringLiteral("~/"));
}

void App::sayServersNotSaved()
{
    if (const QString error = serversSaveError(); !error.isEmpty())
        Q_EMIT actionFailed(QStringLiteral("save servers"), error);
}

bool App::removeServer(const QString &id)
{
    const bool wasLive = m_hasServer && m_server.id == id;
    m_servers->clearSaveError();
    if (!m_serverList->remove(id)) {
        sayServersNotSaved();
        return false;
    }
    qInfo().noquote() << QStringLiteral("server removed: %1").arg(id);
    if (wasLive) {
        // Same teardown as a switch: nothing of the removed server may keep running, reach
        // the next one, or stay on screen when there is no next one.
        beginServerSession();
        m_engine->stop();
        m_engine->setClient(nullptr);
        m_engine->setClient(m_client);
        m_client->clearAuth();
        m_client->setPinnedCertificate(QString());
        m_client->setBaseUrl(QUrl());
        m_prefs->reset();
        m_engine->globalState()->setServerName(QString());
        m_serverLost = false;
        setServerConnecting(false);
        m_hasServer = false;
        m_server = Server();
        updateTray();
        const std::optional<Server> next = m_servers->defaultServer();
        if (next)
            setDefaultServer(next->id);
    }
    Q_EMIT serverChanged();
    return true;
}

bool App::setDefaultServer(const QString &id)
{
    const std::optional<Server> server = m_servers->byId(id);
    if (!server)
        return false;
    // Not written, it is the one this run is on all the same (DECISIONS C77 SV2).
    if (!m_servers->setDefault(id))
        sayServersNotSaved();

    beginServerSession();
    if (!m_demoMode) {
        // A different server is a different world: stop, throw away the rid, the models and
        // the probe (setClient(nullptr) does all three), then configure and start again.
        m_engine->stop();
        m_engine->setClient(nullptr);
        m_engine->setClient(m_client);
        m_serverLost = false;
        applyServer(*server);
    }
    qInfo().noquote() << QStringLiteral("server: %1 (%2) is now default")
                             .arg(server->url.toString(QUrl::RemoveUserInfo), server->name);
    Q_EMIT serverChanged();
    updateTray();
    return true;
}

void App::testServer(const QVariantMap &fields, const QString &secret)
{
    const Server server = ServerListModel::serverFromMap(fields);
    // C25 K4: the engine row's chip. "recognise" (or none, on a server not saved yet) asks
    // each engine in K5's order; a picked engine is the only one asked; a saved server tested
    // as it is asks the engine it is stored with.
    const QString choice = fields.value(QStringLiteral("engineChoice")).toString();
    EngineKind only = EngineKind::Unknown;
    if (choice.isEmpty())
        only = server.id.isEmpty() || !fields.contains(QStringLiteral("engine"))
                   ? EngineKind::Unknown
                   : server.engine;
    else if (choice != QLatin1String("recognise"))
        only = engineKindFromString(choice);

    if (m_demoMode) {
        // There is no network behind a demo run, and the sheet still has to show something.
        QTimer::singleShot(0, this, [this, server]() {
            Q_EMIT serverTested(server.id,
                                true,
                                QStringLiteral("5.2.3"),
                                QStringLiteral("2.15.1"),
                                142,
                                3,
                                QString(),
                                QString(),
                                testInfo(EngineKind::Qbittorrent, server.url));
        });
        return;
    }

    // C28: a saved server of an engine this build doesn't know (a newer build's) is never
    // asked; the sheet says why instead. A Transmission or a Deluge is: its test recognises it
    // and says in K9's words that this build can't drive it yet (C25, runServerTest).
    if (const std::optional<Server> stored =
            server.id.isEmpty() ? std::nullopt : m_servers->byId(server.id);
        stored && stored->engine == EngineKind::Unknown) {
        // #179: refused in the sheet's words, with no "save anyway" (K8), and the engine as
        // servers.json spells it, so a save keeps it.
        const ErrorWords::Text words = ErrorWords::forEngine(*stored);
        QVariantMap info = testInfo(EngineKind::Unknown, stored->url);
        info.insert(QStringLiteral("engine"), stored->extra.value(QStringLiteral("engine")));
        info.insert(QStringLiteral("engineName"), stored->engineName());
        info.insert(QStringLiteral("refused"), true);
        QTimer::singleShot(0, this, [this, id = server.id, words, info]() {
            Q_EMIT serverTested(
                id, false, QString(), QString(), -1, -1, words.headline, words.line, info);
        });
        return;
    }

    if (!server.url.isValid() || server.url.host().isEmpty()) {
        QTimer::singleShot(0, this, [this, server]() {
            Q_EMIT serverTested(
                server.id, false, QString(), QString(), -1, -1, tr("not a URL"), QString());
        });
        return;
    }

    // C25 K10: the daemon step's "use this daemon" connects deluge-web to it, then tests.
    const QString connectHost = server.engine == EngineKind::Deluge
                                    ? fields.value(QStringLiteral("connectDaemon")).toString()
                                    : QString();
    const auto run = [this, server, only, connectHost](const QString &resolved) {
        if (connectHost.isEmpty()) {
            runServerTest(server, resolved, true, only);
            return;
        }
        QElapsedTimer elapsed;
        elapsed.start();
        runEngineTest(server, resolved, true, elapsed, EngineKind::Deluge, connectHost);
    };

    if (!secret.isEmpty() || server.authMode == AuthMode::None || server.id.isEmpty()) {
        run(secret);
        return;
    }

    // An existing server tested without retyping its key: read the stored one first.
    const SecretStore::Kind kind =
        usesPassword(server.authMode) ? SecretStore::Kind::Password : SecretStore::Kind::ApiKey;
    auto *job = m_secrets->secret(server.id, kind, this);
    connect(job,
            &SecretStoreJob::finished,
            this,
            [run](bool ok, const QString &value, const QString &) { run(ok ? value : QString()); });
}

QVariantMap App::testInfo(EngineKind engine, const QUrl &endpoint) const
{
    return {{QStringLiteral("engine"), engineKindToString(engine)},
            {QStringLiteral("engineName"), engineDisplayName(engine)},
            {QStringLiteral("endpoint"), endpoint.toString(QUrl::RemoveUserInfo)},
            {QStringLiteral("refused"), false},
            {QStringLiteral("unrecognised"), false}};
}

void App::runServerTest(const Server &server, const QString &secret, bool announce, EngineKind only)
{
    if (only == EngineKind::Qbittorrent) {
        // A qBittorrent asked for by name: its signed-in probe straight away, as before E3.
        QElapsedTimer elapsed;
        elapsed.start();
        runEngineTest(server, secret, announce, elapsed, EngineKind::Qbittorrent);
        return;
    }

    // C25 K5: which engine answers, asked once each without the login.
    auto *recognizer = new EngineRecognizer(this);
    recognizer->setTimeout(std::chrono::seconds(8));
    recognizer->setPinnedCertificate(server.certificateSha256);
    if (server.authMode == AuthMode::Cookie || server.authMode == AuthMode::Password)
        recognizer->setCredentials(server.username, secret);
    QElapsedTimer elapsed;
    elapsed.start();
    const QString id = server.id;
    connect(
        recognizer,
        &EngineRecognizer::finished,
        this,
        [this, recognizer, server, secret, announce, elapsed, id](const Recognition &found) {
            recognizer->deleteLater();
            // C14 E4: an engine this build drives goes on to its own signed-in probe and
            // count; a version it refuses (K8) stops here, in the recogniser's words.
            if (found.recognised() && !found.signInRefused &&
                engineSupport(found.engine, found.version, found.apiVersion).usable()) {
                runEngineTest(server, secret, announce, elapsed, found.engine);
                return;
            }
            const int latency = int(elapsed.elapsed());
            QVariantMap info = testInfo(found.engine, found.endpoint);
            QString error;
            QString detail;
            QString version = found.version;
            QString apiVersion = found.apiVersion;
            if (found.outcome == Recognition::Outcome::Failed) {
                // As the engine's own probe would have said it.
                const QString pinned = server.certificateSha256;
                error = found.error.toString();
                if (found.error.kind() == ApiError::Kind::Certificate) {
                    detail = error;
                    error = certificateRefusedText(pinned);
                    if (announce)
                        Q_EMIT serverCertificateRefused(
                            id, found.error.certificateSha256(), pinned);
                }
            } else if (found.outcome == Recognition::Outcome::Unrecognised) {
                // K8: says so, and "save anyway" stays.
                info.insert(QStringLiteral("unrecognised"), true);
                const QList<EngineKind> asked = found.asked;
                error = asked.size() == 1
                            ? tr("%1 didn't answer as %2")
                                  .arg(server.url.toString(QUrl::RemoveUserInfo),
                                       engineDisplayName(asked.first()))
                            : tr("%1 answered, but not as qBittorrent, Transmission or Deluge")
                                  .arg(server.url.toString(QUrl::RemoveUserInfo));
                detail = found.error.toString();
            } else if (found.signInRefused) {
                error = credentialRefusedText(ApiError(ApiError::Kind::Unauthorized, {}),
                                              server.authMode);
                detail = tr("%1 turned the login down").arg(engineDisplayName(found.engine));
            } else if (found.wantsSignIn) {
                // #252: a Transmission with rpc-authentication-required answers 401 before
                // it names its version, so this is a login to ask for, not a version
                // to refuse.
                error = credentialRefusedText(ApiError(ApiError::Kind::Unauthorized, {}),
                                              AuthMode::None);
                detail =
                    tr("%1 asks for a username and password").arg(engineDisplayName(found.engine));
            } else {
                // K8, K9: a version omaseed refuses, or an engine it can't drive yet.
                const EngineSupport support =
                    engineSupport(found.engine, found.version, found.apiVersion);
                info.insert(QStringLiteral("refused"), !support.usable());
                info.insert(QStringLiteral("versionRefused"), support.versionRefused);
                error = support.refusal;
                detail = support.advice;
            }
            info.insert(QStringLiteral("wantsSignIn"), found.wantsSignIn);
            info.insert(QStringLiteral("daemons"), found.daemons);
            info.insert(QStringLiteral("daemonConnected"), found.daemonConnected);
            m_probing.remove(id);
            m_serverList->setProbeResult(id,
                                         false,
                                         QString(),
                                         QString(),
                                         -1,
                                         latency,
                                         error,
                                         info.value("engine").toString());
            if (announce)
                Q_EMIT serverTested(
                    id, false, version, apiVersion, -1, latency, error, detail, info);
        });
    recognizer->start(server.url, only);
}

void App::runEngineTest(const Server &server,
                        const QString &secret,
                        bool announce,
                        const QElapsedTimer &elapsed,
                        EngineKind engine,
                        const QString &connectHost)
{
    EngineClient *client = nullptr;
    DelugeEngine *deluge = nullptr;
    if (engine == EngineKind::Transmission)
        client = new TransmissionEngine(this);
    else if (engine == EngineKind::Deluge)
        client = deluge = new DelugeEngine(this);
    else
        client = new QbtEngine(this);
    client->setPinnedCertificate(server.certificateSha256);
    client->setBaseUrl(server.url);
    client->setMaxRetries(0);
    client->setTimeout(std::chrono::seconds(8));
    switch (server.authMode) {
    case AuthMode::ApiKey:
        client->setApiKey(secret);
        break;
    case AuthMode::Cookie:
        client->setCredentials(server.username, secret);
        break;
    case AuthMode::Password:
        // C25 K7: deluge-web's one password.
        client->setCredentials(QString(), secret);
        break;
    case AuthMode::None:
        break;
    }
    // C25 K10: the daemon the step picked, connected by the probe only when deluge-web has none.
    if (deluge != nullptr)
        deluge->setDaemon(server.daemon);

    const QString id = server.id;
    const QVariantMap info = testInfo(engine, server.url);
    const QString engineText = engineKindToString(engine);
    const AuthMode mode = server.authMode;
    const QString pinned = server.certificateSha256;
    const QString chosen = server.daemon;

    const auto probe = [this,
                        client,
                        deluge,
                        elapsed,
                        id,
                        mode,
                        pinned,
                        announce,
                        info,
                        engineText,
                        chosen,
                        connectHost]() {
        client->probe()->then(
            this,
            [this,
             client,
             deluge,
             elapsed,
             id,
             mode,
             pinned,
             announce,
             info,
             engineText,
             chosen,
             connectHost](const Result<ServerInfo> &result) {
                const int latency = int(elapsed.elapsed());
                if (result.isError() && deluge != nullptr &&
                    ErrorWords::isNoDaemon(result.error())) {
                    // K10: signed in, and no daemon behind deluge-web: the step lists them.
                    testDelugeDaemons(
                        deluge, id, announce, latency, std::nullopt, info, chosen, connectHost);
                    return;
                }
                if (result.isError()) {
                    const QString raw = result.error().toString();
                    QString refused = credentialRefusedText(result.error(), mode);
                    if (result.error().kind() == ApiError::Kind::Certificate) {
                        refused = certificateRefusedText(pinned);
                        if (announce)
                            Q_EMIT serverCertificateRefused(
                                id, result.error().certificateSha256(), pinned);
                    }
                    // K8: Transmission's and Deluge's probes refuse a version too old in their
                    // own words.
                    const bool versionRefused = result.error().kind() == ApiError::Kind::Conflict &&
                                                engineText != QLatin1String("qbittorrent");
                    const QString error = refused.isEmpty() ? raw : refused;
                    const QString detail = refused.isEmpty() ? QString() : raw;
                    QVariantMap answered = info;
                    if (versionRefused) {
                        answered.insert(QStringLiteral("refused"), true);
                        answered.insert(QStringLiteral("versionRefused"), true);
                    }
                    answerTest(
                        client, id, announce, false, {}, -1, latency, error, detail, answered);
                    return;
                }
                if (deluge != nullptr) {
                    testDelugeDaemons(
                        deluge, id, announce, latency, result.value(), info, chosen, connectHost);
                    return;
                }
                countForTest(client, id, announce, result.value(), latency, info);
            });
    };

    if (deluge == nullptr || connectHost.isEmpty()) {
        probe();
        return;
    }
    // K10: the daemon step's choice. Connecting switches deluge-web for all its users; the
    // sheet said so before it asked.
    deluge->connectDaemon(connectHost)
        ->then(this,
               [this, client, elapsed, id, announce, info, probe](const Result<Done> &result) {
                   if (result.isError()) {
                       answerTest(client,
                                  id,
                                  announce,
                                  false,
                                  {},
                                  -1,
                                  int(elapsed.elapsed()),
                                  tr("deluge-web couldn't connect to that daemon"),
                                  result.error().toString(),
                                  info);
                       return;
                   }
                   probe();
               });
}

void App::countForTest(EngineClient *client,
                       const QString &id,
                       bool announce,
                       const ServerInfo &serverInfo,
                       int latency,
                       const QVariantMap &info)
{
    // A sync would do this too, but it also allocates a cursor on the server; a plain list is
    // the cheaper way to count what is there.
    client->torrents()->then(
        this,
        [this, client, id, serverInfo, latency, announce, info](
            const Result<QList<TorrentPatch>> &listResult) {
            const int count = listResult.isError() ? -1 : int(listResult.value().size());
            answerTest(
                client, id, announce, true, serverInfo, count, latency, QString(), QString(), info);
        });
}

void App::answerTest(EngineClient *client,
                     const QString &id,
                     bool announce,
                     bool ok,
                     const ServerInfo &serverInfo,
                     int count,
                     int latency,
                     const QString &error,
                     const QString &detail,
                     const QVariantMap &info)
{
    client->deleteLater();
    m_probing.remove(id);
    m_serverList->setProbeResult(id,
                                 ok,
                                 serverInfo.version,
                                 serverInfo.apiVersion,
                                 count,
                                 latency,
                                 error,
                                 ok ? info.value(QStringLiteral("engine")).toString() : QString());
    if (announce)
        Q_EMIT serverTested(
            id, ok, serverInfo.version, serverInfo.apiVersion, count, latency, error, detail, info);
}

void App::testDelugeDaemons(DelugeEngine *deluge,
                            const QString &id,
                            bool announce,
                            int latency,
                            const std::optional<ServerInfo> &probed,
                            const QVariantMap &info,
                            const QString &chosen,
                            const QString &connectHost)
{
    // C25 K10: the daemons deluge-web knows, each with its state. A step only when it has none
    // connected, or knows several and none was picked yet (or another than the one it has).
    deluge->hosts()->then(
        this,
        [this, deluge, id, announce, latency, probed, info, chosen, connectHost](
            const Result<QList<DelugeHost>> &result) {
            const QList<DelugeHost> hosts = result.isError() ? QList<DelugeHost>() : result.value();
            QString connectedId;
            QVariantList rows;
            for (const DelugeHost &host : hosts) {
                const bool connected = host.status == QLatin1String("Connected");
                if (connected)
                    connectedId = host.id;
                rows.append(QVariantMap{
                    {QStringLiteral("id"), host.id},
                    {QStringLiteral("address"),
                     QStringLiteral("%1:%2").arg(host.host).arg(host.port)},
                    {QStringLiteral("status"), host.status},
                    {QStringLiteral("version"), host.version},
                    {QStringLiteral("connected"), connected},
                    {QStringLiteral("online"), connected || host.status == QLatin1String("Online")},
                });
            }
            QVariantMap answered = info;
            answered.insert(QStringLiteral("hosts"), rows);
            if (!probed) {
                answered.insert(QStringLiteral("daemon"), chosen);
                if (hosts.isEmpty()) {
                    // Nothing to pick: deluge-web's own Connection Manager adds one.
                    answered.insert(QStringLiteral("noDaemon"), true);
                    answerTest(deluge,
                               id,
                               announce,
                               false,
                               {},
                               -1,
                               latency,
                               tr("deluge-web knows no Deluge daemon"),
                               tr("Add one in deluge-web's Connection Manager, then test again."),
                               answered);
                    return;
                }
                answered.insert(QStringLiteral("daemonStep"), true);
                answerTest(deluge,
                           id,
                           announce,
                           false,
                           {},
                           -1,
                           latency,
                           tr("deluge-web has no daemon"),
                           QString(),
                           answered);
                return;
            }
            const QString picked = connectHost.isEmpty() ? chosen : connectHost;
            const bool step = connectHost.isEmpty() && hosts.size() > 1 && picked != connectedId;
            answered.insert(QStringLiteral("daemon"), step ? picked : connectedId);
            answered.insert(QStringLiteral("daemonStep"), step);
            countForTest(deluge, id, announce, *probed, latency, answered);
        });
}

// --- the persisted flags ---------------------------------------------------------------

// DECISIONS C49: the Servers switch is the layout's `rail.hidden` holding "servers".
bool App::showServersGroup() const
{
    return !m_layout->layout().rail.hidden.contains(QLatin1String("servers"));
}

void App::setShowServersGroup(bool show)
{
    if (showServersGroup() == show)
        return;
    QStringList hidden = m_layout->layout().rail.hidden;
    if (show)
        hidden.removeAll(QStringLiteral("servers"));
    else
        hidden << QStringLiteral("servers");
    m_layout->set(QStringLiteral("rail.hidden"), QJsonArray::fromStringList(hidden));
}

bool App::pathMapEnabled() const
{
    const_cast<App *>(this)->loadSettings();
    return m_pathMapEnabled;
}

void App::setPathMapEnabled(bool enabled)
{
    loadSettings();
    if (m_pathMapEnabled == enabled)
        return;
    m_pathMapEnabled = enabled;
    saveSettings();
    Q_EMIT settingsChanged();
}

bool App::followOmarchyTheme() const
{
    const_cast<App *>(this)->loadSettings();
    return m_followOmarchyTheme;
}

void App::setFollowOmarchyTheme(bool follow)
{
    loadSettings();
    if (m_followOmarchyTheme == follow)
        return;
    m_followOmarchyTheme = follow;
    saveSettings();
    applyAppearance();
    Q_EMIT settingsChanged();
}

int App::baseSizeOverride() const
{
    const_cast<App *>(this)->loadSettings();
    return m_baseSizeOverride;
}

void App::setBaseSizeOverride(int pixels)
{
    loadSettings();
    // Anything outside the range the shell itself offers is "follow the shell".
    const int clamped = (pixels >= 8 && pixels <= 32) ? pixels : 0;
    if (m_baseSizeOverride == clamped)
        return;
    m_baseSizeOverride = clamped;
    saveSettings();
    applyAppearance();
    Q_EMIT settingsChanged();
}

QString App::windowGround() const
{
    const_cast<App *>(this)->loadSettings();
    return m_windowGround;
}

void App::setWindowGround(const QString &ground)
{
    loadSettings();
    const QString wanted = ground == QLatin1String("translucent") ? QStringLiteral("translucent")
                                                                  : QStringLiteral("opaque");
    if (m_windowGround == wanted)
        return;
    m_windowGround = wanted;
    saveSettings();
    Q_EMIT settingsChanged();
}

int App::windowAlphaOverride() const
{
    const_cast<App *>(this)->loadSettings();
    return m_windowAlphaOverride;
}

void App::setWindowAlphaOverride(int percent)
{
    loadSettings();
    const int clamped = (percent >= 50 && percent <= 100) ? percent : 0;
    if (m_windowAlphaOverride == clamped)
        return;
    m_windowAlphaOverride = clamped;
    saveSettings();
    Q_EMIT settingsChanged();
}

bool App::pulseRows() const
{
    const_cast<App *>(this)->loadSettings();
    return m_pulseRows;
}

void App::setPulseRows(bool on)
{
    loadSettings();
    if (m_pulseRows == on)
        return;
    m_pulseRows = on;
    saveSettings();
    Q_EMIT settingsChanged();
}

void App::setReducedMotion(bool reduced)
{
    if (m_reducedMotion == reduced)
        return;
    m_reducedMotion = reduced;
    Q_EMIT reducedMotionChanged();
}

namespace {

/// `value` when it is one of `allowed`, otherwise the first of them (the default).
QString oneOf(const QString &value, const QStringList &allowed)
{
    return allowed.contains(value) ? value : allowed.constFirst();
}

const QStringList kRailScrollHints{
    QStringLiteral("chevrons"), QStringLiteral("fade"), QStringLiteral("scrollbar")};
const QStringList kDetailsPlacements{
    QStringLiteral("auto"), QStringLiteral("right"), QStringLiteral("bottom")};
// DECISIONS C47 I14: two columns (the default) or one.
const QStringList kAddWindowLayouts{QStringLiteral("two"), QStringLiteral("one")};
const QStringList kSpeedsPlaces{QStringLiteral("title"), QStringLiteral("status")};
const QStringList kTrackerHostStyles{
    QStringLiteral("prefix"), QStringLiteral("left"), QStringLiteral("right")};
const QStringList kTrayIconModes{
    QStringLiteral("auto"), QStringLiteral("always"), QStringLiteral("never")};
// DECISIONS C24 H11: Omarchy (the default), Console, Follow the desktop.
const QStringList kSkinChoices{
    QStringLiteral("omarchy"), QStringLiteral("console"), QStringLiteral("desktop")};

/// A saved or set skin choice: a built-in choice, or any name UserSkins' rule takes, its
/// folder there or not (DECISIONS C37 U1); anything else is the default.
QString skinChoiceOf(const QString &choice)
{
    if (kSkinChoices.contains(choice) ||
        omaseed::integration::UserSkins::nameProblem(choice).isEmpty())
        return choice;
    return kSkinChoices.first();
}

int tintStep(int percent)
{
    return percent == 4 || percent == 8 ? percent : 0;
}

} // namespace

QString App::skinChoice() const
{
    const_cast<App *>(this)->loadSettings();
    return m_skinChoice;
}

void App::setSkinChoice(const QString &choice)
{
    loadSettings();
    const QString wanted = skinChoiceOf(choice);
    if (m_skinChoice == wanted)
        return;
    m_skinChoice = wanted;
    saveSettings();
    applyAppearance();
    Q_EMIT settingsChanged();
}

QVariantList App::userSkins() const
{
    QVariantList skins;
    if (!m_themeReader || !m_themeReader->userSkins())
        return skins;
    for (const auto &skin : m_themeReader->userSkins()->skins())
        skins << QVariantMap{{QStringLiteral("name"), skin.name},
                             {QStringLiteral("description"), skin.description},
                             {QStringLiteral("reads"), skin.skin.drawn()},
                             {QStringLiteral("reason"), skin.skin.reason},
                             {QStringLiteral("dropped"), skin.skin.drops.size()}};
    return skins;
}

QString App::skinsDir() const
{
    return m_themeReader && m_themeReader->userSkins()
               ? m_themeReader->userSkins()->dir()
               : omaseed::integration::ThemeReader::Paths::fromEnvironment().skinsDir;
}

void App::openSkinsFolder() const
{
    const QString dir = skinsDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

QString App::railScrollHint() const
{
    const_cast<App *>(this)->loadSettings();
    return m_railScrollHint;
}

void App::setRailScrollHint(const QString &hint)
{
    loadSettings();
    const QString wanted = oneOf(hint, kRailScrollHints);
    if (m_railScrollHint == wanted)
        return;
    m_railScrollHint = wanted;
    saveSettings();
    Q_EMIT settingsChanged();
}

// DECISIONS C49: the layout's `details.placement` (`I` too, #288 build call 4).
QString App::detailsPlacement() const
{
    return m_layout->detailsPlacement();
}

void App::setDetailsPlacement(const QString &placement)
{
    const QString wanted = oneOf(placement, kDetailsPlacements);
    if (detailsPlacement() != wanted)
        m_layout->set(QStringLiteral("details.placement"), wanted);
}

// DECISIONS C49: the layout's `addWindow`.
QString App::addWindowLayout() const
{
    return m_layout->addWindow();
}

void App::setAddWindowLayout(const QString &layout)
{
    const QString wanted = oneOf(layout, kAddWindowLayouts);
    if (addWindowLayout() != wanted)
        m_layout->set(QStringLiteral("addWindow"), wanted);
}

int App::surfaceTint() const
{
    const_cast<App *>(this)->loadSettings();
    return m_surfaceTint;
}

void App::setSurfaceTint(int percent)
{
    loadSettings();
    const int wanted = tintStep(percent);
    if (m_surfaceTint == wanted)
        return;
    m_surfaceTint = wanted;
    saveSettings();
    Q_EMIT settingsChanged();
}

// DECISIONS C49: the layout's `speeds`.
QString App::speedsPlace() const
{
    return m_layout->speeds();
}

void App::setSpeedsPlace(const QString &place)
{
    const QString wanted = oneOf(place, kSpeedsPlaces);
    if (speedsPlace() != wanted)
        m_layout->set(QStringLiteral("speeds"), wanted);
}

QString App::trackerHostStyle() const
{
    const_cast<App *>(this)->loadSettings();
    return m_trackerHostStyle;
}

void App::setTrackerHostStyle(const QString &style)
{
    loadSettings();
    const QString wanted = oneOf(style, kTrackerHostStyles);
    if (m_trackerHostStyle == wanted)
        return;
    m_trackerHostStyle = wanted;
    saveSettings();
    Q_EMIT settingsChanged();
}

bool App::railHidden() const
{
    const_cast<App *>(this)->loadSettings();
    return m_railHidden;
}

void App::setRailHidden(bool hidden)
{
    loadSettings();
    if (m_railHidden == hidden)
        return;
    m_railHidden = hidden;
    saveSettings();
    Q_EMIT settingsChanged();
}

// DECISIONS C49 LY8 a: the layout's `rail.width`, null for the skin's; a width a layout
// can't hold (32–1200 units) is brought to the nearest it can.
int App::railWidth() const
{
    return m_layout->railWidth();
}

void App::setRailWidth(int units)
{
    const int wanted = units <= 0 ? 0 : qBound(32, units, 1200);
    if (railWidth() != wanted)
        m_layout->set(QStringLiteral("rail.width"),
                      wanted == 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(wanted));
}

void App::setLaunchHidden(bool hidden)
{
    m_launchHidden = hidden;
    if (hidden)
        m_quietStart.start(m_quietStartGrace);
    else
        m_quietStart.stop();
}

QString App::startAtLogin() const
{
    return omaseed::integration::Autostart::mode();
}

void App::setStartAtLogin(const QString &mode)
{
    namespace Autostart = omaseed::integration::Autostart;
    if (Autostart::mode() == mode)
        return;
    if (!Autostart::setMode(mode, Autostart::execProgram(QCoreApplication::applicationFilePath())))
        qWarning().noquote()
            << QStringLiteral("autostart: could not write %1").arg(Autostart::entryPath());
    Q_EMIT settingsChanged();
}

QString App::trayIconMode() const
{
    const_cast<App *>(this)->loadSettings();
    return m_trayIconMode;
}

void App::setTrayIconMode(const QString &mode)
{
    loadSettings();
    const QString next = oneOf(mode, kTrayIconModes);
    if (m_trayIconMode == next)
        return;
    m_trayIconMode = next;
    saveSettings();
    applyTrayIconVisibility();
    Q_EMIT settingsChanged();
}

QString App::versionText() const
{
    return QStringLiteral("omaseed %1").arg(omaseed::core::version());
}

QString App::qtVersionText() const
{
    return QString::fromLatin1(qVersion());
}

QString App::repoUrl() const
{
    return QStringLiteral("https://github.com/diogochaves/omaseed");
}

QString App::barWidgetCommand() const
{
    return QStringLiteral("omaseed --install-bar-widget");
}

QJsonObject App::stateSection(const QString &key) const
{
    if (m_demoMode && m_demoState.contains(key))
        return m_demoState.value(key).toObject();
    return StateFile::readSection(key);
}

void App::writeStateSection(const QString &key, const QJsonObject &value)
{
    if (m_demoMode) {
        m_demoState.insert(key, value);
        return;
    }
    // DECISIONS C24 H4: the display this run decided goes with its first write (AppLibrary).
    if (key != QLatin1String("displays"))
        saveDisplaysFirst();
    // C49 LY12 a: and the migration's layout with the first write, as the displays.
    writeMigratedLayout();
    StateFile::writeSection(key, value);
}

void App::loadSettings()
{
    if (m_settingsLoaded)
        return;
    m_settingsLoaded = true;

    const QJsonObject general = stateSection(QStringLiteral("general"));
    m_pathMapEnabled = general.value(QStringLiteral("pathMapEnabled")).toBool(true);
    // docs/33 D17: the rail's servers block, open the first time.
    m_serversFolded = general.value(QStringLiteral("serversFolded")).toBool(false);

    const QJsonObject appearance = stateSection(QStringLiteral("appearance"));
    m_followOmarchyTheme = appearance.value(QStringLiteral("followOmarchyTheme")).toBool(true);
    m_baseSizeOverride = appearance.value(QStringLiteral("baseSizeOverride")).toInt(0);
    m_windowAlphaOverride = appearance.value(QStringLiteral("windowAlphaOverride")).toInt(0);
    m_skinChoice = skinChoiceOf(appearance.value(QStringLiteral("skin")).toString());
    // DECISIONS C24 H13: opaque by default. Before the choice existed, a transparency set by
    // hand was the only way to ask for a ground of one's own, so it reads as translucent.
    const QJsonValue ground = appearance.value(QStringLiteral("windowGround"));
    if (ground.isString())
        m_windowGround = ground.toString() == QLatin1String("translucent")
                             ? QStringLiteral("translucent")
                             : QStringLiteral("opaque");
    else
        m_windowGround =
            m_windowAlphaOverride > 0 ? QStringLiteral("translucent") : QStringLiteral("opaque");
    m_trayIconMode =
        oneOf(appearance.value(QStringLiteral("trayIconMode")).toString(), kTrayIconModes);
    m_pulseRows = appearance.value(QStringLiteral("pulseRows")).toBool(false);
    m_railScrollHint =
        oneOf(appearance.value(QStringLiteral("railScrollHint")).toString(), kRailScrollHints);
    m_surfaceTint = tintStep(appearance.value(QStringLiteral("surfaceTint")).toInt(0));
    m_trackerHostStyle =
        oneOf(appearance.value(QStringLiteral("trackerHostStyle")).toString(), kTrackerHostStyles);
    m_railHidden = appearance.value(QStringLiteral("railHidden")).toBool(false);
}

void App::saveSettings()
{
    // #288 build call 6: the keys layouts replaced (showServersGroup, speedsPlace, railWidth,
    // detailsPlacement, addWindow) were written beside the layout during v0.27.x for an older
    // omaseed; from v0.28.0 they are not, and only the migration reads them (C49 LY12 a), as
    // the three the hero left behind (speedsAlignment, uploadTrend, downloadTrend, LY12).
    // The section is rewritten whole, so a save drops them.
    QJsonObject general;
    general[QStringLiteral("pathMapEnabled")] = m_pathMapEnabled;
    general[QStringLiteral("serversFolded")] = m_serversFolded;
    writeStateSection(QStringLiteral("general"), general);

    QJsonObject appearance;
    appearance[QStringLiteral("followOmarchyTheme")] = m_followOmarchyTheme;
    appearance[QStringLiteral("baseSizeOverride")] = m_baseSizeOverride;
    appearance[QStringLiteral("windowAlphaOverride")] = m_windowAlphaOverride;
    appearance[QStringLiteral("windowGround")] = m_windowGround;
    appearance[QStringLiteral("skin")] = m_skinChoice;
    appearance[QStringLiteral("trayIconMode")] = m_trayIconMode;
    appearance[QStringLiteral("pulseRows")] = m_pulseRows;
    appearance[QStringLiteral("railScrollHint")] = m_railScrollHint;
    appearance[QStringLiteral("surfaceTint")] = m_surfaceTint;
    appearance[QStringLiteral("trackerHostStyle")] = m_trackerHostStyle;
    appearance[QStringLiteral("railHidden")] = m_railHidden;
    // C49 design point 4: the choice; none until this run has one (the migration's is
    // written with its file, writeMigratedLayout()).
    if (!m_layoutChoice.isEmpty())
        appearance[QStringLiteral("layout")] = m_layoutChoice;
    writeStateSection(QStringLiteral("appearance"), appearance);
}

void App::applyAppearance()
{
    if (!m_themeReader)
        return;
    m_themeReader->setFollowOmarchy(m_followOmarchyTheme);
    m_themeReader->setBaseSizeOverride(m_baseSizeOverride);
    m_themeReader->setSkinChoice(m_skinChoice);
}

// --- end T4.5 --------------------------------------------------------------------------------

// --- T4.6: first run ---------------------------------------------------------------------

void App::detectServers()
{
    if (m_serverDetector) {
        m_serverDetector->disconnect(this);
        m_serverDetector->deleteLater();
    }

    m_serverDetector = new ServerDetector(this);
    connect(m_serverDetector,
            &ServerDetector::finished,
            this,
            [this](const QList<DetectedServer> &candidates) {
                QVariantList list;
                for (const DetectedServer &candidate : candidates) {
                    QVariantMap map;
                    map.insert(QStringLiteral("kind"), candidate.kind);
                    map.insert(QStringLiteral("url"), candidate.url);
                    map.insert(QStringLiteral("label"), candidate.label);
                    map.insert(QStringLiteral("detail"), candidate.detail);
                    // C25 K2: one row per engine; its name for the row and its test.
                    map.insert(QStringLiteral("engine"), candidate.engine);
                    map.insert(QStringLiteral("engineName"),
                               engineDisplayName(engineKindFromString(candidate.engine)));
                    list.append(map);
                }
                Q_EMIT serversDetected(list, m_serverDetector->runningProcesses() > 1);
            });
    m_serverDetector->start();
}

QString App::installCommandsText() const
{
    // `qbittorrent-nox` ships two units (`pacman -Ql qbittorrent-nox | grep service`):
    // `qbittorrent-nox.service` (system-wide, one shared instance) and the per-user template
    // `qbittorrent-nox@.service`. The template is what first run wants: it runs as the
    // person who installed it, with their own config and download directories.
    return QStringLiteral("sudo pacman -S qbittorrent-nox\n"
                          "systemctl --user enable --now qbittorrent-nox@$USER");
}

void App::runInstallWithPkexec()
{
    // Never `sudo` from inside the app (CLAUDE.md): `pkexec` is the polkit-mediated
    // equivalent, and it is the user who authorizes it, not this process.
    runInstall(QStringLiteral("pkexec"),
               {QStringLiteral("pacman"),
                QStringLiteral("-S"),
                QStringLiteral("--noconfirm"),
                QStringLiteral("qbittorrent-nox")});
}

void App::runInstall(const QString &program, const QStringList &arguments)
{
    if (m_installProcess) {
        Q_EMIT installFinished(false, tr("an install is already running"));
        return;
    }

    auto *process = new QProcess(this);
    m_installProcess = process;
    // A crash or a kill emits errorOccurred(Crashed) and *then* finished(CrashExit); a read,
    // write or timeout error is followed by finished too. Only FailedToStart comes alone. So
    // finished answers every run that started, errorOccurred only the one that did not, and
    // each handler works on the process it was connected to, not the member.
    connect(process,
            &QProcess::finished,
            this,
            [this, process](int exitCode, QProcess::ExitStatus status) {
                const bool ok = status == QProcess::NormalExit && exitCode == 0;
                QString message;
                if (!ok) {
                    message = QString::fromUtf8(process->readAllStandardError()).trimmed();
                    if (message.isEmpty())
                        message = status == QProcess::CrashExit
                                      ? process->errorString()
                                      : tr("the installer exited with code %1").arg(exitCode);
                }
                process->deleteLater();
                if (m_installProcess == process)
                    m_installProcess = nullptr;
                Q_EMIT installFinished(ok, message);
            });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        const QString message = process->errorString();
        process->deleteLater();
        if (m_installProcess == process)
            m_installProcess = nullptr;
        Q_EMIT installFinished(false, message);
    });

    process->start(program, arguments);
}

// --- end T4.6 ------------------------------------------------------------------------------

// --- T5.5 Q14: share-limit action ------------------------------------------------------------

bool App::supportsShareLimitAction() const
{
    return m_features.shareLimitAction();
}

// --- docs/36 §4.3: what the server can do -------------------------------------------------------

QbtEngine *App::qbtEngine() const
{
    return m_client == m_qbt ? m_qbt : nullptr;
}

QVariantMap App::featuresMap() const
{
    const EngineFeatures &f = m_features;
    QVariantList priorities;
    for (const int priority : f.filePriorities)
        priorities.append(priority);
    return {
        {QStringLiteral("categories"), f.categories},
        {QStringLiteral("categorySavePaths"), f.categorySavePaths},
        {QStringLiteral("tags"), f.tags},
        // C25 K13–K14: the many-per-torrent group in the engine's own word.
        {QStringLiteral("tagsAreLabels"), f.tagsAreLabels},
        {QStringLiteral("tagWord"), f.tagsAreLabels ? tr("label") : tr("tag")},
        {QStringLiteral("tagsWord"), f.tagsAreLabels ? tr("labels") : tr("tags")},
        {QStringLiteral("untaggedWord"), f.tagsAreLabels ? tr("no label") : tr("untagged")},
        // C25 K13, K15: the one-per-torrent group in the engine's word (Deluge's Label
        // plugin's labels, in the categories place), and the plugin off: no section at all.
        {QStringLiteral("categoriesAreLabels"), f.categoriesAreLabels},
        {QStringLiteral("categoryWord"), f.categoriesAreLabels ? tr("label") : tr("category")},
        {QStringLiteral("categoriesWord"), f.categoriesAreLabels ? tr("labels") : tr("categories")},
        {QStringLiteral("uncategorizedWord"),
         f.categoriesAreLabels ? tr("no label") : tr("no category")},
        {QStringLiteral("labelPluginOff"), f.categoriesAreLabels && !f.categories},
        {QStringLiteral("filePriorities"), priorities},
        {QStringLiteral("shareLimitActions"), f.shareLimitActions},
        {QStringLiteral("shareLimitAction"), f.shareLimitAction()},
        {QStringLiteral("queue"), f.queue},
        {QStringLiteral("forceStart"), f.forceStart},
        {QStringLiteral("sequentialDownload"), f.sequentialDownload},
        {QStringLiteral("firstLastPiece"), f.firstLastPiece},
        {QStringLiteral("superSeeding"), f.superSeeding},
        {QStringLiteral("autoManagement"), f.autoManagement},
        {QStringLiteral("fetchMetadata"), f.fetchMetadata},
        {QStringLiteral("addOptions"), f.addOptions},
        {QStringLiteral("v2Only"), f.v2Only},
        {QStringLiteral("v2OnlyFile"), f.v2OnlyFile},
        {QStringLiteral("addContentLayout"), f.addContentLayout},
        {QStringLiteral("tempFolderPerAdd"), f.tempFolderPerAdd},
        {QStringLiteral("peerControl"), f.peerControl},
        {QStringLiteral("peerBan"), f.peerBan},
        {QStringLiteral("webSeeds"), f.webSeeds},
        {QStringLiteral("trackerStatusInUseOnly"), f.trackerStatusInUseOnly},
        {QStringLiteral("editWebSeeds"), f.editWebSeeds},
        {QStringLiteral("seedingTimeLimit"), f.seedingTimeLimit},
        {QStringLiteral("idleLimit"), f.idleLimit},
        {QStringLiteral("engineLog"), f.engineLog},
        {QStringLiteral("qbtSettings"), f.qbtSettings},
        {QStringLiteral("sessionSettings"), f.sessionSettings},
        // #237: the engine the settings command names ("Deluge settings").
        {QStringLiteral("engineName"),
         m_client == m_qbt ? QStringLiteral("qBittorrent") : serverEngineName()},
        {QStringLiteral("torrentsBackup"), f.torrentsBackup},
        {QStringLiteral("torrentsExport"), f.torrentsExport},
        {QStringLiteral("torrentsImport"), f.torrentsImport},
        {QStringLiteral("rss"), f.rss},
        {QStringLiteral("addAgain"), f.addAgain},
        {QStringLiteral("search"), f.search},
        {QStringLiteral("createTorrent"), f.createTorrent},
        {QStringLiteral("maxSpeedLimit"), double(f.maxSpeedLimit)},
        {QStringLiteral("altSpeeds"), f.altSpeeds},
        {QStringLiteral("renameOnDisk"), f.renameOnDisk},
        // C25 K28: the rename sheet says only the name changes where the engine renames the
        // name shown alone; qBittorrent's rename stays the inline editor it was.
        {QStringLiteral("renameNameOnly"), !f.renameOnDisk && m_client != m_qbt},
        {QStringLiteral("moveProgress"), f.moveProgress},
        {QStringLiteral("moveStopsOnFailure"), f.moveStopsOnFailure},
        {QStringLiteral("listFolders"), f.listFolders},
        {QStringLiteral("movesHoldAnswers"), f.movesHoldAnswers},
        {QStringLiteral("roomOnServer"), f.roomOnServer},
        {QStringLiteral("moveReplacesFile"), f.moveReplacesFile},
    };
}

void App::updateFeatures()
{
    const GlobalState *state = m_engine->globalState();
    const EngineFeatures features =
        m_client->features(ServerInfo{state->serverVersion(), state->apiVersion()});
    // C25 K24: errors in the engine's words, from its log or from the torrent's own text;
    // the rows' sentences name it.
    const QString engine = m_client == m_qbt ? QStringLiteral("qBittorrent") : serverEngineName();
    m_engine->problems()->setEngine(engine,
                                    features.engineLog,
                                    features.pausesOnError ? ProblemMatch::EngineStop::Pauses
                                                           : ProblemMatch::EngineStop::Stops);
    // Board 47 §F: Deluge pauses a torrent in error; the Status column says so.
    m_engine->torrents()->setErrorPauses(features.pausesOnError);
    m_filtered->setEngineName(engine);
    // C25 K29: web seeds read only, with no status, where there is no log to read.
    m_details->webSeeds()->setEngine(engine, features.engineLog);
    // Board 47 H: an engine that reports no web seeds isn't asked for them.
    m_details->setWebSeedsReported(features.webSeeds);
    m_console->setEngineName(engine);
    m_console->setOwnTotals(!features.allTimeTotals);
    if (features == m_features)
        return;
    m_features = features;
    // C25 K17: the Files tab and the add sheet step through the engine's own priorities.
    m_details->files()->setPrioritySet(features.filePriorities);
    m_addFiles->setPrioritySet(features.filePriorities);
    m_windowAddFiles->setPrioritySet(features.filePriorities);
    // C25 K21–K23: moves follow the engine (failures, one at a time, the sheet's checks).
    if (m_move != nullptr)
        m_move->setFeatures(features);
    Q_EMIT featuresChanged();
}

// --- end T5.5 Q14 ----------------------------------------------------------------------------

// --- N1: the Files tab's actions -------------------------------------------------------------

QString App::torrentFileLocalPath(const QString &hash, const QString &relativePath) const
{
    if (hash.isEmpty() || relativePath.isEmpty() || m_engine->torrents()->indexOfHash(hash) < 0)
        return {};
    const Torrent &torrent = m_engine->torrents()->torrent(hash);
    return mapContentPathToLocal(
        TorrentFilesModel::serverPathOf(torrent.contentPath, torrent.savePath, relativePath));
}

void App::openTorrentFile(const QString &hash, const QString &relativePath)
{
    const QString local = torrentFileLocalPath(hash, relativePath);
    if (local.isEmpty() || demoGuard(QStringLiteral("open file"), 1))
        return;
    // A remote server's path with no mapping for it, or a file not written yet: say so
    // rather than let the desktop fail silently.
    if (!QFileInfo::exists(local)) {
        Q_EMIT actionFailed(QStringLiteral("open"), tr("%1 is not on this computer").arg(local));
        return;
    }
    qInfo().noquote() << QStringLiteral("open file: %1").arg(local);
    QDesktopServices::openUrl(QUrl::fromLocalFile(local));
}

void App::revealTorrentFile(const QString &hash, const QString &relativePath)
{
    const QString local = torrentFileLocalPath(hash, relativePath);
    if (local.isEmpty() || demoGuard(QStringLiteral("open folder"), 1) || m_xdg.isNull())
        return;
    if (!QFileInfo::exists(local)) {
        Q_EMIT actionFailed(QStringLiteral("open folder"),
                            tr("%1 is not on this computer").arg(local));
        return;
    }
    qInfo().noquote() << QStringLiteral("open folder: %1").arg(local);
    m_xdg->showInFileManager(local);
}

void App::renameTorrentFile(const QString &hash,
                            const QString &oldPath,
                            const QString &newName,
                            bool folder)
{
    const QString name = newName.trimmed();
    if (hash.isEmpty() || oldPath.isEmpty() || name.isEmpty())
        return;
    if (name.contains(QLatin1Char('/')) || name == QLatin1String(".") ||
        name == QLatin1String("..")) {
        Q_EMIT actionFailed(QStringLiteral("rename"), tr("a name cannot hold a /"));
        return;
    }
    const qsizetype slash = oldPath.lastIndexOf(QLatin1Char('/'));
    const QString newPath = slash < 0 ? name : oldPath.left(slash + 1) + name;
    if (newPath == oldPath)
        return;
    // #64: qBittorrent refuses a name another of the torrent's files has, but lets the rename
    // replace any other file of that name.
    const RenameDisk disk = renameDisk(hash);
    if (folder ? disk.folderTaken(newPath) : disk.fileTaken(newPath)) {
        Q_EMIT actionFailed(QStringLiteral("rename"), tr("%1 already exists on disk").arg(name));
        return;
    }

    Q_EMIT torrentFileRenameRequested(hash, oldPath, newPath, folder);
    if (m_demoMode) {
        // No server: the demo's own copy of the list moves, so the rename can be seen.
        if (m_details->hash() == hash || m_details->hash().isEmpty())
            m_details->files()->renameLocal(oldPath, newPath);
        return;
    }
    if (!m_hasServer)
        return;

    // docs/32 D2: the rename itself happens after the answer; a failure is in the log, and
    // takes the story's line back (DECISIONS C38 R3).
    const int watchId = m_engine->problems()->watchRename(hash, 1);
    noteRenameWatch(watchId, hash, {{oldPath, newPath}}, folder);
    auto *reply = folder ? m_client->renameFolder(hash, oldPath, newPath)
                         : m_client->renameFile(hash, oldPath, newPath);
    reply->then(this,
                [this, hash, oldPath, newPath, folder, watchId, serverId = storyServerId()](
                    const Result<Done> &result) {
                    if (result.isError()) {
                        settleRenameWatch(watchId, 0);
                        Q_EMIT actionFailed(QString(), actionFailureText(result.error()));
                        return;
                    }
                    m_details->refreshNow();
                    // DECISIONS C38 R3: one file or one folder is a line of the story.
                    std::optional<StoryEntry> folded;
                    int line = 0;
                    if (folder) {
                        StoryEntry rename;
                        rename.hash = hash;
                        rename.what = StoryEntry::What::Folder;
                        rename.was = oldPath.mid(oldPath.lastIndexOf(QLatin1Char('/')) + 1);
                        rename.now = newPath.mid(newPath.lastIndexOf(QLatin1Char('/')) + 1);
                        const qsizetype slash = oldPath.lastIndexOf(QLatin1Char('/'));
                        rename.in = slash < 0 ? QString() : oldPath.left(slash);
                        line = recordRename(serverId, rename, &folded);
                    } else {
                        line = recordFileRun(serverId, hash, {{oldPath, newPath}}, 1, &folded);
                    }
                    settleRenameWatch(watchId, line, folded);
                });
}

void App::setFilesWanted(const QString &hash, const QVariantList &fileIndexes, bool wanted)
{
    if (hash.isEmpty() || fileIndexes.isEmpty())
        return;
    const QHash<int, int> current =
        m_details->hash() == hash ? m_details->files()->priorityByFileIndex() : QHash<int, int>();
    QHash<int, int> &before = m_beforeSkip[hash];
    if (!wanted) {
        // DECISIONS C19 T1: the next tick brings back what this untick took, so a file that was
        // skipped already (by the menu, earlier) forgets what it was and stays skipped.
        if (m_details->hash() == hash) {
            for (const QVariant &value : fileIndexes) {
                if (current.value(value.toInt(), int(FilePriority::Skip)) ==
                    int(FilePriority::Skip))
                    before.remove(value.toInt());
            }
        }
        setFilePriority(hash, fileIndexes, int(FilePriority::Skip));
        return;
    }
    QList<int> skipped;
    bool remembered = false;
    for (const QVariant &value : fileIndexes) {
        const int id = value.toInt();
        if (current.value(id, int(FilePriority::Skip)) != int(FilePriority::Skip))
            continue;
        skipped.append(id);
        remembered = remembered || before.contains(id);
    }
    // #129: untick then tick gives back what was there. When some of these files were skipped
    // here, only those come back, and files that were skipped already (a pack's never-wanted
    // ones) stay skipped; a tick on files none of which omaseed skipped wants them all.
    QMap<int, QVariantList> groups;
    for (const int id : std::as_const(skipped)) {
        if (before.contains(id))
            groups[before.take(id)].append(id);
        else if (!remembered)
            groups[int(FilePriority::Normal)].append(id);
    }
    for (auto group = groups.cbegin(); group != groups.cend(); ++group)
        setFilePriority(hash, group.value(), group.key());
}

void App::toggleFilesWanted(const QString &hash, const QVariantList &fileIndexes)
{
    if (hash.isEmpty() || fileIndexes.isEmpty())
        return;
    const QHash<int, int> current =
        m_details->hash() == hash ? m_details->files()->priorityByFileIndex() : QHash<int, int>();
    // DECISIONS C19 T1: a half tick unticks; only a tick with nothing wanted brings files back.
    const bool anyWanted =
        std::any_of(fileIndexes.cbegin(), fileIndexes.cend(), [&](const QVariant &id) {
            return current.value(id.toInt(), int(FilePriority::Skip)) != int(FilePriority::Skip);
        });
    setFilesWanted(hash, fileIndexes, !anyWanted);
}

void App::setFilePriorityGroups(const QString &hash, const QVariantList &groups)
{
    for (const QVariant &group : groups) {
        const QVariantMap map = group.toMap();
        setFilePriority(hash,
                        map.value(QStringLiteral("fileIndexes")).toList(),
                        map.value(QStringLiteral("priority")).toInt());
    }
}

// --- #11: renaming many files ------------------------------------------------------------------

namespace {

RenameOptions renameOptionsFrom(const QVariantMap &map)
{
    RenameOptions options;
    options.find = map.value(QStringLiteral("find")).toString();
    options.replace = map.value(QStringLiteral("replace")).toString();
    options.regex = map.value(QStringLiteral("regex")).toBool();
    options.everyMatch = map.value(QStringLiteral("everyMatch")).toBool();
    options.matchCase = map.value(QStringLiteral("matchCase")).toBool();
    options.includeExtension = map.value(QStringLiteral("includeExtension")).toBool();
    return options;
}

QString renameStatusText(RenameRow::Status status)
{
    switch (status) {
    case RenameRow::Status::Changed:
        return QStringLiteral("changed");
    case RenameRow::Status::Collides:
        return QStringLiteral("collides");
    case RenameRow::Status::Invalid:
        return QStringLiteral("invalid");
    case RenameRow::Status::Unchanged:
        break;
    }
    return QStringLiteral("unchanged");
}

RenamePlan planFor(const TorrentFilesModel *files,
                   const QStringList &paths,
                   const QVariantMap &options,
                   const RenameDisk &disk)
{
    const QSet<QString> renamed(paths.cbegin(), paths.cend());
    QStringList others;
    for (const QString &path : files->filePaths()) {
        if (!renamed.contains(path))
            others.append(path);
    }
    std::function<bool(const QString &)> taken;
    if (disk.sees())
        taken = [&disk](const QString &path) { return disk.fileTaken(path); };
    return RenamePlan::make(paths, others, renameOptionsFrom(options), taken);
}

} // namespace

RenameDisk App::renameDisk(const QString &hash) const
{
    if (hash.isEmpty() || hash != m_details->hash())
        return {};
    const QStringList own = m_details->files()->filePaths();
    if (own.isEmpty())
        return {};
    if (m_demoMode)
        return m_demoDiskFolder.isEmpty() ? RenameDisk() : RenameDisk(m_demoDiskFolder, own);
    if (!m_hasServer || m_engine->torrents()->indexOfHash(hash) < 0)
        return {};
    // The folder the file names are relative to, as the server writes it: one file's full
    // path (TorrentFilesModel::serverPathOf, which follows the content path to a download
    // path) less its name.
    const Torrent &torrent = m_engine->torrents()->torrent(hash);
    const QString first = own.first();
    const QString server =
        TorrentFilesModel::serverPathOf(torrent.contentPath, torrent.savePath, first);
    if (server.size() <= first.size())
        return {};
    const QString local = m_freeSpace.localPathFor(server.left(server.size() - first.size() - 1));
    return local.isEmpty() ? RenameDisk() : RenameDisk(local, own);
}

QVariantMap App::planFileRenames(const QStringList &paths, const QVariantMap &options) const
{
    const RenamePlan plan =
        planFor(m_details->files(), paths, options, renameDisk(m_details->hash()));
    QVariantList rows;
    for (const RenameRow &row : plan.rows()) {
        QVariantList marks;
        for (const auto &[start, length] : row.marks)
            marks.append(QVariant(QVariantList{int(start), int(length)}));
        rows.append(QVariantMap{
            {QStringLiteral("path"), row.path},
            {QStringLiteral("name"), row.path.mid(row.path.lastIndexOf(QLatin1Char('/')) + 1)},
            {QStringLiteral("newName"), row.newName},
            {QStringLiteral("status"), renameStatusText(row.status)},
            {QStringLiteral("marks"), marks},
        });
    }
    return {
        {QStringLiteral("rows"), rows},
        {QStringLiteral("error"), plan.error()},
        {QStringLiteral("changed"), plan.changed()},
        {QStringLiteral("collisions"), plan.collisions()},
        {QStringLiteral("invalid"), plan.invalid()},
        {QStringLiteral("canRun"), plan.canRun()},
    };
}

void App::renameTorrentFiles(const QString &hash,
                             const QStringList &paths,
                             const QVariantMap &options)
{
    if (hash.isEmpty() || hash != m_details->hash())
        return;
    // Planned again here, against the list and the disk as they are now, rather than trusting
    // the preview.
    const RenamePlan plan = planFor(m_details->files(), paths, options, renameDisk(hash));
    if (!plan.canRun()) {
        Q_EMIT actionFailed(QStringLiteral("rename"), tr("the new names collide or are not valid"));
        return;
    }
    QList<std::pair<QString, QString>> moves;
    const QList<RenameRow> rows = plan.rows();
    for (int index : plan.executionOrder())
        moves.append({rows.at(index).path, rows.at(index).newPath});
    for (const auto &[from, to] : std::as_const(moves))
        Q_EMIT torrentFileRenameRequested(hash, from, to, false);

    if (m_demoMode) {
        for (const auto &[from, to] : std::as_const(moves))
            m_details->files()->renameLocal(from, to);
        Q_EMIT torrentFilesRenamed(
            hash, int(moves.size()), int(moves.size()), QString(), QString());
        return;
    }
    if (!m_hasServer)
        return;
    // docs/32 D2: each file's rename happens after its answer; failures are in the log.
    const int watchId = m_engine->problems()->watchRename(hash, int(moves.size()));
    noteRenameWatch(watchId, hash, moves, false);
    sendFileRename(storyServerId(), hash, moves, 0, watchId, m_sessions.current());
}

void App::sendFileRename(const QString &serverId,
                         const QString &hash,
                         const QList<std::pair<QString, QString>> &moves,
                         int at,
                         int watchId,
                         const ServerSession &session,
                         int waited)
{
    if (at >= moves.size()) {
        m_details->refreshNow();
        // DECISIONS C38 R3: the run is one line of the story; a failure its watch reads in the
        // log takes it back.
        std::optional<StoryEntry> folded;
        const int line = recordFileRun(serverId, hash, moves, at, &folded);
        settleRenameWatch(watchId, line, folded);
        Q_EMIT torrentFilesRenamed(hash, at, int(moves.size()), QString(), QString());
        return;
    }
    const auto stop = [this, serverId, hash, moves, at, watchId](const QString &reason) {
        m_details->refreshNow();
        // R3: what went before the refusal still went (none: no line).
        std::optional<StoryEntry> folded;
        const int line = recordFileRun(serverId, hash, moves, at, &folded);
        settleRenameWatch(watchId, line, folded);
        Q_EMIT torrentFilesRenamed(hash, at, int(moves.size()), moves.at(at).first, reason);
    };
    if (session.over()) {
        stop(tr("the server was switched"));
        return;
    }
    auto *reply = m_client->renameFile(hash, moves.at(at).first, moves.at(at).second);
    reply->then(this, [=, this](const Result<Done> &result) {
        if (!result.isError()) {
            sendFileRename(serverId, hash, moves, at + 1, watchId, session);
            return;
        }
        // Until the log says an earlier one failed (a watch reads it for as long).
        const auto watch = m_renameWatchRuns.constFind(watchId);
        const bool runFailed = watch != m_renameWatchRuns.cend() && watch->failed;
        const auto again = [=, this](int waitedNow) {
            sendFileRename(serverId, hash, moves, at, watchId, session, waitedNow);
        };
        if (!runFailed && waitForRunsName(result.error(), moves, at, waited, again))
            return;
        stop(result.error().toString());
    });
}

bool App::waitForRunsName(const ApiError &error,
                          const QList<std::pair<QString, QString>> &moves,
                          int at,
                          int waited,
                          const std::function<void(int)> &again)
{
    // research/396-chained-renames: qBittorrent renames after its OK, and until then lists the name
    // an earlier one of the run gives up and not the one it gives. Either may be a folder's.
    if (error.kind() != ApiError::Kind::Conflict || waited >= kNameFreeWaitMs)
        return false;
    const auto within = [](const QString &path, const QString &name) {
        return path == name || path.startsWith(name + QLatin1Char('/'));
    };
    const auto &[from, to] = moves.at(at);
    if (std::none_of(moves.cbegin(), moves.cbegin() + at, [&](const auto &move) {
            return within(to, move.first) || within(from, move.second);
        }))
        return false;
    const int delay = std::clamp(waited, 50, 1000);
    QTimer::singleShot(delay, this, [again, waited, delay]() { again(waited + delay); });
    return true;
}

// --- end N1 ----------------------------------------------------------------------------------

// --- #2: trusted certificates ------------------------------------------------------------------

QString App::serverId() const
{
    return m_hasServer && m_server.id != QLatin1String("environment") ? m_server.id : QString();
}

bool App::trustCertificate(const QString &id, const QString &sha256)
{
    const QString pin = CertificatePin::normalized(sha256);
    if (!sha256.isEmpty() && pin.isEmpty())
        return false;
    QVariantMap fields = m_serverList->serverMap(id);
    if (fields.isEmpty())
        return false;
    if (fields.value(QStringLiteral("certificateSha256")).toString() == pin)
        return true;
    fields.insert(QStringLiteral("certificateSha256"), pin);
    qInfo().noquote() << (pin.isEmpty()
                              ? QStringLiteral("server %1: trusted certificate forgotten").arg(id)
                              : QStringLiteral("server %1: trusting certificate %2")
                                    .arg(id, CertificatePin::displayText(pin)));
    // updateServer() reconnects the engine when this is its server.
    return updateServer(fields);
}

QString App::certificateText(const QString &sha256)
{
    return CertificatePin::displayText(sha256);
}

bool App::isCertificateError(const QString &lastError)
{
    return lastError.startsWith(ApiError::kindName(ApiError::Kind::Certificate));
}

// --- end #2 ----------------------------------------------------------------------------------

// --- #14: the bar widget's heartbeat ---------------------------------------------------------

void App::attachWidgetHeartbeat(omaseed::integration::WidgetHeartbeat *heartbeat)
{
    if (m_widgetHeartbeat)
        disconnect(m_widgetHeartbeat, nullptr, this, nullptr);
    m_widgetHeartbeat = heartbeat;
    if (heartbeat) {
        connect(
            heartbeat, &omaseed::integration::WidgetHeartbeat::widgetAliveChanged, this, [this]() {
                applyTrayIconVisibility();
                Q_EMIT barWidgetRunningChanged();
            });
    }
    applyTrayIconVisibility();
    Q_EMIT barWidgetRunningChanged();
}

bool App::barWidgetRunning() const
{
    return m_widgetHeartbeat && m_widgetHeartbeat->widgetAlive();
}

void App::applyTrayIconVisibility()
{
    if (m_tray.isNull())
        return;
    loadSettings();
    m_tray->setIconVisible(
        omaseed::integration::WidgetHeartbeat::trayIconVisible(m_trayIconMode, barWidgetRunning()));
}

// --- end #14 ---------------------------------------------------------------------------------

// --- #12: the bar widget's status file --------------------------------------------------------

void App::attachStatusWriter(omaseed::integration::StatusWriter *writer)
{
    m_statusWriter = writer;
    if (writer == nullptr)
        return;

    writer->setEngine(m_engine);
    writer->setPreferences(m_prefs);
    writer->setAltSpeed(m_altSpeed);
    // DECISIONS C36 M8: `alt.pick`, the preset Omarchy's Speeds › ticks.
    writer->setAltPresets(m_altPresets);
    // docs/33 §11 (D24): `servers` and `menu`, the shared menu the widget draws.
    writer->setMenu(m_barMenu);
    // DECISIONS C36 M10: `paused.count`, for Omarchy's menu's Resume Torrents.
    writer->setPauseHold(m_pauseHold);
    // DECISIONS C67 WT10: needs you, arriving and landed in the rows display's own words.
    writer->setFilterModel(m_filtered);
    writer->setPathMapper([this](const QString &path) { return mapContentPathToLocal(path); });
    writer->setLibraryCheck(
        [this](const QString &v1, const QString &v2) { return !findDuplicate(v1, v2).isEmpty(); });
    writer->setDownloadsFolder(downloadsFolder());
    connect(writer,
            &omaseed::integration::StatusWriter::milestone,
            this,
            [this](const QString &hash, const QString &name, int ratio) {
                const Torrent &t = m_engine->torrents()->torrent(hash);
                const qint64 days = t.seedingTime / 86400;
                Q_EMIT seedNotice(QStringLiteral("milestone"),
                                  hash,
                                  ratio == 1 ? tr("%1 paid back").arg(name)
                                             : tr("%1 · %2×").arg(name).arg(ratio),
                                  ratio == 1 ? tr("ratio 1.00 · %n days", nullptr, days)
                                             : tr("%1 given").arg(sizeText(t.uploaded)));
            });
    m_console->setRecentProvider([this]() {
        return m_statusWriter ? m_statusWriter->recent().toVariantList() : QVariantList();
    });
    // C67 WT10: the move and recheck jobs after the downloads, the agent's ask, the skin.
    updateStatusJobs();
    connect(m_move, &MoveController::changed, writer, [this]() { updateStatusJobs(); });
    connect(m_move, &MoveController::rechecksChanged, writer, [this]() { updateStatusJobs(); });
    updateStatusAsk();
    connect(m_agentAsk, &AgentAsk::openChanged, writer, [this]() { updateStatusAsk(); });
    updateStatusSkin();
    connect(this, &App::downloadsFolderChanged, writer, [this]() {
        if (m_statusWriter)
            m_statusWriter->setDownloadsFolder(downloadsFolder());
    });

    updateStatusServer();
    connect(this, &App::serverChanged, writer, [this]() { updateStatusServer(); });
    connect(m_engine, &SyncEngine::serverLost, writer, [writer](const ApiError &error) {
        writer->setServerError(serverLostReasonText(error));
    });
    connect(m_engine, &SyncEngine::authRequired, writer, [writer](const ApiError &error) {
        writer->setServerError(serverLostReasonText(error));
    });
    connect(m_engine, &SyncEngine::serverBack, writer, [writer]() { writer->setServerError({}); });
    connect(m_engine, &SyncEngine::firstSyncFinished, writer, [writer]() {
        writer->setServerError({});
    });
    connect(m_engine,
            &SyncEngine::torrentCompleted,
            writer,
            [writer](const QString &hash,
                     const QString &name,
                     qint64 sizeBytes,
                     const QString &category,
                     const QString &contentPath) {
                writer->addCompletion(hash, name, sizeBytes, category, contentPath);
            });
    writer->start();
}

void App::updateStatusJobs()
{
    if (m_statusWriter.isNull() || m_move == nullptr)
        return;
    QJsonArray jobs;
    // A move that shows (C16 L6) and still moves or would, resumed: its band's words.
    if (m_move->shown() && m_move->active()) {
        const QVariantMap band = m_move->band();
        const double progress = band.value(QStringLiteral("progress"), -1).toDouble();
        const QString state = m_move->stateName();
        const bool paused = state == QLatin1String("paused") || state == QLatin1String("pausing");
        jobs.append(QJsonObject{
            {QStringLiteral("kind"), QStringLiteral("move")},
            {QStringLiteral("job"), m_move->kind()},
            {QStringLiteral("name"), m_move->title()},
            {QStringLiteral("meta"),
             m_move->newPath().isEmpty() ? QString() : tr("to %1").arg(m_move->newPath())},
            {QStringLiteral("fact"),
             progress >= 0 ? QStringLiteral("%1 %").arg(qRound(progress * 100)) : QString()},
            {QStringLiteral("caption"), paused ? tr("paused") : tr("moving")},
            {QStringLiteral("sentence"), band.value(QStringLiteral("line")).toString()},
            {QStringLiteral("progress"), progress},
        });
    }
    // E3: the failures' rechecks, smallest first.
    if (const int left = m_move->rechecksLeft(); left > 0) {
        jobs.append(QJsonObject{
            {QStringLiteral("kind"), QStringLiteral("recheck")},
            {QStringLiteral("job"), QStringLiteral("recheck")},
            {QStringLiteral("name"), tr("Rechecking after the move")},
            {QStringLiteral("meta"), QString()},
            {QStringLiteral("fact"), QString::number(left)},
            {QStringLiteral("caption"), tr("left")},
            {QStringLiteral("sentence"), tr("smallest first, then the complete ones start")},
            {QStringLiteral("progress"), -1},
        });
    }
    m_statusWriter->setJobs(jobs);
}

void App::updateStatusAsk()
{
    if (m_statusWriter.isNull())
        return;
    m_statusWriter->setAsk(m_agentAsk->isOpen(),
                           m_agentAsk->request().value(QStringLiteral("head")).toString(),
                           m_agentAsk->openedAt());
}

void App::updateStatusSkin()
{
    if (m_statusWriter.isNull())
        return;
    // C67 WT9: the skin drawn, resolved into the one file the widget reads (a built-in has
    // none on disk, and a broken user skin is drawn as Omarchy's).
    const omaseed::integration::Skin skin =
        m_themeReader ? m_themeReader->readSkin(m_themeReader->skinName())
                      : omaseed::integration::SkinReader::builtIn(QStringLiteral("omarchy"));
    const QJsonObject resolved = omaseed::integration::SkinReader::resolvedJson(skin);
    m_statusWriter->setSkin(resolved.value(QStringLiteral("skin")).toString(), resolved);
}

void App::updateStatusServer()
{
    if (m_statusWriter.isNull())
        return;
    m_statusWriter->setServer(m_server.id, serverName(), m_hasServer ? m_server.url : QUrl());
    m_statusWriter->setServerEngine(m_hasServer ? m_server.engineSpelling() : QString());
}

// --- end #12 ---------------------------------------------------------------------------------

// --- #24: the seed console ---------------------------------------------------------------------

void App::openLedger()
{
    const QString key = serverId().isEmpty() ? hostPort(m_server.url) : serverId();
    if (key == m_ledgerKey && m_ledger->isOpen())
        return;
    m_ledgerKey = key;
    m_ledgerDemoDone = false;
    m_ledger->open(SeedLedger::defaultPath(key));
}

void App::feedLedger()
{
    if (!m_hasServer && !m_demoMode)
        return;
    const TorrentModel *torrents = m_engine->torrents();
    const GlobalState *state = m_engine->globalState();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const auto totalsOf = [](const Torrent &t) {
        return SeedLedger::TorrentTotals{t.hash,
                                         t.uploaded,
                                         t.downloaded,
                                         t.addedOn.isValid() ? t.addedOn.toSecsSinceEpoch() : 0};
    };
    // C25 K34: an engine with no all-time totals (Deluge) gives the ledger its session's; what a
    // daemon restart takes from those, the torrents' own totals say (#396).
    const bool ownTotals = !m_features.allTimeTotals;
    m_ledger->setSessionTotals(ownTotals);
    const qint64 allUp = ownTotals ? state->upInfoData() : state->allTimeUpload();
    const qint64 allDown = ownTotals ? state->dlInfoData() : state->allTimeDownload();
    // #36: an idle poll changes nothing and costs nothing; a busy one, the rows it touched.
    const bool follows = m_fed && torrents->lastChangeFollows(m_fedRevision);
    if (follows && !m_ledger->wantsWholeList()) {
        const TorrentModel::Change &change = torrents->lastChange();
        QList<SeedLedger::TorrentTotals> changed;
        changed.reserve(change.changed.size());
        for (const QString &hash : change.changed)
            changed.append(totalsOf(torrents->torrent(hash)));
        m_ledger->observeChanges(now, allUp, allDown, changed, change.removed);
    } else {
        QList<SeedLedger::TorrentTotals> totals;
        totals.reserve(torrents->count());
        for (int i = 0; i < torrents->count(); ++i)
            totals.append(totalsOf(torrents->torrentAt(i)));
        m_ledger->observe(now, allUp, allDown, totals);
    }

    // T7: a complete torrent whose swarm just went down to you alone. Nothing is announced
    // from the poll that fills an empty map (the first one).
    const bool announce = !m_lastSwarm.isEmpty();
    if (follows) {
        const TorrentModel::Change &change = torrents->lastChange();
        for (const QString &hash : change.removed) {
            if (!change.changed.contains(hash))
                m_lastSwarm.remove(hash);
        }
        for (const QString &hash : change.changed)
            checkLastSeed(torrents->torrent(hash), m_lastSwarm.value(hash, 0), announce);
    } else {
        const QHash<QString, int> before = std::exchange(m_lastSwarm, {});
        for (int i = 0; i < torrents->count(); ++i) {
            const Torrent &t = torrents->torrentAt(i);
            checkLastSeed(t, before.value(t.hash, 0), announce);
        }
    }
    m_fed = true;
    m_fedRevision = torrents->revision();

    m_ledger->sampleSpeed(now, state->upInfoSpeed(), state->dlInfoSpeed());
    // Dev only: a made-up year before today, to judge the console as it will look a year in.
    if (!m_ledgerDemoDone && (m_demoMode || !env("OMASEED_LEDGER_DEMO").isEmpty()) &&
        torrents->count() > 0) {
        m_ledgerDemoDone = true;
        // A typical made-up day gives about a fifth of what the library holds.
        qint64 held = 0;
        for (int i = 0; i < torrents->count(); ++i)
            held += torrents->torrentAt(i).isComplete() ? torrents->torrentAt(i).size : 0;
        m_ledger->fillDemo(now, torrents->hashes(), std::max<qint64>(held / 5, 64LL * 1024 * 1024));
        m_console->refresh();
    }
}

void App::checkLastSeed(const Torrent &t, int before, bool announce)
{
    const int seeds = SeedConsole::knownSeeds(t);
    if (!t.isComplete() || seeds <= 0) {
        m_lastSwarm.remove(t.hash);
        return;
    }
    m_lastSwarm.insert(t.hash, seeds);
    if (announce && seeds == 1 && before > 1)
        Q_EMIT seedNotice(QStringLiteral("lastSeed"),
                          t.hash,
                          tr("You are now the only seed of %1").arg(t.name),
                          t.numIncomplete > 0 ? tr("%1 waiting").arg(t.numIncomplete) : QString());
}

// --- end #24 ---------------------------------------------------------------------------------

// --- #31: omaseed's own backup (docs/24 §3, §5) --------------------------------------------

namespace {

/// Where an omaseed backup keeps each server's qBittorrent settings (#32 D3 a).
const QString kQbtEntryPrefix = QStringLiteral("qbittorrent/");

QString daysText(int days)
{
    return QCoreApplication::translate("App", "%n days", nullptr, days);
}

QString dayText(qint64 secs)
{
    return QLocale::c().toString(QDateTime::fromSecsSinceEpoch(secs).date(),
                                 QStringLiteral("d MMM yyyy"));
}

} // namespace

OmaseedBackup::Sources App::backupSources() const
{
    OmaseedBackup::Sources sources = OmaseedBackup::defaultSources();
    sources.appVersion = omaseed::core::version();
    // #362: the folders the app reads its skins and layouts from.
    sources.skinsDir = skinsDir();
    if (m_userLayouts)
        sources.layoutsDir = m_userLayouts->dir();
    // #32 (D3 a): each server's qBittorrent settings, as `qbittorrent/<server id>.json`.
    sources.extras = [this] { return qbtBackupExtras(); };
    return sources;
}

QString App::autoBackupMode() const
{
    return m_autoBackup->mode();
}

void App::setAutoBackupMode(const QString &mode)
{
    if (mode == m_autoBackup->mode())
        return;
    m_autoBackup->setMode(mode);
    writeStateSection(QStringLiteral("backup"),
                      QJsonObject{{QStringLiteral("mode"), m_autoBackup->mode()}});
    Q_EMIT backupChanged();
    // Turned on, or made more frequent: a copy now if one is due.
    if (!m_demoMode && m_autoBackupTimer->isActive())
        runAutoBackupIfDue();
}

QString App::lastBackupText() const
{
    const QDateTime last = m_autoBackup->lastCopyTime();
    if (!last.isValid())
        return QString();
    const QLocale locale = QLocale::c();
    const qint64 age = last.secsTo(QDateTime::currentDateTime());
    const QString time = locale.toString(last.time(), QStringLiteral("HH:mm"));
    if (age < 7 * 86400 && age >= 0)
        return locale.toString(last.date(), QStringLiteral("dddd")) + QLatin1Char(' ') + time;
    return locale.toString(last.date(), QStringLiteral("d MMM")) + QLatin1Char(' ') + time;
}

QString App::backupSummary() const
{
    const OmaseedBackup::Sources sources = backupSources();
    qint64 bytes = QFileInfo(sources.statePath).size() + QFileInfo(sources.serversPath).size();
    qint64 earliest = 0;
    const QList<Server> servers = m_servers->servers();
    for (const Server &server : servers) {
        const QString path = sources.ledgerPath(server.id);
        if (!QFileInfo::exists(path))
            continue;
        // The write-ahead log holds what the ledger wrote since its last checkpoint.
        bytes += QFileInfo(path).size() + QFileInfo(path + QStringLiteral("-wal")).size();
        // The open ledger writes every few minutes; its own start is the one to trust.
        const qint64 start = (m_ledger->isOpen() && m_ledger->path() == path)
                                 ? m_ledger->start()
                                 : OmaseedBackup::historyOf(path).start;
        if (start > 0 && (earliest == 0 || start < earliest))
            earliest = start;
    }
    const QString serverText = tr("%n servers", nullptr, int(servers.size()));
    // docs/34 D1 a: whose qBittorrent settings go with it, "with public's and private's
    // qBittorrent settings" (what qbtBackupExtras would put in the file now).
    QStringList owners;
    const QList<TarArchive::Entry> extras = qbtBackupExtras();
    for (const Server &server : servers) {
        const QString entry = kQbtEntryPrefix + server.id + QStringLiteral(".json");
        if (std::any_of(extras.cbegin(), extras.cend(), [&entry](const TarArchive::Entry &e) {
                return e.name == entry;
            })) {
            owners.append(tr("%1's").arg(server.name));
            bytes += std::accumulate(extras.cbegin(),
                                     extras.cend(),
                                     qint64(0),
                                     [&entry](qint64 sum, const TarArchive::Entry &e) {
                                         return e.name == entry ? sum + e.data.size() : sum;
                                     });
        }
    }
    const QString with =
        owners.isEmpty()
            ? QString()
            : tr(", with %1 qBittorrent settings").arg(QLocale::c().createSeparatedList(owners));
    const QString size = Format::size(std::max<qint64>(bytes, 1));
    if (earliest > 0)
        return tr("Settings, %1 and the seed history since %2%3: about %4. Passwords and API "
                  "keys stay in the keyring.")
            .arg(serverText, dayText(earliest), with, size);
    return tr("Settings and %1%2: about %3. Passwords and API keys stay in the keyring.")
        .arg(serverText, with, size);
}

void App::refreshBackupInfo()
{
    Q_EMIT backupChanged();
    // docs/34 D1 a: a backup made now carries the connected server's settings as they are;
    // read them, and the summary names that server.
    // C25 K33: only a qBittorrent's settings go with it.
    if (m_demoMode || !m_hasServer || !m_engine->globalState()->connected() || m_qbtBusy > 0 ||
        !m_features.qbtSettings)
        return;
    collectQbtSettings(
        [this](std::optional<QbtSettingsSnapshot>, const QString &) { Q_EMIT backupChanged(); });
}

QString App::backupsDirText() const
{
    return tildePath(OmaseedBackup::defaultBackupsDir());
}

QString App::pickBackupSavePath() const
{
    const QString suggested = QDir::homePath() + QStringLiteral("/omaseed-") +
                              QDate::currentDate().toString(Qt::ISODate) + OmaseedBackup::kSuffix;
    QFileDialog dialog(
        nullptr, tr("Back up omaseed"), suggested, tr("omaseed backups (*.omaseed)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    QString path = runPicker(dialog, m_dialogParent).value(0);
    if (!path.isEmpty() && !path.endsWith(OmaseedBackup::kSuffix))
        path += OmaseedBackup::kSuffix;
    return path;
}

QString App::backUpTo(const QString &path)
{
    if (path.isEmpty())
        return tr("No file was chosen.");
    if (m_ledger->isOpen())
        m_ledger->flush(QDateTime::currentSecsSinceEpoch());
    QString error;
    if (!OmaseedBackup::createFile(
            backupSources(), path, QDateTime::currentSecsSinceEpoch(), &error))
        return error;
    qInfo().noquote() << QStringLiteral("backup: written to %1").arg(path);
    return QString();
}

QString App::pickBackupFile() const
{
    QFileDialog dialog(nullptr,
                       tr("Restore omaseed"),
                       OmaseedBackup::defaultBackupsDir(),
                       tr("omaseed backups (*.omaseed);;All files (*)"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    return runPicker(dialog, m_dialogParent).value(0);
}

QVariantMap App::readBackup(const QString &path)
{
    m_pendingRestore.reset();
    m_pendingRestorePath.clear();
    // The comparison with this machine's history reads the files: write what is buffered.
    if (m_ledger->isOpen())
        m_ledger->flush(QDateTime::currentSecsSinceEpoch());
    QString error;
    const std::optional<OmaseedBackup::Contents> contents = OmaseedBackup::parseFile(path, &error);
    if (!contents)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    m_pendingRestore = contents;
    m_pendingRestorePath = path;

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const QLocale locale = QLocale::c();
    QVariantMap out{
        {QStringLiteral("ok"), true},
        {QStringLiteral("title"), tr("Restore from %1").arg(QFileInfo(path).fileName())}};
    const QDateTime made = contents->created.toLocalTime();
    out.insert(
        QStringLiteral("sub"),
        tr("Made %1 by omaseed %2 on %3.")
            .arg(locale.toString(made, QStringLiteral("d MMM yyyy HH:mm")),
                 contents->appVersion.isEmpty() ? QStringLiteral("?") : contents->appVersion,
                 contents->machine.isEmpty() ? tr("an unnamed machine") : contents->machine));
    out.insert(
        QStringLiteral("safety"),
        tr("what is here now is saved first, to %1")
            .arg(tildePath(OmaseedBackup::datedName(
                OmaseedBackup::defaultBackupsDir(), QStringLiteral("before-restore"), now))));

    QVariantList parts;
    if (contents->hasSettings)
        parts.append(QVariantMap{
            {QStringLiteral("key"), QStringLiteral("settings")},
            {QStringLiteral("label"), tr("settings")},
            {QStringLiteral("side"), tr("replaces this machine's")},
            {QStringLiteral("detail"), tr("appearance, keys, columns, notifications, tray")},
            {QStringLiteral("checked"), true},
            {QStringLiteral("enabled"), true}});

    const QList<OmaseedBackup::Match> matches =
        OmaseedBackup::match(*contents, m_servers->servers(), backupSources());
    if (contents->hasServers && !matches.isEmpty()) {
        QStringList names;
        QStringList kept;
        QStringList added;
        for (const OmaseedBackup::Match &m : matches) {
            names.append(m.part.server.name);
            (m.localId.isEmpty() ? added : kept).append(m.part.server.name);
        }
        QStringList side;
        if (!kept.isEmpty())
            side.append(tr("%1 kept").arg(kept.size()));
        if (!added.isEmpty())
            side.append(tr("%1 added").arg(added.size()));
        QStringList detail;
        if (!kept.isEmpty())
            detail.append(tr("%1 already here (same address): kept, path maps updated.")
                              .arg(kept.join(QStringLiteral(", "))));
        if (!added.isEmpty())
            detail.append(
                tr("%1 added; you sign in once after.").arg(added.join(QStringLiteral(", "))));
        parts.append(QVariantMap{
            {QStringLiteral("key"), QStringLiteral("servers")},
            {QStringLiteral("label"), tr("servers · %1").arg(names.join(QStringLiteral(", ")))},
            {QStringLiteral("side"), side.join(QStringLiteral(" · "))},
            {QStringLiteral("detail"), detail.join(QLatin1Char(' '))},
            {QStringLiteral("checked"), true},
            {QStringLiteral("enabled"), true}});
    }

    for (const OmaseedBackup::Match &m : matches) {
        if (!m.part.hasLedger || !m.part.history.exists())
            continue;
        const QString name = m.part.server.name;
        const int theirs = m.part.history.days(now);
        QString detail;
        bool needsServers = false;
        if (m.localId.isEmpty()) {
            detail = tr("%1 is new here: its %2 come with it when servers are restored.")
                         .arg(name, daysText(theirs));
            needsServers = true;
        } else if (!m.local.exists()) {
            detail = tr("No history for %1 here yet: it starts with the backup's %2.")
                         .arg(name, daysText(theirs));
        } else if (m.backupLonger) {
            detail = tr("This machine has %1 for %2. The backup's %3 replace them.")
                         .arg(daysText(m.local.days(now)), name, daysText(theirs));
        } else if (m.local.start == m.part.history.start) {
            detail = tr("This machine already has this history for %1.").arg(name);
        } else {
            detail = tr("This machine's %1 for %2 are longer and stay.")
                         .arg(daysText(m.local.days(now)), name);
        }
        parts.append(
            QVariantMap{{QStringLiteral("key"), QStringLiteral("history:") + m.part.server.id},
                        {QStringLiteral("label"), tr("seed history · %1").arg(name)},
                        {QStringLiteral("side"), tr("since %1").arg(dayText(m.part.history.start))},
                        {QStringLiteral("detail"), detail},
                        {QStringLiteral("checked"), m.backupLonger},
                        {QStringLiteral("enabled"), m.backupLonger},
                        {QStringLiteral("needsServers"), needsServers}});
    }
    out.insert(QStringLiteral("parts"), parts);
    return out;
}

QVariantMap App::restoreBackup(const QVariantMap &choice)
{
    // A demo keeps its settings in memory and its servers fictional: it never writes the
    // real files a restore would replace.
    if (m_demoMode)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("text"), tr("Restore is off in the demo.")}};
    if (!m_pendingRestore)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("text"), tr("Choose a backup first.")}};
    OmaseedBackup::Plan plan;
    plan.settings =
        choice.value(QStringLiteral("settings")).toBool() && m_pendingRestore->hasSettings;
    plan.servers = choice.value(QStringLiteral("servers")).toBool();
    plan.history = choice.value(QStringLiteral("history")).toStringList();

    // The ledger's file may be replaced: write what it holds, let go of it, take it back after.
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_ledger->isOpen())
        m_ledger->flush(now);
    m_ledger->close();
    const AgentGate gate = agentGate();
    QString error;
    const std::optional<OmaseedBackup::Outcome> outcome =
        OmaseedBackup::restore(*m_pendingRestore, plan, *m_servers, backupSources(), now, &error);
    m_pendingRestore.reset();
    reloadAfterRestore();
    // DECISIONS C77 RS1: what agents may do is never a restore's to change, whatever was left of
    // the file it was kept from.
    if (AgentGate::fromJson(stateSection(QStringLiteral("agents"))) != gate)
        saveAgentGate();
    if (!outcome)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("text"), error}};

    QStringList done;
    if (plan.settings)
        done.append(tr("settings"));
    if (!outcome->addedServers.isEmpty())
        done.append(outcome->addedServers.size() == 1
                        ? tr("1 server added")
                        : tr("%1 servers added").arg(outcome->addedServers.size()));
    if (!outcome->historyRestored.isEmpty())
        done.append(tr("history for %1")
                        .arg(outcome->historyRestored.size() == 1
                                 ? tr("1 server")
                                 : tr("%1 servers").arg(outcome->historyRestored.size())));
    // #362: the skins and layouts came with the settings.
    if (!outcome->skinsRestored.isEmpty())
        done.append(outcome->skinsRestored.size() == 1
                        ? tr("1 skin")
                        : tr("%1 skins").arg(outcome->skinsRestored.size()));
    if (!outcome->layoutsRestored.isEmpty())
        done.append(outcome->layoutsRestored.size() == 1
                        ? tr("1 layout")
                        : tr("%1 layouts").arg(outcome->layoutsRestored.size()));
    QString text = done.isEmpty() ? tr("Nothing to restore.")
                                  : tr("Restored: %1.").arg(done.join(QStringLiteral(", ")));
    // A file already here was never overwritten (#362); say which, by name.
    QStringList kept;
    const QString comma = QStringLiteral(", ");
    if (!outcome->skinsKept.isEmpty())
        kept.append((outcome->skinsKept.size() == 1 ? tr("skin %1") : tr("skins %1"))
                        .arg(outcome->skinsKept.join(comma)));
    if (!outcome->layoutsKept.isEmpty())
        kept.append((outcome->layoutsKept.size() == 1 ? tr("layout %1") : tr("layouts %1"))
                        .arg(outcome->layoutsKept.join(comma)));
    if (!kept.isEmpty())
        text +=
            QLatin1Char(' ') + tr("Already here, so kept as they were: %1.").arg(kept.join(comma));
    text += QLatin1Char(' ') + tr("What was here is in %1.").arg(tildePath(outcome->safetyCopy));
    if (outcome->agentsKept)
        text += QLatin1Char(' ') + tr("What agents may do stays as it was here.");
    if (!outcome->addedServers.isEmpty())
        text += QLatin1Char(' ') + tr("Sign in to new servers once, in Servers.");
    qInfo().noquote() << QStringLiteral("restore: %1").arg(text);
    Q_EMIT backupChanged();
    if (plan.settings)
        Q_EMIT tableStatesRestored();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("text"), text}};
}

void App::reloadAfterRestore()
{
    // #394: a server kept here got the backup's path map; the one in use has a copy of it. The
    // free space follows with settingsChanged, below.
    if (const std::optional<Server> stored = m_servers->byId(m_server.id);
        m_hasServer && stored && stored->pathMap != m_server.pathMap) {
        m_server.pathMap = stored->pathMap;
        m_spaceDrives->forget();
    }
    m_settingsLoaded = false;
    loadSettings();
    // #288 build call 7: the restored choice, or the migration of a backup from before it.
    readLayoutChoice();
    // #394: everything held in memory is read again, or its next save writes the old one back.
    readDisplays();
    redrawLayout();
    updateDisplay();
    Q_EMIT spaceByChanged();
    Q_EMIT spacePaintChanged();
    m_altPresets->reloadStore(stateSection(QStringLiteral("altPresets")));
    m_deleteFilesDefaultLoaded = false;
    Q_EMIT deleteFilesDefaultChanged();
    m_selectionHintsShown = -1;
    Q_EMIT selectionHintsShownChanged();
    m_storyServerId.clear();
    loadStory();
    if (m_hasServer && !m_demoMode) {
        m_move->reloadHistory();
        loadDismissedFailures();
        loadLogLevels();
    }
    m_notificationTogglesLoaded = false;
    loadNotificationToggles();
    m_autoBackup->setMode(
        stateSection(QStringLiteral("backup")).value(QStringLiteral("mode")).toString());
    applyAppearance();
    Q_EMIT settingsChanged();
    Q_EMIT notificationsEnabledChanged();
    // A fresh machine that had no server now has one.
    if (!m_hasServer && m_servers->count() > 0)
        configureFromStore();
    m_ledgerKey.clear();
    if (m_hasServer)
        openLedger();
    m_console->refresh();
    Q_EMIT serverChanged();
}

void App::openBackupsFolder() const
{
    const QString dir = OmaseedBackup::defaultBackupsDir();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

// --- end #31 ---------------------------------------------------------------------------------

// --- #32: a qBittorrent's settings, exported and imported (docs/24 §4–§6) --------------------

namespace {

QString countText(int n, const QString &one, const QString &many)
{
    return n == 1 ? one : many.arg(n);
}

/// A preference's value in a note: on / off for a switch, else as the server writes it.
QString jsonWord(const QJsonValue &value)
{
    if (value.isBool())
        return value.toBool() ? QCoreApplication::translate("App", "on")
                              : QCoreApplication::translate("App", "off");
    return value.toVariant().toString();
}

/// "2 feeds, 5 rules", "1 feed", "none".
QString rssText(int feeds, int rules)
{
    QStringList parts;
    if (feeds > 0)
        parts.append(countText(feeds,
                               QCoreApplication::translate("App", "1 feed"),
                               QCoreApplication::translate("App", "%1 feeds")));
    if (rules > 0)
        parts.append(countText(rules,
                               QCoreApplication::translate("App", "1 rule"),
                               QCoreApplication::translate("App", "%1 rules")));
    return parts.isEmpty() ? QCoreApplication::translate("App", "none")
                           : parts.join(QStringLiteral(", "));
}

/// A server's name as part of a file name: "home", "seedbox-2".
QString fileStem(const QString &name)
{
    QString out = name.toLower();
    out.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    out.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return out.isEmpty() ? QStringLiteral("server") : out;
}

/// "qbittorrent-public-2026-10-16.json": what the export proposes for `server`.
QString qbtExportName(const QString &server)
{
    return QStringLiteral("qbittorrent-") + fileStem(server) + QLatin1Char('-') +
           QDate::currentDate().toString(Qt::ISODate) + QbtSettingsExport::kSuffix;
}

} // namespace

QString App::qbtExportSummary() const
{
    const int categories = m_engine->categories()->count();
    const int tags = m_engine->tags()->count();
    QStringList parts{tr("Preferences"),
                      countText(categories, tr("1 category"), tr("%1 categories")),
                      countText(tags, tr("1 tag"), tr("%1 tags"))};
    if (m_qbtRssFeeds >= 0 && m_qbtRssRules >= 0) {
        parts.append(countText(m_qbtRssFeeds, tr("1 RSS feed"), tr("%1 RSS feeds")));
        parts.append(countText(m_qbtRssRules, tr("1 rule"), tr("%1 rules")));
    } else {
        parts.append(tr("RSS feeds and rules"));
    }
    const QString last = parts.takeLast();
    // docs/34 D2 a: the file it would be, with the server in its name.
    return tr("%1 and %2. Passwords are left out. Saved as %3.")
        .arg(parts.join(QStringLiteral(", ")), last, qbtExportName(m_server.name));
}

void App::refreshQbtBackupInfo()
{
    if (m_demoMode || !m_hasServer) {
        m_qbtRssFeeds = m_qbtRssRules = m_demoMode ? 0 : -1;
        Q_EMIT qbtBackupChanged();
        return;
    }
    QbtEngine *qbt = m_features.rss ? qbtEngine() : nullptr;
    if (qbt == nullptr) {
        m_qbtRssFeeds = m_qbtRssRules = -1;
        Q_EMIT qbtBackupChanged();
        return;
    }
    const QString id = m_server.id;
    qbt->rssFeedCount()->then(this, [this, id](const Result<int> &r) {
        if (r.isError() || m_server.id != id)
            return;
        m_qbtRssFeeds = r.value();
        Q_EMIT qbtBackupChanged();
    });
    qbt->rssRuleCount()->then(this, [this, id](const Result<int> &r) {
        if (r.isError() || m_server.id != id)
            return;
        m_qbtRssRules = r.value();
        Q_EMIT qbtBackupChanged();
    });
}

QString App::pickLogExportPath() const
{
    const QString suggested = QDir::homePath() + QStringLiteral("/qbittorrent-log-") +
                              fileStem(m_server.name) + QLatin1Char('-') +
                              QDate::currentDate().toString(Qt::ISODate) + QStringLiteral(".txt");
    QFileDialog dialog(nullptr, tr("Export qBittorrent's log"), suggested, tr("Text (*.txt)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    return runPicker(dialog, m_dialogParent).value(0);
}

QString App::pickQbtExportPath() const
{
    const QString suggested = QDir::homePath() + QLatin1Char('/') + qbtExportName(m_server.name);
    QFileDialog dialog(nullptr,
                       tr("Export qBittorrent's settings"),
                       suggested,
                       tr("qBittorrent settings (*.json)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    QString path = runPicker(dialog, m_dialogParent).value(0);
    if (!path.isEmpty() && !path.endsWith(QbtSettingsExport::kSuffix))
        path += QbtSettingsExport::kSuffix;
    return path;
}

void App::collectQbtSettings(
    std::function<void(std::optional<QbtSettingsSnapshot>, const QString &)> done)
{
    if (m_demoMode) {
        // The demo's server: its offline preferences, categories and tags; no RSS.
        QbtSettingsSnapshot s;
        s.created = QDateTime::currentDateTimeUtc();
        s.appVersion = omaseed::core::version();
        s.serverName = m_server.name.isEmpty() ? QStringLiteral("demo") : m_server.name;
        s.version = m_engine->globalState()->serverVersion();
        s.apiVersion = m_engine->globalState()->apiVersion();
        s.preferences = QJsonObject::fromVariantMap(m_prefs->values());
        for (const QString &name : m_engine->categories()->names())
            s.categories.insert(name,
                                QJsonObject{{QStringLiteral("name"), name},
                                            {QStringLiteral("savePath"),
                                             m_engine->categories()->savePathOf(name)}});
        s.tags = m_engine->tags()->tags();
        QTimer::singleShot(0, this, [s, done] { done(s, QString()); });
        return;
    }
    if (!m_hasServer || !m_engine->globalState()->connected()) {
        QTimer::singleShot(0, this, [this, done] {
            done(std::nullopt, tr("%1 is not connected.").arg(m_server.name));
        });
        return;
    }
    // Settings › qBittorrent's own (docs/36 §4.4).
    if (!m_features.qbtSettings || qbtEngine() == nullptr) {
        QTimer::singleShot(0, this, [this, done] {
            done(std::nullopt, tr("%1 has no qBittorrent settings.").arg(m_server.name));
        });
        return;
    }
    auto *exporter = new QbtSettingsExport(qbtEngine(), this);
    const QString id = m_server.id;
    connect(exporter,
            &QbtSettingsExport::collected,
            this,
            [this, exporter, id, done](const QbtSettingsSnapshot &s) {
                exporter->deleteLater();
                // Kept for omaseed's backups (D3 a), under this machine's id for the server.
                if (!id.isEmpty())
                    m_qbtSnapshots.insert(id, QbtSettingsExport::toJson(s));
                done(s, QString());
            });
    connect(exporter, &QbtSettingsExport::failed, this, [exporter, done](const QString &why) {
        exporter->deleteLater();
        done(std::nullopt, why);
    });
    exporter->collect(m_server.name, m_server.url.toString(), omaseed::core::version());
}

void App::exportQbtSettings(const QString &path)
{
    if (path.isEmpty())
        return;
    ++m_qbtBusy;
    Q_EMIT qbtBackupChanged();
    const QString name = m_server.name;
    collectQbtSettings([this, path, name](std::optional<QbtSettingsSnapshot> s,
                                          const QString &why) {
        --m_qbtBusy;
        Q_EMIT qbtBackupChanged();
        QString error = why;
        if (s && QbtSettingsExport::writeFile(*s, path, &error)) {
            m_qbtRssFeeds = s->feedCount();
            m_qbtRssRules = int(s->rssRules.size());
            qInfo().noquote() << QStringLiteral("qBittorrent settings: exported to %1").arg(path);
            Q_EMIT qbtBackupChanged();
            // docs/34 D2 a: the result names the server too.
            Q_EMIT qbtExportFinished(tr("Exported %1's settings to %2.").arg(name, tildePath(path)),
                                     true);
            return;
        }
        Q_EMIT qbtExportFinished(tr("Not exported: %1").arg(error), false);
    });
}

QString App::pickQbtImportFile() const
{
    // docs/34 D8 a: the row offers both, so the first filter shows both. What a file is read
    // as is up to its contents (BackupFormat), whatever it is called.
    QFileDialog dialog(nullptr,
                       tr("Import qBittorrent's settings"),
                       QDir::homePath(),
                       tr("qBittorrent settings or omaseed backup (*.json *.omaseed);;"
                          "qBittorrent settings (*.json);;omaseed backups (*.omaseed);;"
                          "All files (*)"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    return runPicker(dialog, m_dialogParent).value(0);
}

QString App::readQbtSettings(const QString &path)
{
    m_importFile.reset();
    m_importHere.reset();
    if (path.isEmpty())
        return tr("No file was chosen.");
    if (!QFileInfo(path).isReadable())
        return tr("Cannot read %1.").arg(path);
    QString error;
    std::optional<QbtSettingsSnapshot> file;
    QbtImportSource source;
    source.path = path;
    switch (BackupFormat::detectFile(path)) {
    case BackupFormat::Kind::OmaseedBackup: {
        // An omaseed backup (an automatic copy among them) holds each server's settings as
        // `qbittorrent/<id>.json`, under the ids of the machine that made it: this server's
        // is found by its address, then by its id, then as the only one (#34's lesson).
        source.fromBackup = true;
        const std::optional<OmaseedBackup::Contents> backup =
            OmaseedBackup::parseFile(path, &error);
        if (!backup)
            return error;
        QList<QbtSettingsSnapshot> found;
        QStringList ids;
        for (const TarArchive::Entry &entry : backup->extras) {
            if (!entry.name.startsWith(kQbtEntryPrefix))
                continue;
            if (std::optional<QbtSettingsSnapshot> s = QbtSettingsExport::parse(entry.data)) {
                found.append(*s);
                ids.append(QFileInfo(entry.name).completeBaseName());
            }
        }
        const QString here = OmaseedBackup::addressKey(m_server.url);
        for (qsizetype i = 0; i < found.size() && !file; ++i) {
            if (OmaseedBackup::addressKey(QUrl(found.at(i).serverUrl)) == here)
                file = found.at(i);
        }
        for (qsizetype i = 0; i < found.size() && !file; ++i) {
            if (ids.at(i) == m_server.id)
                file = found.at(i);
        }
        if (!file && found.size() == 1)
            file = found.constFirst();
        if (!file)
            return found.isEmpty()
                       ? tr("This backup holds no qBittorrent settings.")
                       : tr("This backup holds no qBittorrent settings for %1.").arg(m_server.name);
        break;
    }
    case BackupFormat::Kind::QbtSettings:
        file = QbtSettingsExport::parseFile(path, &error);
        if (!file)
            return error;
        break;
    case BackupFormat::Kind::OmaseedTorrents:
        return tr("This is a torrents export: import it with Import torrents.");
    case BackupFormat::Kind::Unknown:
        return tr("This file is neither a qBittorrent settings export nor an omaseed backup.");
    }
    m_importFile = file;
    readQbtImportHere(source);
    return QString();
}

void App::readQbtImportHere(const QbtImportSource &source)
{
    ++m_qbtBusy;
    Q_EMIT qbtBackupChanged();
    collectQbtSettings([this, source, name = m_server.name, session = m_sessions.current()](
                           std::optional<QbtSettingsSnapshot> s, const QString &why) {
        --m_qbtBusy;
        Q_EMIT qbtBackupChanged();
        if (!s || !m_importFile) {
            m_importFile.reset();
            Q_EMIT qbtImportRead(
                {{QStringLiteral("ok"), false},
                 {QStringLiteral("error"),
                  tr("Could not read %1's settings: %2")
                      .arg(name, session.over() ? tr("the server was switched") : why)}});
            return;
        }
        m_importHere = s;
        Q_EMIT qbtImportRead(qbtImportInfo(source));
    });
}

void App::withStoredSecret(const Server &server, std::function<void(const QString &)> run)
{
    if (server.authMode == AuthMode::None || server.id.isEmpty()) {
        run(QString());
        return;
    }
    const SecretStore::Kind kind =
        usesPassword(server.authMode) ? SecretStore::Kind::Password : SecretStore::Kind::ApiKey;
    auto *job = m_secrets->secret(server.id, kind, this);
    connect(job,
            &SecretStoreJob::finished,
            this,
            [run](bool ok, const QString &value, const QString &) { run(ok ? value : QString()); });
}

QString App::copyQbtSettingsFrom(const QString &id)
{
    if (m_qbtBusy > 0)
        return tr("Another export, import or copy is running.");
    if (!m_demoMode && (!m_hasServer || !m_engine->globalState()->connected()))
        return tr("Connect to %1 to copy into it.").arg(m_server.name);
    const std::optional<Server> source = m_servers->byId(id);
    if (!source)
        return tr("That server is no longer in the list.");
    if (!source->isQbittorrent()) // C28
        return ErrorWords::forEngine(*source).sentence();
    if (source->id == m_server.id)
        return tr("omaseed is on %1: copy from another server.").arg(source->name);
    m_importFile.reset();
    m_importHere.reset();
    QbtImportSource from;
    from.kind = QbtImportSource::Kind::Server;
    from.server = source->name;

    if (m_demoMode) {
        // The demo's servers are fiction, with nothing to reach: the one "read" is the demo
        // server's own settings under the other name, with one queue limit moved.
        ++m_qbtBusy;
        Q_EMIT qbtBackupChanged();
        collectQbtSettings([this, from](std::optional<QbtSettingsSnapshot> s, const QString &why) {
            --m_qbtBusy;
            Q_EMIT qbtBackupChanged();
            if (!s) {
                Q_EMIT qbtImportRead(
                    {{QStringLiteral("ok"), false}, {QStringLiteral("error"), why}});
                return;
            }
            QbtSettingsSnapshot other = *s;
            other.serverName = from.server;
            const QString key = QStringLiteral("max_active_downloads");
            other.preferences.insert(key, other.preferences.value(key).toInt() + 2);
            m_importFile = other;
            m_importHere = s;
            Q_EMIT qbtImportRead(qbtImportInfo(from));
        });
        return QString();
    }

    ++m_qbtBusy;
    Q_EMIT qbtBackupChanged();
    const Server server = *source;
    // #385: asked into the server on show now, never into the next one.
    const auto left = [this, name = m_server.name, session = m_sessions.current()]() {
        if (!session.over())
            return false;
        Q_EMIT qbtBackupChanged();
        Q_EMIT qbtImportRead(
            {{QStringLiteral("ok"), false},
             {QStringLiteral("error"),
              tr("Could not read %1's settings: %2").arg(name, tr("the server was switched"))}});
        return true;
    };
    withStoredSecret(server, [this, server, from, left](const QString &secret) {
        auto *fetch = new QbtSettingsFetch(this);
        m_qbtFetch = fetch;
        connect(fetch,
                &QbtSettingsFetch::fetched,
                this,
                [this, fetch, server, from, left](const QbtSettingsSnapshot &s) {
                    fetch->deleteLater();
                    --m_qbtBusy;
                    // What was just read is the newest omaseed has of that server: its next
                    // backup carries it (#32 D3 a).
                    m_qbtSnapshots.insert(server.id, QbtSettingsExport::toJson(s));
                    if (left())
                        return;
                    m_importFile = s;
                    qInfo().noquote()
                        << QStringLiteral("qBittorrent settings: read %1 to copy").arg(server.name);
                    readQbtImportHere(from);
                });
        connect(fetch,
                &QbtSettingsFetch::failed,
                this,
                [this, fetch, server, from, left](const QString &why) {
                    fetch->deleteLater();
                    --m_qbtBusy;
                    if (left())
                        return;
                    Q_EMIT qbtBackupChanged();
                    qInfo().noquote() << QStringLiteral("qBittorrent settings: %1 not read: %2")
                                             .arg(server.name, why);
                    const std::optional<QbtSettingsSnapshot> saved = QbtSettingsFetch::newestSaved(
                        server, m_qbtSnapshots, m_autoBackup->copies());
                    if (!saved) {
                        Q_EMIT qbtImportRead(
                            {{QStringLiteral("ok"), false},
                             {QStringLiteral("error"),
                              tr("%1 didn't answer (%2), and omaseed has kept none of its "
                                 "settings.")
                                  .arg(server.name, why)}});
                        return;
                    }
                    QbtImportSource kept = from;
                    kept.kind = QbtImportSource::Kind::Saved;
                    kept.why = why;
                    m_importFile = saved;
                    readQbtImportHere(kept);
                });
        fetch->fetch(server, secret, omaseed::core::version());
    });
    return QString();
}

void App::probeOtherServers()
{
    if (m_demoMode)
        return;
    for (const Server &server : m_servers->servers()) {
        // C28, C25 K9: a server of an engine this build doesn't drive is never asked.
        if (server.id == m_server.id || m_probing.contains(server.id) ||
            !isEngineDriven(server.engine))
            continue;
        m_probing.insert(server.id);
        withStoredSecret(server, [this, server](const QString &secret) {
            runServerTest(server, secret, false, server.engine);
        });
    }
}

QVariantMap App::qbtImportInfo(const QbtImportSource &source)
{
    const QbtSettingsSnapshot &file = *m_importFile;
    const QbtSettingsSnapshot &here = *m_importHere;
    const QbtSettingsImport::Diff d = QbtSettingsImport::diff(file, here);
    const QString name = m_server.name.isEmpty() ? tr("this server") : m_server.name;

    QVariantList rows;
    const auto prefRow = [](const QbtSettingsImport::PrefChange &change) {
        return QVariantMap{{QStringLiteral("key"), change.key},
                           {QStringLiteral("kind"), QStringLiteral("pref")},
                           {QStringLiteral("group"), change.group},
                           {QStringLiteral("now"), change.here.toVariant()},
                           {QStringLiteral("from"), change.file.toVariant()},
                           {QStringLiteral("renamedFrom"), change.renamedFrom},
                           {QStringLiteral("checked"), change.group.isEmpty()}};
    };
    for (const QbtSettingsImport::PrefChange &change : d.changes) {
        if (change.group.isEmpty())
            rows.append(prefRow(change));
    }
    if (!d.categories.isEmpty())
        rows.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("@categories")},
                                {QStringLiteral("kind"), QStringLiteral("categories")},
                                {QStringLiteral("label"), tr("categories")},
                                {QStringLiteral("group"), QString()},
                                {QStringLiteral("now"), QString::number(d.categoriesHere)},
                                {QStringLiteral("from"),
                                 QStringLiteral("+ ") + d.categories.join(QStringLiteral(", "))},
                                {QStringLiteral("checked"), true}});
    const bool newRss = !d.feeds.isEmpty() || !d.rules.isEmpty();
    if (!d.tags.isEmpty() || newRss) {
        QString label = tr("tags · RSS");
        if (d.tags.isEmpty())
            label = tr("RSS");
        else if (!newRss)
            label = tr("tags");
        QStringList now;
        QStringList from;
        if (!d.tags.isEmpty()) {
            now.append(QString::number(d.tagsHere));
            from.append(QStringLiteral("+ ") + d.tags.join(QStringLiteral(", ")));
        }
        if (newRss) {
            now.append(rssText(d.feedsHere, d.rulesHere));
            from.append(QStringLiteral("+ ") + rssText(int(d.feeds.size()), int(d.rules.size())));
        }
        rows.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("@tagsRss")},
                                {QStringLiteral("kind"), QStringLiteral("tagsRss")},
                                {QStringLiteral("label"), label},
                                {QStringLiteral("group"), QString()},
                                {QStringLiteral("now"), now.join(QStringLiteral(" · "))},
                                {QStringLiteral("from"), from.join(QStringLiteral(" · "))},
                                {QStringLiteral("checked"), true}});
    }
    for (const QbtSettingsImport::PrefChange &change : d.changes) {
        if (!change.group.isEmpty())
            rows.append(prefRow(change));
    }
    if (d.hasFolders)
        rows.append(QVariantMap{{QStringLiteral("key"), QbtSettingsImport::kFoldersKey},
                                {QStringLiteral("kind"), QStringLiteral("folders")},
                                {QStringLiteral("label"), tr("category and RSS rule folders")},
                                {QStringLiteral("group"), QStringLiteral("folders")},
                                {QStringLiteral("now"), tr("under %1's save path").arg(name)},
                                {QStringLiteral("from"), tr("as in the file")},
                                {QStringLiteral("checked"), false}});

    QStringList notes;
    if (!d.skipped.isEmpty())
        notes.append(countText(int(d.skipped.size()),
                               tr("1 setting this qBittorrent doesn't have is left out: %2."),
                               tr("%1 settings this qBittorrent doesn't have are left out: %2."))
                         .arg(d.skipped.join(QStringLiteral(", "))));
    // #166: a key this qBittorrent renamed is carried over, and the note says how.
    if (!d.renamed.isEmpty()) {
        QStringList moves;
        for (const QbtSettingsImport::Renamed &moved : d.renamed)
            moves.append(
                QStringLiteral("%1 %2 → %3 %4")
                    .arg(moved.from, jsonWord(moved.was), moved.to, jsonWord(moved.value)));
        notes.append(countText(int(d.renamed.size()),
                               tr("1 setting this qBittorrent names differently is read as its "
                                  "own: %2."),
                               tr("%1 settings this qBittorrent names differently are read as "
                                  "its own: %2."))
                         .arg(moves.join(QStringLiteral(", "))));
    }
    if (d.categoryLimitsLeftOut > 0)
        notes.append(countText(d.categoryLimitsLeftOut,
                               tr("The share limits of 1 new category are left out: "
                                  "qBittorrent's Web API can't set them."),
                               tr("The share limits of %1 new categories are left out: "
                                  "qBittorrent's Web API can't set them.")));

    QString version = file.version.isEmpty() ? QStringLiteral("?") : file.version;
    if (version.startsWith(QLatin1Char('v')))
        version.remove(0, 1);
    const int differ = int(d.changes.size());
    // docs/34 D2 a: whose settings these are, taken from the file (or the read), and when.
    const QString from = file.serverName;
    const QString when =
        file.created.isValid()
            ? QLocale::c().toString(file.created.toLocalTime(), QStringLiteral("d MMM yyyy HH:mm"))
            : QString();
    const bool copy = source.kind != QbtImportSource::Kind::File;
    QString sub;
    switch (source.kind) {
    case QbtImportSource::Kind::File: {
        const QString fileName = QFileInfo(source.path).fileName();
        if (from.isEmpty() || when.isEmpty())
            sub = tr("From %1 (qBittorrent %2).").arg(fileName, version);
        else if (source.fromBackup)
            sub = tr("From %1's settings in %2, read %3 (qBittorrent %4).")
                      .arg(from, fileName, when, version);
        else
            sub = tr("From %1's export of %2 (qBittorrent %3), %4.")
                      .arg(from, when, version, fileName);
        break;
    }
    case QbtImportSource::Kind::Server:
        sub = tr("Read from %1 just now (qBittorrent %2).").arg(source.server, version);
        break;
    case QbtImportSource::Kind::Saved:
        sub = tr("%1 didn't answer (%2). These are its settings as omaseed last kept them, on %3 "
                 "(qBittorrent %4).")
                  .arg(source.server,
                       source.why,
                       when.isEmpty() ? tr("an unknown date") : when,
                       version);
        break;
    }
    sub += QLatin1Char(' ');
    if (differ == 0)
        sub +=
            tr("No setting differs from what %1 has now; %2 are the same.").arg(name).arg(d.same);
    else
        sub += countText(differ,
                         tr("1 setting differs from what %2 has now; %3 are the same and are "
                            "not listed."),
                         tr("%1 settings differ from what %2 has now; %3 are the same and are "
                            "not listed."))
                   .arg(name)
                   .arg(d.same);
    if (copy)
        sub += QLatin1Char(' ') + tr("%1 is not changed.").arg(source.server);
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("copy"), copy},
            {QStringLiteral("saved"), source.kind == QbtImportSource::Kind::Saved},
            {QStringLiteral("title"),
             copy ? tr("Copy settings from %1 into %2").arg(source.server, name)
                  : tr("Import settings into %1").arg(name)},
            {QStringLiteral("sub"), sub},
            {QStringLiteral("nowHead"), tr("%1 now").arg(name)},
            {QStringLiteral("fromHead"),
             copy             ? source.server
             : from.isEmpty() ? tr("from the file")
                              : tr("from %1").arg(from)},
            {QStringLiteral("exportText"), tr("export %1 first").arg(name)},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("notes"), notes},
            {QStringLiteral("secrets"),
             tr("passwords were never exported: proxy, e-mail and DynDNS logins and the Web UI "
                "API key stay as they are")},
            {QStringLiteral("changeCount"), differ}};
}

void App::applyQbtImport(const QVariantMap &choice)
{
    if (!m_importFile || !m_importHere) {
        Q_EMIT qbtImportFinished(tr("Choose a file to import first."), false);
        return;
    }
    QbtSettingsImport::Plan plan;
    plan.keys = choice.value(QStringLiteral("keys")).toStringList();
    plan.categories = choice.value(QStringLiteral("categories")).toBool();
    plan.tags = plan.rss = choice.value(QStringLiteral("tagsRss")).toBool();
    plan.folders = choice.value(QStringLiteral("folders")).toBool();
    if (m_demoMode)
        plan.categories = plan.tags = plan.rss = false; // the demo's server is fiction

    auto *import =
        new QbtSettingsImport(m_demoMode || !m_features.qbtSettings ? nullptr : qbtEngine(), this);
    import->setPreferences(m_prefs);
    import->setSession(m_sessions.current());
    const QString name = m_server.name;
    ++m_qbtBusy;
    Q_EMIT qbtBackupChanged();
    connect(import,
            &QbtSettingsImport::finished,
            this,
            [this, import, name](const QbtSettingsImport::Outcome &outcome) {
                import->deleteLater();
                --m_qbtBusy;
                QStringList done;
                if (outcome.preferences > 0)
                    done.append(countText(outcome.preferences, tr("1 setting"), tr("%1 settings")));
                if (outcome.categories > 0)
                    done.append(
                        countText(outcome.categories, tr("1 category"), tr("%1 categories")));
                if (outcome.tags > 0)
                    done.append(countText(outcome.tags, tr("1 tag"), tr("%1 tags")));
                if (outcome.feeds > 0)
                    done.append(countText(outcome.feeds, tr("1 RSS feed"), tr("%1 RSS feeds")));
                if (outcome.rules > 0)
                    done.append(countText(outcome.rules, tr("1 rule"), tr("%1 rules")));
                QString text =
                    done.isEmpty()
                        ? tr("Nothing was imported.")
                        : tr("Imported into %1: %2.").arg(name, done.join(QStringLiteral(", ")));
                if (!outcome.kept.isEmpty())
                    text += QLatin1Char(' ') + tr("qBittorrent kept its own value for %1.")
                                                   .arg(outcome.kept.join(QStringLiteral(", ")));
                if (outcome.errors.size() == 1)
                    text += QLatin1Char(' ') + tr("Not done: %1.").arg(outcome.errors.constFirst());
                else if (outcome.errors.size() > 1)
                    text += QLatin1Char(' ') + tr("Not done: %1, and %2 more.")
                                                   .arg(outcome.errors.constFirst())
                                                   .arg(outcome.errors.size() - 1);
                qInfo().noquote() << QStringLiteral("qBittorrent settings: %1").arg(text);
                m_importFile.reset();
                m_importHere.reset();
                // The new counts; categories and tags also arrive with the next sync.
                refreshQbtBackupInfo();
                Q_EMIT qbtBackupChanged();
                Q_EMIT qbtImportFinished(text, outcome.ok());
            });
    import->apply(*m_importFile, *m_importHere, plan);
}

QList<TarArchive::Entry> App::qbtBackupExtras() const
{
    QHash<QString, QByteArray> latest;
    // What the newest automatic copy holds, so a server not connected this week keeps its
    // last known settings in the next copy too.
    const QStringList copies = m_autoBackup->copies();
    if (!copies.isEmpty()) {
        if (const std::optional<OmaseedBackup::Contents> last =
                OmaseedBackup::parseFile(copies.constFirst())) {
            for (const TarArchive::Entry &entry : last->extras) {
                if (entry.name.startsWith(kQbtEntryPrefix) &&
                    entry.name.endsWith(QStringLiteral(".json")))
                    latest.insert(QFileInfo(entry.name).completeBaseName(), entry.data);
            }
        }
    }
    for (auto it = m_qbtSnapshots.constBegin(); it != m_qbtSnapshots.constEnd(); ++it)
        latest.insert(it.key(), it.value());
    QList<TarArchive::Entry> out;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const Server &server : m_servers->servers()) {
        if (latest.contains(server.id))
            out.append({kQbtEntryPrefix + server.id + QStringLiteral(".json"),
                        latest.value(server.id),
                        now});
    }
    return out;
}

void App::runAutoBackupIfDue()
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_autoBackupReading || !m_autoBackup->isDue(now))
        return;
    // C25 K33: a copy carries only qBittorrent's settings; on another engine it keeps the
    // ones the last copy had (each qBittorrent server's), with nothing to read now.
    if (m_demoMode || !m_hasServer || !m_engine->globalState()->connected() ||
        !m_features.qbtSettings) {
        m_autoBackup->runNow(now);
        return;
    }
    // D3 a: the copy carries the server's settings as they are now; a failed read still
    // makes the copy, with the settings the last one had.
    m_autoBackupReading = true;
    collectQbtSettings([this](std::optional<QbtSettingsSnapshot> s, const QString &why) {
        m_autoBackupReading = false;
        if (!s)
            qWarning().noquote()
                << QStringLiteral("automatic backup: qBittorrent's settings not read: %1").arg(why);
        m_autoBackup->runNow(QDateTime::currentSecsSinceEpoch());
    });
}

// --- end #32 ---------------------------------------------------------------------------------

} // namespace omaseed::app
