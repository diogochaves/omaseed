#include "core/AgentWords.hpp"
#include "core/ApiError.hpp"
#include "core/FilterCounts.hpp"
#include "core/GlobalState.hpp"
#include "core/HomeGuard.hpp"
#include "core/Paths.hpp"
#include "core/StallProbe.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/TrackerModel.hpp"
#include "core/Version.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "integration/AgentBus.hpp"
#include "integration/AgentGuide.hpp"
#include "integration/AppIdentity.hpp"
#include "integration/BarWidget.hpp"
#include "integration/BarWidgetInstaller.hpp"
#include "integration/MotionPreference.hpp"
#include "integration/Notifier.hpp"
#include "integration/QuitSignals.hpp"
#include "integration/SingleInstance.hpp"
#include "integration/SkillLinker.hpp"
#include "integration/StatusBus.hpp"
#include "integration/StatusWriter.hpp"
#include "integration/Theme.hpp"
#include "integration/ThemeReader.hpp"
#include "integration/Tray.hpp"
#include "integration/WidgetHeartbeat.hpp"
#include "integration/Xdg.hpp"
#include "ui/Words.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/StatusService.hpp"
#include "ui/i18n/Translations.hpp"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QSet>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QWindow>
#include <QtGlobal>

#include <algorithm>
#include <memory>

using omaseed::integration::AppIdentity::applicationId;

namespace {

/// Demo names the plan reserves. Unknown names are accepted too: every one of them logs and
/// continues until the views behind them exist.
const QStringList &reservedDemoNames()
{
    static const QStringList names{
        QStringLiteral("details"),
        QStringLiteral("firstrun"),
        QStringLiteral("gallery"),
        QStringLiteral("notify"),
        QStringLiteral("overlays"),
        QStringLiteral("rail"),
        QStringLiteral("states"),
        QStringLiteral("sync"),
        QStringLiteral("table"),
        QStringLiteral("torrents"),
        QStringLiteral("tray"),
    };
    return names;
}

/// `--demo notify`: sends the three notices of spec §6 (completed, disk almost full, server
/// lost; the tracker notice of Fig. 20 was dropped in Q16) through the real Notifier and
/// keeps the event loop alive (no window) until NotificationClosed arrived for all three or
/// 30 s passed. Every ActionInvoked is logged as "action: <class> <subject> <key>".
int runNotifyDemo()
{
    using omaseed::integration::Notifier;

    Notifier notifier;

    const QString hash = QStringLiteral("2f1e9c7a4b6d8e0f1a2b3c4d5e6f7089abcdef01");
    const QString serverId = QStringLiteral("home");

    QSet<QString> pending{
        QStringLiteral("completed|%1").arg(hash),
        QStringLiteral("disk|%1").arg(serverId),
        QStringLiteral("server|%1").arg(serverId),
    };

    QObject::connect(
        &notifier,
        &Notifier::actionInvoked,
        [](const QString &eventClass, const QString &subjectId, const QString &actionKey) {
            qInfo().noquote()
                << QStringLiteral("action: %1 %2 %3").arg(eventClass, subjectId, actionKey);
        });
    QObject::connect(&notifier,
                     &Notifier::noticeClosed,
                     [&pending](const QString &eventClass, const QString &subjectId) {
                         pending.remove(QStringLiteral("%1|%2").arg(eventClass, subjectId));
                         if (pending.isEmpty())
                             QCoreApplication::quit();
                     });

    const quint32 completedId =
        notifier.notifyCompleted(hash,
                                 QStringLiteral("archlinux-2026.09.01-x86_64.iso"),
                                 QStringLiteral("1.31 GB"),
                                 QStringLiteral("linux"),
                                 /*hasFolder=*/true);
    qInfo().noquote() << QStringLiteral("notified completed id=%1").arg(completedId);

    const quint32 diskId = notifier.notifyDiskAlmostFull(serverId, QStringLiteral("1.8 GB"));
    qInfo().noquote() << QStringLiteral("notified disk id=%1").arg(diskId);

    const quint32 serverLostId = notifier.notifyServerLost(
        serverId,
        QStringLiteral("home is unreachable"),
        QStringLiteral("Connection refused at nas.local:9090. Is qBittorrent running? omaseed "
                       "tries again in 10 s."));
    qInfo().noquote() << QStringLiteral("notified server id=%1").arg(serverLostId);

    QTimer::singleShot(30000, &notifier, []() { QCoreApplication::quit(); });

    return QCoreApplication::exec();
}

/// "<state>" for the --demo tray log line.
QString trayStateName(omaseed::integration::Tray::State state)
{
    using Tray = omaseed::integration::Tray;
    switch (state) {
    case Tray::Disconnected:
        return QStringLiteral("disconnected");
    case Tray::Idle:
        return QStringLiteral("idle");
    case Tray::Downloading:
        return QStringLiteral("downloading");
    case Tray::AltSpeed:
        return QStringLiteral("alt-speed");
    case Tray::Error:
        return QStringLiteral("error");
    }
    return QString();
}

/// `--demo tray`: cycles the five icon states every 2 s with the spec's sample tooltip and
/// stats, no window, so a screenshot of the bar strip can be taken at leisure. Runs until
/// killed.
int runTrayDemo()
{
    using omaseed::integration::ThemeReader;
    using omaseed::integration::Tray;

    ThemeReader themeReader;
    Tray tray(&themeReader);

    tray.setTooltip(
        QStringLiteral("home"), QStringLiteral("4.21 MB/s"), QStringLiteral("812 KB/s"), 6, 118);
    tray.setStats(
        QStringLiteral("4.21 MB/s"), QStringLiteral("812 KB/s"), 6, 118, QStringLiteral("1.8 TB"));
    tray.setDownloadingCount(6);

    const QList<Tray::State> states{
        Tray::Disconnected,
        Tray::Idle,
        Tray::Downloading,
        Tray::AltSpeed,
        Tray::Error,
    };
    int index = 0;

    QTimer cycle;
    QObject::connect(&cycle, &QTimer::timeout, [&]() {
        const Tray::State state = states.at(index);
        tray.setState(state);
        qInfo().noquote() << QStringLiteral("tray state: %1").arg(trayStateName(state));
        index = (index + 1) % states.size();
    });
    cycle.start(2000);

    tray.setState(states.at(index));
    qInfo().noquote() << QStringLiteral("tray state: %1").arg(trayStateName(states.at(index)));
    index = (index + 1) % states.size();

    return QCoreApplication::exec();
}

/// `--demo sync`: polls QBT_TEST_URL (default: the :8081 playground) through SyncEngine,
/// prints the table of spec §1 Fig. 1 and the hero's numbers once the first full update has
/// landed, and exits. No window; it only reads.
int runSyncDemo()
{
    using namespace omaseed::core;

    const QString fromEnv =
        QProcessEnvironment::systemEnvironment().value(QStringLiteral("QBT_TEST_URL"));
    const QString urlText = fromEnv.isEmpty() ? QStringLiteral("http://127.0.0.1:8081") : fromEnv;
    // The live tests' rule (review REG-7): a mistyped QBT_TEST_URL must not read the real
    // library on :8080.
    if (isHomeUrl(urlText)) {
        qWarning().noquote() << QStringLiteral("refusing --demo sync against %1: port 8080 is "
                                               "the real library (use :8081 or :8082)")
                                    .arg(urlText);
        return 2;
    }
    const QUrl url(urlText);

    QbtEngine client;
    client.setBaseUrl(url);
    const QString apiKey =
        QProcessEnvironment::systemEnvironment().value(QStringLiteral("QBT_API_KEY"));
    if (!apiKey.isEmpty())
        client.setApiKey(apiKey);

    SyncEngine engine;
    engine.setClient(&client);

    int exitCode = 0;
    const auto printTable = [&engine, &url]() {
        const TorrentModel *torrents = engine.torrents();
        const GlobalState *state = engine.globalState();

        QTextStream out(stdout);
        out << QStringLiteral("omaseed · %1 · qBittorrent %2 · API %3\n")
                   .arg(url.toString(), state->serverVersion(), state->apiVersion());
        out << QStringLiteral("%1  %2  %3  %4  %5  %6  %7  %8\n")
                   .arg(QStringLiteral("name"), -44)
                   .arg(QStringLiteral("size"), 10)
                   .arg(QStringLiteral("progress"), 8)
                   .arg(QStringLiteral("status"), -12)
                   .arg(QStringLiteral("down"), 10)
                   .arg(QStringLiteral("up"), 10)
                   .arg(QStringLiteral("eta"), 8)
                   .arg(QStringLiteral("category"), -12);
        for (int row = 0; row < torrents->count(); ++row) {
            const QModelIndex index = torrents->index(row);
            const auto text = [&](int role) { return torrents->data(index, role).toString(); };
            out << QStringLiteral("%1  %2  %3  %4  %5  %6  %7  %8\n")
                       .arg(text(TorrentModel::NameRole), -44)
                       .arg(text(TorrentModel::SizeTextRole), 10)
                       .arg(text(TorrentModel::ProgressTextRole), 8)
                       .arg(text(TorrentModel::StateTextRole), -12)
                       .arg(text(TorrentModel::DlspeedTextRole), 10)
                       .arg(text(TorrentModel::UpspeedTextRole), 10)
                       .arg(text(TorrentModel::EtaTextRole), 8)
                       .arg(text(TorrentModel::CategoryRole), -12);
        }
        out << QStringLiteral("%1 torrents · %2 downloading · %3 seeding · ↓ %4 · ↑ %5 · %6 · %7\n")
                   .arg(torrents->count())
                   .arg(engine.counts()->downloading())
                   .arg(engine.counts()->seeding())
                   .arg(state->dlSpeedText(),
                        state->upSpeedText(),
                        // #357: a server that can't tell its free space.
                        state->freeSpaceText().isEmpty()
                            ? QStringLiteral("free space unknown")
                            : QStringLiteral("%1 free").arg(state->freeSpaceText()),
                        state->connectionStatus());
    };

    const auto fail = [&exitCode](const ApiError &error) {
        qWarning().noquote() << error.toString();
        exitCode = 1;
        QCoreApplication::quit();
    };

    QObject::connect(&engine, &SyncEngine::firstSyncFinished, &engine, [&]() {
        printTable();
        QCoreApplication::quit();
    });
    QObject::connect(&engine, &SyncEngine::serverLost, &engine, fail);
    QObject::connect(&engine, &SyncEngine::authRequired, &engine, fail);
    QTimer::singleShot(30000, &engine, [&exitCode]() {
        qWarning().noquote() << QStringLiteral("no full update within 30 s");
        exitCode = 1;
        QCoreApplication::quit();
    });

    engine.start();
    QCoreApplication::exec();
    engine.stop();
    return exitCode;
}

/// `--headless --demo table`: builds the whole app object graph with fictional data and no
/// server, prints what landed in the models, and exits. This is the cheap way to check that
/// a 10 000-row library still loads (and how fast) without opening a window.
int runHeadlessTableDemo(int rows)
{
    using namespace omaseed::core;

    QElapsedTimer timer;
    timer.start();

    omaseed::app::App app;
    app.startDemo(rows);

    const qint64 elapsed = timer.elapsed();
    const GlobalState *state = app.globalState();
    qInfo().noquote() << QStringLiteral("demo table: %1 torrents in %2 ms")
                             .arg(app.torrents()->count())
                             .arg(elapsed);
    qInfo().noquote()
        << QStringLiteral(
               "filtered %1 · %2 downloading · %3 seeding · %4 errored · %5 categories · "
               "%6 tags · %7 trackers · ↓ %8 ↑ %9 · %10 free")
               .arg(app.filtered()->count())
               .arg(app.counts()->downloading())
               .arg(app.counts()->seeding())
               .arg(app.counts()->errored())
               .arg(app.categories()->count())
               .arg(app.tags()->count())
               .arg(app.trackers()->count())
               .arg(state->dlSpeedText(), state->upSpeedText(), state->freeSpaceText());
    return 0;
}

/// `--theme-roles` (#76): the colour and alpha roles as Theme resolves them for the current
/// Omarchy theme, as JSON on stdout, for tools (a contrast check across themes) that must not
/// re-implement the palette's cascade or the dim foreground's lift. The reader is the app's,
/// on XDG_STATE_HOME and XDG_CONFIG_HOME; the Appearance pane's overrides are not applied.
/// `skin` (`--skin`, #171) draws the grounds in that skin; "" keeps OMASEED_SKIN's, or
/// Omarchy's.
int runThemeRoles(const QString &skin)
{
    using omaseed::integration::Theme;

    omaseed::integration::ThemeReader reader;
    // No Hyprland: an empty hyprctl fails to start on the spot (nothing is spawned) and no
    // event socket is opened. Neither feeds a colour or an alpha.
    Theme theme(&reader, Theme::Hyprland{QString(), QString()});
    if (!skin.isEmpty())
        theme.setSkin(skin);
    QTextStream(stdout) << QJsonDocument(Theme::rolesJson(theme)).toJson(QJsonDocument::Indented);
    return 0;
}

/// The source tree's plugin/ in a development build; empty in a release (the package).
QString devPluginDir()
{
#ifdef OMASEED_SOURCE_PLUGIN_DIR
    return QStringLiteral(OMASEED_SOURCE_PLUGIN_DIR);
#else
    return QString();
#endif
}

/// The source tree's data/agents/skill in a development build; empty in a release.
QString devSkillDir()
{
#ifdef OMASEED_SOURCE_SKILL_DIR
    return QStringLiteral(OMASEED_SOURCE_SKILL_DIR);
#else
    return QString();
#endif
}

/// `--install-bar-widget` (#17): what Settings › Appearance's switch does, from a terminal:
/// links the packaged bar widget into the shell's plugins folder and puts it in the bar. Runs
/// on a QCoreApplication, so it needs no display, and before anything else: it never starts
/// the app or touches its single instance.
int runInstallBarWidget(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    omaseed::integration::BarWidget widget(devPluginDir());
    int code = 1;
    QObject::connect(&widget,
                     &omaseed::integration::BarWidget::finished,
                     &app,
                     [&code](bool ok, const QString &message) {
                         QTextStream(ok ? stdout : stderr) << message << Qt::endl;
                         code = ok ? 0 : 1;
                         QCoreApplication::quit();
                     });
    QTimer::singleShot(0, &widget, &omaseed::integration::BarWidget::install);
    QCoreApplication::exec();
    return code;
}

/// `--quit` (#128): asks the running omaseed to quit, as the tray's "quit" does, and waits until
/// it has (its single-instance name or socket gone, so what it keeps is written). Runs on a
/// QCoreApplication: no display, and it never becomes the instance itself. 0 when it quit or
/// was not running, 1 when it is still there after the wait.
int runQuit(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    constexpr int timeoutMs = 15000;
    omaseed::integration::SingleInstance instance;
    using Result = omaseed::integration::SingleInstance::QuitResult;
    switch (instance.askToQuit(timeoutMs)) {
    case Result::NotRunning:
        QTextStream(stderr) << QStringLiteral("omaseed: not running") << Qt::endl;
        return 0;
    case Result::Quit:
        return 0;
    case Result::TimedOut:
        break;
    }
    QTextStream(stderr)
        << QStringLiteral("omaseed: asked to quit, still running after %1 s").arg(timeoutMs / 1000)
        << Qt::endl;
    return 1;
}

/// The names Qt and omaseed give the application, for --version and the rest.
void setApplicationNames()
{
    QCoreApplication::setApplicationName(omaseed::integration::AppIdentity::applicationName());
    QCoreApplication::setApplicationVersion(omaseed::core::version());
    QCoreApplication::setOrganizationDomain(
        omaseed::integration::AppIdentity::organizationDomain());
}

/// Every option omaseed takes: one list for the print-only pass (#143) and for the app.
struct CommandLine
{
    QCommandLineOption demo{QStringList{QStringLiteral("demo")},
                            QStringLiteral("Show a demo view with fictional data: %1.")
                                .arg(reservedDemoNames().join(QStringLiteral(", "))),
                            QStringLiteral("name")};
    QCommandLineOption rows{
        QStringList{QStringLiteral("rows")},
        QStringLiteral("How many fictional torrents `--demo table` builds (default 16, the "
                       "16 rows of the spec's Fig. 1)."),
        QStringLiteral("n"),
        QStringLiteral("16")};
    QCommandLineOption headless{
        QStringList{QStringLiteral("headless")},
        QStringLiteral("Run without a window. Implemented for --demo table, which prints "
                       "what it loaded and exits.")};
    // Settings › General › Start at login writes an autostart entry with this flag.
    QCommandLineOption hidden{
        QStringList{QStringLiteral("hidden")},
        QStringLiteral("Start without showing the window: in the tray, or the bar widget. "
                       "Launch omaseed again to open it.")};
    QCommandLineOption themeRoles{
        QStringList{QStringLiteral("theme-roles")},
        QStringLiteral("Print the current theme's colour and alpha roles, as omaseed resolves "
                       "them, as JSON, and exit. Opens no window.")};
    QCommandLineOption skin{
        QStringList{QStringLiteral("skin")},
        QStringLiteral("With --theme-roles: resolve the grounds in this skin (omarchy, "
                       "console) instead of OMASEED_SKIN's."),
        QStringLiteral("name")};
    // DECISIONS C45 V19, C48 (AS9 a): printed before any GUI exists (runPrintOnly); a
    // spelling of the word omaseed skill.
    QCommandLineOption skill{
        QStringList{QStringLiteral("skill")},
        QStringLiteral("Print the guide for coding agents (as omaseed skill does) and exit.")};
    // Handled before the application starts (runInstallBarWidget); listed for --help.
    QCommandLineOption installBarWidget{
        QStringList{QStringLiteral("install-bar-widget")},
        QStringLiteral("Put omaseed's bar widget in the Omarchy bar: link "
                       "~/.config/omarchy/plugins/%1 to the installed widget and enable it.")
            .arg(omaseed::integration::BarWidgetInstaller::pluginId())};
    // DECISIONS C36 M5 (#215): the Omarchy menu's window rows run it.
    QCommandLineOption open{
        QStringList{QStringLiteral("open")},
        QStringLiteral("Open omaseed on a page: add (the add sheet, where you are), search or "
                       "settings. Starts omaseed when it isn't running, else asks the running "
                       "one."),
        QStringLiteral("page")};
    // Handled before the application starts (runQuit); listed for --help.
    QCommandLineOption quit{
        QStringList{QStringLiteral("quit")},
        QStringLiteral("Quit the running omaseed as the tray's quit does (a running move is "
                       "paused), and wait until it has. SIGTERM, SIGINT and SIGHUP do the same.")};

    void addTo(QCommandLineParser &parser) const
    {
        parser.setApplicationDescription(QStringLiteral(
            "omaseed — torrents for Omarchy, powered by qBittorrent, Transmission or Deluge."));
        parser.addHelpOption();
        parser.addVersionOption();
        parser.addOptions(
            {demo, rows, headless, hidden, open, themeRoles, skin, skill, installBarWidget, quit});
        parser.addPositionalArgument(QStringLiteral("uris"),
                                     QStringLiteral("magnet: links or .torrent files to add."),
                                     QStringLiteral("[magnet: links or .torrent files...]"));
    }
};

/// C36 M5 (#215): `--open add|search|settings`, alone. An unknown page, or one given with
/// links (which open the add sheet themselves) or with --demo, is refused here, before any
/// display is needed and before anything starts or is forwarded: the message and 2, or -1.
int refusedOpen(const QCommandLineParser &parser,
                const QCommandLineOption &open,
                const QCommandLineOption &demo)
{
    if (!parser.isSet(open))
        return -1;
    const QString page = parser.value(open);
    const QStringList pages = omaseed::integration::SingleInstance::openPages();
    QString why;
    if (!pages.contains(page))
        why = QStringLiteral("--open takes %1, not \"%2\"")
                  .arg(pages.join(QStringLiteral(", ")), page);
    else if (!parser.positionalArguments().isEmpty())
        why = QStringLiteral("--open takes no links or files; they open the add sheet themselves");
    else if (parser.isSet(demo))
        why = QStringLiteral("--open doesn't go with --demo");
    if (why.isEmpty())
        return -1;
    QTextStream(stderr) << QStringLiteral("omaseed: ") << why << Qt::endl;
    return 2;
}

/// #143: the flags that only print (--help, --help-all, --version, --theme-roles) run before
/// the GUI application exists, so they work with no display: over SSH, in a container, in a
/// package check. --help and --version on a QCoreApplication; the theme's roles on the
/// offscreen platform. -1 when the command line asks for more than printing: anything else,
/// Qt's own GUI options included, is left to the app's parser.
int runPrintOnly(int argc, char *argv[])
{
    QStringList arguments;
    for (int i = 0; i < argc; ++i)
        arguments << QString::fromLocal8Bit(argv[i]);

    QCommandLineParser parser;
    const CommandLine options;
    options.addTo(parser);
    if (!parser.parse(arguments))
        return -1;
    static const QStringList printing{
        QStringLiteral("h"),
        QStringLiteral("?"),
        QStringLiteral("help"),
        QStringLiteral("help-all"),
        QStringLiteral("v"),
        QStringLiteral("version"),
        QStringLiteral("skill"),
    };
    const QStringList given = parser.optionNames();
    const bool prints = std::any_of(
        given.cbegin(), given.cend(), [](const QString &name) { return printing.contains(name); });
    // --help and --version win over a wrong `--open`; anything else hears of it here.
    if (const int code = prints ? -1 : refusedOpen(parser, options.open, options.demo); code >= 0)
        return code;
    if (!prints && !parser.isSet(options.themeRoles))
        return -1;

    if (prints) {
        QCoreApplication app(argc, argv);
        setApplicationNames();
        // DECISIONS C45 V2: --help (-h, -?) is the help page, the words above Qt's options.
        // --version wins over it, as in Qt's own process(); --help-all stays Qt's.
        if (parser.isSet(QStringLiteral("help")) && !parser.isSet(QStringLiteral("version")) &&
            !parser.isSet(QStringLiteral("help-all"))) {
            QTextStream(stdout) << omaseed::core::AgentWords::helpPage(parser.helpText());
            return 0;
        }
        // DECISIONS C45 V19, C48: the skill's map as printed, then the pages line (and the
        // link line while nothing is linked), with no display; --help and --version win over it.
        if (parser.isSet(options.skill) && !parser.isSet(QStringLiteral("help")) &&
            !parser.isSet(QStringLiteral("help-all")) && !parser.isSet(QStringLiteral("version"))) {
            QTextStream(stdout) << omaseed::integration::SkillLinker::printedGuide();
            return 0;
        }
        // --help-all and --version print and end the process here, as they always have.
        parser.process(app);
    }
    // Theme reads fontconfig's monospace through QFont, which wants a QGuiApplication: the
    // offscreen platform is one that needs no display and opens nothing.
    qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    QGuiApplication app(argc, argv);
    setApplicationNames();
    return runThemeRoles(parser.value(options.skin));
}

} // namespace

int main(int argc, char *argv[])
{
    // DECISIONS C45 V2, C37 U10: a first argument that is a word (status, errors, log, moves,
    // help) is a command, before Qt's parser and any display. Only the first counts: a file
    // named like a word opens as ./status, and links and options never match.
    if (argc > 1 && omaseed::core::AgentWords::isWord(QString::fromLocal8Bit(argv[1])))
        return omaseed::ui::runWord(argc, argv, []() {
            setApplicationNames();
            QCommandLineParser parser;
            CommandLine().addTo(parser);
            return parser.helpText();
        });
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--install-bar-widget") == 0)
            return runInstallBarWidget(argc, argv);
        if (qstrcmp(argv[i], "--quit") == 0)
            return runQuit(argc, argv);
    }
    if (const int code = runPrintOnly(argc, argv); code >= 0)
        return code;

    // File pickers go through the FileChooser portal, so the chooser is the portal backend's
    // window. Omarchy floats the default backend's (xdg-desktop-portal-gtk) by its class;
    // another, such as Strata's, floats only as a dialog of ours (App::setDialogParent). Omarchy
    // sets QT_QPA_PLATFORMTHEME=gtk3, under which Qt opens GTK's chooser inside this process: a
    // tiled window with our class and no title. Nothing else here reads the platform theme
    // (colours come from Theme, the font from fontconfig, the tray is StatusNotifierItem), so
    // the switch changes only the pickers. OMASEED_PLATFORMTHEME picks another theme.
    const QByteArray platformTheme = qgetenv("OMASEED_PLATFORMTHEME");
    qputenv("QT_QPA_PLATFORMTHEME",
            platformTheme.isEmpty() ? QByteArrayLiteral("xdgdesktopportal") : platformTheme);

    // QSystemTrayIcon lives in QtWidgets, which needs a QApplication rather than a plain
    // QGuiApplication; nothing else in this app touches a QWidget.
    QApplication app(argc, argv);
    setApplicationNames();
    // Before any string is made: the English catalogue gives every `%n` string its singular
    // and plural (C41, #197), in C++ and in QML alike.
    omaseed::i18n::installTranslations(&app);
    QGuiApplication::setDesktopFileName(omaseed::integration::AppIdentity::desktopFileName());

    QCommandLineParser parser;
    const CommandLine options;
    options.addTo(parser);
    parser.process(app);

    if (parser.isSet(options.themeRoles))
        return runThemeRoles(parser.value(options.skin));

    qInfo().noquote() << omaseed::core::versionLine() << QStringLiteral("as") << applicationId();

    const QString demo = parser.isSet(options.demo) ? parser.value(options.demo) : QString();
    const bool headless = parser.isSet(options.headless);

    bool rowsOk = true;
    const int demoRows = parser.value(options.rows).toInt(&rowsOk);
    if (!rowsOk || demoRows < 1) {
        qWarning().noquote() << QStringLiteral("--rows needs a positive number, not %1")
                                    .arg(parser.value(options.rows));
        return 2;
    }

    // The demos that never open a window: each one owns the event loop and ends the process.
    if (demo == QStringLiteral("notify"))
        return runNotifyDemo();
    if (demo == QStringLiteral("tray"))
        return runTrayDemo();
    if (demo == QStringLiteral("sync"))
        return runSyncDemo();
    if (demo == QStringLiteral("table") && headless)
        return runHeadlessTableDemo(demoRows);

    // What is left goes on to the window. `gallery` swaps the QML root for the theme gallery.
    // Every other name fills the models with fictional data (`--rows`) and then looks for a
    // host view `Demo<Name>` in Omaseed.Views (`--demo rail` -> DemoRail, `--demo details` ->
    // DemoDetails); when there is none, Main.qml is the host (`--demo table`).
    const bool windowDemo = !demo.isEmpty() && demo != QStringLiteral("gallery");
    QString demoHost;
    if (windowDemo && demo != QStringLiteral("table"))
        demoHost = QStringLiteral("Demo") + demo.at(0).toUpper() + demo.mid(1);

    // Everything below opens a window; `--headless` promised there would be none.
    if (headless) {
        qWarning().noquote() << QStringLiteral("--headless works with --demo table only");
        return 2;
    }

    const QStringList uris = parser.positionalArguments();

    // C36 M5: `--open`'s page. Checked before the application too; again here for a command
    // line only this parser reads (Qt's own GUI options in it).
    if (const int code = refusedOpen(parser, options.open, options.demo); code >= 0)
        return code;
    const QString openPage = parser.value(options.open);

    // SingleInstance: one omaseed per session. A second launch forwards its URIs (or a plain
    // activation, if none) to the running process over D-Bus (org.freedesktop.Application) —
    // or a QLocalServer when the session bus is unreachable — and exits here, before any QML
    // engine or window is created. The URIs this very process was started with travel the
    // same openRequested() path, so there is exactly one place that logs a URI; App routes
    // it (wired up below, once App exists).
    auto *singleInstance = new omaseed::integration::SingleInstance(&app);
    QWindow *window = nullptr;
    // Best-effort Wayland focus hand-off: Qt 6.11 has no public API to apply an XDG
    // activation token to an already-mapped window, so this only helps on platforms where
    // requestActivate() alone is enough (notably X11); on Wayland compositors that require a
    // fresh token per activation, the window still raises but may not receive focus until
    // the user clicks it. A hand-off applies it too, for whichever window it maps.
    auto applyActivationToken = [](omaseed::integration::SingleInstance *instance) {
        const QString token = instance->takeLastActivationToken();
        if (!token.isEmpty())
            qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
    };
    auto raiseWindow = [&window,
                        applyActivationToken](omaseed::integration::SingleInstance *instance) {
        if (!window)
            return;
        applyActivationToken(instance);
        window->show();
        window->raise();
        window->requestActivate();
    };
    // A plain activation (a second launch with no URI, the launcher, a dock) still raises.
    // docs/DECISIONS.md C35: a hand-off with URIs no longer does; App decides where it opens.
    QObject::connect(singleInstance,
                     &omaseed::integration::SingleInstance::activateRequested,
                     &app,
                     [singleInstance, raiseWindow]() { raiseWindow(singleInstance); });
    QObject::connect(singleInstance,
                     &omaseed::integration::SingleInstance::openRequested,
                     &app,
                     [singleInstance, applyActivationToken](const QStringList &openedUris) {
                         for (const QString &uri : openedUris)
                             qInfo().noquote() << QStringLiteral("uri: %1").arg(uri);
                         applyActivationToken(singleInstance);
                     });
    // A `--demo` run never receives URIs and must never take the name: two agents' demos
    // (and a demo beside a real omaseed) have to coexist on one session bus.
    if (demo.isEmpty()) {
        // A login entry (`--hidden`, no URIs) that finds omaseed already running has nothing
        // to hand over: leave it as it is instead of popping its window up.
        if (parser.isSet(options.hidden) && uris.isEmpty() && openPage.isEmpty()) {
            const QDBusConnection bus = QDBusConnection::sessionBus();
            if (bus.isConnected() && bus.interface() &&
                bus.interface()->isServiceRegistered(
                    omaseed::integration::AppIdentity::dbusServiceName()))
                return 0;
        }
        singleInstance->setLaunchAction(openPage);
        if (!singleInstance->start(uris))
            return 0;
        // DECISIONS C45 V19: the guide in omaseed's config folder, for an agent started there.
        omaseed::integration::AgentGuide::writeInto(omaseed::core::paths::configDir());
    } else {
        qInfo().noquote() << QStringLiteral("demo: single-instance skipped");
    }

    // Exposed to QML as the `Xdg` singleton (XdgForeign.hpp); the DropArea in Main.qml is its
    // only caller for now.
    omaseed::integration::Xdg xdg;
    omaseed::integration::Xdg::setDefaultInstance(&xdg);

    // The theme is read before the engine exists, so the first frame is already themed. The
    // Theme singleton the QML engine creates binds to this reader.
    omaseed::integration::ThemeReader theme;
    omaseed::integration::Theme::setDefaultReader(&theme);
    // On the connection that owns the app's name, where the theme-set hook's call arrives. A
    // demo owns no name and exports nothing: it must never answer for the real app.
    if (demo.isEmpty())
        theme.exportToDBus(singleInstance->connection());
    qInfo().noquote() << QStringLiteral("theme: %1 (%2) from %3")
                             .arg(theme.themeName(), theme.mode(), theme.source());

    // The composition root. Everything QML reads hangs off it, and it is the `App` singleton
    // of module `Omaseed` (src/ui/qml/AppForeign.hpp) from here on.
    omaseed::app::App omaseedApp;
    omaseed::app::App::setDefaultInstance(&omaseedApp);
    omaseedApp.barWidget()->setDevSourceDir(devPluginDir());
    omaseedApp.agentSkill()->setDevSourceDir(devSkillDir());
    // Main.qml reads it for its first `visible`; a demo always shows its window.
    omaseedApp.setLaunchHidden(demo.isEmpty() && parser.isSet(options.hidden));
    // The Appearance pane's "follow the Omarchy theme" and base-size override live in
    // state.json; App applies them to the reader here, before the first frame (T4.5).
    omaseedApp.attachTheme(&theme);
    // Only a real launch loads servers.json and polls. Every demo stays offline: the default
    // server is somebody's real library, and a demo must never talk to it. The gallery needs
    // no models at all, so its App stays serverless.
    if (windowDemo)
        omaseedApp.startDemo(demoRows);
    else if (demo.isEmpty())
        omaseedApp.start();

    // A walk's main-thread stall probe (#314, #323): OMASEED_STALL_LOG names its file; unset,
    // nothing is made.
    const std::unique_ptr<omaseed::core::StallProbe> stallProbe(
        omaseed::core::StallProbe::fromEnvironment());

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(1); },
        Qt::QueuedConnection);
    if (demo == QStringLiteral("gallery"))
        engine.loadFromModule("Omaseed.Views", "ThemeGallery");
    else if (!demoHost.isEmpty() &&
             QQmlComponent(&engine, "Omaseed.Views", demoHost).status() == QQmlComponent::Ready)
        engine.loadFromModule("Omaseed.Views", demoHost);
    else {
        if (!demoHost.isEmpty())
            qInfo().noquote() << QStringLiteral(
                                     "demo %1: no Omaseed.Views/%2 host yet, showing Main")
                                     .arg(demo, demoHost);
        engine.loadFromModule("Omaseed", "Main");
    }
    if (engine.rootObjects().isEmpty())
        return 1;
    window = qobject_cast<QWindow *>(engine.rootObjects().constFirst());
    omaseedApp.setDialogParent(window);

    // The tray, created once the window exists so toggleWindowRequested has something to
    // show. Its window signals become window control (toggle, raise) and a real quit here;
    // the rest of its menu is App's (attachTray below).
    omaseed::integration::Tray tray(&theme);

    QQuickWindow *rootWindow = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!rootWindow)
        qWarning().noquote() << QStringLiteral("tray: root object is not a window; window "
                                               "control from the tray is disabled");

    QObject::connect(
        &tray, &omaseed::integration::Tray::toggleWindowRequested, &app, [rootWindow]() {
            if (!rootWindow)
                return;
            if (rootWindow->isVisible()) {
                rootWindow->hide();
            } else {
                rootWindow->show();
                rootWindow->raise();
                rootWindow->requestActivate();
            }
        });
    // The tray's "show", and a notice's "show" or "settings": whatever the window is doing
    // (hidden to the tray, on another workspace), it comes up with that torrent or modal.
    auto showWindow = [rootWindow]() {
        if (!rootWindow)
            return;
        rootWindow->show();
        rootWindow->raise();
        rootWindow->requestActivate();
    };
    QObject::connect(&tray, &omaseed::integration::Tray::showRequested, &app, showWindow);

    // Everything else in the menu is the shared menu (docs/33 §11, D10, D24), App's: the
    // servers, alt-speed, pause and resume torrents go out as real requests, add and settings
    // bring the window up, and quit is a real quit. The bar widget's ⋯ shows the same rows.
    // The quit is queued, so a widget's Invoke("quit") still gets its answer.
    omaseedApp.attachTray(&tray);
    QObject::connect(&omaseedApp,
                     &omaseed::app::App::quitRequested,
                     &app,
                     &QCoreApplication::quit,
                     Qt::QueuedConnection);
    // #128: SIGTERM (a logout, a shutdown, `kill`), SIGINT (ctrl+c) and SIGHUP end omaseed
    // through that same quit, so what it writes on quit is written.
    omaseed::integration::QuitSignals quitSignals;
    QObject::connect(&quitSignals,
                     &omaseed::integration::QuitSignals::received,
                     &omaseedApp,
                     [&omaseedApp](int signal) {
                         omaseedApp.quitFromOutside(
                             omaseed::integration::QuitSignals::nameOf(signal));
                     });
    QObject::connect(&omaseedApp, &omaseed::app::App::raiseRequested, &app, showWindow);
    // MainView answers both signals (the cursor moves, the settings modal opens); this only
    // brings the window up for them.
    QObject::connect(&omaseedApp, &omaseed::app::App::openSettings, &app, showWindow);
    QObject::connect(&omaseedApp, &omaseed::app::App::openSearchRequested, &app, showWindow);
    QObject::connect(&omaseedApp, &omaseed::app::App::showNeedsYouRequested, &app, showWindow);

    // Notifications (spec §6): the tray icon already reflects the same events through
    // App::updateTray; this is the desktop toast side. Xdg is attached so "open folder" can
    // reveal a completed torrent's content path.
    omaseed::integration::Notifier notifier;
    omaseedApp.attachXdg(&xdg);
    omaseedApp.attachNotifier(&notifier);
    QObject::connect(&omaseedApp, &omaseed::app::App::showTorrentRequested, &app, showWindow);
    QObject::connect(&omaseedApp, &omaseed::app::App::showConsoleRequested, &app, showWindow);

    // #24 T5: the desktop's reduced-motion setting (the settings portal) stills the rows'
    // pulse and the tide's halo, and follows the setting when it changes; so does Hyprland's
    // animations turned off (#111: Omarchy's "no animations" toggle, as its shell does).
    omaseed::integration::MotionPreference motion;
    QObject::connect(&motion,
                     &omaseed::integration::MotionPreference::reducedChanged,
                     &omaseedApp,
                     [&]() { omaseedApp.setReducedMotion(motion.reduced()); });

    // The window's visibility drives the poll cadence (1.5 s shown, 5 s hidden). Main.qml
    // forwards its own `visible`; this catches the tray's hide/show of the same window, and
    // the first call states where the window started (its `onVisibleChanged` fired while the
    // component was still being built).
    if (rootWindow) {
        omaseedApp.setVisible(rootWindow->isVisible());
        QObject::connect(rootWindow,
                         &QWindow::visibleChanged,
                         &omaseedApp,
                         [&omaseedApp](bool shown) { omaseedApp.setVisible(shown); });
    }

    // Spec §7 Fig. 26's "act" keys, as MainView reports them. The actions themselves run
    // through App's own invokables; this only logs the key and the row count.
    QObject::connect(
        &omaseedApp,
        &omaseed::app::App::torrentActionRequested,
        &app,
        [](const QString &action, const QStringList &hashes) {
            qInfo().noquote()
                << QStringLiteral("torrent action: %1 on %2").arg(action).arg(hashes.size());
        });

    // --- T4.2: add flow ---
    // The URI hand-off. `SingleInstance` emits openRequested for the URIs this process was
    // started with as well as for every one a second launch forwards, always through a queued
    // singleShot, so connecting here — after the App exists — still catches our own argv.
    // docs/DECISIONS.md C35: App::requestAdd decides where they open (the add window where
    // the user is, or the main window's sheet) and whether the main window comes up.
    QObject::connect(singleInstance,
                     &omaseed::integration::SingleInstance::openRequested,
                     &omaseedApp,
                     [&omaseedApp](const QStringList &openedUris, bool atLaunch) {
                         omaseedApp.requestAdd(openedUris,
                                               atLaunch ? omaseed::app::AddSource::Startup
                                                        : omaseed::app::AddSource::Handoff);
                     });
    // C35 W2: "the main window had focus just before" is read from its focus over time.
    if (rootWindow) {
        omaseedApp.setMainWindowActive(rootWindow->isActive());
        QObject::connect(
            rootWindow, &QWindow::activeChanged, &omaseedApp, [&omaseedApp, rootWindow]() {
                omaseedApp.setMainWindowActive(rootWindow->isActive());
            });
    }
    // --- end T4.2 ---

    // #12: the bar widget's status file (plugin/STATUS.md). A real launch only: a demo must
    // never stand in for the real app in the bar, unless OMASEED_DEMO_STATUS asks it to (a
    // box with no real omaseed, to see the widget against the demo library).
    omaseed::integration::StatusWriter statusWriter;
    const bool demoStatus = windowDemo && !qEnvironmentVariableIsEmpty("OMASEED_DEMO_STATUS");
    if (demo.isEmpty() || demoStatus) {
        if (rootWindow) {
            statusWriter.setWindowShown(rootWindow->isVisible());
            QObject::connect(rootWindow,
                             &QWindow::visibleChanged,
                             &statusWriter,
                             &omaseed::integration::StatusWriter::setWindowShown);
        }
        omaseedApp.attachStatusWriter(&statusWriter);
    }

    // --- #13, #14: the companion bar widget ---
    // The widget acts through io.github.diogochaves.omaseed.Status on the app's object path
    // (StatusBus, StatusService), its gear and `r` through ActivateAction("settings"/"retry").
    // While its heartbeat is fresh, the tray icon mode "auto" hides the tray icon
    // (WidgetHeartbeat). A demo owns no bus name and leaves the runtime directory alone.
    omaseed::app::StatusService statusService(&omaseedApp);
    omaseed::app::AgentService agentService(&omaseedApp);
    std::unique_ptr<omaseed::integration::WidgetHeartbeat> heartbeat;
    if (demo.isEmpty()) {
        omaseed::integration::StatusBus::exportOn(
            singleInstance, singleInstance->connection(), &statusService);
        // DECISIONS C45 V3: the words' interface beside it, on the same object; never in a
        // demo, whose library is fictional.
        omaseed::integration::AgentBus::exportOn(
            singleInstance, singleInstance->connection(), &agentService);
        if (rootWindow) {
            agentService.setWindowShown(rootWindow->isVisible());
            QObject::connect(rootWindow,
                             &QWindow::visibleChanged,
                             &agentService,
                             &omaseed::app::AgentService::setWindowShown);
        }
        heartbeat = std::make_unique<omaseed::integration::WidgetHeartbeat>();
        omaseedApp.attachWidgetHeartbeat(heartbeat.get());
    }
    QObject::connect(
        &statusService, &omaseed::app::StatusService::raiseRequested, &app, showWindow);
    QObject::connect(
        singleInstance,
        &omaseed::integration::SingleInstance::actionRequested,
        &omaseedApp,
        [&omaseedApp, singleInstance, applyActivationToken](const QString &name, bool atLaunch) {
            if (name == QLatin1String("settings"))
                Q_EMIT omaseedApp.openSettings();
            // C36 M5 (`omaseed --open`), through C35's one entry for an add
            // from outside: Omarchy's menu holds the keyboard as the shared
            // menu does, and a launch's own add opens in its new main window.
            else if (name == QLatin1String("add"))
                omaseedApp.requestAdd({},
                                      atLaunch ? omaseed::app::AddSource::Startup
                                               : omaseed::app::AddSource::Menu);
            else if (name == QLatin1String("search"))
                Q_EMIT omaseedApp.openSearchRequested();
            else if (name == QLatin1String("retry"))
                omaseedApp.retryNow();
            else if (name == QLatin1String("quit")) // #128: `omaseed --quit`
                omaseedApp.quitFromOutside(QStringLiteral("omaseed --quit"));
            // C67 WT10: the widget's ask band; nothing without an open ask.
            else if (name == QLatin1String("ask") && omaseedApp.agentAsk()->isOpen()) {
                applyActivationToken(singleInstance);
                Q_EMIT omaseedApp.askForwardRequested();
            }
            // C67 WT5: the widget's "and N more in omaseed ›" and `n`.
            else if (name == QLatin1String("needs-you"))
                Q_EMIT omaseedApp.showNeedsYouRequested();
        });
    // A widget add remembered its category: the next status write carries it at once.
    QObject::connect(&statusService,
                     &omaseed::app::StatusService::addCategoryRemembered,
                     &statusWriter,
                     &omaseed::integration::StatusWriter::reloadAddCategory);
    // --- end #13, #14 ---

    const int code = QApplication::exec();
    omaseedApp.engine()->stop();
    statusWriter.removeFile();
    return code;
}
