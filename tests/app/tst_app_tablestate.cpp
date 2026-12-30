// T4.4 — the table-state round trip through `state.json` (`App::saveTableState()` /
// `tableState()` / `tableStateKey()`), plus the small App helpers the palettes call in demo
// mode: `jumpMatches()`/`jumpMatchCount()`, `tagsOf()`, and the demo-mode no-op paths of
// `createCategory()`/`applyCategory()`/`createTag()`/`applyTags()` (they must not crash or
// reach a client with no server configured).

#include "core/AltPresets.hpp"
#include "core/OmaseedBackup.hpp"
#include "core/ServerStore.hpp"
#include "core/StateFile.hpp"
#include "core/Torrent.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/TorrentPatch.hpp"
#include "ui/app/App.hpp"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QVariantMap>

using omaseed::app::App;

class TestAppTableState : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void tableStateKeyIsDemoUnderDemoMode();
    void saveThenLoadRoundTrips();
    void unknownKeyGivesEmptyMap();
    void jumpMatchesFindsByNameHashAndTracker();
    void errorReasonTextKeepsOnlyTheReason();
    void tagsOfSplitsTheJoinedText();
    void demoModeCategoryAndTagCallsDoNotCrash();
    void restoringSettingsAppliesTheLayoutsAtOnce();
    void restoringAnOlderBackupMigratesItsTable();
    void aRestoreIsInForceAtOnceAndNeverWidensTheAgentsGate(); // #394
    void aRestoredPathMapIsInForceAtOnce();                    // #394
    void recentCommandsKeepTheLastFiveNewestFirst();

private:
    QTemporaryDir m_dir;
    QByteArray m_previousConfigHome;
};

void TestAppTableState::init()
{
    QVERIFY(m_dir.isValid());
    m_previousConfigHome = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", m_dir.path().toUtf8());
}

void TestAppTableState::cleanup()
{
    if (m_previousConfigHome.isNull())
        qunsetenv("XDG_CONFIG_HOME");
    else
        qputenv("XDG_CONFIG_HOME", m_previousConfigHome);
}

void TestAppTableState::tableStateKeyIsDemoUnderDemoMode()
{
    App app;
    QCOMPARE(app.tableStateKey(), QString());
    app.startDemo(16);
    QCOMPARE(app.tableStateKey(), QStringLiteral("demo"));
}

void TestAppTableState::saveThenLoadRoundTrips()
{
    App app;
    app.startDemo(16);
    const QString key = app.tableStateKey();
    QVERIFY(!key.isEmpty());

    QVariantMap state;
    state.insert(QStringLiteral("columns"),
                 QStringList{QStringLiteral("name"), QStringLiteral("size")});
    state.insert(QStringLiteral("sortRole"), QStringLiteral("name"));
    state.insert(QStringLiteral("sortOrder"), int(Qt::AscendingOrder));
    app.saveTableState(key, state);

    const QVariantMap loaded = app.tableState(key);
    QCOMPARE(loaded.value(QStringLiteral("sortRole")).toString(), QStringLiteral("name"));
    QCOMPARE(loaded.value(QStringLiteral("sortOrder")).toInt(), int(Qt::AscendingOrder));
    // #288 build call 6, v0.28.0: the columns are the layout's (DECISIONS C49 LY7 a), so the
    // keys that held them before v0.27 are not written, even when handed in.
    for (const char *old :
         {"columns", "columnOrder", "columnWidths", "detailsWidth", "detailsHeight"})
        QVERIFY2(!loaded.contains(QLatin1String(old)), old);

    // APP-16: a demo keeps it in memory only. A second App, same XDG_CONFIG_HOME, does not
    // see it, and state.json was never written.
    App second;
    second.startDemo(16);
    QVERIFY(second.tableState(key).isEmpty());
    QVERIFY(!QFile::exists(m_dir.path() + QStringLiteral("/omaseed/state.json")));

    // The same holds for settings, notices and the delete default.
    app.setRailHidden(!app.railHidden());
    app.setDeleteFilesDefault(!app.deleteFilesDefault());
    QVERIFY(!QFile::exists(m_dir.path() + QStringLiteral("/omaseed/state.json")));
}

// docs/30 D7 (#61): the command palette's last five commands, by action id, in state.json
// beside the table states. A command run again moves to the front instead of repeating.
void TestAppTableState::recentCommandsKeepTheLastFiveNewestFirst()
{
    {
        App app;
        QCOMPARE(app.recentCommands(), QStringList());
        for (const char *id : {"stop", "location", "copyMagnet", "delete", "recheck", "sort"})
            app.noteCommandRun(QString::fromLatin1(id));
        QCOMPARE(app.recentCommands(),
                 (QStringList{QStringLiteral("sort"),
                              QStringLiteral("recheck"),
                              QStringLiteral("delete"),
                              QStringLiteral("copyMagnet"),
                              QStringLiteral("location")}));
        app.noteCommandRun(QStringLiteral("delete"));
        QCOMPARE(app.recentCommands().first(), QStringLiteral("delete"));
        QCOMPARE(app.recentCommands().count(QStringLiteral("delete")), 1);
        QCOMPARE(app.recentCommands().size(), 5);
        // An empty id is no command.
        app.noteCommandRun(QString());
        QCOMPARE(app.recentCommands().first(), QStringLiteral("delete"));
    }
    // Kept across a restart, under its own key of state.json.
    App again;
    QCOMPARE(again.recentCommands().first(), QStringLiteral("delete"));
    QVERIFY(omaseed::core::StateFile::readSection(QStringLiteral("commands"))
                .contains(QStringLiteral("recent")));

    // A demo remembers in memory only (APP-16).
    App demo;
    demo.startDemo(16);
    demo.noteCommandRun(QStringLiteral("quit"));
    QCOMPARE(demo.recentCommands().first(), QStringLiteral("quit"));
    App after;
    QCOMPARE(after.recentCommands().first(), QStringLiteral("delete"));
}

void TestAppTableState::unknownKeyGivesEmptyMap()
{
    App app;
    app.startDemo(16);
    QVERIFY(app.tableState(QStringLiteral("no-such-server")).isEmpty());
    // saveTableState() with an empty key (no server) is a no-op, not a crash.
    app.saveTableState(QString(), QVariantMap{{QStringLiteral("columns"), QStringList{}}});
}

void TestAppTableState::jumpMatchesFindsByNameHashAndTracker()
{
    App app;
    app.startDemo(16);

    // "bunny" only hits the one movie in the demo library (DemoData.cpp).
    QCOMPARE(app.jumpMatchCount(QStringLiteral("bunny")), 1);
    const QVariantList bunnyRows = app.jumpMatches(QStringLiteral("bunny"), 50);
    QCOMPARE(bunnyRows.size(), 1);
    const QVariantMap row = bunnyRows.first().toMap();
    QVERIFY(row.value(QStringLiteral("title")).toString().contains(QStringLiteral("Bunny")));
    QVERIFY(!row.value(QStringLiteral("key")).toString().isEmpty());
    QVERIFY(row.value(QStringLiteral("detail")).toString().contains(QStringLiteral("·")));

    // "fedora" is a substring hit on the one Fedora ISO ("fed" alone also hits other names
    // as a subsequence, e.g. any name with an f...e...d in order, so the test picks a query
    // specific enough to be exact).
    QCOMPARE(app.jumpMatchCount(QStringLiteral("fedora")), 1);

    // An empty query matches the whole library; the cap still applies.
    QCOMPARE(app.jumpMatchCount(QString()), app.torrents()->count());
    QCOMPARE(app.jumpMatches(QString(), 3).size(), 3);

    // The tracker host is searchable too: every "movies"-categorised row shares
    // tracker.example.org (DemoData.cpp's kMoviesTracker).
    QVERIFY(app.jumpMatchCount(QStringLiteral("example.org")) > 1);

    // A hash is matched by PREFIX only (spec §4 Fig. 12 "also matches hash"): a subsequence
    // test over 40 hex characters matched almost the whole library for a query like "fed".
    const QString hash = row.value(QStringLiteral("key")).toString();
    QCOMPARE(hash.size(), 40);
    QCOMPARE(app.jumpMatchCount(hash), 1);
    QCOMPARE(app.jumpMatches(hash, 50).first().toMap().value(QStringLiteral("key")).toString(),
             hash);
    QCOMPARE(app.jumpMatchCount(hash.left(12)), 1);
    // A Deluge's list says neither of a torrent's hashes, only the id it goes by.
    using omaseed::core::Torrent;
    using omaseed::core::TorrentField;
    omaseed::core::TorrentPatch bare(hash);
    bare.set(&Torrent::infohashV1, TorrentField::InfohashV1, QString());
    bare.set(&Torrent::infohashV2, TorrentField::InfohashV2, QString());
    app.torrents()->applyPartial({bare});
    QCOMPARE(app.jumpMatchCount(hash.left(12)), 1);
    // The same 12 characters taken from the middle of the hash are no longer a hash hit.
    const QVariantList middle = app.jumpMatches(hash.mid(14, 12), 50);
    for (const QVariant &candidate : middle)
        QVERIFY(candidate.toMap().value(QStringLiteral("key")).toString() != hash);
    // "fed" is hex, but no demo hash starts with it, and neither demo tracker host holds an
    // "f", so every row it still returns has to hit on the NAME as a subsequence. Before the
    // prefix rule it matched 6 of the 16 rows through their hashes.
    const auto subsequence = [](const QString &text, const QString &word) {
        qsizetype at = 0;
        for (const QChar ch : word) {
            const qsizetype found = text.toLower().indexOf(ch, at);
            if (found < 0)
                return false;
            at = found + 1;
        }
        return true;
    };
    const QVariantList fed = app.jumpMatches(QStringLiteral("fed"), 50);
    QVERIFY(!fed.isEmpty());
    for (const QVariant &candidate : fed) {
        const QString title = candidate.toMap().value(QStringLiteral("title")).toString();
        QVERIFY2(subsequence(title, QStringLiteral("fed")), qPrintable(title));
    }
    QCOMPARE(app.jumpMatchCount(QStringLiteral("fed")), fed.size());
}

void TestAppTableState::errorReasonTextKeepsOnlyTheReason()
{
    // Fig. 23's banner and Fig. 21's notice print the reason alone.
    QCOMPARE(App::errorReasonText(QStringLiteral("network: GET sync/maindata: Connection refused")),
             QStringLiteral("connection refused"));
    QCOMPARE(App::errorReasonText(QStringLiteral("GET sync/maindata: Host not found")),
             QStringLiteral("host not found"));
    QCOMPARE(App::errorReasonText(QStringLiteral("Connection refused")),
             QStringLiteral("connection refused"));
    QCOMPARE(App::errorReasonText(QString()), QString());
}

void TestAppTableState::tagsOfSplitsTheJoinedText()
{
    App app;
    app.startDemo(16);
    const QString hash = app.torrents()->hashes().constFirst();
    const QStringList tags = app.tagsOf(hash);
    // Every demo row with a tracker carries "private" (DemoData.cpp's tagsFor()).
    for (const QString &tag : tags)
        QVERIFY(!tag.trimmed().isEmpty());
    QCOMPARE(app.tagsOf(QStringLiteral("not-a-hash")), QStringList());
}

void TestAppTableState::demoModeCategoryAndTagCallsDoNotCrash()
{
    App app;
    app.startDemo(16);
    const QStringList hashes = {app.torrents()->hashes().constFirst()};
    app.createCategory(QStringLiteral("omaseed-test-cat"));
    app.applyCategory(hashes, QStringLiteral("omaseed-test-cat"));
    app.createTag(QStringLiteral("omaseed-test-tag"));
    app.applyTags(hashes, {QStringLiteral("omaseed-test-tag")}, {});
    app.applyTags(hashes, {}, {QStringLiteral("omaseed-test-tag")});
    // No server is configured in demo mode, so every call above is a log line, not a
    // network request; reaching this point without a crash is the assertion.
}

void TestAppTableState::restoringSettingsAppliesTheLayoutsAtOnce()
{
    // #34: a restore that brings the settings tells the window, which reads the table layout
    // again (MainView's onTableStatesRestored; tst_TableState.qml covers that half). One
    // without the settings changes no layout and says nothing.
    using omaseed::core::OmaseedBackup;
    using omaseed::core::StateFile;
    QTemporaryDir home;
    QVERIFY(home.isValid());
    const QByteArray previousData = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", home.filePath(QStringLiteral("data")).toUtf8());
    const auto restoreData = qScopeGuard([&] {
        if (previousData.isNull())
            qunsetenv("XDG_DATA_HOME");
        else
            qputenv("XDG_DATA_HOME", previousData);
    });

    // A backup with settings in it (no server: which layout lands where is tst_omaseedbackup's).
    StateFile::writeSection(
        QStringLiteral("appearance"),
        QJsonObject{{QStringLiteral("speedsAlignment"), QStringLiteral("right")}});
    const QString path = home.filePath(QStringLiteral("layouts.omaseed"));
    QString error;
    QVERIFY2(OmaseedBackup::createFile(
                 OmaseedBackup::defaultSources(), path, QDateTime::currentSecsSinceEpoch(), &error),
             qPrintable(error));

    App app;
    QSignalSpy restored(&app, &App::tableStatesRestored);
    QVERIFY(app.readBackup(path).value(QStringLiteral("ok")).toBool());
    QVariantMap result = app.restoreBackup({{QStringLiteral("settings"), false}});
    QVERIFY(result.value(QStringLiteral("ok")).toBool());
    QCOMPARE(restored.count(), 0);

    QVERIFY(app.readBackup(path).value(QStringLiteral("ok")).toBool());
    result = app.restoreBackup({{QStringLiteral("settings"), true}});
    QVERIFY2(result.value(QStringLiteral("ok")).toBool(),
             qPrintable(result.value(QStringLiteral("text")).toString()));
    QCOMPARE(restored.count(), 1);
}

void TestAppTableState::restoringAnOlderBackupMigratesItsTable()
{
    // #288 build call 7: a backup from before layouts has no `appearance.layout`; restoring
    // its settings runs the migration (DECISIONS C49 LY12 a) on its default server's table,
    // so its columns come back as the layout `mine`, its sort as the server's own.
    using omaseed::core::OmaseedBackup;
    using omaseed::core::Server;
    using omaseed::core::ServerStore;
    using omaseed::core::StateFile;
    QTemporaryDir home;
    QVERIFY(home.isValid());
    const QByteArray previousData = qgetenv("XDG_DATA_HOME");
    const QByteArray previousLayout = qgetenv("OMASEED_LAYOUT");
    qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", home.filePath(QStringLiteral("data")).toUtf8());
    qunsetenv("OMASEED_LAYOUT"); // ctest pins omarchy; this case tests the choice
    const auto restoreEnv = qScopeGuard([&] {
        const auto put = [](const char *name, const QByteArray &value) {
            if (value.isNull())
                qunsetenv(name);
            else
                qputenv(name, value);
        };
        put("XDG_DATA_HOME", previousData);
        put("OMASEED_LAYOUT", previousLayout);
    });

    const QString id = QStringLiteral("server-one");
    {
        ServerStore store;
        Server server;
        server.id = id;
        server.name = QStringLiteral("one");
        server.url = QUrl(QStringLiteral("http://127.0.0.1:9")); // nothing listens there
        store.add(server);
        store.setDefault(id);
    }
    const QJsonArray shown{QStringLiteral("name"), QStringLiteral("eta"), QStringLiteral("size")};
    StateFile::writeSection(
        QStringLiteral("tables"),
        QJsonObject{
            {id,
             QJsonObject{{QStringLiteral("columns"), shown},
                         {QStringLiteral("columnOrder"), shown},
                         {QStringLiteral("columnWidths"), QJsonObject{{QStringLiteral("eta"), 90}}},
                         {QStringLiteral("sortRole"), QStringLiteral("size")}}}});
    const QString path = home.filePath(QStringLiteral("older.omaseed"));
    QString error;
    QVERIFY2(OmaseedBackup::createFile(
                 OmaseedBackup::defaultSources(), path, QDateTime::currentSecsSinceEpoch(), &error),
             qPrintable(error));

    // Since then the install chose omarchy and its table went back to the defaults.
    StateFile::writeSection(QStringLiteral("tables"), QJsonObject());
    StateFile::writeSection(QStringLiteral("appearance"),
                            QJsonObject{{QStringLiteral("layout"), QStringLiteral("omarchy")}});

    App app;
    QCOMPARE(app.layoutChoice(), QStringLiteral("omarchy"));
    QVERIFY(app.readBackup(path).value(QStringLiteral("ok")).toBool());
    const QVariantMap result =
        app.restoreBackup({{QStringLiteral("settings"), true}, {QStringLiteral("servers"), true}});
    QVERIFY2(result.value(QStringLiteral("ok")).toBool(),
             qPrintable(result.value(QStringLiteral("text")).toString()));

    QCOMPARE(app.layoutChoice(), QStringLiteral("mine"));
    const omaseed::core::Layout &layout = app.layout()->layout();
    QStringList drawn;
    for (const QString &column : layout.table.order)
        if (!layout.table.hidden.contains(column))
            drawn << column;
    QCOMPARE(drawn,
             (QStringList{QStringLiteral("name"), QStringLiteral("eta"), QStringLiteral("size")}));
    QVERIFY(layout.table.hidden.contains(QStringLiteral("progress")));
    QCOMPARE(layout.tableWidths.value(QStringLiteral("eta")), 90);
    QCOMPARE(app.tableState(id).value(QStringLiteral("sortRole")).toString(),
             QStringLiteral("size"));
}

void TestAppTableState::aRestoreIsInForceAtOnceAndNeverWidensTheAgentsGate()
{
    using omaseed::core::OmaseedBackup;
    using omaseed::core::Server;
    using omaseed::core::ServerStore;
    using omaseed::core::StateFile;
    QTemporaryDir home;
    QVERIFY(home.isValid());
    const QByteArray previousData = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", home.filePath(QStringLiteral("data")).toUtf8());
    const auto restoreData = qScopeGuard([&] {
        if (previousData.isNull())
            qunsetenv("XDG_DATA_HOME");
        else
            qputenv("XDG_DATA_HOME", previousData);
    });
    const QString id = QStringLiteral("server-one");
    {
        ServerStore store;
        Server server;
        server.id = id;
        server.name = QStringLiteral("one");
        server.url = QUrl(QStringLiteral("http://127.0.0.1:9")); // nothing listens there
        store.add(server);
        store.setDefault(id);
    }
    // The backup: agents may fix, Space by tracker, a burst of its own, delete with the files.
    StateFile::writeSection(QStringLiteral("agents"),
                            {{QStringLiteral("fixes"), QStringLiteral("allow")}});
    StateFile::writeSection(QStringLiteral("displays"),
                            {{QStringLiteral("spaceBy"), QStringLiteral("tracker")}});
    StateFile::writeSection(QStringLiteral("altPresets"),
                            {{id, QJsonObject{{QStringLiteral("burstDl"), 7000}}}});
    StateFile::writeSection(QStringLiteral("deleteFiles"), {{QStringLiteral("value"), true}});
    const QString path = home.filePath(QStringLiteral("older.omaseed"));
    QString error;
    QVERIFY2(OmaseedBackup::createFile(
                 OmaseedBackup::defaultSources(), path, QDateTime::currentSecsSinceEpoch(), &error),
             qPrintable(error));

    // Since then: all of it back to the defaults.
    for (const char *key : {"agents", "displays", "altPresets", "deleteFiles"})
        StateFile::writeSection(QLatin1String(key), {});
    App app;
    app.start();
    QCOMPARE(app.agentFixes(), QStringLiteral("off"));
    QCOMPARE(app.spaceBy(), QStringLiteral("folder"));
    QCOMPARE(app.altPresets()->burstDl(), 0);
    QVERIFY(!app.deleteFilesDefault());

    QVERIFY(app.readBackup(path).value(QStringLiteral("ok")).toBool());
    const QVariantMap result = app.restoreBackup({{QStringLiteral("settings"), true}});
    const QString text = result.value(QStringLiteral("text")).toString();
    QVERIFY2(result.value(QStringLiteral("ok")).toBool(), qPrintable(text));
    QCOMPARE(app.spaceBy(), QStringLiteral("tracker"));
    QCOMPARE(app.altPresets()->burstDl(), 7000);
    QVERIFY(app.deleteFilesDefault());
    QCOMPARE(app.agentFixes(), QStringLiteral("off"));
    QCOMPARE(App().agentFixes(), QStringLiteral("off")); // the next start's
    QVERIFY2(text.contains(QStringLiteral("What agents may do stays as it was here.")),
             qPrintable(text));
}

void TestAppTableState::aRestoredPathMapIsInForceAtOnce()
{
    using omaseed::core::OmaseedBackup;
    using omaseed::core::Server;
    using omaseed::core::ServerStore;
    QTemporaryDir home;
    QVERIFY(home.isValid());
    const QByteArray previousData = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", home.filePath(QStringLiteral("data")).toUtf8());
    const auto restoreData = qScopeGuard([&] {
        if (previousData.isNull())
            qunsetenv("XDG_DATA_HOME");
        else
            qputenv("XDG_DATA_HOME", previousData);
    });
    Server server;
    server.id = QStringLiteral("server-one");
    server.name = QStringLiteral("one");
    server.url = QUrl(QStringLiteral("http://127.0.0.1:9")); // nothing listens there
    server.pathMap = {{QStringLiteral("/data"), QStringLiteral("/mnt/media")}};
    ServerStore store;
    QVERIFY(store.add(server));
    const QString path = home.filePath(QStringLiteral("maps.omaseed"));
    QString error;
    QVERIFY2(OmaseedBackup::createFile(
                 OmaseedBackup::defaultSources(), path, QDateTime::currentSecsSinceEpoch(), &error),
             qPrintable(error));
    server.pathMap.clear();
    QVERIFY(store.update(server));

    App app;
    app.start();
    QCOMPARE(app.mapContentPathToLocal(QStringLiteral("/data/film")), QStringLiteral("/data/film"));
    QVERIFY(app.readBackup(path).value(QStringLiteral("ok")).toBool());
    const QVariantMap result = app.restoreBackup({{QStringLiteral("servers"), true}});
    QVERIFY2(result.value(QStringLiteral("ok")).toBool(),
             qPrintable(result.value(QStringLiteral("text")).toString()));
    QCOMPARE(app.mapContentPathToLocal(QStringLiteral("/data/film")),
             QStringLiteral("/mnt/media/film"));
}

QTEST_MAIN(TestAppTableState)
#include "tst_app_tablestate.moc"
