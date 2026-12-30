// C53 (DECISIONS): `omaseed do delete <hash…>`, a torrent and its files, the app's side,
// against a stand-in qBittorrent: off by default; a torrent another torrent shares files with
// refused shares-files, naming that torrent; both in one delete asks, and allowed, the server's
// delete carries deleteFiles=true; it always asks; a dry run sends nothing and says the bytes.

#include "core/Format.hpp"
#include "core/GlobalState.hpp"
#include "core/LocateCheck.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"

#include "FakeHttp.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSet>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>
#include <QUrlQuery>

#include <chrono>
#include <memory>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::AgentService;
using omaseed::app::App;
namespace Format = omaseed::core::Format;
namespace LocateCheck = omaseed::core::LocateCheck;

namespace {

// tests/fixtures/fixtures.json: single_file_v1.torrent and multi_file_v1_unicode.torrent.
const QString kSingle = QStringLiteral("857ddb9df19f876e5a5e3f5b9c4f3991cbce1b04");
const QString kPack = QStringLiteral("6f04b6c7642d15dc5cfa6cd2478e7f128a0e556f");
// A cross-seed of kPack: another torrent over the same folder (docs/26).
const QString kTwin = QStringLiteral("c0ffee12") + QString(32, QLatin1Char('c'));

QByteArray fixture(const QString &name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR) + QLatin1Char('/') + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// One torrent as the stand-in keeps it.
struct Item
{
    QString name;
    QString state = QStringLiteral("missingFiles");
    QString savePath;
    QString fixture; ///< its .torrent in tests/fixtures; "" fails its export
    QList<std::pair<QString, qint64>> files; ///< relative to the save path
    bool flat = false;                       ///< no folder of its own: content_path is save_path
};

/// Just enough qBittorrent 5 for a remove: the list, file lists, the export Backup reads, the
/// delete (recorded with its deleteFiles), and an add putting a torrent back.
struct Qbt
{
    QString savePath;
    QString localSavePath;
    QHash<QString, Item> items;
    QHash<QString, Item> removed; ///< what torrents/delete took, for an add to bring back
    QSet<QString> unread;         ///< whose torrents/files is an error (409: not asked again)
    QStringList deleteFiles;      ///< each torrents/delete's deleteFiles
    QByteArray lastAdd;

    QJsonObject info(const QString &hash, const Item &item) const
    {
        qint64 size = 0;
        for (const auto &file : item.files)
            size += file.second;
        return QJsonObject{
            {QStringLiteral("hash"), hash},
            {QStringLiteral("infohash_v1"), hash},
            {QStringLiteral("name"), item.name},
            {QStringLiteral("state"), item.state},
            {QStringLiteral("progress"), 1.0},
            {QStringLiteral("size"), size},
            {QStringLiteral("total_size"), size},
            {QStringLiteral("save_path"), item.savePath},
            {QStringLiteral("download_path"), QString()},
            {QStringLiteral("has_metadata"), true},
            {QStringLiteral("content_path"),
             item.flat ? item.savePath : item.savePath + QLatin1Char('/') + item.name},
            {QStringLiteral("added_on"), 1700000000}};
    }

    QByteArray answer(const Recorded &request)
    {
        const QByteArray target = request.target;
        const QUrlQuery query(QUrl(QString::fromUtf8(target)).query());
        if (target.startsWith("/api/v2/app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (target.startsWith("/api/v2/app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (target.startsWith("/api/v2/app/preferences"))
            return httpResponse(
                200,
                "OK",
                QJsonDocument(QJsonObject{{QStringLiteral("save_path"), savePath}}).toJson());
        if (target.startsWith("/api/v2/sync/maindata")) {
            QJsonObject torrents;
            for (auto it = items.cbegin(); it != items.cend(); ++it)
                torrents.insert(it.key(), info(it.key(), it.value()));
            const QJsonObject body{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), true},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("free_space_on_disk"),
                              QStorageInfo(localSavePath).bytesAvailable()}}},
                {QStringLiteral("torrents"), torrents}};
            return httpResponse(200, "OK", QJsonDocument(body).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/info")) {
            const QStringList only = query.queryItemValue(QStringLiteral("hashes"))
                                         .split(QLatin1Char('|'), Qt::SkipEmptyParts);
            QJsonArray out;
            for (auto it = items.cbegin(); it != items.cend(); ++it)
                if (only.isEmpty() || only.contains(it.key()))
                    out.append(info(it.key(), it.value()));
            return httpResponse(200, "OK", QJsonDocument(out).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/files")) {
            if (unread.contains(query.queryItemValue(QStringLiteral("hash"))))
                return httpResponse(409, "Conflict", "busy");
            const Item item = items.value(query.queryItemValue(QStringLiteral("hash")));
            QJsonArray files;
            int index = 0;
            for (const auto &file : item.files)
                files.append(QJsonObject{{QStringLiteral("index"), index++},
                                         {QStringLiteral("name"), file.first},
                                         {QStringLiteral("size"), file.second},
                                         {QStringLiteral("progress"), 1.0},
                                         {QStringLiteral("priority"), 1}});
            return httpResponse(200, "OK", QJsonDocument(files).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/export")) {
            const Item item = items.value(query.queryItemValue(QStringLiteral("hash")));
            if (item.fixture.isEmpty())
                return httpResponse(500, "Internal Server Error", "disk read error");
            return httpResponse(200, "OK", fixture(item.fixture));
        }
        if (target.startsWith("/api/v2/torrents/delete")) {
            const QUrlQuery form(QString::fromUtf8(request.body));
            deleteFiles << form.queryItemValue(QStringLiteral("deleteFiles"));
            for (const QString &hash :
                 form.queryItemValue(QStringLiteral("hashes")).split(QLatin1Char('|')))
                if (items.contains(hash))
                    removed.insert(hash, items.take(hash));
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/add")) {
            lastAdd = request.body;
            for (auto it = removed.begin(); it != removed.end(); ++it) {
                Item item = it.value();
                item.state = QStringLiteral("stoppedDL");
                items.insert(it.key(), item);
            }
            removed.clear();
            return httpResponse(200, "OK", "Ok.");
        }
        if (target.startsWith("/api/v2/torrents/categories"))
            return httpResponse(200, "OK", "{}");
        if (target.startsWith("/api/v2/log/") || target.startsWith("/api/v2/torrents/tags") ||
            target.startsWith("/api/v2/torrents/trackers"))
            return httpResponse(200, "OK", "[]");
        return httpResponse(200, "OK", "Ok.");
    }
};

struct Pending
{
    QString json;
    int replies = 0;
};

std::shared_ptr<Pending> begin(AgentService &service, const QString &options)
{
    auto pending = std::make_shared<Pending>();
    service.doAction(options, 4242, [pending](const QString &reply) {
        pending->json = reply;
        ++pending->replies;
    });
    return pending;
}

QJsonObject finish(const std::shared_ptr<Pending> &pending)
{
    [&]() { QTRY_VERIFY_WITH_TIMEOUT(pending->replies > 0, 8000); }();
    QTest::qWait(20);
    [&]() { QCOMPARE(pending->replies, 1); }();
    return QJsonDocument::fromJson(pending->json.toUtf8()).object();
}

QJsonObject run(AgentService &service, const QString &options)
{
    return finish(begin(service, options));
}

QString codeOf(const QJsonObject &object)
{
    return object.value(QLatin1String("error")).toObject().value(QLatin1String("code")).toString();
}

QString messageOf(const QJsonObject &object)
{
    return object.value(QLatin1String("error"))
        .toObject()
        .value(QLatin1String("message"))
        .toString();
}

QString deleteJson(const QStringList &hashes, bool dryRun = false)
{
    QJsonArray torrents;
    for (const QString &hash : hashes)
        torrents.append(hash.left(8));
    QJsonObject object{{QStringLiteral("action"), QStringLiteral("delete")},
                       {QStringLiteral("torrents"), torrents}};
    if (dryRun)
        object.insert(QStringLiteral("dryRun"), true);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

} // namespace

class TestAppAgentDelete : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void deleteOffIsNotAllowed();
    void sharedFilesAreRefused();
    void bothInOneDeleteAskThenDeleteWithFiles();
    void dryRunSendsNothing();
    void freedBesideTheSize();
    void anUnfinishedFilesBytesAreCounted_data();
    void anUnfinishedFilesBytesAreCounted();
    void otherFilesInTheFolderAreKept();
    void anUnseenFolderIsSaid();
    void aPlansAskSaysAFolderIsUnseen();
    void aPlansAskNamesTheFilesThatStay();
    void anotherServersFilesAreRefused();
    void aServerNotOpenedYetIsSaid();
    void aListThatCantBeReadIsFailed();
    void aSharerByAnotherPathIsFound();
    void aThirdTorrentsFilesAreKeptBytes();
    void manyTorrentsBesideANetworkMountAreChecked();
    void aServerSwitchDuringTheCheckDeletesNothing_data();
    void aServerSwitchDuringTheCheckDeletesNothing();
    void anAskEndsWithItsServer_data();
    void anAskEndsWithItsServer();
    void aRunningPlanEndsWithItsServer();
    void nothingIsDeletedBeforeTheListIsIn();
    void aListThatComesDuringTheCheckIsRead_data();
    void aListThatComesDuringTheCheckIsRead();

private:
    /// The first group of the window a plan of these delete lines opens (refused then).
    QVariantMap planGroup(const QList<QStringList> &lines);
    /// A second server holding the same torrents; its id in the list.
    QString addOther(FakeServer &other, Qbt &others);
    void start(const omaseed::core::StorageReader &reader = nullptr, int count = 3);
    void write(const QString &path, qint64 size);
    int sent(const QByteArray &path) const;
    QString path(const QString &rel) const { return m_home->path() + QLatin1Char('/') + rel; }

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentDelete::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
}

void TestAppAgentDelete::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    QVERIFY(m_home->isValid());
    for (const char *name :
         {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
        qputenv(name, (m_home->path() + QLatin1Char('/') + QLatin1String(name)).toUtf8());
    for (const char *name : {"OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD"})
        qunsetenv(name);
    m_qbt = Qbt();
    m_qbt.savePath = path(QStringLiteral("lib"));
    m_qbt.localSavePath = m_qbt.savePath;
    QVERIFY(QDir().mkpath(m_qbt.savePath));
    // C53: healthy, seeding torrents (a delete needs no missing files, unlike a remove).
    Item single;
    single.name = QStringLiteral("Single.bin");
    single.state = QStringLiteral("stoppedUP");
    single.savePath = m_qbt.savePath;
    single.files = {{QStringLiteral("Single.bin"), 50000}};
    Item pack;
    pack.name = QStringLiteral("Unicode Pack");
    pack.state = QStringLiteral("stoppedUP");
    pack.savePath = m_qbt.savePath;
    pack.files = {{QStringLiteral("Unicode Pack/a.txt"), 2000},
                  {QStringLiteral("Unicode Pack/b.txt"), 2226}};
    m_qbt.items.insert(kSingle, single);
    m_qbt.items.insert(kPack, pack);
    m_qbt.items.insert(kTwin, pack);
    m_server = std::make_unique<FakeServer>();
    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
}

void TestAppAgentDelete::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

void TestAppAgentDelete::write(const QString &path, qint64 size)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(size, 'x'));
}

void TestAppAgentDelete::start(const omaseed::core::StorageReader &reader, int count)
{
    using namespace std::chrono_literals;
    qputenv("OMASEED_SERVER_URL", m_server->url().toString().toUtf8());
    m_app = std::make_unique<App>();
    if (reader)
        m_app->setStorageReaderForTests(reader);
    m_service = std::make_unique<AgentService>(m_app.get());
    m_app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    m_proc = std::make_unique<QTemporaryDir>();
    m_service->agentDo()->setProcRoot(m_proc->path());
    m_app->start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                 m_app->engine()->torrents()->count() == count,
                             5000);
}

int TestAppAgentDelete::sent(const QByteArray &prefix) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(prefix))
            ++count;
    return count;
}

// C53 DF2: the Delete line is off by default.
void TestAppAgentDelete::deleteOffIsNotAllowed()
{
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: delete")));
    const QJsonObject object = run(*m_service, deleteJson({kSingle}));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("Delete is off")),
             qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// C53 DF3: board 26's guard. kPack's folder is kTwin's too: deleting it alone is refused, with
// kTwin named, before anything is asked or sent.
void TestAppAgentDelete::sharedFilesAreRefused()
{
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, deleteJson({kPack}));
    QCOMPARE(codeOf(object), QStringLiteral("shares-files"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not deleted: Unicode Pack shares its files with Unicode Pack.")),
             qPrintable(messageOf(object)));
    const QJsonArray refused = object.value(QLatin1String("refused")).toArray();
    QCOMPARE(refused.size(), 1);
    QCOMPARE(refused.first().toObject().value(QLatin1String("hash")).toString(), kPack);
    const QJsonArray with = refused.first().toObject().value(QLatin1String("with")).toArray();
    QCOMPARE(with.size(), 1);
    QCOMPARE(with.first().toObject().value(QLatin1String("hash")).toString(), kTwin);
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// DECISIONS C85 RC1 (#400): a file another saved server's torrent uses, as omaseed last saw it,
// refuses the delete as a sharer here does, by that server's name; so does one a plan's earlier
// line moves the torrent onto.
void TestAppAgentDelete::anotherServersFilesAreRefused()
{
    m_qbt.items.remove(kTwin);
    const QString lib2 = path(QStringLiteral("lib2"));
    QVERIFY(QDir().mkpath(lib2));
    start(nullptr, 2);
    m_app->setAgentDelete(QStringLiteral("ask"));
    m_app->setAgentMoves(QStringLiteral("ask"));
    Qbt others;
    FakeServer other;
    const QString id = addOther(other, others);
    others.items.remove(kPack);
    Item pack = m_qbt.items.value(kPack);
    pack.savePath = lib2;
    others.items.insert(kTwin, pack);
    const QString own = m_app->addServer({{QStringLiteral("name"), QStringLiteral("own")},
                                          {QStringLiteral("url"), m_server->url().toString()},
                                          {QStringLiteral("authMode"), QStringLiteral("none")}});
    for (const QString &server : {id, own}) {
        QVERIFY(m_app->switchServer(server));
        QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                     m_app->engine()->torrents()->count() == 2 &&
                                     m_app->freeSpaceProbe().seesServerDisks(),
                                 5000);
        QTest::qWait(250); // a poll or two: its list is kept
    }

    const QJsonArray with{
        QJsonObject{{QStringLiteral("name"), QStringLiteral("a torrent on other")},
                    {QStringLiteral("server"), QStringLiteral("other")}}};
    for (const bool dryRun : {true, false}) {
        const QJsonObject object = run(*m_service, deleteJson({kSingle}, dryRun));
        QCOMPARE(codeOf(object), QStringLiteral("shares-files"));
        QCOMPARE(messageOf(object),
                 QStringLiteral("Not deleted: Single.bin shares its files with a torrent on "
                                "other.\nDeleting the files would take them from under the torrent "
                                "there, which can't go in the same delete."));
        const QJsonObject refused =
            object.value(QLatin1String("refused")).toArray().first().toObject();
        QCOMPARE(refused.value(QLatin1String("hash")).toString(), kSingle);
        QCOMPARE(refused.value(QLatin1String("with")).toArray(), with);
    }
    // The one nothing there uses goes, as before.
    QCOMPARE(codeOf(run(*m_service, deleteJson({kPack}, true))), QString());
    // Unless an earlier line puts it on the other server's files.
    const QString plan =
        QStringLiteral(R"({"v":1,"lines":[{"action":"move","torrents":["%1"],"to":"%2"},)"
                       R"({"action":"delete","torrents":["%1"]}]})")
            .arg(kPack, lib2);
    const QJsonObject object =
        run(*m_service,
            QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("plan"), plan},
                                                        {QStringLiteral("dryRun"), true}})
                                  .toJson(QJsonDocument::Compact)));
    const QString said = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    QVERIFY2(said.contains(QStringLiteral("Unicode Pack would share its files with a torrent on "
                                          "other once line 1 (move to %1) has run")
                               .arg(lib2)),
             qPrintable(said));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// C85 RC1: a saved server never opened has no list: the ask, a plan's window and the dry run name
// it, and nothing is refused for it.
void TestAppAgentDelete::aServerNotOpenedYetIsSaid()
{
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    Qbt others;
    FakeServer other;
    addOther(other, others);
    const QString line =
        QStringLiteral("other may use these files too: open it once, and omaseed knows.");
    const QJsonObject dry = run(*m_service, deleteJson({kSingle}, true));
    QCOMPARE(codeOf(dry), QString());
    QCOMPARE(dry.value(QLatin1String("unsure")).toString(), line);
    QVERIFY(dry.value(QLatin1String("outcome")).toString().endsWith(u" · " + line.chopped(1)));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, deleteJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(ask->request().value(QStringLiteral("checks")).toStringList(), QStringList{line});
    const QString where = ask->request().value(QStringLiteral("where")).toString();
    QVERIFY2(where.contains(QStringLiteral(" · no other torrent on ")), qPrintable(where));
    ask->refuse();
    finish(pending);
    QCOMPARE(planGroup({{kSingle}}).value(QStringLiteral("checks")).toStringList(),
             QStringList{line});
}

// #376 (agents#3): kTwin has no folder of its own beside kSingle and may use its file; its list
// can't be read, so nothing is asked and nothing is deleted, the window's word for it included.
void TestAppAgentDelete::aListThatCantBeReadIsFailed()
{
    Item flat;
    flat.name = QStringLiteral("Flat");
    flat.state = QStringLiteral("stoppedUP");
    flat.savePath = m_qbt.savePath;
    flat.flat = true;
    flat.files = {{QStringLiteral("Single.bin"), 50000}};
    m_qbt.items.insert(kTwin, flat);
    m_qbt.unread.insert(kTwin);
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    const auto pending = begin(*m_service, deleteJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(pending->replies > 0 || m_app->agentAsk()->isOpen(), 8000);
    QVERIFY2(!m_app->agentAsk()->isOpen(), "asked without knowing who uses the file");
    const QJsonObject object = finish(pending);
    QCOMPARE(codeOf(object), QStringLiteral("failed"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("omaseed couldn't read the file lists it needs")),
             qPrintable(messageOf(object)));
    QCOMPARE(m_app->sharedData({kSingle}).value(QStringLiteral("unread")).toStringList(),
             QStringList{kTwin});

    // The delete itself stops on it too, whatever asked for it.
    QSignalSpy failed(m_app.get(), &App::actionFailed);
    m_app->remove({kSingle}, true);
    QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
    QCOMPARE(failed.first().at(1).toString(),
             QStringLiteral("Not deleted: Single.bin: couldn't read the file list of a torrent "
                            "beside it: nothing done"));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
    QVERIFY(QFile::exists(path(QStringLiteral("lib/Single.bin"))));
}

// C85 RC7 (#401): kTwin, loose files in the same folder, shares one with kSingle and another with a
// third torrent, bigger than both: of the two the third keeps that one file, by the lists' sizes.
void TestAppAgentDelete::aThirdTorrentsFilesAreKeptBytes()
{
    const QString third = QString(40, QLatin1Char('e'));
    Item loose;
    loose.name = QStringLiteral("Loose");
    loose.state = QStringLiteral("stoppedUP");
    loose.savePath = m_qbt.savePath;
    loose.flat = true;
    loose.files = {{QStringLiteral("Single.bin"), 50000}, {QStringLiteral("D.bin"), 7000}};
    m_qbt.items.insert(kTwin, loose);
    loose.files = {{QStringLiteral("D.bin"), 7000}, {QStringLiteral("Else.bin"), 90000}};
    m_qbt.items.insert(third, loose);
    start({}, 4);
    m_app->sharedData({kSingle}, true);
    QTRY_COMPARE_WITH_TIMEOUT(
        m_app->sharedData({kSingle}).value(QStringLiteral("outside")).toStringList(),
        QStringList{kTwin},
        5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        !m_app->sharedData({kSingle, kTwin}).value(QStringLiteral("pending")).toBool(), 5000);
    const QVariantMap both = m_app->sharedData({kSingle, kTwin});
    QCOMPARE(both.value(QStringLiteral("outside")).toStringList(), QStringList{third});
    QCOMPARE(both.value(QStringLiteral("diskSize")).toLongLong(), 57000);
    QCOMPARE(both.value(QStringLiteral("keptSize")).toLongLong(), 7000);
}

// #397: kTwin has kSingle's file through a symlink to its folder. The window's question and an
// agent's refusal both name it; known only once the disk was read (`pending` until then).
void TestAppAgentDelete::aSharerByAnotherPathIsFound()
{
    Item twin = m_qbt.items.value(kSingle);
    twin.savePath = path(QStringLiteral("alias"));
    m_qbt.items.insert(kTwin, twin);
    QVERIFY(QFile::link(m_qbt.savePath, twin.savePath));
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
    m_app->sharedData({kSingle}, true);
    QTRY_COMPARE_WITH_TIMEOUT(
        m_app->sharedData({kSingle}).value(QStringLiteral("outside")).toStringList(),
        QStringList{kTwin},
        5000);
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, deleteJson({kSingle}));
    QCOMPARE(codeOf(object), QStringLiteral("shares-files"));

    // Sent anyway (an answer given before the check): the file stays for the other torrent.
    m_app->remove({kSingle}, true);
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.deleteFiles, QStringList{QStringLiteral("false")}, 5000);
    QTest::qWait(200);
    QVERIFY(QFile::exists(path(QStringLiteral("lib/Single.bin"))));
}

// C53 DF2, DF4: both sharers in one delete; it asks (a hand-edited allow reads as ask), says the
// bytes once, and allowed, the server's delete carries deleteFiles=true.
void TestAppAgentDelete::bothInOneDeleteAskThenDeleteWithFiles()
{
    for (const auto &item : {m_qbt.items.value(kSingle), m_qbt.items.value(kPack)})
        for (const auto &[name, size] : item.files) {
            const QString path = m_qbt.savePath + QLatin1Char('/') + name;
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QByteArray(size, 'x'));
        }
    start();
    m_app->setAgentDelete(QStringLiteral("allow")); // read as ask
    QCOMPARE(m_app->agentDelete(), QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, deleteJson({kPack, kTwin, kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantMap request = ask->request();
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to delete 3 torrents and their files"));
    QVERIFY2(request.value(QStringLiteral("where"))
                 .toString()
                 .endsWith(QStringLiteral("of files deleted for good · no torrent outside this "
                                          "delete uses them")),
             qPrintable(request.value(QStringLiteral("where")).toString()));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: delete")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QCOMPARE(object.value(QLatin1String("done")).toArray().size(), 3);
    QCOMPARE(m_qbt.deleteFiles, QStringList{QStringLiteral("true")});
}

// GT5: every check, nothing asked or sent; the bytes counted once for shared files.
void TestAppAgentDelete::dryRunSendsNothing()
{
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, deleteJson({kSingle, kPack, kTwin}, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(object.value(QLatin1String("torrents")).toArray().size(), 3);
    QCOMPARE(object.value(QLatin1String("bytes")).toInteger(), 50000 + 4226);
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// C56 RF3 (#344): a delete says the bytes it frees, as the disk holds them, beside the files'
// size when that is less: a pre-allocated placeholder frees almost nothing.
void TestAppAgentDelete::freedBesideTheSize()
{
    const QString single = m_qbt.savePath + QStringLiteral("/Single.bin");
    {
        QFile file(single);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(50000)); // sparse: no byte written
    }
    const auto placeholder = LocateCheck::statSpaceLocal(single);
    QVERIFY(placeholder);
    if (LocateCheck::holdsData(*placeholder))
        QSKIP("this filesystem doesn't make sparse files");
    qint64 held = placeholder->allocated;
    for (const auto &[name, size] : m_qbt.items.value(kPack).files) {
        const QString path = m_qbt.savePath + QLatin1Char('/') + name;
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(size, 'x'));
        file.close();
        held += LocateCheck::statSpaceLocal(path)->allocated; // kTwin's are the same: once
    }
    start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QString beside = QStringLiteral("%1 of files deleted for good (%2 by their size)")
                               .arg(Format::size(held), Format::size(50000 + 4226));
    const QJsonObject dry = run(*m_service, deleteJson({kSingle, kPack, kTwin}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QCOMPARE(dry.value(QLatin1String("bytes")).toInteger(), 50000 + 4226);
    QCOMPARE(dry.value(QLatin1String("freed")).toInteger(), held);
    QVERIFY2(
        dry.value(QLatin1String("outcome")).toString().endsWith(QStringLiteral(" · ") + beside),
        qPrintable(dry.value(QLatin1String("outcome")).toString()));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, deleteJson({kSingle, kPack, kTwin}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(ask->request().value(QStringLiteral("where")).toString(),
             beside + QStringLiteral(" · no torrent outside this delete uses them"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: delete")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("freed")).toInteger(), held);
    QCOMPARE(object.value(QLatin1String("bytes")).toInteger(), 50000 + 4226);
    QVERIFY2(object.value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral("with their files, %1 freed (%2 by their size)")
                               .arg(Format::size(held), Format::size(50000 + 4226))),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
}

void TestAppAgentDelete::anUnfinishedFilesBytesAreCounted_data()
{
    QTest::addColumn<QString>("suffix");
    QTest::newRow("qBittorrent's") << QStringLiteral(".!qB");
    QTest::newRow("Transmission's") << QStringLiteral(".part");
}

// #401: an unfinished file is on disk by the name its engine gives it until it is done: its bytes
// go with the delete, so they are in what it frees.
void TestAppAgentDelete::anUnfinishedFilesBytesAreCounted()
{
    QFETCH(QString, suffix);
    const QString single = m_qbt.savePath + QStringLiteral("/Single.bin") + suffix;
    write(single, 20000);
    const qint64 held = LocateCheck::statSpaceLocal(single)->allocated;
    QVERIFY(held > 0);
    start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QJsonObject dry = run(*m_service, deleteJson({kSingle}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QCOMPARE(dry.value(QLatin1String("freed")).toInteger(), held);
    QVERIFY2(dry.value(QLatin1String("outcome"))
                 .toString()
                 .contains(QStringLiteral("%1 of files deleted for good (%2 by their size)")
                               .arg(Format::size(held), Format::size(50000))),
             qPrintable(dry.value(QLatin1String("outcome")).toString()));
}

// C56 RF2 (#346): a file no torrent has, in the folder of a torrent being deleted (a subtitle
// copied back beside the film). The dry run and the ask name it, kept; allowed, the torrents
// whose folder holds it go without their files (deleteFiles=false) and omaseed deletes their
// own files itself: the file stays, and so does the folder that holds it. A torrent with
// nothing else in its folder goes to the engine's delete with files, as before.
void TestAppAgentDelete::otherFilesInTheFolderAreKept()
{
    const QString single = m_qbt.savePath + QStringLiteral("/Single.bin");
    write(single, 50000);
    for (const auto &[name, size] : m_qbt.items.value(kPack).files)
        write(m_qbt.savePath + QLatin1Char('/') + name, size);
    const QString folder = m_qbt.savePath + QStringLiteral("/Unicode Pack");
    const QString extra = folder + QStringLiteral("/extra.srt");
    write(extra, 300);
    qint64 held = LocateCheck::statSpaceLocal(single)->allocated;
    for (const auto &[name, size] : m_qbt.items.value(kPack).files)
        held += LocateCheck::statSpaceLocal(m_qbt.savePath + QLatin1Char('/') + name)->allocated;
    start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
    m_app->setAgentDelete(QStringLiteral("ask"));

    const QJsonObject dry = run(*m_service, deleteJson({kPack, kTwin, kSingle}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QVERIFY(!dry.contains(QLatin1String("foldersUnchecked")));
    for (const QJsonValue &value : dry.value(QLatin1String("torrents")).toArray()) {
        const QJsonObject torrent = value.toObject();
        const QJsonArray kept = torrent.value(QLatin1String("kept")).toArray();
        if (torrent.value(QLatin1String("hash")).toString() == kSingle) {
            QVERIFY(kept.isEmpty());
            continue;
        }
        QCOMPARE(kept.size(), 1);
        QCOMPARE(kept.first().toObject().value(QLatin1String("path")).toString(), extra);
        QCOMPARE(kept.first().toObject().value(QLatin1String("size")).toInteger(), 300);
    }
    const QString keptText =
        QStringLiteral("1 file not in any torrent (extra.srt, %1)").arg(Format::size(300));
    QVERIFY2(dry.value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral(" · also in their folders: %1: kept").arg(keptText)),
             qPrintable(dry.value(QLatin1String("outcome")).toString()));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, deleteJson({kPack, kTwin, kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    bool named = false;
    for (const QVariant &shown : ask->request().value(QStringLiteral("torrents")).toList())
        named =
            named || shown.toMap()
                         .value(QStringLiteral("line"))
                         .toString()
                         .endsWith(QStringLiteral(" · also in its folder: %1: kept").arg(keptText));
    QVERIFY(named);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: delete")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("done")).toArray().size(), 3);
    QVERIFY(object.value(QLatin1String("failed")).toArray().isEmpty());
    // The pack and its twin without their files, the single with them.
    QStringList flags = m_qbt.deleteFiles;
    flags.sort();
    QCOMPARE(flags, (QStringList{QStringLiteral("false"), QStringLiteral("true")}));
    for (const auto &[name, size] : m_qbt.items.value(kPack).files)
        QVERIFY(!QFile::exists(m_qbt.savePath + QLatin1Char('/') + name));
    QVERIFY(QFile::exists(extra));
    QVERIFY(QFileInfo(folder).isDir());
    QCOMPARE(object.value(QLatin1String("freed")).toInteger(), held);
    const QJsonArray kept = object.value(QLatin1String("kept")).toArray();
    QCOMPARE(kept.size(), 2);
    QCOMPARE(kept.first()
                 .toObject()
                 .value(QLatin1String("kept"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("path"))
                 .toString(),
             extra);
    QVERIFY2(object.value(QLatin1String("outcome")).toString().endsWith(" · kept " + keptText),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
}

// C56 RF2: where this machine can't see the server's disks nothing can be checked: the dry run
// and the ask say so (foldersUnchecked), and the engine deletes with the files, as before.
void TestAppAgentDelete::anUnseenFolderIsSaid()
{
    // The free space never agrees with the server's: the disks aren't this machine's.
    start([](const QString &) {
        omaseed::core::StorageReading reading;
        reading.valid = true;
        reading.exists = true;
        reading.bytesFree = 1;
        reading.bytesTotal = 2;
        return reading;
    });
    QVERIFY(!m_app->freeSpaceProbe().seesServerDisks());
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QJsonObject dry = run(*m_service, deleteJson({kSingle}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QCOMPARE(dry.value(QLatin1String("foldersUnchecked")).toBool(), true);
    QVERIFY2(dry.value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral(" · its folder isn't checked for other files: anything "
                                          "else in it goes too")),
             qPrintable(dry.value(QLatin1String("outcome")).toString()));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, deleteJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QVERIFY2(ask->request()
                 .value(QStringLiteral("note"))
                 .toString()
                 .endsWith(QStringLiteral(" omaseed can't check its folder for other files: "
                                          "anything else in it goes too.")),
             qPrintable(ask->request().value(QStringLiteral("note")).toString()));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: delete")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("foldersUnchecked")).toBool(), true);
    QCOMPARE(m_qbt.deleteFiles, QStringList{QStringLiteral("true")});
}

QVariantMap TestAppAgentDelete::planGroup(const QList<QStringList> &lines)
{
    QJsonArray plan;
    for (const QStringList &hashes : lines)
        plan.append(QJsonObject{{QStringLiteral("action"), QStringLiteral("delete")},
                                {QStringLiteral("torrents"), QJsonArray::fromStringList(hashes)}});
    const QByteArray text =
        QJsonDocument(QJsonObject{{QStringLiteral("v"), 1}, {QStringLiteral("lines"), plan}})
            .toJson(QJsonDocument::Compact);
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending =
        begin(*m_service,
              QString::fromUtf8(
                  QJsonDocument(QJsonObject{{QStringLiteral("plan"), QString::fromUtf8(text)}})
                      .toJson()));
    [&]() { QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000); }();
    const QVariantList groups = ask->request().value(QStringLiteral("groups")).toList();
    ask->refuse();
    finish(pending);
    return groups.value(0).toMap();
}

// #390: the same delete as a plan's line: its window says it too, once for all its lines.
void TestAppAgentDelete::aPlansAskSaysAFolderIsUnseen()
{
    start([](const QString &) {
        omaseed::core::StorageReading reading;
        reading.valid = true;
        reading.exists = true;
        reading.bytesFree = 1;
        reading.bytesTotal = 2;
        return reading;
    });
    QVERIFY(!m_app->freeSpaceProbe().seesServerDisks());
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QString checks = QStringLiteral("checks");
    QCOMPARE(planGroup({{kSingle}}).value(checks).toStringList(),
             QStringList{QStringLiteral("omaseed can't check its folder for other files: anything "
                                        "else in it goes too.")});
    const QStringList both{
        QStringLiteral("omaseed can't check 3 of their folders for other files: anything else in "
                       "them goes too.")};
    QCOMPARE(planGroup({{kSingle, kPack, kTwin}}).value(checks).toStringList(), both);
    QCOMPARE(planGroup({{kSingle}, {kPack, kTwin}}).value(checks).toStringList(), both);
}

void TestAppAgentDelete::aPlansAskNamesTheFilesThatStay()
{
    write(m_qbt.savePath + QStringLiteral("/Single.bin"), 50000);
    for (const auto &[name, size] : m_qbt.items.value(kPack).files)
        write(m_qbt.savePath + QLatin1Char('/') + name, size);
    write(m_qbt.savePath + QStringLiteral("/Unicode Pack/extra.srt"), 300);
    start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QVariantMap group = planGroup({{kSingle}, {kPack, kTwin}});
    QVERIFY(group.value(QStringLiteral("checks")).toStringList().isEmpty());
    const QVariantList rows = group.value(QStringLiteral("rows")).toList();
    QCOMPARE(rows.size(), 3);
    const QString kept =
        QStringLiteral("also in its folder: 1 file not in any torrent (extra.srt, %1): kept")
            .arg(Format::size(300));
    for (const QVariant &row : rows)
        QCOMPARE(row.toMap().value(QStringLiteral("kept")).toString(),
                 row.toMap().value(QStringLiteral("name")).toString() == QLatin1String("Single.bin")
                     ? QString()
                     : kept);
}

// #397: with a pool or a network mount among the save folders each torrent's own list is read, one
// answer after another. All of them count as going on, however many there are.
void TestAppAgentDelete::manyTorrentsBesideANetworkMountAreChecked()
{
    m_qbt.items.remove(kTwin);
    // A mount with no drive of its own, as those have none.
    m_qbt.items[kPack].savePath = QStringLiteral("/proc/sys");
    QStringList hashes;
    for (int i = 0; i < 60; ++i) {
        const QString name = QStringLiteral("Many %1.bin").arg(i);
        Item item;
        item.name = name;
        item.state = QStringLiteral("stoppedUP");
        item.savePath = m_qbt.savePath;
        item.files = {{name, 10}};
        hashes << QStringLiteral("%1").arg(i + 1, 8, 16, QLatin1Char('0')) +
                      QString(32, QLatin1Char('e'));
        m_qbt.items.insert(hashes.constLast(), item);
        write(m_qbt.savePath + QLatin1Char('/') + name, 10);
    }
    start(nullptr, 62);
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, deleteJson(hashes, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
}

void TestAppAgentDelete::aServerSwitchDuringTheCheckDeletesNothing_data()
{
    QTest::addColumn<bool>("walking");
    QTest::newRow("while its file list is read") << false;
    QTest::newRow("while its folder is looked at") << true;
}

// #389 (delete-disk#4): the same torrent is on two servers, and the other one is on show before
// the check of its folder ends. The delete was asked of the first: nothing goes on either.
void TestAppAgentDelete::aServerSwitchDuringTheCheckDeletesNothing()
{
    QFETCH(bool, walking);
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    Qbt others = m_qbt;
    FakeServer other;
    other.setHandler([&others](const Recorded &request, int) { return others.answer(request); });
    start();
    const QString id = m_app->addServer({{QStringLiteral("name"), QStringLiteral("other")},
                                         {QStringLiteral("url"), other.url().toString()},
                                         {QStringLiteral("authMode"), QStringLiteral("none")}});
    QSignalSpy failed(m_app.get(), &App::actionFailed);
    // Every worker busy, so the look at the disk waits its turn.
    const auto free = std::make_shared<QSemaphore>();
    const int workers = walking ? QThreadPool::globalInstance()->maxThreadCount() : 0;
    const auto unblock = qScopeGuard([free, workers]() { free->release(workers); });
    for (int i = 0; i < workers; ++i)
        QThreadPool::globalInstance()->start([free]() { free->acquire(); });
    if (walking) {
        m_app->remove({kSingle}, true);
        QTRY_VERIFY_WITH_TIMEOUT(sent("/api/v2/torrents/files") > 0, 5000);
        QTest::qWait(100); // its answer
    } else {
        m_server->setHandler([this](const Recorded &request, int) {
            m_server->hold = m_server->hold || request.target.startsWith("/api/v2/torrents/files");
            return m_qbt.answer(request);
        });
        m_app->remove({kSingle}, true);
        QTRY_VERIFY_WITH_TIMEOUT(m_server->heldCount() > 0, 5000);
    }
    QVERIFY(m_app->setDefaultServer(id));
    if (walking) {
        QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->count(), 3, 5000);
        free->release(workers);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!failed.isEmpty() || !others.deleteFiles.isEmpty(), 5000);
    QCOMPARE(others.deleteFiles, QStringList());
    QCOMPARE(m_qbt.deleteFiles, QStringList());
    QCOMPARE(failed.first().at(1).toString(),
             QStringLiteral("Not deleted: the server went away: nothing deleted"));
    QVERIFY(QFile::exists(path(QStringLiteral("lib/Single.bin"))));
}

QString TestAppAgentDelete::addOther(FakeServer &other, Qbt &others)
{
    others = m_qbt;
    other.setHandler([&others](const Recorded &request, int) { return others.answer(request); });
    return m_app->addServer({{QStringLiteral("name"), QStringLiteral("other")},
                             {QStringLiteral("url"), other.url().toString()},
                             {QStringLiteral("authMode"), QStringLiteral("none")}});
}

void TestAppAgentDelete::anAskEndsWithItsServer_data()
{
    QTest::addColumn<QString>("options");
    QTest::addColumn<QByteArray>("request"); // what the act sends
    QTest::newRow("delete") << deleteJson({kSingle}) << QByteArray("/api/v2/torrents/delete");
    QTest::newRow("pause everything")
        << QStringLiteral(R"({"action":"pause"})") << QByteArray("/api/v2/torrents/stop");
    QTest::newRow("plan")
        << QString::fromUtf8(
               QJsonDocument(
                   QJsonObject{
                       {QStringLiteral("plan"),
                        QStringLiteral(R"({"v":1,"lines":[{"action":"delete","torrents":["%1"]}]})")
                            .arg(kSingle)}})
                   .toJson(QJsonDocument::Compact))
        << QByteArray("/api/v2/torrents/delete");
}

// #385 (agents#0): asked about one server, the act never runs on the one shown when it is allowed,
// though the same torrents are there.
void TestAppAgentDelete::anAskEndsWithItsServer()
{
    QFETCH(QString, options);
    QFETCH(QByteArray, request);
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    m_qbt.items[kPack].state = QStringLiteral("stalledUP"); // something to pause
    Qbt others;
    FakeServer other;
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    m_app->setAgentFixes(QStringLiteral("ask"));
    const QString id = addOther(other, others);
    const auto pending = begin(*m_service, options);
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QVERIFY(m_app->setDefaultServer(id));
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                 m_app->engine()->torrents()->count() == 3,
                             5000);
    ask->allow({QStringLiteral("0:") + kSingle}); // nothing once it is closed
    const QJsonObject object = finish(pending);
    for (const Recorded &one : std::as_const(other.requests))
        QVERIFY2(!one.target.startsWith(request), one.target.constData());
    QCOMPARE(sent(request), 0);
    QCOMPARE(codeOf(object), QStringLiteral("not-current"));
}

// #385: the lines of a plan left when the server is switched don't run on the other one.
void TestAppAgentDelete::aRunningPlanEndsWithItsServer()
{
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    Qbt others;
    FakeServer other;
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString first = m_app->serverName();
    const QString id = addOther(other, others);
    const QString plan = QStringLiteral(R"({"v":1,"lines":[{"action":"delete","torrents":["%1"]},)"
                                        R"({"action":"recheck","torrents":["%2"]}]})")
                             .arg(kSingle, kPack);
    const auto pending =
        begin(*m_service,
              QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("plan"), plan}})
                                    .toJson(QJsonDocument::Compact)));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    // Every worker busy, so the first line waits for its look at the disk.
    const auto free = std::make_shared<QSemaphore>();
    const int workers = QThreadPool::globalInstance()->maxThreadCount();
    const auto unblock = qScopeGuard([free, workers]() { free->release(workers); });
    for (int i = 0; i < workers; ++i)
        QThreadPool::globalInstance()->start([free]() { free->acquire(); });
    ask->allow({QStringLiteral("0:") + kSingle});
    QTest::qWait(200);
    QVERIFY(m_app->setDefaultServer(id));
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                 m_app->engine()->torrents()->count() == 3,
                             5000);
    free->release(workers);
    const QJsonObject object = finish(pending);
    for (const Recorded &one : std::as_const(other.requests))
        QVERIFY2(!one.target.startsWith("/api/v2/torrents/recheck") &&
                     !one.target.startsWith("/api/v2/torrents/delete"),
                 one.target.constData());
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(object.value(QLatin1String("server")).toString(), first);
    const QJsonArray lines = object.value(QLatin1String("lines")).toArray();
    QCOMPARE(lines.size(), 2);
    for (const QJsonValue &line : lines) {
        QCOMPARE(line.toObject().value(QLatin1String("done")).toArray().size(), 0);
        QCOMPARE(line.toObject().value(QLatin1String("failed")).toArray().size(), 1);
    }
}

// #385: a torrent the list doesn't hold is deleted unchecked, as one added a moment ago. Before
// the server's list is in, every torrent looks like that.
void TestAppAgentDelete::nothingIsDeletedBeforeTheListIsIn()
{
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    Qbt others;
    FakeServer other;
    start();
    const QString id = addOther(other, others);
    QSignalSpy failed(m_app.get(), &App::actionFailed);
    other.hold = true; // its list never comes during the check
    QVERIFY(m_app->setDefaultServer(id));
    QCOMPARE(m_app->engine()->torrents()->count(), 0);
    m_app->remove({kSingle}, true);
    QTRY_VERIFY_WITH_TIMEOUT(!failed.isEmpty() || !others.deleteFiles.isEmpty(), 5000);
    QCOMPARE(others.deleteFiles, QStringList());
    QCOMPARE(failed.first().at(1).toString(),
             QStringLiteral("Not deleted: other's list of torrents isn't in yet"));
}

void TestAppAgentDelete::aListThatComesDuringTheCheckIsRead_data()
{
    QTest::addColumn<QString>("hash");
    QTest::addColumn<QStringList>("deletes"); // each delete's deleteFiles
    QTest::newRow("its own files") << kSingle << QStringList{QStringLiteral("true")};
    // The torrent only: kTwin has the same files, so they stay.
    QTest::newRow("files another one uses") << kPack << QStringList{QStringLiteral("false")};
}

// #416: the server's list comes while the check, begun without it, is still running. The delete
// went nowhere and said nothing; now everything is read again, and who uses the files counts.
void TestAppAgentDelete::aListThatComesDuringTheCheckIsRead()
{
    QFETCH(QString, hash);
    QFETCH(QStringList, deletes);
    write(path(QStringLiteral("lib/Single.bin")), 50000);
    write(path(QStringLiteral("lib/Unicode Pack/a.txt")), 2000);
    write(path(QStringLiteral("lib/Unicode Pack/b.txt")), 2226);
    Qbt others;
    FakeServer other;
    start();
    const QString id = addOther(other, others);
    QSignalSpy failed(m_app.get(), &App::actionFailed);
    // Every worker busy, so the check waits for its look at the disk.
    const auto free = std::make_shared<QSemaphore>();
    const int workers = QThreadPool::globalInstance()->maxThreadCount();
    const auto unblock = qScopeGuard([free, workers]() { free->release(workers); });
    for (int i = 0; i < workers; ++i)
        QThreadPool::globalInstance()->start([free]() { free->acquire(); });
    QVERIFY(m_app->setDefaultServer(id));
    QCOMPARE(m_app->engine()->torrents()->count(), 0);
    m_app->remove({hash}, true);
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->count(), 3, 5000);
    QCOMPARE(others.deleteFiles, QStringList());
    free->release(workers);
    QTRY_COMPARE_WITH_TIMEOUT(others.deleteFiles, deletes, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->count(), 2, 5000);
    QCOMPARE(failed.count(), 0);
    QVERIFY(QFile::exists(path(QStringLiteral("lib/Unicode Pack/a.txt"))));
    QVERIFY(QFile::exists(path(QStringLiteral("lib/Unicode Pack/b.txt"))));
    QCOMPARE(m_qbt.deleteFiles, QStringList());
}

QTEST_MAIN(TestAppAgentDelete)
#include "tst_app_agentdelete.moc"
