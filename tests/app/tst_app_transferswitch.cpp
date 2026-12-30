// #385 (DECISIONS C70): a switch while a qBittorrent's torrents or settings are imported, on two
// stand-in qBittorrents. The import ends with its server: nothing of it reaches the other one, its
// journal stays, and the same file finishes it once back. A sheet read for the first server is
// not applied to the second. (Transmission's and Deluge's are in their own import tests.) And
// the links a qBittorrent waits for the details of, finished on the server they are on (#393).

#include "FakeHttp.hpp"

#include "core/GlobalState.hpp"
#include "core/RemovedKeep.hpp"
#include "core/ServerListModel.hpp"
#include "core/ServerSession.hpp"
#include "core/ServerStore.hpp"
#include "core/SyncEngine.hpp"
#include "core/TarArchive.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "core/engines/qbt/TorrentsImport.hpp"
#include "ui/app/App.hpp"
#include "ui/app/MoveController.hpp"
#include "ui/app/StatusService.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <memory>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::App;
using namespace omaseed::core;

namespace {

QByteArray torrentBytes()
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/single_file_v1.torrent"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// Just enough qBittorrent 5 for an import of the one torrent: it is there once it is added, and
/// checks for as long as `checking` says.
struct Qbt
{
    FakeServer server;
    QString hash = TorrentFile::parse(torrentBytes()).torrentId();
    bool present = false;
    bool checking = true;
    bool holdAdds = false; ///< an add is taken and never answered
    qint64 addedOn = 0;
    qint64 downloaded = 0;
    QByteArrayList posts; ///< every POST's path past /api/v2/, in order
    QJsonObject preferences{{QStringLiteral("save_path"), QStringLiteral("/data")},
                            {QStringLiteral("max_uploads"), 5}};

    Qbt()
    {
        server.setHandler([this](const Recorded &request, int) { return answer(request); });
    }

    static QByteArray json(const QJsonDocument &document)
    {
        return httpResponse(200, "OK", document.toJson(QJsonDocument::Compact));
    }

    QByteArray answer(const Recorded &request)
    {
        const QByteArray path = request.target.mid(8);
        if (request.method == "POST")
            posts << path;
        if (path.startsWith("app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (path.startsWith("app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (path.startsWith("app/preferences"))
            return json(QJsonDocument(preferences));
        const QJsonObject torrent{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("infohash_v1"), hash},
            {QStringLiteral("name"), QStringLiteral("Single.bin")},
            {QStringLiteral("state"),
             checking ? QStringLiteral("checkingResumeData") : QStringLiteral("stoppedUP")},
            {QStringLiteral("progress"), checking ? 0.0 : 1.0},
            {QStringLiteral("amount_left"), checking ? 1000 : 0},
            {QStringLiteral("total_size"), 1000},
            {QStringLiteral("added_on"), addedOn},
            {QStringLiteral("downloaded"), downloaded},
            {QStringLiteral("save_path"), QStringLiteral("/data")}};
        if (path.startsWith("sync/maindata"))
            return json(QJsonDocument(QJsonObject{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), true},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("free_space_on_disk"), 1LL << 40}}},
                {QStringLiteral("torrents"),
                 present ? QJsonObject{{hash, torrent}} : QJsonObject()}}));
        if (path.startsWith("torrents/info")) {
            const QString only =
                QUrlQuery(QUrl(QString::fromUtf8(request.target))).queryItemValue("hashes");
            return json(QJsonDocument(
                present && (only.isEmpty() || only == hash) ? QJsonArray{torrent} : QJsonArray()));
        }
        if (path.startsWith("torrents/add")) {
            present = true;
            addedOn = QDateTime::currentSecsSinceEpoch();
            server.hold = holdAdds;
        }
        if (path.startsWith("torrents/categories") || path.startsWith("rss/items") ||
            path.startsWith("rss/rules"))
            return httpResponse(200, "OK", "{}");
        if (path.startsWith("torrents/files"))
            return json(QJsonDocument(
                QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                                       {QStringLiteral("name"), QStringLiteral("Single.bin")},
                                       {QStringLiteral("size"), 1000},
                                       {QStringLiteral("progress"), 1.0},
                                       {QStringLiteral("priority"), 1}}}));
        if (path.startsWith("log/") || path.startsWith("torrents/tags") ||
            path.startsWith("torrents/trackers"))
            return httpResponse(200, "OK", "[]");
        return httpResponse(200, "OK", "Ok.");
    }
};

} // namespace

class TestAppTransferSwitch : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void aSwitchEndsTheImportAndKeepsItsJournal();
    void aSwitchWithAnAddOnItsWayKeepsIt();
    void anAddOnItsWayMayBeThere();
    void theWidgetsAddOnItsWayMayBeThere();
    void linksAreFinishedOnTheirServer();
    void anIncompleteFolderNoRowCoversIsLeftOut();
    void aSwitchEndsTheSettingsImport();
    void aSheetReadForOneServerIsNotAppliedToAnother();
    void aCopyAskedIntoOneServerIsNotOfferedToAnother();
    void aMoveWaitingForItsListEndsWithItsServer();
    void aMoveWaitingForItsListEndsWithAnEdit();
    void aServersRemovalSaysTheMoveItEnded();     // #403
    void aSwitchAnswersAChangeOnItsWay_data();    // #403
    void aSwitchAnswersAChangeOnItsWay();         // #403
    void anAddBackCutOffSaysWhatToDo();           // #403
    void aNewNameKeepsWhatRuns();                 // C85 RC5
    void aNewNameKeepsAMoveWaitingForItsList();   // C85 RC5
    void anythingButTheNameEndsTheSession_data(); // C85 RC5
    void anythingButTheNameEndsTheSession();      // C85 RC5

private:
    /// "first" and "second" saved, `app` on the first and connected.
    bool startOnFirst(App &app);
    bool switchTo(App &app, const QString &id);
    /// The first server's fields with `changes` over them saved, as the server sheet saves them.
    bool edit(App &app, const QVariantMap &changes, const QString &secret = QString());
    /// The file "attic" exported: the one torrent, complete and started.
    QString write(const QString &incomplete = QString());
    QVariantMap read(App &app, const QString &path);

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<Qbt> m_first;
    std::unique_ptr<Qbt> m_second;
    QString m_firstId;
    QString m_secondId;
};

void TestAppTransferSwitch::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", m_home->filePath(QStringLiteral("data")).toUtf8());
    m_first = std::make_unique<Qbt>();
    m_second = std::make_unique<Qbt>();
}

void TestAppTransferSwitch::cleanup()
{
    m_first.reset();
    m_second.reset();
    m_home.reset();
}

bool TestAppTransferSwitch::startOnFirst(App &app)
{
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const auto add = [&app](const char *name, const Qbt &qbt) {
        return app.addServer({{QStringLiteral("name"), QString::fromLatin1(name)},
                              {QStringLiteral("url"), qbt.server.url().toString()},
                              {QStringLiteral("authMode"), QStringLiteral("none")}});
    };
    m_firstId = add("first", *m_first);
    m_secondId = add("second", *m_second);
    return switchTo(app, m_firstId);
}

bool TestAppTransferSwitch::switchTo(App &app, const QString &id)
{
    return app.setDefaultServer(id) &&
           QTest::qWaitFor([&app]() { return app.engine()->globalState()->connected(); }, 5000);
}

bool TestAppTransferSwitch::edit(App &app, const QVariantMap &changes, const QString &secret)
{
    QVariantMap fields = app.serverList()->serverMap(m_firstId);
    fields.insert(changes);
    return app.updateServer(fields, secret);
}

QString TestAppTransferSwitch::write(const QString &incomplete)
{
    const TorrentFile parsed = TorrentFile::parse(torrentBytes());
    TorrentRecord record;
    record.id = parsed.torrentId();
    record.infohashV1 = parsed.infoHashV1;
    record.name = parsed.name;
    record.size = parsed.totalSize;
    record.progress = 1;
    record.savePath = QStringLiteral("/data");
    record.downloadPath = incomplete;
    record.state = QStringLiteral("started");
    TorrentsManifest manifest;
    manifest.created = QDateTime::currentDateTimeUtc();
    manifest.appVersion = QStringLiteral("test");
    manifest.serverName = QStringLiteral("attic");
    manifest.serverUrl = QStringLiteral("http://attic.test:8080");
    manifest.version = QStringLiteral("v5.2.3");
    manifest.savePath = QStringLiteral("/data");
    manifest.count = 1;
    const QString path = m_home->filePath(QStringLiteral("attic.omaseed-torrents"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    TarWriter writer(&file);
    const bool ok =
        writer.add(TorrentsBackup::kManifest, QJsonDocument(manifest.toJson()).toJson(), 0) &&
        writer.add(
            TorrentsBackup::recordEntry(record.id), QJsonDocument(record.toJson()).toJson(), 0) &&
        writer.add(TorrentsBackup::torrentEntry(record.id), torrentBytes(), 0) && writer.finish();
    return ok ? path : QString();
}

QVariantMap TestAppTransferSwitch::read(App &app, const QString &path)
{
    QSignalSpy spy(&app, &App::torrentsImportRead);
    const QString error = app.readTorrentsImport(path);
    if (!error.isEmpty() || !spy.wait(5000))
        return {{QStringLiteral("error"), error}};
    return spy.at(0).at(0).toMap();
}

// Between two polls of a check nothing is in flight, so the switch cancels nothing: the next poll
// asked the second server, which has none of the torrents, and the journal went with them.
void TestAppTransferSwitch::aSwitchEndsTheImportAndKeepsItsJournal()
{
    const QString path = write();
    App app;
    QVERIFY(startOnFirst(app));
    const QString journal = TorrentsImport::Journal::pathFor(m_firstId);
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport({});
    QTRY_VERIFY_WITH_TIMEOUT(app.torrentsBackupProgress().startsWith(QStringLiteral("checking")) &&
                                 QFile::exists(journal),
                             10000);
    m_second->server.requests.clear();
    QVERIFY(switchTo(app, m_secondId));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY(!finished.at(0).at(1).toBool());
    QCOMPARE(finished.at(0).at(0).toString(),
             QStringLiteral("Imported into first: 1 torrent. Stopped after 1 of 1. Import the same "
                            "file again to finish: what is here is kept."));
    QVERIFY(app.torrentsBackupRunning().isEmpty());
    // #403: Settings may be closed: the strip says it too.
    QTRY_COMPARE_WITH_TIMEOUT(
        app.outcomes()->current().value(QStringLiteral("headline")).toString(),
        QStringLiteral("The import into first stopped"),
        1000);
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("line")).toString(),
             QStringLiteral("the server was switched after 1 of 1 · import the same file there "
                            "again to finish"));
    QTest::qWait(2500); // past the importer's poll
    for (const Recorded &request : std::as_const(m_second->server.requests))
        QVERIFY2(!request.target.contains(m_first->hash.toLatin1()), request.target.constData());
    QCOMPARE(TorrentsImport::Journal::load(journal).stages.size(), 1);

    // Back on the first, its check over meanwhile: the same file finishes it.
    m_first->checking = false;
    QVERIFY(switchTo(app, m_firstId));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    m_first->posts.clear();
    app.applyTorrentsImport({});
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 15000);
    QVERIFY2(finished.at(1).at(1).toBool(), qPrintable(finished.at(1).at(0).toString()));
    QVERIFY(m_first->posts.contains("torrents/start"));
    QVERIFY(!QFile::exists(journal));
    app.engine()->stop();
}

// #387: switched away before the add was answered: the first server has the torrent, so its journal
// says so, and the same file finishes it there.
void TestAppTransferSwitch::aSwitchWithAnAddOnItsWayKeepsIt()
{
    const QString path = write();
    App app;
    QVERIFY(startOnFirst(app));
    const QString journal = TorrentsImport::Journal::pathFor(m_firstId);
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    m_first->holdAdds = true;
    app.applyTorrentsImport({});
    QTRY_VERIFY_WITH_TIMEOUT(m_first->server.hold, 10000);
    QVERIFY(switchTo(app, m_secondId));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QVERIFY(!finished.at(0).at(1).toBool());
    QVERIFY(QFile::exists(journal));
    m_first->holdAdds = false;
    m_first->server.release();
    m_first->checking = false;
    m_first->posts.clear();

    QVERIFY(switchTo(app, m_firstId));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    app.applyTorrentsImport({});
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 15000);
    QVERIFY2(finished.at(1).at(1).toBool(), qPrintable(finished.at(1).at(0).toString()));
    QVERIFY(m_first->posts.contains("torrents/recheck"));
    QVERIFY(m_first->posts.contains("torrents/start"));
    QVERIFY(!QFile::exists(journal));
    app.engine()->stop();
}

// #403 (DECISIONS C70 SS5, SS8): a plain add sent and not answered yet when the server is left: it
// is said in words, and that it may be there. The other server never gets it.
void TestAppTransferSwitch::anAddOnItsWayMayBeThere()
{
    App app;
    QVERIFY(startOnFirst(app));
    m_first->holdAdds = true;
    QVariantMap request = app.parseAddable(
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=Sampler").arg(QString(40, QLatin1Char('a'))));
    request[QStringLiteral("ask")] = 7;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QTRY_VERIFY_WITH_TIMEOUT(m_first->server.hold, 10000);
    QVERIFY(switchTo(app, m_secondId));
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toBool(), false);
    QCOMPARE(finished.first().at(1).toString(),
             QStringLiteral("Sampler may not have been added: the server was switched before it "
                            "answered"));
    QCOMPARE(finished.first().at(1), app.addFailure().value(QStringLiteral("sentence")));
    QCOMPARE(finished.first().at(3).toInt(), 7);
    QVERIFY(!m_second->posts.contains("torrents/add"));
    app.engine()->stop();
}

// #419: the bar widget's add says the same of its own.
void TestAppTransferSwitch::theWidgetsAddOnItsWayMayBeThere()
{
    App app;
    QVERIFY(startOnFirst(app));
    m_first->holdAdds = true;
    omaseed::app::StatusService service(&app);
    QString json;
    service.addSources(
        {QStringLiteral("magnet:?xt=urn:btih:%1&dn=Sampler").arg(QString(40, QLatin1Char('a')))},
        QString(),
        false,
        [&json](const QString &answer) { json = answer; });
    QTRY_VERIFY_WITH_TIMEOUT(m_first->server.hold, 10000);
    QVERIFY(switchTo(app, m_secondId));
    QTRY_VERIFY_WITH_TIMEOUT(!json.isEmpty(), 10000);
    const QJsonArray failed =
        QJsonDocument::fromJson(json.toUtf8()).object().value(QStringLiteral("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QStringLiteral("error")).toString(),
             QStringLiteral("Sampler may not have been added: the server was switched before it "
                            "answered"));
    app.engine()->stop();
}

// #393: with folders mapped, an incomplete folder no row covers is the other machine's: it isn't
// sent, and the sheet's note says so.
void TestAppTransferSwitch::anIncompleteFolderNoRowCoversIsLeftOut()
{
    m_first->checking = false;
    const QString path = write(QStringLiteral("/old/incomplete"));
    App app;
    QVERIFY(startOnFirst(app));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    const auto row = [](const char *from, const char *to) {
        return QVariantMap{{QStringLiteral("from"), QString::fromLatin1(from)},
                           {QStringLiteral("to"), QString::fromLatin1(to)}};
    };
    QCOMPARE(app.torrentsImportPathsNote({}),
             QStringLiteral("save paths are kept as they are in the file"));
    QCOMPARE(app.torrentsImportPathsNote({row("/data", "/srv"), row("/old", "/new")}), QString());
    QCOMPARE(app.torrentsImportPathsNote({row("/data", "/srv")}),
             QStringLiteral("1 incomplete folder no row covers is left out"));
    QCOMPARE(app.torrentsImportPathsNote({row("/other", "/srv")}),
             QStringLiteral("1 save paths don't start with /other and are kept as they are · "
                            "1 incomplete folder no row covers is left out"));
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport({{QStringLiteral("rows"), QVariantList{row("/data", "/srv")}}});
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
    QByteArray add;
    for (const Recorded &request : std::as_const(m_first->server.requests)) {
        if (request.target.endsWith("torrents/add"))
            add = request.body;
    }
    QVERIFY(add.contains("/srv"));
    QVERIFY(!add.contains("/old/incomplete"));
    app.engine()->stop();
}

// #393, C40 X7: a link added with its file choices waits in the first server's journal. A look at
// the second leaves it, and the first finishes it once connected, in the one strip.
void TestAppTransferSwitch::linksAreFinishedOnTheirServer()
{
    using namespace std::chrono_literals;
    m_first->checking = false;
    TorrentRecord link;
    link.id = m_first->hash;
    link.name = QStringLiteral("Single.bin");
    link.savePath = QStringLiteral("/data");
    link.state = QStringLiteral("started");
    link.priorities = {6};
    App app;
    QVERIFY(startOnFirst(app));
    QVERIFY(switchTo(app, m_secondId));
    m_first->present = true;
    const QString path = TorrentsImport::Journal::pathFor(m_firstId);
    TorrentsImport::Journal journal;
    journal.links.insert(link.id,
                         {{QStringLiteral("stage"), QStringLiteral("link")},
                          {QStringLiteral("hash"), link.id},
                          {QStringLiteral("savePath"), link.savePath},
                          {QStringLiteral("record"), link.toJson()}});
    QVERIFY(journal.save(path));
    app.setLinksInterval(50ms);
    QTest::qWait(300);
    QCOMPARE(TorrentsImport::linksWaiting(path), 1);
    m_first->posts.clear();
    QVERIFY(switchTo(app, m_firstId));
    QTRY_VERIFY_WITH_TIMEOUT(!app.outcomes()->current().isEmpty(), 10000);
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("headline")).toString(),
             QStringLiteral("1 imported link got its details and was checked."));
    QCOMPARE(m_first->posts,
             QByteArrayList({"torrents/filePrio", "torrents/recheck", "torrents/start"}));
    QCOMPARE(TorrentsImport::linksWaiting(path), 0);

    // A rename that isn't sent is said (this machine doesn't see /data).
    link.renamed = {{0, QStringLiteral("Single.bin"), QStringLiteral("Mine.bin")}};
    journal.links[link.id].insert(QStringLiteral("record"), link.toJson());
    m_first->downloaded = 500;
    app.outcomes()->dismiss();
    QVERIFY(journal.save(path));
    QTRY_VERIFY_WITH_TIMEOUT(!app.outcomes()->current().isEmpty(), 10000);
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("line")).toString(),
             QStringLiteral("Files not renamed: the rename could replace a file already on disk "
                            "(Single.bin)."));
    QVERIFY(!m_first->posts.contains("torrents/renameFile"));
    app.engine()->stop();
}

// A settings import goes on past a step that failed, so past one the switch cancelled too: the
// steps left were the second server's.
void TestAppTransferSwitch::aSwitchEndsTheSettingsImport()
{
    const QString path = m_home->filePath(QStringLiteral("settings.json"));
    App app;
    QVERIFY(startOnFirst(app));
    QSignalSpy exported(&app, &App::qbtExportFinished);
    app.exportQbtSettings(path);
    QVERIFY(exported.wait(5000));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    root.insert(QStringLiteral("categories"),
                QJsonObject{{QStringLiteral("a"), QJsonObject()},
                            {QStringLiteral("b"), QJsonObject()},
                            {QStringLiteral("c"), QJsonObject()},
                            {QStringLiteral("d"), QJsonObject()}});
    QJsonObject preferences = root.value(QStringLiteral("preferences")).toObject();
    preferences.insert(QStringLiteral("max_uploads"), 77);
    root.insert(QStringLiteral("preferences"), preferences);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(root).toJson());
    file.close();

    QSignalSpy sheet(&app, &App::qbtImportRead);
    QCOMPARE(app.readQbtSettings(path), QString());
    QVERIFY(sheet.wait(5000));
    QVERIFY(sheet.at(0).at(0).toMap().value(QStringLiteral("ok")).toBool());
    QSignalSpy finished(&app, &App::qbtImportFinished);
    m_first->server.hold = true;
    m_first->posts.clear();
    app.applyQbtImport({{QStringLiteral("keys"), QStringList{QStringLiteral("max_uploads")}},
                        {QStringLiteral("categories"), true}});
    QTRY_COMPARE_WITH_TIMEOUT(m_first->posts, QByteArrayList{"torrents/createCategory"}, 5000);
    m_second->posts.clear();
    QVERIFY(switchTo(app, m_secondId));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QTest::qWait(300);
    QCOMPARE(m_second->posts, QByteArrayList());
    QCOMPARE(finished.at(0).at(0).toString(),
             QStringLiteral("Nothing was imported. Not done: the server was switched before the "
                            "import was over, and 1 more."));
    QVERIFY(!app.qbtBackupBusy());
    app.engine()->stop();
}

// The import sheets' plans, read for the first server: pressed after a switch, they went to the
// second.
void TestAppTransferSwitch::aSheetReadForOneServerIsNotAppliedToAnother()
{
    const QString path = write();
    App app;
    QVERIFY(startOnFirst(app));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    QVERIFY(switchTo(app, m_secondId));
    m_second->posts.clear();
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport({});
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
    QCOMPARE(m_second->posts, QByteArrayList());
    QCOMPARE(finished.at(0).at(0).toString(), QStringLiteral("Choose a file to import first."));

    // The settings' sheet: the second server's own copied into the first.
    QVERIFY(switchTo(app, m_firstId));
    m_second->preferences.insert(QStringLiteral("max_uploads"), 77);
    QSignalSpy sheet(&app, &App::qbtImportRead);
    QCOMPARE(app.copyQbtSettingsFrom(m_secondId), QString());
    QVERIFY(sheet.wait(5000));
    QVERIFY(sheet.at(0).at(0).toMap().value(QStringLiteral("ok")).toBool());
    QVERIFY(switchTo(app, m_secondId));
    m_second->posts.clear();
    QSignalSpy imported(&app, &App::qbtImportFinished);
    app.applyQbtImport({{QStringLiteral("keys"), QStringList{QStringLiteral("max_uploads")}}});
    QTRY_COMPARE_WITH_TIMEOUT(imported.count(), 1, 5000);
    QCOMPARE(m_second->posts, QByteArrayList());
    QCOMPARE(imported.at(0).at(0).toString(), QStringLiteral("Choose a file to import first."));
    app.engine()->stop();
}

// The other server's settings are read first, which takes a while: switched away meanwhile, the
// sheet opened for the server now on show.
void TestAppTransferSwitch::aCopyAskedIntoOneServerIsNotOfferedToAnother()
{
    App app;
    QVERIFY(startOnFirst(app));
    m_second->server.hold = true;
    QSignalSpy sheet(&app, &App::qbtImportRead);
    QCOMPARE(app.copyQbtSettingsFrom(m_secondId), QString());
    QTRY_VERIFY_WITH_TIMEOUT(m_second->server.heldCount() > 0, 5000);
    QVERIFY(app.setDefaultServer(m_secondId));
    m_second->server.release();
    QTRY_COMPARE_WITH_TIMEOUT(sheet.count(), 1, 10000);
    const QVariantMap info = sheet.at(0).at(0).toMap();
    QVERIFY2(!info.value(QStringLiteral("ok")).toBool(),
             qPrintable(info.value(QStringLiteral("title")).toString()));
    QCOMPARE(info.value(QStringLiteral("error")).toString(),
             QStringLiteral("Could not read first's settings: the server was switched"));
    QVERIFY(!app.qbtBackupBusy());
    app.engine()->stop();
}

// A move is accepted and its torrent's file list still on its way: the switch dropped it with
// nothing said.
void TestAppTransferSwitch::aMoveWaitingForItsListEndsWithItsServer()
{
    m_first->present = m_second->present = true;
    m_first->checking = m_second->checking = false;
    // #355: the second's version is known only after the switch, and saved with its server then:
    // that ends nothing the strip says (C85 RC5).
    m_second->server.hold = true;
    App app;
    QVERIFY(startOnFirst(app));
    QTRY_COMPARE_WITH_TIMEOUT(app.torrents()->count(), 1, 5000);
    m_first->posts.clear();
    m_second->posts.clear();
    m_first->server.hold = true;
    QVERIFY(app.move()->startSelection(
        {m_first->hash}, QStringLiteral("/data/elsewhere"), QStringLiteral("oneFolder")));
    QVERIFY(!app.move()->active());
    QVERIFY(app.setDefaultServer(m_secondId));
    const auto version = [&app, this]() {
        return app.serverList()->serverMap(m_secondId).value(QStringLiteral("engineVersion"));
    };
    QVERIFY2(version().toString().isEmpty(), qPrintable(version().toString()));
    m_second->server.release();
    QTRY_VERIFY_WITH_TIMEOUT(
        app.engine()->globalState()->connected() && !version().toString().isEmpty(), 5000);
    const QVariantMap said = app.outcomes()->current();
    m_first->server.release();
    QVERIFY(switchTo(app, m_firstId));
    QTest::qWait(300);
    QVERIFY(!app.move()->active());
    QVERIFY2(!m_first->posts.contains("torrents/setLocation") &&
                 !m_second->posts.contains("torrents/setLocation"),
             "the move was sent");
    QCOMPARE(said.value(QStringLiteral("headline")).toString(),
             QStringLiteral("Single.bin didn't move"));
    QCOMPARE(said.value(QStringLiteral("line")).toString(),
             QStringLiteral("the server was switched"));
    app.engine()->stop();
}

// The same with the server edited, here to another address; asked for again there, it is sent.
void TestAppTransferSwitch::aMoveWaitingForItsListEndsWithAnEdit()
{
    m_first->present = m_second->present = true;
    m_first->checking = m_second->checking = false;
    App app;
    QVERIFY(startOnFirst(app));
    QTRY_COMPARE_WITH_TIMEOUT(app.torrents()->count(), 1, 5000);
    m_second->posts.clear();
    m_first->server.hold = true;
    QVERIFY(app.move()->startSelection(
        {m_first->hash}, QStringLiteral("/data/elsewhere"), QStringLiteral("oneFolder")));
    QVariantMap fields = app.serverList()->serverMap(m_firstId);
    fields.insert(QStringLiteral("url"), m_second->server.url().toString());
    QVERIFY(app.updateServer(fields));
    const QVariantMap said = app.outcomes()->current();
    QTest::qWait(300);
    QVERIFY(!app.move()->active());
    QTRY_COMPARE_WITH_TIMEOUT(app.torrents()->count(), 1, 5000);
    QVERIFY(app.move()->startSelection(
        {m_first->hash}, QStringLiteral("/data/elsewhere"), QStringLiteral("oneFolder")));
    QTRY_VERIFY_WITH_TIMEOUT(m_second->posts.contains("torrents/setLocation"), 3000);
    QCOMPARE(said.value(QStringLiteral("line")).toString(),
             QStringLiteral("the server was switched"));
    app.engine()->stop();
}

// #403: the server on show is removed: the next one comes on show, and the strip about the move
// that ended with it was gone at once.
void TestAppTransferSwitch::aServersRemovalSaysTheMoveItEnded()
{
    m_first->present = m_second->present = true;
    m_first->checking = m_second->checking = false;
    App app;
    QVERIFY(startOnFirst(app));
    QTRY_COMPARE_WITH_TIMEOUT(app.torrents()->count(), 1, 5000);
    m_first->server.hold = true;
    QVERIFY(app.move()->startSelection(
        {m_first->hash}, QStringLiteral("/data/elsewhere"), QStringLiteral("oneFolder")));
    QVERIFY(app.removeServer(m_firstId));
    QCOMPARE(app.serverId(), m_secondId);
    QTRY_VERIFY_WITH_TIMEOUT(app.engine()->globalState()->connected(), 5000);
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("headline")).toString(),
             QStringLiteral("Single.bin didn't move"));
    app.engine()->stop();
}

void TestAppTransferSwitch::aSwitchAnswersAChangeOnItsWay_data()
{
    QTest::addColumn<bool>("taken"); // the change is in, and only its read-back on its way
    QTest::newRow("the change") << false;
    QTest::newRow("its read-back") << true;
}

// #403: a settings import and an agent's queueing wait for the answer to a change of the server's
// settings: a switch before it came is one too.
void TestAppTransferSwitch::aSwitchAnswersAChangeOnItsWay()
{
    QFETCH(bool, taken);
    App app;
    QVERIFY(startOnFirst(app));
    QTRY_VERIFY_WITH_TIMEOUT(app.serverPrefs()->isLoaded(), 5000);
    QSignalSpy posted(app.serverPrefs(), &ServerPreferences::posted);
    QSignalSpy applied(app.serverPrefs(), &ServerPreferences::applied);
    QSignalSpy failed(app.serverPrefs(), &ServerPreferences::applyFailed);
    if (taken)
        connect(app.serverPrefs(), &ServerPreferences::posted, this, [this]() {
            m_first->server.hold = true;
        });
    else
        m_first->server.hold = true;
    m_first->posts.clear();
    app.serverPrefs()->apply({{QStringLiteral("max_uploads"), 77}});
    if (taken)
        QTRY_COMPARE_WITH_TIMEOUT(posted.count(), 1, 5000);
    else
        QTRY_VERIFY_WITH_TIMEOUT(m_first->posts.contains("app/setPreferences"), 5000);
    QTest::qWait(100);
    QCOMPARE(applied.count() + failed.count(), 0);
    QVERIFY(switchTo(app, m_secondId));
    QCOMPARE(applied.count(), taken ? 1 : 0);
    QCOMPARE(failed.count(), taken ? 0 : 1);
    app.engine()->stop();
}

// #403: the add back of a removed torrent is an import inside, and gave the import's advice, a file
// the person never saw.
void TestAppTransferSwitch::anAddBackCutOffSaysWhatToDo()
{
    App app;
    QVERIFY(startOnFirst(app));
    TorrentsManifest manifest;
    manifest.created = QDateTime::currentDateTimeUtc();
    manifest.serverName = QStringLiteral("first");
    manifest.serverUrl = m_first->server.url().toString();
    manifest.version = QStringLiteral("v5.2.3");
    manifest.savePath = QStringLiteral("/data");
    manifest.count = 1;
    TorrentRecord record;
    record.id = m_first->hash;
    record.infohashV1 = m_first->hash;
    record.name = QStringLiteral("Single.bin");
    record.size = 1000;
    record.savePath = QStringLiteral("/data");
    record.state = QStringLiteral("stopped");
    const auto kept = RemovedKeep::keep(manifest, record, torrentBytes());
    QVERIFY(kept.has_value());
    m_first->holdAdds = true;
    app.addBack({kept->id});
    QTRY_VERIFY_WITH_TIMEOUT(m_first->server.hold, 10000);
    QVERIFY(switchTo(app, m_secondId));
    QTRY_COMPARE_WITH_TIMEOUT(
        app.outcomes()->current().value(QStringLiteral("headline")).toString(),
        QStringLiteral("Single.bin didn't come back"),
        5000);
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("line")).toString(),
             QStringLiteral("the server was switched. It is still kept: add it back on first "
                            "again."));
    QVERIFY(RemovedKeep::entry(kept->id).has_value());
    app.engine()->stop();
}

// DECISIONS C85 RC5: a new name is not another server. What runs goes on, and says the new one.
void TestAppTransferSwitch::aNewNameKeepsWhatRuns()
{
    const QString path = write();
    App app;
    QVERIFY(startOnFirst(app));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport({});
    QTRY_VERIFY_WITH_TIMEOUT(app.torrentsBackupProgress().startsWith(QStringLiteral("checking")),
                             10000);
    app.outcomes()->reportWords({{QStringLiteral("kind"), QStringLiteral("failed")},
                                 {QStringLiteral("headline"), QStringLiteral("said before")}});
    const ServerSession session = app.serverSession();
    QSignalSpy left(&app, &App::serverLeft);
    QVERIFY(edit(app, {{QStringLiteral("name"), QStringLiteral("cellar")}}));
    QCOMPARE(left.count(), 0);
    QVERIFY(!session.over());
    QVERIFY(app.engine()->globalState()->connected());
    QCOMPARE(app.serverName(), QStringLiteral("cellar"));
    QCOMPARE(app.engine()->globalState()->serverName(), QStringLiteral("cellar"));
    QCOMPARE(app.torrentsBackupRunning(), QStringLiteral("import"));
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("headline")).toString(),
             QStringLiteral("said before"));
    QCOMPARE(finished.count(), 0);
    m_first->checking = false;
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
    const QString said = finished.at(0).at(0).toString();
    QVERIFY2(finished.at(0).at(1).toBool(), qPrintable(said));
    QVERIFY2(said.startsWith(QStringLiteral("Imported into cellar: 1 torrent.")), qPrintable(said));
    app.engine()->stop();
}

void TestAppTransferSwitch::aNewNameKeepsAMoveWaitingForItsList()
{
    m_first->present = true;
    m_first->checking = false;
    App app;
    QVERIFY(startOnFirst(app));
    QTRY_COMPARE_WITH_TIMEOUT(app.torrents()->count(), 1, 5000);
    m_first->server.hold = true;
    QVERIFY(app.move()->startSelection(
        {m_first->hash}, QStringLiteral("/data/elsewhere"), QStringLiteral("oneFolder")));
    QVERIFY(edit(app, {{QStringLiteral("name"), QStringLiteral("cellar")}}));
    QVERIFY(app.outcomes()->current().isEmpty());
    m_first->server.hold = false;
    m_first->server.release();
    QTRY_VERIFY_WITH_TIMEOUT(m_first->posts.contains("torrents/setLocation"), 5000);
    app.engine()->stop();
}

void TestAppTransferSwitch::anythingButTheNameEndsTheSession_data()
{
    QTest::addColumn<QVariantMap>("changes");
    QTest::addColumn<QString>("secret");
    const QVariantMap name{{QStringLiteral("name"), QStringLiteral("cellar")}};
    const auto with = [&name](const char *key, const QVariant &value) {
        QVariantMap map = name;
        map.insert(QString::fromLatin1(key), value);
        return map;
    };
    QTest::newRow("the address") << with("url", QStringLiteral("http://127.0.0.1:9")) << QString();
    QTest::newRow("the login") << with("authMode", QStringLiteral("cookie")) << QString();
    QTest::newRow("a password") << name << QStringLiteral("secret");
    QTest::newRow("the engine") << with("engine", QStringLiteral("transmission")) << QString();
    QTest::newRow("the certificate")
        << with("certificateSha256", QString(64, QLatin1Char('a'))) << QString();
    // Saved as it was: a reconnect, as before.
    QTest::newRow("nothing") << QVariantMap() << QString();
}

void TestAppTransferSwitch::anythingButTheNameEndsTheSession()
{
    QFETCH(QVariantMap, changes);
    QFETCH(QString, secret);
    App app;
    QVERIFY(startOnFirst(app));
    const ServerSession session = app.serverSession();
    QVERIFY(edit(app, changes, secret));
    QVERIFY(session.over());
    app.engine()->stop();
}

QTEST_MAIN(TestAppTransferSwitch)
#include "tst_app_transferswitch.moc"
