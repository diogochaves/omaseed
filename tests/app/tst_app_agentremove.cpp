// #295 (DECISIONS C50 GT1, GT6; C45 V15, V17): `omaseed do remove <hash…>`, the app's side,
// against a stand-in qBittorrent whose save path is a temporary folder this machine sees: off
// by default; a torrent whose files aren't gone by the server's word refused not-removable; one
// with a file still at its save path refused not-removable; an unseen disk goes by the server's
// word, and the ask says so; it always asks; allowed, the torrent is kept first, then removed
// without its files, the strip and the answer saying kept; a keep that fails refuses the remove;
// a dry run sends nothing; and the kept torrent added back, stopped, at the save path it had.

#include "core/GlobalState.hpp"
#include "core/LocateCheck.hpp"
#include "core/PauseHold.hpp"
#include "core/RemovedKeep.hpp"
#include "core/Server.hpp"
#include "core/ServerStore.hpp"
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
#include <QSet>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>

#include <chrono>
#include <functional>
#include <memory>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::AgentService;
using omaseed::app::App;
using omaseed::core::RemovedKeep;
namespace LocateCheck = omaseed::core::LocateCheck;

namespace {

// tests/fixtures/fixtures.json: single_file_v1.torrent and multi_file_v1_unicode.torrent.
const QString kSingle = QStringLiteral("857ddb9df19f876e5a5e3f5b9c4f3991cbce1b04");
const QString kPack = QStringLiteral("6f04b6c7642d15dc5cfa6cd2478e7f128a0e556f");
/// C56 RF3: a torrent downloading a path another one lists.
const QString kSharer = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900aabbccdd");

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
    double progress = 1.0;
    QString content; ///< its content path under the save path; "" for its name
    QString tracker; ///< its tracker's URL; "" for none
};

/// Just enough qBittorrent 5 for a remove: the list, file lists, the export Backup reads, the
/// delete (recorded with its deleteFiles), and an add putting a torrent back.
struct Qbt
{
    QString savePath;
    QString localSavePath;
    QHash<QString, Item> items;
    QHash<QString, Item> removed; ///< what torrents/delete took, for an add to bring back
    QStringList deleteFiles;      ///< each torrents/delete's deleteFiles
    QByteArray lastAdd;
    /// The list whole once and then in part, and torrents/info by its filter: what a check and a
    /// start afterwards go by (CheckedStart).
    bool asQbittorrent = false;
    QSet<QString> told;

    static bool isStopped(const Item &item)
    {
        return item.state.startsWith(QLatin1String("stopped"));
    }

    QJsonObject info(const QString &hash, const Item &item) const
    {
        qint64 size = 0;
        for (const auto &file : item.files)
            size += file.second;
        return QJsonObject{{QStringLiteral("hash"), hash},
                           {QStringLiteral("infohash_v1"), hash},
                           {QStringLiteral("name"), item.name},
                           {QStringLiteral("state"), item.state},
                           {QStringLiteral("progress"), item.progress},
                           {QStringLiteral("size"), size},
                           {QStringLiteral("total_size"), size},
                           {QStringLiteral("save_path"), item.savePath},
                           {QStringLiteral("download_path"), QString()},
                           {QStringLiteral("has_metadata"), true},
                           {QStringLiteral("content_path"),
                            item.savePath + QLatin1Char('/') +
                                (item.content.isEmpty() ? item.name : item.content)},
                           {QStringLiteral("tracker"), item.tracker},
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
            QJsonObject body{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), true},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("free_space_on_disk"),
                              QStorageInfo(localSavePath).bytesAvailable()}}},
                {QStringLiteral("torrents"), torrents}};
            if (asQbittorrent) {
                const QStringList now = items.keys();
                QJsonArray gone;
                for (const QString &hash : std::as_const(told))
                    if (!now.contains(hash))
                        gone.append(hash);
                told = QSet<QString>(now.cbegin(), now.cend());
                if (!target.contains("rid=0")) {
                    body.insert(QStringLiteral("full_update"), false);
                    body.insert(QStringLiteral("torrents_removed"), gone);
                }
            }
            return httpResponse(200, "OK", QJsonDocument(body).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/info")) {
            const QStringList only = query.queryItemValue(QStringLiteral("hashes"))
                                         .split(QLatin1Char('|'), Qt::SkipEmptyParts);
            QJsonArray out;
            for (auto it = items.cbegin(); it != items.cend(); ++it)
                if ((only.isEmpty() || only.contains(it.key())) &&
                    !(asQbittorrent && target.contains("filter=stopped") && !isStopped(*it)) &&
                    !(asQbittorrent && target.contains("filter=running") && isStopped(*it)))
                    out.append(info(it.key(), it.value()));
            return httpResponse(200, "OK", QJsonDocument(out).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/files")) {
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

QString removeJson(const QStringList &hashes, bool dryRun = false)
{
    QJsonArray torrents;
    for (const QString &hash : hashes)
        torrents.append(hash.left(8));
    QJsonObject object{{QStringLiteral("action"), QStringLiteral("remove")},
                       {QStringLiteral("torrents"), torrents}};
    if (dryRun)
        object.insert(QStringLiteral("dryRun"), true);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

/// A file at `size` with no byte written: sparse, as qBittorrent's pre-allocation leaves it.
bool sparseFile(const QString &path, qint64 size)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.resize(size);
}

/// A sharer downloading `content` beside the others, for C56 RF3.
Item downloading(const QString &savePath, const QString &content, qint64 size)
{
    Item item;
    item.name = QStringLiteral("Getting It Again");
    item.state = QStringLiteral("downloading");
    item.savePath = savePath;
    item.content = content;
    item.progress = 0.1;
    item.files = {{content, size}};
    return item;
}

/// A cross-seed of `content`, complete and seeding from another tracker, for C56 RF4.
Item twin(const QString &savePath, const QString &content, qint64 size)
{
    Item item;
    item.name = QStringLiteral("The Twin");
    item.state = QStringLiteral("stalledUP");
    item.savePath = savePath;
    item.content = content;
    item.tracker = QStringLiteral("https://tracker.twin.example/announce");
    item.files = {{content, size}};
    return item;
}

bool writeFile(const QString &path, qint64 size)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QByteArray(size, 'x'));
    return true;
}

} // namespace

class TestAppAgentRemove : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void removeOffIsNotAllowed();
    void healthyTorrentIsNotRemovable();
    void aFileStillThereIsNotRemovable();
    void alwaysAsksThenKeepsAndRemoves();
    void unseenDiskGoesByTheServersWord();
    void aFolderOnAnUnpluggedDriveIsNotRemovable();
    void errorsSaysTheDriveIsNotMounted();
    void keepFailureRefusesTheRemove();
    void dryRunSendsNothing();
    void aPlaceholderIsNotItsFiles();
    void anUnfinishedFileStillThereIsNotRemovable_data();
    void anUnfinishedFileStillThereIsNotRemovable();
    void aFileBeingDownloadedIsNamed();
    void aRefusalNamesTheDownload();
    void addBackAddsItStoppedWhereItWas();
    void addAgainThatFailsIsAddedBack();
    void addedAgainItStartsOnceItsFilesAreRead();
    void addedAgainItRunsOnlyIfItRan_data();
    void addedAgainItRunsOnlyIfItRan();
    void crossSeededPairRemovesOne();
    void aFileOfItsOwnBesideASharerIsRefused();
    void unseenCrossSeedGoesByThePaths();
    void theWayBackStaysUnlessTheRemoveIsRefused_data();
    void theWayBackStaysUnlessTheRemoveIsRefused();

private:
    void start(bool viaEnv = true);
    int sent(const QByteArray &path) const;
    QString path(const QString &rel) const { return m_home->path() + QLatin1Char('/') + rel; }
    /// A remove allowed in the ask window, its answer.
    QJsonObject allowed(const QString &options);

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentRemove::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
}

void TestAppAgentRemove::init()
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
    Item single;
    single.name = QStringLiteral("Single.bin");
    single.savePath = m_qbt.savePath;
    single.fixture = QStringLiteral("single_file_v1.torrent");
    single.files = {{QStringLiteral("Single.bin"), 50000}};
    Item pack;
    pack.name = QStringLiteral("Unicode Pack");
    pack.savePath = m_qbt.savePath;
    pack.fixture = QStringLiteral("multi_file_v1_unicode.torrent");
    pack.files = {{QStringLiteral("Unicode Pack/a.txt"), 2000},
                  {QStringLiteral("Unicode Pack/b.txt"), 2226}};
    m_qbt.items.insert(kSingle, single);
    m_qbt.items.insert(kPack, pack);
    m_server = std::make_unique<FakeServer>();
    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
}

void TestAppAgentRemove::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

void TestAppAgentRemove::start(bool viaEnv)
{
    using namespace std::chrono_literals;
    if (viaEnv)
        qputenv("OMASEED_SERVER_URL", m_server->url().toString().toUtf8());
    m_app = std::make_unique<App>();
    m_service = std::make_unique<AgentService>(m_app.get());
    m_app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    m_proc = std::make_unique<QTemporaryDir>();
    m_service->agentDo()->setProcRoot(m_proc->path());
    m_app->start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                 m_app->engine()->torrents()->count() == m_qbt.items.size(),
                             5000);
    if (viaEnv)
        QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
}

int TestAppAgentRemove::sent(const QByteArray &prefix) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(prefix))
            ++count;
    return count;
}

QJsonObject TestAppAgentRemove::allowed(const QString &options)
{
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, options);
    [&]() { QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000); }();
    ask->allow();
    return finish(pending);
}

// C50 GT3: the Remove line is off by default.
void TestAppAgentRemove::removeOffIsNotAllowed()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: remove")));
    const QJsonObject object = run(*m_service, removeJson({kSingle}));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("Remove is off")),
             qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// GT1: a torrent the server doesn't say lost its files is never removed through do.
void TestAppAgentRemove::healthyTorrentIsNotRemovable()
{
    m_qbt.items[kSingle].state = QStringLiteral("stoppedUP");
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kSingle}));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QVERIFY2(messageOf(object).startsWith(QStringLiteral("Not removed: ")) &&
                 messageOf(object).endsWith(QStringLiteral(
                     "omaseed do removes only a torrent whose files are gone. Try recheck.")),
             qPrintable(messageOf(object)));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// GT1: where omaseed sees the disk, any file at the save path refuses it (docs/67 §2's words).
void TestAppAgentRemove::aFileStillThereIsNotRemovable()
{
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/b.txt"), 10));
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kSingle, kPack}));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not removed: Unicode Pack has its files (1 of 2 at %1).\n")
                     .arg(m_qbt.savePath)),
             qPrintable(messageOf(object)));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
    QVERIFY(RemovedKeep::list().isEmpty());
}

// GT1: it asks, whatever the line says (a hand-edited allow reads as ask); allowed, each kept
// (GT6), then removed without its files.
void TestAppAgentRemove::alwaysAsksThenKeepsAndRemoves()
{
    start();
    m_app->setAgentRemove(QStringLiteral("allow")); // read as ask
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, removeJson({kSingle, kPack}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantMap request = ask->request();
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to remove 2 torrents"));
    QCOMPARE(request.value(QStringLiteral("where")).toString(),
             QStringLiteral("none of their files is on disk (checked) · each kept 30 days to add "
                            "back"));
    QCOMPARE(request.value(QStringLiteral("allowText")).toString(),
             QStringLiteral("allow the remove"));
    const QString line =
        request.value(QStringLiteral("torrents")).toList().first().toMap().value("line").toString();
    QVERIFY2(line.endsWith(QStringLiteral(" · files gone")), qPrintable(line));
    QCOMPARE(sent("/api/v2/torrents/export"), 0); // nothing kept before the answer
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    QTest::ignoreMessage(
        QtInfoMsg,
        QRegularExpression(QStringLiteral("^agent: remove on 2 torrents, allowed in the window")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    const QJsonArray done = object.value(QLatin1String("done")).toArray();
    QCOMPARE(done.size(), 2);
    const QString day = QDate::currentDate().addDays(RemovedKeep::kDays).toString(Qt::ISODate);
    QCOMPARE(done.first().toObject().value(QLatin1String("kept")).toString(), day);
    QVERIFY2(object.value(QLatin1String("outcome"))
                 .toString()
                 .startsWith(QStringLiteral("Removed 2 torrents from ")),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
    QCOMPARE(m_qbt.deleteFiles, QStringList{QStringLiteral("false")});
    QCOMPARE(sent("/api/v2/torrents/export"), 2);
    // Each kept on its own, with its record, and the strip says so.
    const QList<RemovedKeep::Entry> kept = RemovedKeep::list();
    QCOMPARE(kept.size(), 2);
    QStringList keptHashes{kept.at(0).hash, kept.at(1).hash};
    keptHashes.sort();
    QStringList both{kSingle, kPack};
    both.sort();
    QCOMPARE(keptHashes, both);
    const QVariantMap strip = m_app->outcomes()->current();
    QCOMPARE(strip.value(QStringLiteral("headline")).toString(),
             QStringLiteral("2 removed · kept 30 days"));
    QCOMPARE(strip.value(QStringLiteral("agent")).toString(), QStringLiteral("by an agent"));
    QCOMPARE(strip.value(QStringLiteral("keptIds")).toStringList().size(), 2);
    // The Agents row's add back… lists them, on the server on show.
    const QVariantList listed = m_app->removedKept();
    QCOMPARE(listed.size(), 2);
    QVERIFY(listed.first().toMap().value(QStringLiteral("here")).toBool());
    QCOMPARE(listed.first().toMap().value(QStringLiteral("savePath")).toString(), m_qbt.savePath);
}

// GT1: a server whose disks omaseed can't see: the server's word alone, and the ask says so.
void TestAppAgentRemove::unseenDiskGoesByTheServersWord()
{
    m_qbt.savePath = QStringLiteral("/srv/attic/lib");
    for (Item &item : m_qbt.items)
        item.savePath = m_qbt.savePath;
    {
        omaseed::core::Server server;
        server.id = QStringLiteral("attic");
        server.name = QStringLiteral("attic");
        server.url = m_server->url();
        omaseed::core::ServerStore store;
        QVERIFY(store.add(server));
    }
    start(false);
    QVERIFY(m_app->freeSpaceProbe().localPathFor(m_qbt.savePath).isEmpty());
    m_app->setAgentRemove(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, removeJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(ask->request().value(QStringLiteral("where")).toString(),
             QStringLiteral("omaseed can't see attic's disks: the server's word alone · kept 30 "
                            "days to add back"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: remove")));
    ask->refuse();
    const QJsonObject object = finish(pending);
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
    QCOMPARE(sent("/api/v2/torrents/export"), 0);
}

// GT1: files gone means gone, not a drive unplugged: a save path under /run/media whose drive
// isn't mounted is refused, though the server says missing and nothing is there.
void TestAppAgentRemove::aFolderOnAnUnpluggedDriveIsNotRemovable()
{
    const QString drive = QStringLiteral("/run/media/omaseed-test-nobody/SHELF");
    QVERIFY(!QFileInfo::exists(drive));
    m_qbt.items[kSingle].savePath = drive + QStringLiteral("/Films");
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    for (const bool dry : {false, true}) {
        const QJsonObject object = run(*m_service, removeJson({kSingle}, dry));
        QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
        QCOMPARE(messageOf(object),
                 QStringLiteral("Not removed: Single.bin's folder is on a drive that isn't "
                                "mounted (%1): plug it in and recheck.\nomaseed do removes only "
                                "a torrent whose files are gone.")
                     .arg(drive));
    }
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/export"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// #300: errors says the same torrent's drive isn't mounted, and its fix is a recheck.
void TestAppAgentRemove::errorsSaysTheDriveIsNotMounted()
{
    const QString drive = QStringLiteral("/run/media/omaseed-test-nobody/SHELF");
    QVERIFY(!QFileInfo::exists(drive));
    m_qbt.items[kSingle].savePath = drive + QStringLiteral("/Films");
    start();
    QString json;
    m_service->errors(QStringLiteral("{}"), [&json](const QString &answer) { json = answer; });
    QTRY_VERIFY(!json.isEmpty());
    const QJsonArray torrents =
        QJsonDocument::fromJson(json.toUtf8()).object().value(QLatin1String("torrents")).toArray();
    QJsonObject single;
    for (const QJsonValue &value : torrents)
        if (value.toObject().value(QLatin1String("hash")).toString() == kSingle)
            single = value.toObject();
    QCOMPARE(single.value(QLatin1String("kind")).toString(), QStringLiteral("missing-files"));
    QCOMPARE(single.value(QLatin1String("sentence")).toString(),
             QStringLiteral("Its folder is on a drive that isn't mounted (%1): plug it in, then "
                            "recheck.")
                 .arg(drive));
    QCOMPARE(single.value(QLatin1String("fix")).toObject().value(QLatin1String("do")).toString(),
             QStringLiteral("recheck"));
    // The other, in a folder this machine has: files missing, a locate.
    for (const QJsonValue &value : torrents)
        if (value.toObject().value(QLatin1String("hash")).toString() == kPack)
            QCOMPARE(
                value.toObject().value(QLatin1String("fix")).toObject().value(QLatin1String("do")),
                QJsonValue(QStringLiteral("locate")));
}

// GT6, Q11: no way back (its export failed), no remove; what was kept for the others goes.
void TestAppAgentRemove::keepFailureRefusesTheRemove()
{
    m_qbt.items[kPack].fixture.clear();
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    const QJsonObject object = allowed(removeJson({kSingle, kPack}));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QVERIFY2(messageOf(object).startsWith(QStringLiteral("Not removed: ")) &&
                 messageOf(object).endsWith(
                     QStringLiteral("omaseed keeps a way back before every remove.")),
             qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
    QVERIFY(RemovedKeep::list().isEmpty());
}

// GT5: every check, the disk's too; nothing asked, kept or removed.
void TestAppAgentRemove::dryRunSendsNothing()
{
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kSingle}, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY(object.value(QLatin1String("dryRun")).toBool());
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QVERIFY(object.value(QLatin1String("torrents"))
                .toArray()
                .first()
                .toObject()
                .value(QLatin1String("checked"))
                .toBool());
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/export"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// #389, GT1: an unfinished file is there under the engine's own name for it.
void TestAppAgentRemove::anUnfinishedFileStillThereIsNotRemovable_data()
{
    QTest::addColumn<QString>("suffix");
    QTest::newRow("qBittorrent") << QStringLiteral(".!qB");
    QTest::newRow("Transmission") << QStringLiteral(".part");
}

void TestAppAgentRemove::anUnfinishedFileStillThereIsNotRemovable()
{
    QFETCH(QString, suffix);
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/b.txt") + suffix, 10));
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kPack}, true));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not removed: Unicode Pack has its files (1 of 2 at %1).\n")
                     .arg(m_qbt.savePath)),
             qPrintable(messageOf(object)));
}

// C56 RF3 (#344): a file pre-allocated at its full length holds none of its bytes: the torrent's
// files are gone, and the remove asks.
void TestAppAgentRemove::aPlaceholderIsNotItsFiles()
{
    const QString path = m_qbt.savePath + QStringLiteral("/Single.bin");
    QVERIFY(sparseFile(path, 50000));
    const auto space = LocateCheck::statSpaceLocal(path);
    QVERIFY(space);
    if (LocateCheck::holdsData(*space))
        QSKIP("this filesystem doesn't make sparse files");
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kSingle}, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("remove would ask in omaseed's window · Single.bin · none of its "
                            "files is on disk (checked)"));
}

// C56 RF3: a file another torrent is downloading is that download's: the remove asks, and
// the ask names it.
void TestAppAgentRemove::aFileBeingDownloadedIsNamed()
{
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Single.bin"), 50000));
    m_qbt.items.insert(kSharer, downloading(m_qbt.savePath, QStringLiteral("Single.bin"), 50000));
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QString named = QStringLiteral(
        "its file is being downloaded by Getting It Again: remove leaves that file alone");
    const QJsonObject dry = run(*m_service, removeJson({kSingle}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QVERIFY2(dry.value(QLatin1String("outcome")).toString().endsWith(QStringLiteral(" · ") + named),
             qPrintable(dry.value(QLatin1String("outcome")).toString()));
    QCOMPARE(dry.value(QLatin1String("torrents"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("downloadedBy"))
                 .toArray(),
             QJsonArray{QStringLiteral("Getting It Again")});

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, removeJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QString line = ask->request()
                             .value(QStringLiteral("torrents"))
                             .toList()
                             .first()
                             .toMap()
                             .value(QStringLiteral("line"))
                             .toString();
    QVERIFY2(line.endsWith(QStringLiteral(" · files gone · ") + named), qPrintable(line));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: remove")));
    ask->refuse();
    finish(pending);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// C56 RF3: a torrent that still has a file of its own is refused, and the file another torrent
// is downloading is named in the refusal.
void TestAppAgentRemove::aRefusalNamesTheDownload()
{
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/a.txt"), 2000));
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/b.txt"), 2226));
    m_qbt.items.insert(kSharer,
                       downloading(m_qbt.savePath, QStringLiteral("Unicode Pack/b.txt"), 2226));
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kPack}));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QCOMPARE(messageOf(object),
             QStringLiteral("Not removed: Unicode Pack has its files (1 of 2 at %1).\nIts file "
                            "is being downloaded by Getting It Again: remove leaves that file "
                            "alone.\nomaseed do removes only a torrent whose files are gone. Try "
                            "recheck.")
                 .arg(m_qbt.savePath));
    QVERIFY(!m_app->agentAsk()->isOpen());
}

// GT6: the kept torrent goes back stopped, at the save path it had, and is forgotten.
void TestAppAgentRemove::addBackAddsItStoppedWhereItWas()
{
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: remove")));
    const QJsonObject object = allowed(removeJson({kSingle}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->count(), 1, 5000);
    const QList<RemovedKeep::Entry> kept = RemovedKeep::list();
    QCOMPARE(kept.size(), 1);
    QCOMPARE(kept.first().savePath, m_qbt.savePath);

    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^removed: Single.bin added back")));
    // The strip's add back (App::addBack), its own strip after.
    m_app->addBack({kept.first().id});
    QTRY_COMPARE_WITH_TIMEOUT(
        m_app->outcomes()->current().value(QStringLiteral("headline")).toString(),
        QStringLiteral("Single.bin added back · stopped"),
        8000);
    QCOMPARE(sent("/api/v2/torrents/add"), 1);
    QVERIFY(m_qbt.lastAdd.contains(m_qbt.savePath.toUtf8()));
    QVERIFY(m_qbt.lastAdd.contains("stopped"));
    QVERIFY(RemovedKeep::list().isEmpty());
    QVERIFY(m_app->removedKept().isEmpty());
}

// #389: the same way back when it was omaseed's own "add it again" that couldn't put it back.
void TestAppAgentRemove::addAgainThatFailsIsAddedBack()
{
    start();
    m_server->setHandler([this](const Recorded &request, int) {
        return request.target.startsWith("/api/v2/torrents/add")
                   ? httpResponse(415, "Unsupported Media Type", "not a valid torrent file")
                   : m_qbt.answer(request);
    });
    m_app->addTorrentAgain(kSingle, false);
    QTRY_COMPARE_WITH_TIMEOUT(
        m_app->outcomes()->current().value(QStringLiteral("headline")).toString(),
        QStringLiteral("Single.bin didn't come back"),
        8000);
    const QVariantMap strip = m_app->outcomes()->current();
    QCOMPARE(strip.value(QStringLiteral("kind")).toString(), QStringLiteral("mixed"));
    QVERIFY2(
        strip.value(QStringLiteral("line")).toString().endsWith(QStringLiteral(" · kept 30 days")),
        qPrintable(strip.value(QStringLiteral("line")).toString()));
    const QStringList ids = strip.value(QStringLiteral("keptIds")).toStringList();
    QCOMPARE(ids.size(), 1);
    QCOMPARE(m_app->removedKept().size(), 1);
    QCOMPARE(m_app->removedKept().constFirst().toMap().value(QStringLiteral("here")).toBool(),
             true);
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->torrents()->indexOfHash(kSingle) < 0, 5000);

    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
    m_app->addBack(ids);
    QTRY_COMPARE_WITH_TIMEOUT(
        m_app->outcomes()->current().value(QStringLiteral("headline")).toString(),
        QStringLiteral("Single.bin added back · stopped"),
        8000);
    QVERIFY(m_app->removedKept().isEmpty());
}

// #410, C88 RU: its file was renamed, so qBittorrent finds nothing as it is added and reads 0 %
// (research/410-names-already-there, sent.py). It is checked, and runs once that is over.
void TestAppAgentRemove::addedAgainItStartsOnceItsFilesAreRead()
{
    const QString renamed = QStringLiteral("Renamed.bin");
    m_qbt.items[kSingle].state = QStringLiteral("stalledUP");
    m_qbt.items[kSingle].files = {{renamed, 50000}};
    QList<double> startedAt;
    m_qbt.asQbittorrent = true;
    m_server->setHandler([&](const Recorded &request, int) {
        const QUrlQuery form(QString::fromUtf8(request.body));
        const QByteArray answer = m_qbt.answer(request);
        if (!m_qbt.items.contains(kSingle))
            return answer;
        Item &item = m_qbt.items[kSingle];
        if (request.target.startsWith("/api/v2/torrents/add")) {
            item.files = {{QStringLiteral("Single.bin"), 50000}};
            item.progress = 0;
        } else if (request.target.startsWith("/api/v2/torrents/renameFile")) {
            item.files = {{form.queryItemValue(QStringLiteral("newPath")), 50000}};
        } else if (request.target.startsWith("/api/v2/torrents/recheck")) {
            item.state = QStringLiteral("checkingDL");
            QTimer::singleShot(400, m_server.get(), [&] {
                Item &read = m_qbt.items[kSingle];
                read.progress = read.files.constFirst().first == renamed ? 1 : 0;
                read.state = QStringLiteral("stoppedUP");
            });
        } else if (request.target.startsWith("/api/v2/torrents/start")) {
            startedAt << item.progress;
            item.state = QStringLiteral("stalledUP");
        }
        return answer;
    });
    start();
    QSignalSpy again(m_app.get(), &App::torrentAddedAgain);
    m_app->addTorrentAgain(kSingle, false);
    QTRY_COMPARE_WITH_TIMEOUT(again.count(), 1, 8000);
    const QVariantMap outcome = again.constFirst().constFirst().toMap();
    QVERIFY2(outcome.value(QStringLiteral("ok")).toBool(),
             qPrintable(outcome.value(QStringLiteral("error")).toString()));
    QTRY_COMPARE_WITH_TIMEOUT(startedAt.size(), 1, 8000);
    QCOMPARE(startedAt, QList<double>{1});
    QCOMPARE(sent("/api/v2/torrents/recheck"), 1);
    m_app->engine()->stop();
}

void TestAppAgentRemove::addedAgainItRunsOnlyIfItRan_data()
{
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("hold"); // Pause Torrents: "" none, else when it is resumed
    QTest::addColumn<bool>("runs");
    QTest::newRow("in error, stopped by a person before") << "stopped" << "" << false;
    QTest::newRow("in error, running before") << "running" << "" << true;
    QTest::newRow("held by a pause") << "running" << "after" << true;
    QTest::newRow("held by a pause, resumed while it is away") << "running" << "away" << true;
    QTest::newRow("stopped by a person, a pause held") << "stopped" << "after" << false;
}

// C88 RU: a recheck or an error hides from qBittorrent that a person stopped it, and a pause's stop
// isn't a person's. It runs again only if it ran, once its files are read and no pause holds it.
void TestAppAgentRemove::addedAgainItRunsOnlyIfItRan()
{
    QFETCH(const QString, before);
    QFETCH(const QString, hold);
    QFETCH(const bool, runs);
    m_qbt.items.remove(kPack);
    m_qbt.items[kSingle].files = {{QStringLiteral("Single.bin"), 50000}};
    m_qbt.items[kSingle].state =
        before == u"stopped" ? QStringLiteral("stoppedUP") : QStringLiteral("stalledUP");
    m_qbt.asQbittorrent = true;
    QList<double> startedAt;
    std::function<void()> onAway;
    m_server->setHandler([&](const Recorded &request, int) {
        const QByteArray answer = m_qbt.answer(request);
        if (request.target.startsWith("/api/v2/torrents/delete") && onAway)
            onAway();
        if (!m_qbt.items.contains(kSingle))
            return answer;
        Item &item = m_qbt.items[kSingle];
        if (request.target.startsWith("/api/v2/torrents/add")) {
            item.progress = 0;
        } else if (request.target.startsWith("/api/v2/torrents/stop")) {
            item.state = QStringLiteral("stoppedUP");
        } else if (request.target.startsWith("/api/v2/torrents/recheck")) {
            item.state = QStringLiteral("checkingDL");
            QTimer::singleShot(400, m_server.get(), [&] {
                m_qbt.items[kSingle].progress = 1;
                m_qbt.items[kSingle].state = QStringLiteral("stoppedUP");
            });
        } else if (request.target.startsWith("/api/v2/torrents/start")) {
            startedAt << item.progress;
            item.state = QStringLiteral("stalledUP");
        }
        return answer;
    });
    start();
    omaseed::core::PauseHold *pause = m_app->pauseHold();
    const auto phase = [this] {
        return m_app->engine()->torrents()->torrent(kSingle).status.phase;
    };
    using omaseed::core::TorrentPhase;
    QTRY_VERIFY_WITH_TIMEOUT((before == u"stopped") == (phase() == TorrentPhase::Stopped), 5000);
    if (!hold.isEmpty()) {
        QSignalSpy paused(pause, &omaseed::core::PauseHold::paused);
        QVERIFY(pause->pause());
        QTRY_COMPARE_WITH_TIMEOUT(paused.count(), 1, 5000);
        QCOMPARE(pause->held(), runs);
        QTRY_VERIFY_WITH_TIMEOUT(phase() == TorrentPhase::Stopped, 5000);
    } else {
        m_qbt.items[kSingle].state = QStringLiteral("error"); // as a recheck left it
        QTRY_VERIFY_WITH_TIMEOUT(phase() == TorrentPhase::Errored, 5000);
    }
    if (hold == QLatin1String("away"))
        onAway = [pause] { QTimer::singleShot(0, pause, [pause] { pause->resume(); }); };
    QSignalSpy again(m_app.get(), &App::torrentAddedAgain);
    m_app->addTorrentAgain(kSingle, false);
    QTRY_COMPARE_WITH_TIMEOUT(again.count(), 1, 8000);
    const QVariantMap outcome = again.constFirst().constFirst().toMap();
    QVERIFY2(outcome.value(QStringLiteral("ok")).toBool(),
             qPrintable(outcome.value(QStringLiteral("error")).toString()));
    if (hold == QLatin1String("after") && runs) {
        QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kSingle).progress, 1.0, 8000);
        QTest::qWait(500);
        QCOMPARE(startedAt, QList<double>()); // the pause holds it
        QVERIFY(pause->resume());
    }
    if (runs) {
        QTRY_COMPARE_WITH_TIMEOUT(startedAt.size(), 1, 8000);
        QCOMPARE(startedAt, QList<double>{1});
    } else {
        QTest::qWait(1500);
        QCOMPARE(startedAt, QList<double>());
    }
    m_app->engine()->stop();
}

// C56 RF4 (#345): one of a cross-seeded pair, its files present and seeded by the other: the
// dry run and the ask name the sharer, the remove takes the torrent and leaves the files, and
// the other stays.
void TestAppAgentRemove::crossSeededPairRemovesOne()
{
    const QString file = m_qbt.savePath + QStringLiteral("/Single.bin");
    QVERIFY(writeFile(file, 50000));
    m_qbt.items[kSingle].state = QStringLiteral("stalledUP");
    m_qbt.items.insert(kSharer, twin(m_qbt.savePath, QStringLiteral("Single.bin"), 50000));
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QString stays = QStringLiteral("its files stay: The Twin seeds them");

    const QJsonObject dry = run(*m_service, removeJson({kSingle}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QCOMPARE(dry.value(QLatin1String("outcome")).toString(),
             QStringLiteral("remove would ask in omaseed's window · Single.bin · ") + stays +
                 QStringLiteral(" (checked)"));
    const QJsonArray keptFor = dry.value(QLatin1String("torrents"))
                                   .toArray()
                                   .first()
                                   .toObject()
                                   .value(QLatin1String("keptFor"))
                                   .toArray();
    QCOMPARE(keptFor.size(), 1);
    QCOMPARE(keptFor.first().toObject().value(QLatin1String("hash")).toString(), kSharer);
    QCOMPARE(keptFor.first().toObject().value(QLatin1String("tracker")).toString(),
             QStringLiteral("tracker.twin.example"));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, removeJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QString line = ask->request()
                             .value(QStringLiteral("torrents"))
                             .toList()
                             .first()
                             .toMap()
                             .value(QStringLiteral("line"))
                             .toString();
    QVERIFY2(line.endsWith(QStringLiteral(" · ") + stays), qPrintable(line));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: remove")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    const QJsonObject done = object.value(QLatin1String("done")).toArray().first().toObject();
    QCOMPARE(done.value(QLatin1String("hash")).toString(), kSingle);
    QCOMPARE(done.value(QLatin1String("keptFor"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("name"))
                 .toString(),
             QStringLiteral("The Twin"));
    QVERIFY2(object.value(QLatin1String("outcome")).toString().contains(stays),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
    QCOMPARE(m_qbt.deleteFiles, QStringList{QStringLiteral("false")});
    QVERIFY(m_qbt.items.contains(kSharer));
    QVERIFY(!m_qbt.items.contains(kSingle));
    QCOMPARE(QFileInfo(file).size(), 50000);
    QCOMPARE(RemovedKeep::list().size(), 1);
}

// C56 RF4: a torrent with a file of its own beside the one a sharer seeds is refused, as a
// sole owner always was.
void TestAppAgentRemove::aFileOfItsOwnBesideASharerIsRefused()
{
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/a.txt"), 2000));
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/b.txt"), 2226));
    m_qbt.items[kPack].state = QStringLiteral("stalledUP");
    m_qbt.items.insert(kSharer, twin(m_qbt.savePath, QStringLiteral("Unicode Pack/b.txt"), 2226));
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, removeJson({kPack}));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QCOMPARE(messageOf(object),
             QStringLiteral("Not removed: Unicode Pack has its files (1 of 2 at %1).\nomaseed do "
                            "removes only a torrent whose files are gone. Try recheck.")
                 .arg(m_qbt.savePath));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// C56 RF4: where omaseed can't see the disk, a healthy torrent goes when a sharer that stays
// holds every one of its files by path, and the dry run says how it knows.
void TestAppAgentRemove::unseenCrossSeedGoesByThePaths()
{
    m_qbt.savePath = QStringLiteral("/srv/attic/lib");
    for (Item &item : m_qbt.items) {
        item.savePath = m_qbt.savePath;
        item.state = QStringLiteral("stalledUP");
    }
    m_qbt.items.insert(kSharer, twin(m_qbt.savePath, QStringLiteral("Single.bin"), 50000));
    {
        omaseed::core::Server server;
        server.id = QStringLiteral("attic");
        server.name = QStringLiteral("attic");
        server.url = m_server->url();
        omaseed::core::ServerStore store;
        QVERIFY(store.add(server));
    }
    start(false);
    QVERIFY(m_app->freeSpaceProbe().localPathFor(m_qbt.savePath).isEmpty());
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject dry = run(*m_service, removeJson({kSingle}, true));
    QVERIFY2(codeOf(dry).isEmpty(), qPrintable(messageOf(dry)));
    QCOMPARE(dry.value(QLatin1String("outcome")).toString(),
             QStringLiteral("remove would ask in omaseed's window · Single.bin · its files stay: "
                            "The Twin seeds them (by the files' paths)"));
    // The pack has no sharer: refused as before.
    const QJsonObject pack = run(*m_service, removeJson({kPack}, true));
    QCOMPARE(codeOf(pack), QStringLiteral("not-removable"));
    QVERIFY2(messageOf(pack).contains(QStringLiteral("doesn't say Unicode Pack's files are gone")),
             qPrintable(messageOf(pack)));
}

void TestAppAgentRemove::theWayBackStaysUnlessTheRemoveIsRefused_data()
{
    QTest::addColumn<QString>("end");
    QTest::addColumn<bool>("kept");
    QTest::newRow("the server is switched") << QStringLiteral("switch") << true;
    QTest::newRow("the answer is lost") << QStringLiteral("lost") << true;
    QTest::newRow("refused") << QStringLiteral("refused") << false;
}

// #385 (DECISIONS C70 SS5): qBittorrent may have removed it though its answer never came, so what
// was kept of it goes only when the server said no.
void TestAppAgentRemove::theWayBackStaysUnlessTheRemoveIsRefused()
{
    QFETCH(QString, end);
    QFETCH(bool, kept);
    start();
    m_app->setAgentRemove(QStringLiteral("ask"));
    FakeServer other;
    other.setHandler([](const Recorded &, int) { return httpResponse(200, "OK", "Ok."); });
    const QString id = m_app->addServer({{QStringLiteral("name"), QStringLiteral("other")},
                                         {QStringLiteral("url"), other.url().toString()},
                                         {QStringLiteral("authMode"), QStringLiteral("none")}});
    m_server->setHandler([this, end](const Recorded &request, int) {
        if (!request.target.startsWith("/api/v2/torrents/delete"))
            return m_qbt.answer(request);
        if (end == QLatin1String("refused"))
            return httpResponse(403, "Forbidden", "no");
        m_server->hold = end == QLatin1String("switch");
        const QByteArray answer = m_qbt.answer(request); // it goes
        return end == QLatin1String("lost") ? httpResponse(502, "Bad Gateway", "") : answer;
    });
    const auto pending = begin(*m_service, removeJson({kSingle}));
    QTRY_VERIFY_WITH_TIMEOUT(m_app->agentAsk()->isOpen(), 5000);
    m_app->agentAsk()->allow();
    QTRY_VERIFY_WITH_TIMEOUT(sent("/api/v2/torrents/delete") > 0, 5000);
    if (end == QLatin1String("switch"))
        QVERIFY(m_app->setDefaultServer(id));
    const QJsonObject object = finish(pending);
    QCOMPARE(object.value(QLatin1String("failed")).toArray().size(), 1);
    QCOMPARE(m_qbt.items.contains(kSingle), !kept);
    QCOMPARE(RemovedKeep::list().size(), kept ? 1 : 0);
    QCOMPARE(m_app->removedKept().size(), kept ? 1 : 0);
}

QTEST_GUILESS_MAIN(TestAppAgentRemove)
#include "tst_app_agentremove.moc"
