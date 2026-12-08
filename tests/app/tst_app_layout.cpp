// #288 step 3 (DECISIONS C49, board 66): the App's layout in force. The choice in state.json,
// the migration on the first start without one (LY12 a), the first edit on omarchy cloning
// `mine` (LY3 a, build call 4), a user layout's own key edited, OMASEED_LAYOUT pinning one and
// writing nothing, a save redrawing, a broken file drawn as omarchy with the choice kept, the
// old keys no longer written (build call 6, v0.28.0) and the library's display in the layout
// while the other scopes stay in state.json (LY6 a). Each case has its own scratch config
// folder.

#include "core/StateFile.hpp"
#include "ui/app/App.hpp"
#include "ui/app/LayoutInForce.hpp"

#include <QDir>
#include <QFile>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using omaseed::app::App;
using omaseed::core::StateFile;

class TestAppLayout : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void migrationOnFirstStart();
    void noMineWhenDefault();
    void firstEditClonesMine();
    void placementEditClonesMine();
    void editOnMineWritesFile();
    void envPinsAndWritesNothing();
    void aSaveRedraws();
    void brokenFileDrawsOmarchyKeepsChoice();
    void oldKeysNotWritten();
    void libraryDisplayInLayoutScopesInState();

private:
    QString layoutsDir() const { return m_dir->path() + QStringLiteral("/omaseed/layouts"); }
    QString fileOf(const QString &name) const
    {
        return layoutsDir() + QLatin1Char('/') + name + QStringLiteral("/layout.json");
    }
    QJsonObject fileJson(const QString &name) const;
    QByteArray bytesOf(const QString &path) const;
    void writeLayout(const QString &name, const QByteArray &text) const;
    QString savedChoice() const
    {
        return StateFile::readSection(QStringLiteral("appearance"))
            .value(QStringLiteral("layout"))
            .toString();
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    QByteArray m_configHome, m_layout, m_display;
};

void TestAppLayout::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_configHome = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", m_dir->path().toUtf8());
    // ctest pins omarchy and the table (tests/CMakeLists.txt); these cases test the choice.
    m_layout = qgetenv("OMASEED_LAYOUT");
    qunsetenv("OMASEED_LAYOUT");
    m_display = qgetenv("OMASEED_DISPLAY");
    qunsetenv("OMASEED_DISPLAY");
}

void TestAppLayout::cleanup()
{
    const auto restore = [](const char *name, const QByteArray &value) {
        if (value.isNull())
            qunsetenv(name);
        else
            qputenv(name, value);
    };
    restore("XDG_CONFIG_HOME", m_configHome);
    restore("OMASEED_LAYOUT", m_layout);
    restore("OMASEED_DISPLAY", m_display);
    m_dir.reset();
}

QJsonObject TestAppLayout::fileJson(const QString &name) const
{
    return QJsonDocument::fromJson(bytesOf(fileOf(name))).object();
}

QByteArray TestAppLayout::bytesOf(const QString &path) const
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void TestAppLayout::writeLayout(const QString &name, const QByteArray &text) const
{
    QDir().mkpath(layoutsDir() + QLatin1Char('/') + name);
    QFile file(fileOf(name));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(text);
}

// LY12 a: a state.json from before layouts, arranged its own way, is drawn as that at once and
// written as `mine` with the run's first write, only the keys that differ in it.
void TestAppLayout::migrationOnFirstStart()
{
    StateFile::writeSection(
        QStringLiteral("appearance"),
        QJsonObject{{QStringLiteral("detailsPlacement"), QStringLiteral("bottom")},
                    {QStringLiteral("speedsPlace"), QStringLiteral("status")},
                    {QStringLiteral("pulseRows"), true}});
    StateFile::writeSection(QStringLiteral("displays"),
                            QJsonObject{{QStringLiteral("library"), QStringLiteral("table")}});
    App app;
    QCOMPARE(app.detailsPlacement(), QStringLiteral("bottom"));
    QCOMPARE(app.speedsPlace(), QStringLiteral("status"));
    QCOMPARE(app.display(), QStringLiteral("table"));
    QCOMPARE(app.layoutChoice(), QStringLiteral("mine"));
    QVERIFY(!QFile::exists(fileOf(QStringLiteral("mine")))); // not before the first write

    app.setRailHidden(true);
    const QJsonObject mine = fileJson(QStringLiteral("mine"));
    QCOMPARE(mine.value(QStringLiteral("details")).toObject().value(QStringLiteral("placement")),
             QJsonValue(QStringLiteral("bottom")));
    QCOMPARE(mine.value(QStringLiteral("speeds")), QJsonValue(QStringLiteral("status")));
    QCOMPARE(mine.value(QStringLiteral("library")).toObject().value(QStringLiteral("display")),
             QJsonValue(QStringLiteral("table")));
    QVERIFY(!mine.contains(QStringLiteral("addWindow")));
    QCOMPARE(mine.value(QStringLiteral("cloned_from")).toObject().value(QStringLiteral("layout")),
             QJsonValue(QStringLiteral("omarchy")));
    QCOMPARE(savedChoice(), QStringLiteral("mine"));
    QCOMPARE(app.layout()->name(), QStringLiteral("mine"));

    // The next start reads the choice: no second migration.
    App again;
    QCOMPARE(again.layoutChoice(), QStringLiteral("mine"));
    QCOMPARE(again.detailsPlacement(), QStringLiteral("bottom"));
    QVERIFY(!QFile::exists(fileOf(QStringLiteral("mine-2"))));
}

// LY12 a: nothing of its own arranged, the install chooses omarchy and no file is made.
void TestAppLayout::noMineWhenDefault()
{
    StateFile::writeSection(
        QStringLiteral("appearance"),
        QJsonObject{{QStringLiteral("detailsPlacement"), QStringLiteral("auto")},
                    {QStringLiteral("pulseRows"), true}});
    StateFile::writeSection(QStringLiteral("displays"),
                            QJsonObject{{QStringLiteral("library"), QStringLiteral("rows")}});
    App app;
    QCOMPARE(app.layoutChoice(), QStringLiteral("omarchy"));
    app.setRailHidden(true);
    QVERIFY(!QDir(layoutsDir()).exists());
    QCOMPARE(savedChoice(), QStringLiteral("omarchy"));
}

// LY3 a, build call 4: the first edit on omarchy clones it into `mine`, chooses it and says so;
// the next edit goes to mine.
void TestAppLayout::firstEditClonesMine()
{
    App app;
    QCOMPARE(app.layoutChoice(), QStringLiteral("omarchy"));
    QCOMPARE(app.layout()->savedAs(), QString());
    QSignalSpy saved(app.layout(), &omaseed::app::LayoutInForce::savedAsChanged);
    app.setDetailsPlacement(QStringLiteral("bottom"));
    QCOMPARE(app.detailsPlacement(), QStringLiteral("bottom"));
    QCOMPARE(app.layoutChoice(), QStringLiteral("mine"));
    QCOMPARE(app.layout()->savedAs(), QStringLiteral("mine"));
    QCOMPARE(saved.count(), 1);
    QCOMPARE(savedChoice(), QStringLiteral("mine"));
    QJsonObject mine = fileJson(QStringLiteral("mine"));
    QCOMPARE(mine.value(QStringLiteral("details")).toObject().value(QStringLiteral("placement")),
             QJsonValue(QStringLiteral("bottom")));
    // Every key written out (docs/66 §2), the rest omarchy's.
    QCOMPARE(mine.value(QStringLiteral("speeds")), QJsonValue(QStringLiteral("title")));

    // `I` cycles the same key (MainView): App.detailsPlacement again, mine's file.
    app.setSpeedsPlace(QStringLiteral("status"));
    QCOMPARE(saved.count(), 1);
    QVERIFY(!QFile::exists(fileOf(QStringLiteral("mine-2"))));
    QCOMPARE(fileJson(QStringLiteral("mine")).value(QStringLiteral("speeds")),
             QJsonValue(QStringLiteral("status")));

    // Back on omarchy with mine taken, the next first edit makes mine-2.
    app.setLayoutChoice(QStringLiteral("omarchy"));
    QCOMPARE(app.speedsPlace(), QStringLiteral("title"));
    QVERIFY(app.layout()->edit(QStringLiteral("addWindow"), QJSValue(QStringLiteral("one"))));
    QCOMPARE(app.layoutChoice(), QStringLiteral("mine-2"));
    QCOMPARE(app.addWindowLayout(), QStringLiteral("one"));
}

// DECISIONS C59 PL9 a: the Rail and Status line rows write their keys as the other rows do:
// on omarchy the first clones it into `mine`, said once; the second edits mine.
void TestAppLayout::placementEditClonesMine()
{
    App app;
    QCOMPARE(app.layout()->statusLine(), QStringLiteral("bottom"));
    QCOMPARE(app.layout()->railSide(), QStringLiteral("left"));
    QVERIFY(app.layout()->edit(QStringLiteral("statusLine"), QJSValue(QStringLiteral("top"))));
    QCOMPARE(app.layoutChoice(), QStringLiteral("mine"));
    QCOMPARE(app.layout()->savedAs(), QStringLiteral("mine"));
    QCOMPARE(app.layout()->statusLine(), QStringLiteral("top"));
    QCOMPARE(fileJson(QStringLiteral("mine")).value(QStringLiteral("statusLine")),
             QJsonValue(QStringLiteral("top")));

    QVERIFY(app.layout()->edit(QStringLiteral("rail.side"), QJSValue(QStringLiteral("right"))));
    QCOMPARE(app.layoutChoice(), QStringLiteral("mine"));
    QVERIFY(!QFile::exists(fileOf(QStringLiteral("mine-2"))));
    QCOMPARE(app.layout()->railSide(), QStringLiteral("right"));
    const QJsonObject mine = fileJson(QStringLiteral("mine"));
    QCOMPARE(mine.value(QStringLiteral("rail")).toObject().value(QStringLiteral("side")),
             QJsonValue(QStringLiteral("right")));
    QCOMPARE(mine.value(QStringLiteral("statusLine")), QJsonValue(QStringLiteral("top")));
    // A value the row doesn't offer is refused, the file as it was.
    QVERIFY(!app.layout()->edit(QStringLiteral("statusLine"), QJSValue(QStringLiteral("left"))));
    QCOMPARE(app.layout()->statusLine(), QStringLiteral("top"));
}

// LY3 a: a user layout's own file, one key changed, its description and order kept; a value
// the reader would drop is refused and the file left alone.
void TestAppLayout::editOnMineWritesFile()
{
    writeLayout(QStringLiteral("tidy"),
                "{\n  \"version\": 1,\n  \"description\": \"Mine, tidy.\",\n"
                "  \"speeds\": \"status\"\n}\n");
    StateFile::writeSection(QStringLiteral("appearance"),
                            QJsonObject{{QStringLiteral("layout"), QStringLiteral("tidy")}});
    App app;
    QCOMPARE(app.layout()->name(), QStringLiteral("tidy"));
    QCOMPARE(app.layout()->description(), QStringLiteral("Mine, tidy."));
    QCOMPARE(app.speedsPlace(), QStringLiteral("status"));
    app.setAddWindowLayout(QStringLiteral("one"));
    QCOMPARE(bytesOf(fileOf(QStringLiteral("tidy"))),
             QByteArray("{\n  \"version\": 1,\n  \"description\": \"Mine, tidy.\",\n"
                        "  \"speeds\": \"status\",\n  \"addWindow\": \"one\"\n}\n"));
    QCOMPARE(app.addWindowLayout(), QStringLiteral("one"));
    QVERIFY(!QFile::exists(fileOf(QStringLiteral("mine"))));
    QCOMPARE(app.layout()->savedAs(), QString());

    const QByteArray before = bytesOf(fileOf(QStringLiteral("tidy")));
    QVERIFY(!app.layout()->edit(QStringLiteral("speeds"), QJSValue(QStringLiteral("left"))));
    QVERIFY(!app.layout()->problem().isEmpty());
    QCOMPARE(bytesOf(fileOf(QStringLiteral("tidy"))), before);
    QVERIFY(app.layout()->edit(QStringLiteral("rail.width"), QJSValue(300)));
    QCOMPARE(app.railWidth(), 300);
    QCOMPARE(app.layout()->problem(), QString());
}

// Design point 4: OMASEED_LAYOUT draws its layout for the run, an edit stays in memory, and
// nothing is written: no layouts/, no migration, no choice.
void TestAppLayout::envPinsAndWritesNothing()
{
    StateFile::writeSection(
        QStringLiteral("appearance"),
        QJsonObject{{QStringLiteral("detailsPlacement"), QStringLiteral("bottom")}});
    qputenv("OMASEED_LAYOUT", "omarchy");
    {
        App app;
        QVERIFY(app.layout()->pinned());
        QCOMPARE(app.detailsPlacement(), QStringLiteral("auto"));
        app.setDetailsPlacement(QStringLiteral("right"));
        QCOMPARE(app.detailsPlacement(), QStringLiteral("right"));
        app.setDisplay(QStringLiteral("space"));
        QCOMPARE(app.layout()->libraryDisplay(), QStringLiteral("space"));
    }
    QVERIFY(!QDir(layoutsDir()).exists());
    QVERIFY(
        !StateFile::readSection(QStringLiteral("appearance")).contains(QStringLiteral("layout")));
    QCOMPARE(StateFile::readSection(QStringLiteral("appearance"))
                 .value(QStringLiteral("detailsPlacement"))
                 .toString(),
             QStringLiteral("bottom"));

    // A user layout pinned is drawn, its file left as it is.
    writeLayout(QStringLiteral("tidy"), "{\"version\": 1, \"speeds\": \"status\"}\n");
    qputenv("OMASEED_LAYOUT", "tidy");
    App pinned;
    QCOMPARE(pinned.speedsPlace(), QStringLiteral("status"));
    pinned.setSpeedsPlace(QStringLiteral("title"));
    QCOMPARE(pinned.speedsPlace(), QStringLiteral("title"));
    QCOMPARE(bytesOf(fileOf(QStringLiteral("tidy"))),
             QByteArray("{\"version\": 1, \"speeds\": \"status\"}\n"));
}

// C49 (as C37 U1): a save of the drawn file redraws, live.
void TestAppLayout::aSaveRedraws()
{
    writeLayout(QStringLiteral("tidy"), "{\"version\": 1}\n");
    StateFile::writeSection(QStringLiteral("appearance"),
                            QJsonObject{{QStringLiteral("layout"), QStringLiteral("tidy")}});
    App app;
    QCOMPARE(app.speedsPlace(), QStringLiteral("title"));
    QSignalSpy settings(&app, &App::settingsChanged);
    writeLayout(QStringLiteral("tidy"), "{\"version\": 1, \"speeds\": \"status\"}\n");
    QTRY_COMPARE(app.speedsPlace(), QStringLiteral("status"));
    QVERIFY(settings.count() >= 1);
}

// LY4 a, LY3 a: a file that doesn't read is drawn as omarchy with why, the choice kept, and
// never written: the rows refuse an edit.
void TestAppLayout::brokenFileDrawsOmarchyKeepsChoice()
{
    writeLayout(QStringLiteral("tidy"), "{ not json");
    StateFile::writeSection(QStringLiteral("appearance"),
                            QJsonObject{{QStringLiteral("layout"), QStringLiteral("tidy")}});
    App app;
    QCOMPARE(app.layout()->reason(), QStringLiteral("unparseable"));
    QCOMPARE(app.layout()->name(), QStringLiteral("omarchy"));
    QCOMPARE(app.layout()->requested(), QStringLiteral("tidy"));
    QCOMPARE(app.layoutChoice(), QStringLiteral("tidy"));
    QVERIFY(!app.layout()->writable());
    app.setSpeedsPlace(QStringLiteral("status"));
    QCOMPARE(app.speedsPlace(), QStringLiteral("title"));
    QVERIFY(!app.layout()->problem().isEmpty());
    QCOMPARE(bytesOf(fileOf(QStringLiteral("tidy"))), QByteArray("{ not json"));
    QVERIFY(!QFile::exists(fileOf(QStringLiteral("mine"))));
    app.setRailHidden(true);
    QCOMPARE(savedChoice(), QStringLiteral("tidy"));
}

// Build call 6, v0.28.0: the keys layouts replaced, and the three the hero left, are read only
// by the migration. A state.json that still has them is migrated at the first write, which
// drops them; the next start draws the same from the layout.
void TestAppLayout::oldKeysNotWritten()
{
    StateFile::writeSection(
        QStringLiteral("appearance"),
        QJsonObject{{QStringLiteral("detailsPlacement"), QStringLiteral("bottom")},
                    {QStringLiteral("railWidth"), 300},
                    {QStringLiteral("addWindow"), QStringLiteral("one")},
                    {QStringLiteral("speedsPlace"), QStringLiteral("status")},
                    {QStringLiteral("speedsAlignment"), QStringLiteral("right")},
                    {QStringLiteral("uploadTrend"), true},
                    {QStringLiteral("downloadTrend"), true},
                    {QStringLiteral("pulseRows"), true}});
    StateFile::writeSection(QStringLiteral("general"),
                            QJsonObject{{QStringLiteral("showServersGroup"), false}});
    StateFile::writeSection(QStringLiteral("displays"),
                            QJsonObject{{QStringLiteral("library"), QStringLiteral("table")}});
    {
        App app;
        app.setRailHidden(true);
    }
    const QJsonObject appearance = StateFile::readSection(QStringLiteral("appearance"));
    for (const char *old : {"detailsPlacement",
                            "railWidth",
                            "addWindow",
                            "speedsPlace",
                            "speedsAlignment",
                            "uploadTrend",
                            "downloadTrend"})
        QVERIFY2(!appearance.contains(QLatin1String(old)), old);
    QCOMPARE(appearance.value(QStringLiteral("pulseRows")), QJsonValue(true));
    QVERIFY(!StateFile::readSection(QStringLiteral("general"))
                 .contains(QLatin1String("showServersGroup")));
    QVERIFY(!StateFile::readSection(QStringLiteral("displays")).contains(QLatin1String("library")));

    App again;
    QCOMPARE(again.layoutChoice(), QStringLiteral("mine"));
    QCOMPARE(again.detailsPlacement(), QStringLiteral("bottom"));
    QCOMPARE(again.railWidth(), 300);
    QCOMPARE(again.addWindowLayout(), QStringLiteral("one"));
    QCOMPARE(again.speedsPlace(), QStringLiteral("status"));
    QVERIFY(!again.showServersGroup());
    QCOMPARE(again.display(), QStringLiteral("table"));
}

// LY6 a: the library's display is the layout's; each other scope's stays in state.json's
// `displays`, which no longer says the library's (build call 6, v0.28.0).
void TestAppLayout::libraryDisplayInLayoutScopesInState()
{
    App app;
    QCOMPARE(app.display(), QStringLiteral("rows"));
    app.setDisplay(QStringLiteral("table"));
    QCOMPARE(fileJson(QStringLiteral("mine"))
                 .value(QStringLiteral("library"))
                 .toObject()
                 .value(QStringLiteral("display")),
             QJsonValue(QStringLiteral("table")));
    app.filtered()->setFolder(QStringLiteral("/data/films"));
    app.setDisplay(QStringLiteral("space"));
    QCOMPARE(fileJson(QStringLiteral("mine"))
                 .value(QStringLiteral("library"))
                 .toObject()
                 .value(QStringLiteral("display")),
             QJsonValue(QStringLiteral("table")));
    const QJsonObject displays = StateFile::readSection(QStringLiteral("displays"));
    QVERIFY(!displays.contains(QLatin1String("library")));
    QCOMPARE(displays.value(QStringLiteral("scopes"))
                 .toObject()
                 .value(QStringLiteral("folder:/data/films"))
                 .toString(),
             QStringLiteral("space"));

    // The layout's display is what the next start shows.
    app.filtered()->setFolder(QString());
    App again;
    QCOMPARE(again.display(), QStringLiteral("table"));
    QCOMPARE(again.displayFor(QStringLiteral("folder:/data/films")), QStringLiteral("space"));
}

QTEST_MAIN(TestAppLayout)
#include "tst_app_layout.moc"
