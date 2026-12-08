#include "ui/Check.hpp"

#include "core/Version.hpp"
#include "integration/AppIdentity.hpp"
#include "integration/LayoutWords.hpp"
#include "integration/SkinReader.hpp"
#include "integration/SkinWords.hpp"
#include "integration/Theme.hpp"
#include "integration/ThemeInk.hpp"
#include "integration/ThemeReader.hpp"
#include "ui/app/App.hpp"
#include "ui/i18n/Translations.hpp"

#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QLoggingCategory>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QTimer>

namespace omaseed::ui {

namespace {

namespace SkinWords = integration::SkinWords;
namespace LayoutWords = integration::LayoutWords;
using integration::Theme;
using integration::ThemeInk;
using integration::ThemeReader;

/// The frames to wait for once the sheet is loaded, before the grab: the skin, the fonts and
/// the theme are applied before the first, and the second shows anything a first frame set
/// off (herdr's stale-frame lesson, `8ab0a55`). Past the deadline the grab happens anyway.
constexpr int kFrames = 2;
constexpr int kDeadlineMs = 10000;
/// Longer than any colour Behavior in the kit (Theme.fillChangeDuration, 120 ms).
constexpr int kSettleMs = 200;

/// Every pair (role, ground) the floor lifted under `theme`, with the lift.
QHash<QString, ThemeInk::Lift> liftsOf(const Theme &theme)
{
    QHash<QString, ThemeInk::Lift> out;
    const ThemeInk::Roles &window = theme.on()->window()->roles();
    for (const ThemeInk *ink : theme.on()->all()) {
        for (const ThemeInk::Lift &lift : ThemeInk::lifts(window, ink->ground()))
            out.insert(ink->name() + QLatin1Char('\n') + lift.role, lift);
    }
    return out;
}

/// The lifts the drawn skin needed that Omarchy's skin in the same theme doesn't (#283: so a
/// copy of Omarchy's reports none), in Theme.on's ground order.
QList<SkinWords::CheckLift> liftsBeyondOmarchy(ThemeReader *reader)
{
    const Theme::Hyprland none{QString(), QString()};
    Theme drawn(reader, none);
    Theme omarchy(reader, none);
    omarchy.setSkin(QStringLiteral("omarchy"));
    const QHash<QString, ThemeInk::Lift> omarchys = liftsOf(omarchy);
    QList<SkinWords::CheckLift> out;
    const ThemeInk::Roles &window = drawn.on()->window()->roles();
    for (const ThemeInk *ink : drawn.on()->all()) {
        for (const ThemeInk::Lift &lift : ThemeInk::lifts(window, ink->ground())) {
            if (omarchys.contains(ink->name() + QLatin1Char('\n') + lift.role))
                continue;
            out.append({lift.role, ink->name(), lift.from, lift.to});
        }
    }
    return out;
}

/// Waits for `window`'s frames, then grabs it once two grabs a settle apart agree.
QImage grabSettled(QQuickWindow &window)
{
    QEventLoop loop;
    int frames = 0;
    QObject::connect(&window, &QQuickWindow::frameSwapped, &loop, [&]() {
        if (++frames >= kFrames)
            loop.quit();
        else
            window.update();
    });
    QTimer::singleShot(kDeadlineMs, &loop, &QEventLoop::quit);
    window.update();
    loop.exec();

    // Then until two grabs a settle apart agree (#298): a fill's colour Behavior
    // (Theme.fillChangeDuration) can still be running from the theme's first colours to the
    // ones read, so a grab then caught a shade of the way, different on every run.
    QElapsedTimer waited;
    waited.start();
    QImage last = window.grabWindow();
    while (waited.elapsed() < kDeadlineMs) {
        QEventLoop settle;
        QTimer::singleShot(kSettleMs, &settle, &QEventLoop::quit);
        window.update();
        settle.exec();
        QImage now = window.grabWindow();
        if (now == last)
            break;
        last = std::move(now);
    }
    return last;
}

/// Shows the sheet, waits for its frames, and grabs it; a null image when it didn't load.
QImage drawSheet()
{
    QQuickView view;
    view.setColor(Qt::black);
    view.loadFromModule("Omaseed.Views", "CheckSheet");
    if (view.status() != QQuickView::Ready || !view.rootObject())
        return {};
    view.show();
    return grabSettled(view);
}

/// The stock Omarchy themes that stand for a lightness the person's theme isn't (C37 U5,
/// amended 2026-11-20), the first installed one drawn. Dark ends on omaseed's bundled Tokyo
/// Night, so a dark picture is always drawn; light has no bundled theme to fall back on.
QStringList standInsFor(const QString &mode)
{
    if (mode == QLatin1String("light"))
        return {QStringLiteral("catppuccin-latte"), QStringLiteral("flexoki-light")};
    return {QStringLiteral("tokyo-night")};
}

/// The folder of the first installed stand-in for `mode`, the bundled Tokyo Night's for dark
/// when none is installed; "" when no light theme is.
QString standInDir(const QString &mode)
{
    for (const QString &name : standInsFor(mode)) {
        if (const QString dir = ThemeReader::Paths::installedThemeDir(name); !dir.isEmpty())
            return dir;
    }
    if (mode == QLatin1String("dark"))
        return QFileInfo(ThemeReader::bundledColorsPath()).absolutePath();
    return {};
}

/// One picture: the demo library drawn under the theme `paths` reads, and the facts that
/// depend on that theme. The reader, the app and the view live only for this picture.
struct Drawn
{
    QImage image;
    SkinWords::CheckPicture picture;
    integration::Skin skin;
    int baseSize = 0;
};

Drawn drawUnder(const ThemeReader::Paths &paths, const QString &skin)
{
    Drawn drawn;
    ThemeReader reader(paths);
    Theme::setDefaultReader(&reader);
    {
        // The person's base size and window ground from state.json apply, read only: a demo
        // never writes it (App::writeStateSection).
        app::App omaseedApp;
        app::App::setDefaultInstance(&omaseedApp);
        omaseedApp.attachTheme(&reader);
        omaseedApp.startDemo(16);
        drawn.image = drawSheet();
        app::App::setDefaultInstance(nullptr);
    }
    drawn.skin = reader.readSkin(skin);
    drawn.picture.mode = reader.mode();
    drawn.picture.theme = reader.themeName();
    drawn.picture.lifted = liftsBeyondOmarchy(&reader);
    {
        const Theme measured(&reader, Theme::Hyprland{QString(), QString()});
        drawn.baseSize = measured.font()->baseSize();
    }
    Theme::setDefaultReader(nullptr);
    return drawn;
}

/// C37 U5: no display, no bus, by construction. A session or system bus address that leads
/// nowhere (an unset one would fall back to $XDG_RUNTIME_DIR/bus), no Hyprland to ask for its
/// rounding, no QML disk cache, the software scene graph offscreen. Before the application.
void prepareOffscreen()
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null/omaseed-check-has-no-bus");
    qputenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/dev/null/omaseed-check-has-no-bus");
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
    qputenv("QML_DISABLE_DISK_CACHE", "1");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    // Its answer is all it says: the app's start-up notes ("demo: 16 fictional torrents")
    // stay out of the terminal unless someone asks for them.
    if (qEnvironmentVariableIsEmpty("QT_LOGGING_RULES"))
        QLoggingCategory::setFilterRules(QStringLiteral("*.info=false"));
}

void nameApplication(QGuiApplication *app)
{
    QCoreApplication::setApplicationName(integration::AppIdentity::applicationName());
    QCoreApplication::setApplicationVersion(core::version());
    QCoreApplication::setOrganizationDomain(integration::AppIdentity::organizationDomain());
    i18n::installTranslations(app);
    // #289: the offscreen platform's pointer rests at (10, 10), and a window shown over it
    // is entered there: in `check --layout` that was the rail's mark, hovered, its tooltip
    // up 400 ms later, so a grab caught it or not by the machine's load (tst_check's
    // pictureStableTwice). Off every screen before any window shows, nothing is hovered.
    QCursor::setPos(-10000, -10000);
}

/// The folder every check's pictures go in.
QString checkFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) +
           QStringLiteral("/omaseed/check");
}

/// The first item under `root` that has the QML method `signature` (MainView's, found by what
/// it does rather than by a name Main.qml would have to carry).
QObject *itemWith(QQuickItem *root, const char *signature)
{
    if (!root)
        return nullptr;
    if (root->metaObject()->indexOfMethod(signature) >= 0)
        return root;
    for (QQuickItem *child : root->childItems()) {
        if (QObject *found = itemWith(child, signature))
            return found;
    }
    return nullptr;
}

} // namespace

CheckResult runCheck(int argc, char *argv[], const QString &skin, const QString &theme)
{
    prepareOffscreen();
    qputenv("OMASEED_SKIN", skin.toUtf8());
    // The rows display, so its proxy is grouped by question as the person's rows are.
    qputenv("OMASEED_DISPLAY", "rows");

    QGuiApplication app(argc, argv);
    nameApplication(&app);

    CheckResult result;
    ThemeReader::Paths paths = ThemeReader::Paths::fromEnvironment();
    if (!theme.isEmpty()) {
        paths.themeDir = ThemeReader::Paths::installedThemeDir(theme);
        if (paths.themeDir.isEmpty()) {
            result.code = QStringLiteral("no-theme");
            result.message = QStringLiteral("No theme called %1. ls ~/.config/omarchy/themes "
                                            "/usr/share/omarchy/themes lists them.")
                                 .arg(theme);
            return result;
        }
    }

    // C37 U5, amended 2026-11-20: by default a light and a dark picture, the person's theme
    // for its own lightness and a stock one for the other; --theme NAME draws that one alone.
    QList<Drawn> drawn{drawUnder(paths, skin)};
    QString unchecked;
    if (theme.isEmpty()) {
        const QString other = drawn.first().picture.mode == QLatin1String("light")
                                  ? QStringLiteral("dark")
                                  : QStringLiteral("light");
        ThemeReader::Paths otherPaths = paths;
        otherPaths.themeDir = standInDir(other);
        if (otherPaths.themeDir.isEmpty())
            unchecked = other;
        else if (other == QLatin1String("light"))
            drawn.prepend(drawUnder(otherPaths, skin));
        else
            drawn.append(drawUnder(otherPaths, skin));
    }

    SkinWords::CheckFacts facts;
    facts.name = skin;
    facts.skin = drawn.first().skin;
    facts.missingFonts =
        integration::SkinReader::missingFonts(facts.skin, QFontDatabase::families());
    facts.baseSize = drawn.first().baseSize;
    facts.unchecked = unchecked;
    if (!unchecked.isEmpty())
        facts.uncheckedThemes = standInsFor(unchecked);
    facts.omabox = !QStandardPaths::findExecutable(QStringLiteral("omabox")).isEmpty();

    // `<skin>.light.png` and `<skin>.dark.png`, the same names whatever the person's theme;
    // `<skin>@<theme>.png` for --theme.
    const QString folder = checkFolder();
    for (Drawn &one : drawn) {
        one.picture.path =
            folder + QLatin1Char('/') + skin +
            (theme.isEmpty() ? QLatin1Char('.') + one.picture.mode : QLatin1Char('@') + theme) +
            QStringLiteral(".png");
        if (one.image.isNull() || !QDir().mkpath(folder) ||
            !one.image.save(one.picture.path, "PNG")) {
            result.code = QStringLiteral("not-written");
            result.message =
                one.image.isNull()
                    ? QStringLiteral("The picture couldn't be drawn: omaseed's sheet didn't load.")
                    : QStringLiteral("The picture can't be written in %1.").arg(folder);
            return result;
        }
        facts.pictures.append(one.picture);
    }

    result.json = SkinWords::check(facts, QDateTime::currentDateTimeUtc(), core::version());
    result.exit = facts.skin.drawn() ? 0 : 1;
    return result;
}

CheckResult runLayoutCheck(
    int argc, char *argv[], const QString &layout, const QString &skin, const QString &display)
{
    prepareOffscreen();
    // C49 design point 4: OMASEED_LAYOUT arranges this run and writes nothing; the skin in
    // force unless one is named (LY10 a).
    qputenv("OMASEED_LAYOUT", layout.toUtf8());
    if (!skin.isEmpty())
        qputenv("OMASEED_SKIN", skin.toUtf8());
    // C49 LY10 a: --display pins the library's display (the seed console over the layout's
    // own); without it the layout's library.display is drawn, so no pin from outside.
    const bool console = display == QLatin1String("console");
    if (display.isEmpty() || console)
        qunsetenv("OMASEED_DISPLAY");
    else
        qputenv("OMASEED_DISPLAY", display.toUtf8());

    QGuiApplication app(argc, argv);
    nameApplication(&app);

    CheckResult result;
    ThemeReader reader(ThemeReader::Paths::fromEnvironment());
    Theme::setDefaultReader(&reader);
    LayoutWords::CheckFacts facts;
    facts.name = layout;
    QImage image;
    {
        // The person's base size and choices from state.json apply, read only: a demo never
        // writes it (App::writeStateSection), nor a layout (App::editLayout holds a demo's).
        app::App omaseedApp;
        app::App::setDefaultInstance(&omaseedApp);
        omaseedApp.attachTheme(&reader);
        omaseedApp.startDemo(16);
        facts.layout = omaseedApp.layout()->layout();
        facts.layout.name = layout;
        facts.skin = reader.skinName();
        facts.display = console ? display : omaseedApp.display();

        // DECISIONS C49 LY10 a, #288 build call 13: the real Main window on demo data at 1440 × 960
        // spec px, the size of the skin check's sheet.
        const Theme measured(&reader, Theme::Hyprland{QString(), QString()});
        QQmlApplicationEngine engine;
        // Its answer is all it says: the window's own QML warnings (a block's rows filling
        // in) are not the layout's, and a window that doesn't load says so as not-written.
        engine.setOutputWarningsToStandardError(false);
        engine.loadFromModule("Omaseed", "Main");
        auto *window = engine.rootObjects().isEmpty()
                           ? nullptr
                           : qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        if (window) {
            window->resize(measured.space(1440), measured.space(960));
            window->show();
            // MainView's startup state (`--demo table`'s Fig. 1: Arriving, rows 1 and 2
            // picked, the details on row 1) is a Qt.callLater: it runs first, then ours.
            QCoreApplication::processEvents();
            QCoreApplication::processEvents();
            // Details open on a demo torrent, the cursor's (the first row); --display console
            // turns the window to the seed console.
            if (QObject *view = itemWith(window->contentItem(), "openDetails()")) {
                QMetaObject::invokeMethod(view, "openDetails");
                // MainView's setView, as `` ` `` opens it (the scope set as it is there).
                if (console && !QMetaObject::invokeMethod(
                                   view, "setView", Q_ARG(QString, QStringLiteral("seed"))))
                    view->setProperty("view", QStringLiteral("seed"));
            }
            image = grabSettled(*window);
        }
        app::App::setDefaultInstance(nullptr);
    }
    Theme::setDefaultReader(nullptr);

    const QString folder = checkFolder();
    facts.picture = folder + QLatin1Char('/') + layout + QStringLiteral(".layout.png");
    if (image.isNull() || !QDir().mkpath(folder) || !image.save(facts.picture, "PNG")) {
        result.code = QStringLiteral("not-written");
        result.message =
            image.isNull()
                ? QStringLiteral("The picture couldn't be drawn: omaseed's window didn't load.")
                : QStringLiteral("The picture can't be written in %1.").arg(folder);
        return result;
    }
    result.json = LayoutWords::check(facts, QDateTime::currentDateTimeUtc(), core::version());
    result.exit = facts.layout.drawn() ? 0 : 1;
    return result;
}

} // namespace omaseed::ui
