// DECISIONS C85 RC1 (#400): two saved qBittorrents whose torrents use the same files, both
// stand-ins saving in a temporary folder of this machine. omaseed keeps the list of the server it
// leaves, and a delete with files on the other keeps what that list uses; with nothing shared the
// engine deletes them, as before. "Free the space…" is in tst_app_skipped.

#include "FakeHttp.hpp"

#include "core/FilePlaces.hpp"
#include "core/GlobalState.hpp"
#include "core/OtherLibraries.hpp"
#include "core/ServerListModel.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <memory>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::App;
using omaseed::core::FilePlaces;
using omaseed::core::OtherLibraries;

namespace {

const QString kFilm = QString(40, QLatin1Char('a'));
const QString kFlat = QString(40, QLatin1Char('b'));
constexpr int kBytes = 1000;

struct Item
{
    QString content;   ///< below its folder; "" for one with no folder of its own
    QStringList files; ///< below its folder
};

struct Qbt
{
    FakeServer server;
    QString folder;  ///< its default save path and every torrent's, as it writes it
    QString measure; ///< the folder of this machine its free space is
    QMap<QString, Item> items;
    QByteArrayList deletes; ///< torrents/delete's bodies
    int lists = 0;          ///< torrents/files asked
    bool stale = false;     ///< its free space is an old reading: nothing like the folder's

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
        if (path.startsWith("app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (path.startsWith("app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (path.startsWith("app/preferences"))
            return json(QJsonDocument(QJsonObject{{QStringLiteral("save_path"), folder}}));
        if (path.startsWith("sync/maindata")) {
            QJsonObject torrents;
            for (auto it = items.cbegin(); it != items.cend(); ++it)
                torrents.insert(
                    it.key(),
                    QJsonObject{{QStringLiteral("name"), QStringLiteral("Film")},
                                {QStringLiteral("state"), QStringLiteral("stoppedUP")},
                                {QStringLiteral("progress"), 1.0},
                                {QStringLiteral("total_size"), kBytes},
                                {QStringLiteral("save_path"), folder},
                                {QStringLiteral("content_path"),
                                 it->content.isEmpty() ? folder : folder + u'/' + it->content}});
            return json(QJsonDocument(QJsonObject{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), true},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("free_space_on_disk"),
                              QStorageInfo(measure).bytesAvailable() / (stale ? 2 : 1)}}},
                {QStringLiteral("torrents"), torrents}}));
        }
        if (path.startsWith("torrents/files")) {
            ++lists;
            const QString hash =
                QUrlQuery(QUrl(QString::fromUtf8(request.target)).query()).queryItemValue("hash");
            QJsonArray files;
            for (const QString &file : items.value(hash).files)
                files << QJsonObject{{QStringLiteral("index"), files.size()},
                                     {QStringLiteral("name"), file},
                                     {QStringLiteral("size"), kBytes},
                                     {QStringLiteral("progress"), 1.0},
                                     {QStringLiteral("priority"), 1}};
            return json(QJsonDocument(files));
        }
        if (path.startsWith("torrents/delete")) {
            deletes << request.body;
            items.remove(QUrlQuery(QString::fromUtf8(request.body)).queryItemValue("hashes"));
            return httpResponse(200, "OK", "Ok.");
        }
        if (path.startsWith("torrents/categories"))
            return httpResponse(200, "OK", "{}");
        if (path.startsWith("log/") || path.startsWith("torrents/"))
            return httpResponse(200, "OK", "[]");
        return httpResponse(200, "OK", "{}");
    }
};

} // namespace

class TestAppOtherServers : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void aDeleteKeepsWhatTheOtherServerUses_data();
    void aDeleteKeepsWhatTheOtherServerUses();
    void theListFollowsTheServer();
    void aMomentUnseenDeletesNothingShared_data();
    void aMomentUnseenDeletesNothingShared();
    void aDeadMountOfTheOtherServersHoldsUpNothingElse();
    void oneAddedJustBeforeLeavingHasItsList();
    void aServerMovedOutOfSightMayUseThem();
    void aListIsAsOldAsItsLastAnswer();
    void disksUnseenDuringTheCheckKeepWhatItFound();
    void aLargeDeleteLooksOnce();

private:
    QString add(App &app, const char *name, const Qbt &qbt, const QVariantMap &more = {});
    bool switchTo(App &app, const QString &id);
    QString listPath(const QString &id) const;

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_disk;
    std::unique_ptr<Qbt> m_first;
    std::unique_ptr<Qbt> m_second;
};

void TestAppOtherServers::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    m_disk = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", m_home->filePath(QStringLiteral("data")).toUtf8());
    m_first = std::make_unique<Qbt>();
    m_second = std::make_unique<Qbt>();
    for (Qbt *one : {m_first.get(), m_second.get()})
        one->folder = one->measure = m_disk->path();
    m_first->items.insert(kFilm, {QStringLiteral("Film"), {QStringLiteral("Film/film.mkv")}});
    QVERIFY(QDir(m_disk->path()).mkpath(QStringLiteral("Film")));
    QFile film(m_disk->filePath(QStringLiteral("Film/film.mkv")));
    QVERIFY(film.open(QIODevice::WriteOnly));
    QCOMPARE(film.write(QByteArray(kBytes, 'x')), kBytes);
}

void TestAppOtherServers::cleanup()
{
    m_first.reset();
    m_second.reset();
    m_disk.reset();
    m_home.reset();
}

QString
TestAppOtherServers::add(App &app, const char *name, const Qbt &qbt, const QVariantMap &more)
{
    QVariantMap fields{{QStringLiteral("name"), QString::fromLatin1(name)},
                       {QStringLiteral("url"), qbt.server.url().toString()},
                       {QStringLiteral("authMode"), QStringLiteral("none")}};
    fields.insert(more);
    return app.addServer(fields);
}

bool TestAppOtherServers::switchTo(App &app, const QString &id)
{
    return app.switchServer(id) && QTest::qWaitFor(
                                       [&app]() {
                                           return app.engine()->globalState()->connected() &&
                                                  app.freeSpaceProbe().isCalibrated();
                                       },
                                       5000);
}

QString TestAppOtherServers::listPath(const QString &id) const
{
    return m_home->filePath(QStringLiteral("config/omaseed/libraries/%1.json").arg(id));
}

void TestAppOtherServers::aDeleteKeepsWhatTheOtherServerUses_data()
{
    QTest::addColumn<QString>("content");
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<QString>("folder"); // "" for this machine's
    QTest::addColumn<bool>("mapped");
    QTest::addColumn<bool>("kept");
    QTest::addColumn<bool>("unsure");
    using S = QStringList;
    const QString no;
    QTest::newRow("the same torrent") << "Film" << S() << no << false << true << false;
    QTest::newRow("its one file") << "Film/film.mkv" << S() << no << false << true << false;
    QTest::newRow("one with no folder of its own")
        << no << S{"Film/film.mkv"} << no << false << true << false;
    QTest::newRow("through its path map") << "Film" << S() << "/downloads" << true << true << false;
    QTest::newRow("nothing shared") << "Other" << S() << no << false << false << false;
    QTest::newRow("no folder of its own, nothing shared")
        << no << S{"other.mkv"} << no << false << false << false;
    // Another place this machine can't see is never an owner; that nothing says so is told.
    QTest::newRow("its disks not seen") << "Film" << S() << "/downloads" << false << false << true;
}

void TestAppOtherServers::aDeleteKeepsWhatTheOtherServerUses()
{
    QFETCH(const QString, content);
    QFETCH(const QStringList, files);
    QFETCH(const QString, folder);
    QFETCH(const bool, mapped);
    QFETCH(const bool, kept);
    QFETCH(const bool, unsure);
    // The same torrent has the same hash on both.
    m_second->items.insert(content.isEmpty() ? kFlat : kFilm, {content, files});
    if (!folder.isEmpty())
        m_second->folder = folder;
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVariantMap more;
    if (mapped)
        more = {{QStringLiteral("pathMapRemote"), folder},
                {QStringLiteral("pathMapLocal"), m_disk->path()}};
    const QString second = add(app, "second", *m_second, more);
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, second));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    if (content.isEmpty())
        QTRY_COMPARE_WITH_TIMEOUT(m_second->lists, 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(
        app.freeSpaceProbe().seesServerDisks(), folder.isEmpty() || mapped, 5000);
    QTest::qWait(250); // a poll or two: the list of files is in
    QVERIFY(switchTo(app, first));
    QTRY_VERIFY_WITH_TIMEOUT(app.freeSpaceProbe().seesServerDisks(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(kFilm) >= 0, 5000);

    const QList<OtherLibraries::Unsure> said =
        app.unsureServers({m_disk->filePath(QStringLiteral("Film"))});
    QCOMPARE(said.size(), unsure ? 1 : 0);
    if (unsure) {
        QCOMPARE(said.first().name, QStringLiteral("second"));
        QVERIFY(said.first().at.isValid());
        QCOMPARE(app.unsureText({m_disk->filePath(QStringLiteral("Film"))}),
                 QStringLiteral("second may use these files too: omaseed can't tell from here."));
    }
    // What the delete's confirm and an agent are told of it.
    app.sharedData({kFilm}, true);
    const auto told = [&app]() { return app.sharedElsewhere({kFilm}); };
    QTRY_VERIFY_WITH_TIMEOUT(!app.sharedData({kFilm}).value(QStringLiteral("pending")).toBool() &&
                                 !told().value(QStringLiteral("pending")).toBool(),
                             5000);
    QCOMPARE(told().value(QStringLiteral("servers")).toString(),
             kept ? QStringLiteral("second") : QString());
    QCOMPARE(told().value(QStringLiteral("size")).toInt(), kept ? kBytes : 0);
    QCOMPARE(told().value(QStringLiteral("torrents")).toList().size(), kept ? 1 : 0);
    QCOMPARE(told().value(QStringLiteral("unsure")).toString().isEmpty(), !unsure);
    QCOMPARE(app.sharedData({kFilm}).value(QStringLiteral("outside")).toStringList(),
             QStringList());
    {
        omaseed::app::AgentService service(&app);
        QString files;
        service.files(QStringLiteral(R"({"torrents":["%1"]})").arg(kFilm),
                      [&files](const QString &reply) { files = reply; });
        QTRY_VERIFY_WITH_TIMEOUT(!files.isEmpty(), 5000);
        const QJsonObject film = QJsonDocument::fromJson(files.toUtf8())
                                     .object()
                                     .value(QStringLiteral("torrents"))
                                     .toArray()
                                     .at(0)
                                     .toObject();
        QJsonArray sharers;
        if (kept)
            sharers << QJsonObject{{QStringLiteral("name"), QStringLiteral("a torrent on second")},
                                   {QStringLiteral("server"), QStringLiteral("second")}};
        QCOMPARE(film.value(QStringLiteral("sharesWith")).toArray(), sharers);
        QCOMPARE(film.value(QStringLiteral("unsure")).toString().isEmpty(), !unsure);
    }
    QSignalSpy failed(&app, &App::actionFailed);
    app.remove({kFilm}, true);
    QTRY_COMPARE_WITH_TIMEOUT(m_first->deletes.size(), 1, 5000);
    QVERIFY(m_first->deletes.first().contains(kept ? "deleteFiles=false" : "deleteFiles=true"));
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(kFilm) < 0, 5000);
    QTest::qWait(100); // omaseed's own delete, which has nothing to take
    QVERIFY(QFile::exists(m_disk->filePath(QStringLiteral("Film/film.mkv"))));
    QCOMPARE(failed.size(), 0);
    const QVariantMap strip = app.outcomes()->current();
    QCOMPARE(strip.value(QStringLiteral("headline")).toString(),
             kept ? QStringLiteral("Film deleted") : QStringLiteral("Film deleted with its files"));
    QCOMPARE(strip.value(QStringLiteral("line")).toString(),
             kept ? QStringLiteral("files a torrent on second uses were kept") : QString());
    app.engine()->stop();
}

// What changed is written on leaving; nothing while nothing did; an edited address has no list yet;
// a removed server's file goes.
void TestAppOtherServers::theListFollowsTheServer()
{
    m_second->items.insert(kFilm, {QStringLiteral("Film"), {}});
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString second = add(app, "second", *m_second);
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, second));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    QVERIFY(QFile::remove(listPath(second)));
    QTest::qWait(500);
    QVERIFY(!QFile::exists(listPath(second))); // polls write nothing
    QVERIFY(switchTo(app, first));
    QTRY_COMPARE_WITH_TIMEOUT(app.otherUsers().size(), 1, 5000);
    QVERIFY(!QFile::exists(listPath(second))); // nor does leaving, unchanged
    QVERIFY(app.otherListAt(second).isValid());

    // Deleted on the second, then left: the first may delete the files.
    QVERIFY(switchTo(app, second));
    m_second->items.clear();
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(kFilm) < 0, 5000);
    QVERIFY(switchTo(app, first));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    QCOMPARE(app.otherUsers().size(), 0);
    QCOMPARE(app.unsureServers({QStringLiteral("/srv/Film")}).size(), 0);

    QVariantMap fields = app.serverList()->serverMap(second);
    fields.insert(QStringLiteral("url"), QStringLiteral("http://127.0.0.1:1"));
    QVERIFY(app.updateServer(fields));
    const QList<OtherLibraries::Unsure> said = app.unsureServers({QStringLiteral("/srv/Film")});
    QCOMPARE(said.size(), 1);
    QCOMPARE(said.first().why, OtherLibraries::Unsure::Why::NoList);
    QCOMPARE(app.unsureText({QStringLiteral("/srv/Film")}),
             QStringLiteral("second may use these files too: open it once, and omaseed knows."));
    QVERIFY(!app.otherListAt(second).isValid());
    QVERIFY(app.removeServer(second));
    QVERIFY(!QFile::exists(listPath(second)));
    QCOMPARE(app.unsureServers({QStringLiteral("/srv/Film")}).size(), 0);
    app.engine()->stop();
}

void TestAppOtherServers::aMomentUnseenDeletesNothingShared_data()
{
    QTest::addColumn<bool>("restarted");
    QTest::newRow("just after a large delete") << false;
    QTest::newRow("just after a start") << true;
}

// C95 DM4: qBittorrent measures its room every 30 s, so for a while its figure isn't this machine's
// reading, and its disks read as not seen. The other server's files were then nobody's.
void TestAppOtherServers::aMomentUnseenDeletesNothingShared()
{
    QFETCH(const bool, restarted);
    m_second->items.insert(kFilm, {QStringLiteral("Film"), {}});
    using namespace std::chrono_literals;
    auto app = std::make_unique<App>();
    app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app->start();
    const QString second = add(*app, "second", *m_second);
    const QString first = add(*app, "first", *m_first);
    for (const QString &id : {second, first}) {
        QVERIFY(switchTo(*app, id));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(id)), 5000);
    }
    m_first->stale = true;
    if (restarted) {
        app->engine()->stop();
        app = std::make_unique<App>();
        app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
        app->start();
    }
    QTRY_VERIFY_WITH_TIMEOUT(app->freeSpaceProbe().isCalibrated() &&
                                 !app->freeSpaceProbe().seesServerDisks() &&
                                 app->torrents()->indexOfHash(kFilm) >= 0,
                             5000);
    app->sharedData({kFilm}, true);
    QTRY_VERIFY_WITH_TIMEOUT(
        !app->sharedData({kFilm}).value(QStringLiteral("pending")).toBool() &&
            !app->sharedElsewhere({kFilm}).value(QStringLiteral("pending")).toBool(),
        5000);
    QCOMPARE(app->sharedElsewhere({kFilm}).value(QStringLiteral("servers")).toString(),
             QStringLiteral("second"));
    QSignalSpy failed(app.get(), &App::actionFailed);
    app->remove({kFilm}, true);
    QTRY_VERIFY_WITH_TIMEOUT(!failed.isEmpty() || !m_first->deletes.isEmpty(), 5000);
    QCOMPARE(m_first->deletes, QByteArrayList());
    QCOMPARE(failed.at(0).at(1).toString(),
             QStringLiteral("Not deleted: Film: a torrent on second uses its files: nothing done"));
    app->engine()->stop();
}

// C95 DM1: the second server saves on a network mount that is gone. The torrent it may share stays,
// said; another goes, where every delete said "Checking…" for ever.
void TestAppOtherServers::aDeadMountOfTheOtherServersHoldsUpNothingElse()
{
    const QString other = QString(40, QLatin1Char('c'));
    m_second->folder = m_second->measure = m_home->filePath(QStringLiteral("nas"));
    QVERIFY(QDir().mkpath(m_second->folder));
    m_second->items.insert(kFilm, {QStringLiteral("Film"), {}});
    m_first->items.insert(other, {QStringLiteral("Other"), {QStringLiteral("Other/other.mkv")}});
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString second = add(app, "second", *m_second);
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, second));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    QVERIFY(switchTo(app, first));
    QTRY_VERIFY_WITH_TIMEOUT(
        app.freeSpaceProbe().seesServerDisks() && app.torrents()->indexOfHash(kFilm) >= 0, 5000);
    QCOMPARE(app.otherUsers().size(), 1);

    auto back = std::make_shared<QSemaphore>();
    const auto answers = qScopeGuard([back] {
        back->release(100);
        FilePlaces::setBeforeFolder({});
    });
    FilePlaces::setBeforeFolder(
        [back, dead = m_second->folder](const QString &folder) {
            if (folder == dead)
                back->acquire();
        },
        200ms);
    app.sharedData({kFilm}, true);
    QTRY_VERIFY_WITH_TIMEOUT(
        !app.sharedData({kFilm}).value(QStringLiteral("pending")).toBool() &&
            !app.sharedElsewhere({kFilm}).value(QStringLiteral("pending")).toBool(),
        5000);
    QCOMPARE(app.sharedElsewhere({kFilm}).value(QStringLiteral("unsure")).toString(),
             QStringLiteral("second may use these files too: omaseed can't tell from here."));
    QCOMPARE(app.sharedElsewhere({other}).value(QStringLiteral("unsure")).toString(), QString());

    QSignalSpy failed(&app, &App::actionFailed);
    app.remove({kFilm, other}, true);
    QTRY_COMPARE_WITH_TIMEOUT(m_first->deletes.size(), 1, 5000);
    QVERIFY(m_first->deletes.first().contains("deleteFiles=true"));
    QVERIFY(!m_first->deletes.first().contains(kFilm.toUtf8()));
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(1).toString(),
             QStringLiteral("Not deleted: Film: %1 doesn't answer, so omaseed can't tell whether a "
                            "torrent on second uses its files: nothing done")
                 .arg(m_second->folder));
    app.engine()->stop();
}

// C95 DM3: one with no folder of its own, added a moment before the server is left. Without its
// list it may use anything in that folder, and deletes there waited for the server to be opened.
void TestAppOtherServers::oneAddedJustBeforeLeavingHasItsList()
{
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString second = add(app, "second", *m_second);
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, second));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    m_second->items.insert(kFlat, {QString(), {QStringLiteral("other.mkv")}});
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(kFlat) >= 0, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(m_second->lists, 1, 1000);
    QTest::qWait(50);
    QVERIFY(switchTo(app, first));
    QTRY_VERIFY_WITH_TIMEOUT(
        app.freeSpaceProbe().seesServerDisks() && app.torrents()->indexOfHash(kFilm) >= 0, 5000);
    app.remove({kFilm}, true);
    QTRY_COMPARE_WITH_TIMEOUT(m_first->deletes.size(), 1, 5000);
    QVERIFY(m_first->deletes.first().contains("deleteFiles=true"));
    app.engine()->stop();
}

// C95 DM4: a server whose disks were seen here once, moved into a container at the same address:
// its paths are another machine's now, and compared as this one's they met nothing, with no word.
void TestAppOtherServers::aServerMovedOutOfSightMayUseThem()
{
    m_second->items.insert(kFilm, {QStringLiteral("Film"), {}});
    using namespace std::chrono_literals;
    auto app = std::make_unique<App>();
    app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app->start();
    const QString second = add(*app, "second", *m_second);
    const QString first = add(*app, "first", *m_first);
    for (const QString &id : {second, first}) {
        QVERIFY(switchTo(*app, id));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(id)), 5000);
    }
    app->engine()->stop();
    app.reset();
    m_first->folder = QStringLiteral("/downloads");
    app = std::make_unique<App>();
    app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app->start();
    QTRY_VERIFY_WITH_TIMEOUT(
        app->freeSpaceProbe().isCalibrated() && app->torrents()->indexOfHash(kFilm) >= 0, 5000);
    QVERIFY(!app->freeSpaceProbe().seesServerDisks());
    QCOMPARE(app->unsureText({QStringLiteral("/downloads/Film")}),
             QStringLiteral("second may use these files too: omaseed can't tell from here."));
    QCOMPARE(app->unsureText({QStringLiteral("/downloads/Another")}), QString());
    // And from the other side.
    QVERIFY(switchTo(*app, second));
    QTRY_VERIFY_WITH_TIMEOUT(app->freeSpaceProbe().seesServerDisks(), 5000);
    QCOMPARE(app->unsureText({m_disk->filePath(QStringLiteral("Film"))}),
             QStringLiteral("first may use these files too: omaseed can't tell from here."));
    app->engine()->stop();
}

// C95 DM2: lost for a while, then left: its list is from its last answer. Dated when it was left,
// it lacked every torrent added at its other address meanwhile, which made them two for good.
void TestAppOtherServers::aListIsAsOldAsItsLastAnswer()
{
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString second = add(app, "second", *m_second);
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, second));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    m_second->items.insert(kFilm, {QStringLiteral("Film"), {}});
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(kFilm) >= 0, 5000);
    m_second->server.setHandler([](const Recorded &, int) { return QByteArray(); });
    QTRY_VERIFY_WITH_TIMEOUT(!app.engine()->globalState()->connected(), 5000);
    const qint64 lost = QDateTime::currentSecsSinceEpoch();
    QTest::qWait(2100);
    QVERIFY(switchTo(app, first)); // written now: it has one more
    const auto at = [&]() {
        QFile file(listPath(second));
        return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object()
                                              : QJsonObject();
    };
    QTRY_VERIFY_WITH_TIMEOUT(
        !at().value(QStringLiteral("here")).toObject().value(m_disk->path()).isUndefined(), 5000);
    const qint64 read = at().value(QStringLiteral("at")).toInteger();
    QVERIFY2(read <= lost, qPrintable(QString::number(read - lost)));
    app.engine()->stop();
}

// C95 DM4: the disks read as not seen while a delete checks. Asked again after each step, the
// answer changed on the way: what the check had found was forgotten, or the torrent went and its
// files stayed, unsaid. It ends as it began.
void TestAppOtherServers::disksUnseenDuringTheCheckKeepWhatItFound()
{
    QFile notes(m_disk->filePath(QStringLiteral("Film/notes.txt"))); // no torrent's
    QVERIFY(notes.open(QIODevice::WriteOnly));
    QCOMPARE(notes.write("mine"), 4);
    notes.close();
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, first));
    QTRY_VERIFY_WITH_TIMEOUT(
        app.freeSpaceProbe().seesServerDisks() && app.torrents()->indexOfHash(kFilm) >= 0, 5000);
    auto reached = std::make_shared<QSemaphore>();
    auto go = std::make_shared<QSemaphore>();
    const auto free = qScopeGuard([go] {
        go->release(100);
        FilePlaces::setBeforeFolder({});
    });
    FilePlaces::setBeforeFolder([reached, go](const QString &) {
        reached->release();
        go->acquire();
    });
    QSignalSpy failed(&app, &App::actionFailed);
    app.remove({kFilm}, true);
    QTRY_VERIFY_WITH_TIMEOUT(reached->available() > 0, 5000);
    m_first->stale = true;
    QTRY_VERIFY_WITH_TIMEOUT(!app.freeSpaceProbe().seesServerDisks(), 5000);
    go->release(100);
    QTRY_COMPARE_WITH_TIMEOUT(m_first->deletes.size(), 1, 5000);
    QVERIFY(m_first->deletes.first().contains("deleteFiles=false"));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(m_disk->filePath(QStringLiteral("Film/film.mkv"))),
                             5000);
    QVERIFY(notes.exists());
    QCOMPARE(failed.size(), 0);
    app.engine()->stop();
}

// The delete's confirm looks again at each sharedFilesLoaded, as DeleteConfirm.qml does. With the
// same 300 torrents on the other server that was one look for each file list that came in.
void TestAppOtherServers::aLargeDeleteLooksOnce()
{
    constexpr int kTorrents = 300;
    QStringList hashes;
    m_first->items.clear();
    for (int i = 0; i < kTorrents; ++i) {
        const QString hash = QStringLiteral("%1").arg(i, 40, 16, QLatin1Char('0'));
        const QString name = QStringLiteral("Film %1").arg(i);
        hashes << hash;
        for (Qbt *one : {m_first.get(), m_second.get()})
            one->items.insert(hash, {name, {name + QStringLiteral("/film.mkv")}});
    }
    using namespace std::chrono_literals;
    App app;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString second = add(app, "second", *m_second);
    const QString first = add(app, "first", *m_first);
    QVERIFY(switchTo(app, second));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(listPath(second)), 5000);
    QVERIFY(switchTo(app, first));
    QTRY_VERIFY_WITH_TIMEOUT(
        app.freeSpaceProbe().seesServerDisks() && app.torrents()->count() == kTorrents, 5000);
    app.engine()->stop();
    int looks = 0;
    qint64 spent = 0;
    bool pending = true;
    const auto look = [&](bool fresh) {
        QElapsedTimer timer;
        timer.start();
        ++looks;
        const QVariantMap shared = app.sharedData(hashes, fresh);
        const QVariantMap elsewhere = app.sharedElsewhere(hashes);
        pending = shared.value(QStringLiteral("pending")).toBool() ||
                  elsewhere.value(QStringLiteral("pending")).toBool();
        if (!pending)
            QCOMPARE(elsewhere.value(QStringLiteral("size")).toInt(), kTorrents * kBytes);
        spent += timer.elapsed();
    };
    connect(&app, &App::sharedFilesLoaded, this, [&look] { look(false); });
    look(true);
    QTRY_VERIFY_WITH_TIMEOUT(!pending, 30000);
    qInfo("%d looks, %lld ms", looks, spent);
    QVERIFY2(looks <= 4, qPrintable(QString::number(looks)));
}

QTEST_MAIN(TestAppOtherServers)
#include "tst_app_otherservers.moc"
