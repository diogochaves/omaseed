// #296 (DECISIONS C50 GT4, GT5; board 67 §4, §6): `omaseed do --plan`, the app's side,
// against the stand-in qBittorrent of tst_app_agentremove (two torrents whose files are gone,
// their save path a temporary folder this machine sees): one off or refused line runs none
// and says which; a plan Settings allows runs without an ask; a mixed one asks once, grouped,
// and a box left unticked is said so; a line refused as it runs (a setting turned off during
// the ask) fails alone; a refused ask runs none; a dry run asks and sends nothing; and the
// app's own keys are refused from the bus.

#include "core/Format.hpp"
#include "core/GlobalState.hpp"
#include "core/RemovedKeep.hpp"
#include "core/Server.hpp"
#include "core/ServerStore.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/MoveController.hpp"

#include "FakeHttp.hpp"
#include "OwnClock.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <chrono>
#include <memory>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::AgentService;
using omaseed::app::App;
using omaseed::core::RemovedKeep;

namespace {

// tests/fixtures/fixtures.json: single_file_v1.torrent and multi_file_v1_unicode.torrent.
const QString kSingle = QStringLiteral("857ddb9df19f876e5a5e3f5b9c4f3991cbce1b04");
const QString kPack = QStringLiteral("6f04b6c7642d15dc5cfa6cd2478e7f128a0e556f");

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
    double progress = 1.0;
    QString savePath;
    QString fixture; ///< its .torrent in tests/fixtures; "" fails its export
    QList<std::pair<QString, qint64>> files; ///< relative to the save path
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
            {QStringLiteral("progress"), item.progress},
            {QStringLiteral("size"), size},
            {QStringLiteral("total_size"), size},
            {QStringLiteral("save_path"), item.savePath},
            {QStringLiteral("download_path"), QString()},
            {QStringLiteral("has_metadata"), true},
            {QStringLiteral("content_path"), item.savePath + QLatin1Char('/') + item.name},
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
            for (auto it = items.begin(); it != items.end(); ++it) {
                torrents.insert(it.key(), info(it.key(), it.value()));
                // A recheck reads as checking, half way, for one poll, then seeding again.
                if (it->state == QLatin1String("checkingUP")) {
                    it->state = QStringLiteral("stalledUP");
                    it->progress = 1.0;
                }
            }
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
        if (target.startsWith("/api/v2/torrents/recheck")) {
            // What qBittorrent reports next: each torrent checking (#323's burst).
            const QUrlQuery form(QString::fromUtf8(request.body));
            for (const QString &hash :
                 form.queryItemValue(QStringLiteral("hashes")).split(QLatin1Char('|')))
                if (items.contains(hash)) {
                    items[hash].state = QStringLiteral("checkingUP");
                    items[hash].progress = 0.5;
                }
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/setLocation")) {
            const QUrlQuery form(QString::fromUtf8(request.body));
            for (const QString &hash :
                 form.queryItemValue(QStringLiteral("hashes")).split(QLatin1Char('|')))
                if (items.contains(hash))
                    items[hash].savePath = QDir::cleanPath( // as qBittorrent keeps it
                        form.queryItemValue(QStringLiteral("location"), QUrl::FullyDecoded));
            return httpResponse(200, "OK", "");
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

bool writeFile(const QString &path, qint64 size)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QByteArray(size, 'x'));
    return true;
}

/// A plan's options as the CLI sends them: the file's text.
QString planJson(const QString &plan, bool dryRun = false)
{
    QJsonObject object{{QStringLiteral("plan"), plan}};
    if (dryRun)
        object.insert(QStringLiteral("dryRun"), true);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

/// recheck the single file torrent, remove the pack (or both, `both`).
QString mixedPlan(bool both = false)
{
    return QStringLiteral(R"({"v":1,"lines":[{"action":"recheck","torrents":["%1"]},)"
                          R"({"action":"remove","torrents":[%2]}]})")
        .arg(kSingle.left(8),
             both ? QStringLiteral("\"%1\",\"%2\"").arg(kPack.left(8), kSingle.left(8))
                  : QStringLiteral("\"%1\"").arg(kPack.left(8)));
}

QJsonObject lineOf(const QJsonObject &answer, int i)
{
    return answer.value(QLatin1String("lines")).toArray().at(i).toObject();
}

} // namespace

class TestAppAgentPlan : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void oneOffLineRunsNone();
    void oneRefusedLineRunsNone();
    void allowedPlanRunsWithoutAnAsk();
    void mixedAsksOnceAndSaysUnticked();
    void lineRefusedAfterTheAskFailsAlone();
    void refusedAskRunsNone();
    void lineAllowedWhileProbedWaitsForTheAnswer();
    void refusedLineNamesEveryTorrent();
    void dryRunAsksAndSendsNothing();
    void usageFromTheBus();
    void bigPlanKeepsTheWindowAnswering();
    void deleteCountsOnlyWhatRan();
    void crossSeededRemoveLine();
    void aLineThatPointsAtTheFilesRefusesTheirDelete_data();
    void aLineThatPointsAtTheFilesRefusesTheirDelete();
    void aLineThatPointsElsewhereRefusesNothing();
    void aDeleteWaitsToSeeWhereALocatePointed();
    void aFolderSpelledAnotherWayIsSeen_data();
    void aFolderSpelledAnotherWayIsSeen();
    void aMoveBackAndAMoveMeetOnOneFile_data();
    void aMoveBackAndAMoveMeetOnOneFile();
    void aMoveBackPointsAtTheFilesToo_data();
    void aMoveBackPointsAtTheFilesToo();
    void aMoveBackFromUnderALocateIsRefused();
    void aDeleteKnowsWhereAMoveBackWent_data();
    void aDeleteKnowsWhereAMoveBackWent();

private:
    void start(bool viaEnv = true, int count = 2);
    int sent(const QByteArray &path) const;
    void startWithALandedMove(const QString &from, QString *id);
    QString path(const QString &rel) const { return m_home->path() + QLatin1Char('/') + rel; }

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentPlan::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
}

void TestAppAgentPlan::init()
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

void TestAppAgentPlan::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

void TestAppAgentPlan::start(bool viaEnv, int count)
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
                                 m_app->engine()->torrents()->count() == count,
                             5000);
    if (viaEnv)
        QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
}

int TestAppAgentPlan::sent(const QByteArray &prefix) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(prefix))
            ++count;
    return count;
}

// GT4: one line off (Remove is off by default) and nothing runs, the recheck included.
void TestAppAgentPlan::oneOffLineRunsNone()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object = run(*m_service, planJson(mixedPlan()));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("1 line off: nothing ran. Fix the plan and try again. Line 2 "
                                "(remove): omaseed doesn't let agents remove")),
             qPrintable(messageOf(object)));
    QVERIFY(object.value(QLatin1String("plan")).toBool());
    QCOMPARE(lineOf(object, 0).value(QLatin1String("would")).toString(), QStringLiteral("run"));
    QCOMPARE(lineOf(object, 1).value(QLatin1String("would")).toString(), QStringLiteral("off"));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// GT4 with GT1's guard: a remove whose files are there after all refuses the plan.
void TestAppAgentPlan::oneRefusedLineRunsNone()
{
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/a.txt"), 10));
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    const QJsonObject object = run(*m_service, planJson(mixedPlan()));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QCOMPARE(lineOf(object, 1).value(QLatin1String("would")).toString(), QStringLiteral("refused"));
    QVERIFY(lineOf(object, 1)
                .value(QLatin1String("error"))
                .toObject()
                .value(QLatin1String("message"))
                .toString()
                .contains(QStringLiteral("Unicode Pack has its files")));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// #303: a refused line names every torrent it refuses, each with why, and its count; the
// torrents it would let through aren't listed.
void TestAppAgentPlan::refusedLineNamesEveryTorrent()
{
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/a.txt"), 10));
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Single.bin"), 10));
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    QJsonObject object = run(*m_service, planJson(mixedPlan(true), true));
    QCOMPARE(codeOf(object), QStringLiteral("not-removable"));
    QJsonObject line = lineOf(object, 1);
    QCOMPARE(line.value(QLatin1String("would")).toString(), QStringLiteral("refused"));
    QCOMPARE(line.value(QLatin1String("of")).toInt(), 2);
    QJsonArray refused = line.value(QLatin1String("torrents")).toArray();
    QCOMPARE(refused.size(), 2);
    QStringList hashes;
    for (const QJsonValue &value : std::as_const(refused)) {
        const QJsonObject torrent = value.toObject();
        hashes << torrent.value(QLatin1String("hash")).toString();
        QCOMPARE(torrent.value(QLatin1String("code")).toString(), QStringLiteral("not-removable"));
        QVERIFY2(torrent.value(QLatin1String("message"))
                     .toString()
                     .contains(torrent.value(QLatin1String("name")).toString() +
                               QStringLiteral(" has its files")),
                 qPrintable(torrent.value(QLatin1String("message")).toString()));
    }
    hashes.sort();
    QCOMPARE(hashes, (QStringList{kPack, kSingle}));

    // One of the two gone after all: only the other is refused.
    QVERIFY(QFile::remove(m_qbt.savePath + QStringLiteral("/Single.bin")));
    object = run(*m_service, planJson(mixedPlan(true), true));
    line = lineOf(object, 1);
    refused = line.value(QLatin1String("torrents")).toArray();
    QCOMPARE(refused.size(), 1);
    QCOMPARE(refused.at(0).toObject().value(QLatin1String("hash")).toString(), kPack);
    QCOMPARE(refused.at(0).toObject().value(QLatin1String("name")).toString(),
             QStringLiteral("Unicode Pack"));
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// Every line allowed in Settings: no window, each line run and answered.
void TestAppAgentPlan::allowedPlanRunsWithoutAnAsk()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString plan = QStringLiteral(R"({"lines":[{"action":"recheck","torrents":["%1"]},)"
                                        R"({"action":"reannounce","torrents":["%2","%1"]}]})")
                             .arg(kSingle.left(8), kPack.left(8));
    const QJsonObject object = run(*m_service, planJson(plan));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY(!object.value(QLatin1String("asked")).toBool());
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("not-asked"));
    QCOMPARE(lineOf(object, 0).value(QLatin1String("done")).toArray().size(), 1);
    QCOMPARE(lineOf(object, 1).value(QLatin1String("done")).toArray().size(), 2);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Done: 3 of 3 · 1 rechecking · by an agent"));
    QCOMPARE(object.value(QLatin1String("rechecking")).toInt(), 1);
    QTRY_COMPARE(sent("/api/v2/torrents/recheck"), 1); // stopped first (C88 PE3)
    QCOMPARE(sent("/api/v2/torrents/reannounce"), 1);
}

// GT4: one window for the lot, grouped; the allowed line dim, a box per torrent that asks;
// a box left unticked runs nothing and is said.
void TestAppAgentPlan::mixedAsksOnceAndSaysUnticked()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    QStringList heard;
    m_service->setAsking([&heard](uint pid, const QString &words) {
        heard << QStringLiteral("%1 %2").arg(pid).arg(words);
    });
    const auto pending = begin(*m_service, planJson(mixedPlan(true)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    // docs/67 §6: what asks, counted as the dry run counts it; the allowed line isn't said.
    QCOMPARE(heard, QStringList{QStringLiteral("4242 Asking in omaseed's window… 2 removes ask.")});
    m_service->setAsking({});
    const QVariantMap request = ask->request();
    QVERIFY(request.value(QStringLiteral("plan")).toBool());
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to run a plan"));
    QCOMPARE(request.value(QStringLiteral("allowText")).toString(), QStringLiteral("allow these"));
    QCOMPARE(request.value(QStringLiteral("word")).toString(), QStringLiteral("omaseed do --plan"));
    const QVariantList groups = request.value(QStringLiteral("groups")).toList();
    QCOMPARE(groups.size(), 2);
    const QVariantMap allowed = groups.at(0).toMap();
    QVERIFY(!allowed.value(QStringLiteral("asks")).toBool());
    QCOMPARE(allowed.value(QStringLiteral("head")).toString(), QStringLiteral("Recheck 1"));
    // #305: what the window's foot counts.
    QCOMPARE(allowed.value(QStringLiteral("count")).toInt(), 1);
    QCOMPARE(allowed.value(QStringLiteral("units")).toString(), QStringLiteral("rechecks"));
    QVERIFY(allowed.value(QStringLiteral("rows")).toList().isEmpty());
    const QVariantMap removes = groups.at(1).toMap();
    QVERIFY(removes.value(QStringLiteral("asks")).toBool());
    QVERIFY2(removes.value(QStringLiteral("head"))
                 .toString()
                 .startsWith(QStringLiteral("Remove 2 from ")),
             qPrintable(removes.value(QStringLiteral("head")).toString()));
    QCOMPARE(removes.value(QStringLiteral("more")).toString(),
             QStringLiteral("none of their files is on disk (checked) · each kept 30 days to add "
                            "back"));
    QCOMPARE(removes.value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(removes.value(QStringLiteral("unit")).toString(), QStringLiteral("remove"));
    QCOMPARE(removes.value(QStringLiteral("units")).toString(), QStringLiteral("removes"));
    const QVariantList rows = removes.value(QStringLiteral("rows")).toList();
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("key")).toString(),
             QStringLiteral("1:") + kPack);
    QVERIFY(rows.at(0).toMap().value(QStringLiteral("line")).toString().startsWith(m_qbt.savePath));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0); // nothing before the answer

    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    // #304: the journal's plan line, then a line per torrent by name.
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral(
                             "^agent: plan on 2 torrents \\(1 recheck, 1 remove\\), allowed in "
                             "the window")));
    QTest::ignoreMessage(QtInfoMsg, "agent: recheck on Single.bin, in the plan");
    QTest::ignoreMessage(QtInfoMsg, "agent: remove on Unicode Pack, in the plan");
    ask->allow({QStringLiteral("1:") + kPack});
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY(object.value(QLatin1String("asked")).toBool());
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QCOMPARE(lineOf(object, 0).value(QLatin1String("done")).toArray().size(), 1);
    QVERIFY(!lineOf(object, 0).contains(QLatin1String("unticked")));
    const QJsonObject removed = lineOf(object, 1);
    QCOMPARE(removed.value(QLatin1String("done")).toArray().size(), 1);
    QCOMPARE(
        removed.value(QLatin1String("done")).toArray().first().toObject().value("hash").toString(),
        kPack);
    const QJsonArray unticked = removed.value(QLatin1String("unticked")).toArray();
    QCOMPARE(unticked.size(), 1);
    QCOMPARE(unticked.first().toObject().value(QLatin1String("hash")).toString(), kSingle);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Done: 2 of 3 · 1 rechecking · by an agent"));
    // #304: one strip, one last line for the plan, its remove's add back on the strip.
    const QVariantMap strip = m_app->outcomes()->current();
    QCOMPARE(strip.value(QStringLiteral("action")).toString(), QStringLiteral("plan"));
    QCOMPARE(strip.value(QStringLiteral("headline")).toString(),
             QStringLiteral("Plan: 1 sent to recheck · 1 removed"));
    QCOMPARE(strip.value(QStringLiteral("line")).toString(),
             QStringLiteral("Done: 2 of 3 · 1 rechecking"));
    QCOMPARE(strip.value(QStringLiteral("agent")).toString(), QStringLiteral("by an agent"));
    QCOMPARE(strip.value(QStringLiteral("keptIds")).toStringList().size(), 1);
    QCOMPARE(m_app->agentLast().value(QStringLiteral("what")).toString(),
             QStringLiteral("plan · 2 torrents"));
    QTRY_COMPARE(sent("/api/v2/torrents/recheck"), 1); // stopped first (C88 PE3)
    QCOMPARE(sent("/api/v2/torrents/delete"), 1);
    QVERIFY(m_qbt.items.contains(kSingle));
    QVERIFY(!m_qbt.items.contains(kPack));
    QVERIFY(!ask->isOpen());
}

// GT4: each line checked again as it runs; Fixes turned off during the ask fails the recheck
// alone, and the remove the person allowed still runs.
void TestAppAgentPlan::lineRefusedAfterTheAskFailsAlone()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, planJson(mixedPlan()));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    m_app->setAgentFixes(QStringLiteral("off"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    ask->allow({QStringLiteral("1:") + kPack});
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    const QJsonArray failed = lineOf(object, 0).value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QLatin1String("code")).toString(),
             QStringLiteral("not-allowed"));
    QCOMPARE(failed.first().toObject().value(QLatin1String("hash")).toString(), kSingle);
    QCOMPARE(lineOf(object, 1).value(QLatin1String("done")).toArray().size(), 1);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Done: 1 of 2 · by an agent"));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 1);
}

// V17: refuse (esc, close) runs none of the plan, the allowed lines included.
void TestAppAgentPlan::refusedAskRunsNone()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, planJson(mixedPlan()));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: plan on")));
    ask->refuse();
    const QJsonObject object = finish(pending);
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY(object.value(QLatin1String("plan")).toBool());
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("refused"));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// GT4 (#305): a line whose Settings line turns to allow between the plan's check and its window
// runs nothing before the person's answer: it shows dim, and a refuse runs none of the plan.
void TestAppAgentPlan::lineAllowedWhileProbedWaitsForTheAnswer()
{
    start();
    m_app->setAgentFixes(QStringLiteral("ask"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    // The remove's file list is read once for its check, once for its probe: Fixes turns to
    // allow at the probe, after the recheck's check and before its probe.
    int lists = 0;
    m_server->setHandler([this, &lists](const Recorded &request, int) {
        if (request.target.startsWith("/api/v2/torrents/files") &&
            request.target.contains(kPack.toUtf8()) && ++lists == 2)
            m_app->setAgentFixes(QStringLiteral("allow"));
        return m_qbt.answer(request);
    });
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const QString plan = QStringLiteral(R"({"lines":[{"action":"remove","torrents":["%1"]},)"
                                        R"({"action":"recheck","torrents":["%2"]}]})")
                             .arg(kPack.left(8), kSingle.left(8));
    const auto pending = begin(*m_service, planJson(plan));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(lists, 2);
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    const QVariantList groups = ask->request().value(QStringLiteral("groups")).toList();
    QCOMPARE(groups.size(), 2);
    bool dimRecheck = false;
    for (const QVariant &group : groups)
        dimRecheck = dimRecheck ||
                     (group.toMap().value(QStringLiteral("action")) == QStringLiteral("recheck") &&
                      !group.toMap().value(QStringLiteral("asks")).toBool());
    QVERIFY(dimRecheck);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: plan on")));
    ask->refuse();
    const QJsonObject object = finish(pending);
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// GT5: every check, line by line; nothing asked or sent. 0 would run or ask, 5 one off.
void TestAppAgentPlan::dryRunAsksAndSendsNothing()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentRemove(QStringLiteral("ask"));
    QJsonObject object = run(*m_service, planJson(mixedPlan(), true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY(object.value(QLatin1String("dryRun")).toBool());
    QCOMPARE(lineOf(object, 0).value(QLatin1String("would")).toString(), QStringLiteral("run"));
    QCOMPARE(lineOf(object, 1).value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(lineOf(object, 1).value(QLatin1String("torrents")).toArray().size(), 1);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Would ask once, for 1 remove."));
    QCOMPARE(object.value(QLatin1String("torrents")).toInt(), 2);
    QVERIFY(!m_app->agentAsk()->isOpen());

    m_app->setAgentRemove(QStringLiteral("off"));
    object = run(*m_service, planJson(mixedPlan(), true));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY(messageOf(object).startsWith(QStringLiteral("1 line off: nothing would run.")));
    QCOMPARE(lineOf(object, 1).value(QLatin1String("would")).toString(), QStringLiteral("off"));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
    QCOMPARE(sent("/api/v2/torrents/export"), 0);
    QCOMPARE(sent("/api/v2/torrents/delete"), 0);
}

// A plan that doesn't read is usage; the app's own keys never come from the bus.
void TestAppAgentPlan::usageFromTheBus()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    QJsonObject object = run(*m_service, planJson(QStringLiteral(R"({"lines":[]})")));
    QCOMPARE(codeOf(object), QStringLiteral("usage"));
    object = run(*m_service,
                 QStringLiteral(R"({"action":"recheck","torrents":["%1"],"probe":true})")
                     .arg(kSingle.left(8)));
    QCOMPARE(codeOf(object), QStringLiteral("usage"));
    object = run(*m_service,
                 QStringLiteral(R"({"action":"recheck","torrents":["%1"],"inPlan":true})")
                     .arg(kSingle.left(8)));
    QCOMPARE(codeOf(object), QStringLiteral("usage"));
    object = run(
        *m_service,
        QStringLiteral(R"({"plan":"{\"lines\":[{\"action\":\"pause\"}]}","action":"recheck"})"));
    QCOMPARE(codeOf(object), QStringLiteral("usage"));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
}

namespace {

/// The longest the event loop went without turning while it lives (#323): a 5 ms timer that
/// notes the widest gap between two of its turns, on tests/OwnClock.hpp's clock, so a loaded
/// machine's wait for a CPU is not read as a stall (#355) while a freeze still is.
class LoopWatch
{
public:
    LoopWatch()
    {
        m_timer.setInterval(5);
        QObject::connect(&m_timer, &QTimer::timeout, [this]() {
            const double now = ownclock::nowMs();
            m_longest = std::max(m_longest, qint64(now - m_last));
            m_last = now;
        });
        m_last = ownclock::nowMs();
        m_timer.start();
    }
    qint64 longest() const { return m_longest; }
    void reset()
    {
        m_longest = 0;
        m_last = ownclock::nowMs();
    }

private:
    QTimer m_timer;
    double m_last = 0;
    qint64 m_longest = 0;
};

QtMessageHandler g_previous = nullptr;

/// The plan's journal, a line per torrent, kept out of the test's output.
void quietJournal(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtInfoMsg && message.startsWith(QLatin1String("agent: ")))
        return;
    g_previous(type, context, message);
}

} // namespace

// #323: the issue's plan, 1,370 rechecks in three lines (264 + 338 + 768) on a library of
// 3,500, is checked, asked, run and then polled with every torrent in it changed, and the
// loop never stalls past kStall.
void TestAppAgentPlan::bigPlanKeepsTheWindowAnswering()
{
    constexpr int kCount = 3500;
    constexpr int kPlan = 1370;
    constexpr qint64 kStall = 200; // ms, the issue's limit: generous for a Debug build on CI
    QStringList hashes;
    for (int i = 0; i < kCount; ++i) {
        const QString hash = QString::fromLatin1(
            QCryptographicHash::hash(QByteArray::number(i), QCryptographicHash::Sha1).toHex());
        hashes << hash;
        Item item;
        item.name = QStringLiteral("Torrent %1").arg(i);
        item.state = QStringLiteral("stalledUP");
        item.savePath = m_qbt.savePath;
        item.files = {{item.name, 1000}};
        m_qbt.items.insert(hash, item);
    }
    start(true, kCount + 2);
    m_app->setAgentFixes(QStringLiteral("ask"));
    QJsonArray lines;
    for (const auto &[from, to] : {std::pair{0, 264}, std::pair{264, 602}, std::pair{602, kPlan}}) {
        QJsonArray torrents;
        for (int i = from; i < to; ++i)
            torrents.append(hashes.at(i).left(12));
        lines.append(QJsonObject{{QStringLiteral("action"), QStringLiteral("recheck")},
                                 {QStringLiteral("torrents"), torrents}});
    }
    const QString plan =
        QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("lines"), lines}})
                              .toJson(QJsonDocument::Compact));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();

    g_previous = qInstallMessageHandler(quietJournal);
    LoopWatch watch;
    QElapsedTimer clock;
    clock.start();
    const auto pending = begin(*m_service, planJson(plan));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 30000);
    const qint64 asked = clock.restart();
    const qint64 askStall = watch.longest();

    QVariantList ticks;
    const QVariantList groups = ask->request().value(QStringLiteral("groups")).toList();
    for (const QVariant &group : groups)
        for (const QVariant &row : group.toMap().value(QStringLiteral("rows")).toList())
            ticks << row.toMap().value(QStringLiteral("key"));
    QCOMPARE(ticks.size(), kPlan);
    watch.reset();
    clock.restart();
    ask->allow(ticks);
    QTRY_VERIFY_WITH_TIMEOUT(pending->replies > 0, 30000);
    const qint64 ran = clock.restart();
    const qint64 runStall = watch.longest();
    watch.reset();

    // The polls after it: every torrent in the plan checking, then seeding again.
    int syncs = 0;
    const auto counting = connect(
        m_app->engine(), &omaseed::core::SyncEngine::synced, this, [&syncs](bool) { ++syncs; });
    QTRY_VERIFY_WITH_TIMEOUT(syncs >= 4, 10000);
    disconnect(counting);
    const omaseed::core::TorrentModel *model = m_app->engine()->torrents();
    QCOMPARE(model->torrent(hashes.at(kPlan - 1)).status.word, QStringLiteral("stalledUP"));
    const qint64 syncStall = watch.longest();
    qInstallMessageHandler(g_previous);

    qInfo("#323: check and ask %lld ms (longest stall %lld ms), run %lld ms (%lld ms), polls "
          "after (%lld ms)",
          asked,
          askStall,
          ran,
          runStall,
          syncStall);
    const QJsonObject object = QJsonDocument::fromJson(pending->json.toUtf8()).object();
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Done: 1370 of 1370 · 1370 rechecking · by an agent"));
    QCOMPARE(sent("/api/v2/torrents/recheck"), 3);
    QVERIFY2(askStall < kStall, qPrintable(QString::number(askStall)));
    QVERIFY2(runStall < kStall, qPrintable(QString::number(runStall)));
    QVERIFY2(syncStall < kStall, qPrintable(QString::number(syncStall)));
}

// #319: a delete line with a box left unticked says the bytes of what it deleted, not of the
// line as checked before the ask.
void TestAppAgentPlan::deleteCountsOnlyWhatRan()
{
    const QString third = QString(40, QLatin1Char('c'));
    Item item;
    item.name = QStringLiteral("Third.bin");
    item.state = QStringLiteral("stalledUP");
    item.savePath = m_qbt.savePath;
    item.files = {{QStringLiteral("Third.bin"), 70000}};
    m_qbt.items.insert(third, item);
    for (Item &each : m_qbt.items)
        each.state = QStringLiteral("stalledUP");
    // On disk, so what the delete frees is the files' size (C56 RF3).
    for (const QString &name : {QStringLiteral("Unicode Pack/a.txt"),
                                QStringLiteral("Unicode Pack/b.txt"),
                                QStringLiteral("Third.bin")})
        QVERIFY(writeFile(m_qbt.savePath + QLatin1Char('/') + name,
                          name.endsWith(QLatin1String("a.txt"))   ? 2000
                          : name.endsWith(QLatin1String("b.txt")) ? 2226
                                                                  : 70000));
    start(true, 3);
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QString plan =
        QStringLiteral(R"({"lines":[{"action":"delete","torrents":["%1","%2","%3"]}]})")
            .arg(kSingle.left(8), kPack.left(8), third.left(8));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, planJson(plan));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    ask->allow({QStringLiteral("0:") + kPack, QStringLiteral("0:") + third});
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    const QJsonObject line = lineOf(object, 0);
    QCOMPARE(line.value(QLatin1String("done")).toArray().size(), 2);
    QCOMPARE(line.value(QLatin1String("unticked")).toArray().size(), 1);
    QVERIFY2(line.value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral("with their files, %1")
                               .arg(omaseed::core::Format::size(2000 + 2226 + 70000))),
             qPrintable(line.value(QLatin1String("outcome")).toString()));
    QCOMPARE(sent("/api/v2/torrents/delete"), 1);
    QVERIFY(m_qbt.items.contains(kSingle));
}

// C56 RF4 (#345): a plan's remove line takes one of a cross-seeded pair and leaves the files to
// the other; with a delete line on the other too, the sharer doesn't stay and the remove is
// refused.
void TestAppAgentPlan::crossSeededRemoveLine()
{
    const QString twin = QString(40, QLatin1Char('d'));
    Item item = m_qbt.items.value(kSingle);
    item.fixture.clear();
    m_qbt.items.insert(twin, item);
    for (Item &each : m_qbt.items)
        each.state = QStringLiteral("stalledUP");
    const QString file = m_qbt.savePath + QStringLiteral("/Single.bin");
    QVERIFY(writeFile(file, 50000));
    start(true, 3);
    m_app->setAgentRemove(QStringLiteral("ask"));
    m_app->setAgentDelete(QStringLiteral("ask"));

    const QString both = QStringLiteral(R"({"lines":[{"action":"remove","torrents":["%1"]},)"
                                        R"({"action":"delete","torrents":["%2"]}]})")
                             .arg(kSingle.left(8), twin.left(8));
    QJsonObject object = run(*m_service, planJson(both, true));
    QCOMPARE(lineOf(object, 0).value(QLatin1String("would")).toString(), QStringLiteral("refused"));
    QCOMPARE(lineOf(object, 0)
                 .value(QLatin1String("error"))
                 .toObject()
                 .value(QLatin1String("code"))
                 .toString(),
             QStringLiteral("not-removable"));

    const QString plan =
        QStringLiteral(R"({"lines":[{"action":"remove","torrents":["%1"]}]})").arg(kSingle.left(8));
    object = run(*m_service, planJson(plan, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(lineOf(object, 0).value(QLatin1String("would")).toString(), QStringLiteral("ask"));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, planJson(plan));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^removed: .* kept for 30")));
    ask->allow({QStringLiteral("0:") + kSingle});
    object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    const QJsonObject done =
        lineOf(object, 0).value(QLatin1String("done")).toArray().first().toObject();
    QCOMPARE(done.value(QLatin1String("hash")).toString(), kSingle);
    QCOMPARE(done.value(QLatin1String("keptFor"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("hash"))
                 .toString(),
             twin);
    QCOMPARE(m_qbt.deleteFiles, QStringList{QStringLiteral("false")});
    QVERIFY(m_qbt.items.contains(twin));
    QCOMPARE(QFileInfo(file).size(), 50000);
}

// #389: a line that points a torrent at files (a locate, or a move onto the copy there) and one
// that takes them from under it (a delete, a move of the torrent they are of) don't go in one
// plan, by text or by where the folder really is: the taking line is refused at the check.
void TestAppAgentPlan::aLineThatPointsAtTheFilesRefusesTheirDelete_data()
{
    QTest::addColumn<QString>("lines"); // X and Y the torrents, D Y's folder, A a link to it
    QTest::addColumn<bool>("missing");  // X's files are missing, else it has a copy of its own
    QTest::addColumn<int>("refused");
    QTest::addColumn<QString>("code");
    const QString shares = QStringLiteral("shares-files");
    QTest::newRow("locate, then delete")
        << QStringLiteral(R"({"action":"locate","torrents":["X"],"to":"D"},)"
                          R"({"action":"delete","torrents":["Y"]})")
        << true << 1 << shares;
    QTest::newRow("locate by a link, then delete")
        << QStringLiteral(R"({"action":"locate","torrents":["X"],"to":"A"},)"
                          R"({"action":"delete","torrents":["Y"]})")
        << true << 1 << shares;
    QTest::newRow("locate by another spelling, then delete")
        << QStringLiteral(R"({"action":"locate","torrents":["X"],"to":"S"},)"
                          R"({"action":"delete","torrents":["Y"]})")
        << true << 1 << shares;
    QTest::newRow("delete, then locate")
        << QStringLiteral(R"({"action":"delete","torrents":["Y"]},)"
                          R"({"action":"locate","torrents":["X"],"to":"D"})")
        << true << 0 << shares;
    QTest::newRow("locate, then delete the located")
        << QStringLiteral(R"({"action":"locate","torrents":["X"],"to":"D"},)"
                          R"({"action":"delete","torrents":["X"]})")
        << true << 1 << shares;
    QTest::newRow("move onto the copy, then delete")
        << QStringLiteral(R"({"action":"move","torrents":["X"],"to":"D"},)"
                          R"({"action":"delete","torrents":["Y"]})")
        << false << 1 << shares;
    QTest::newRow("locate, then move away")
        << QStringLiteral(R"({"action":"locate","torrents":["X"],"to":"D"},)"
                          R"({"action":"move","torrents":["Y"],"to":"E"})")
        << true << 1 << QStringLiteral("splits-shared");
}

void TestAppAgentPlan::aLineThatPointsAtTheFilesRefusesTheirDelete()
{
    QFETCH(QString, lines);
    QFETCH(bool, missing);
    QFETCH(int, refused);
    QFETCH(QString, code);
    const QString twin = QString(40, QLatin1Char('d'));
    const QString there = path(QStringLiteral("other"));
    const QString alias = path(QStringLiteral("alias"));
    Item item = m_qbt.items.value(kSingle);
    item.name = QStringLiteral("Single.bin");
    item.state = QStringLiteral("stalledUP");
    item.savePath = there;
    m_qbt.items.insert(twin, item);
    QVERIFY(writeFile(there + QStringLiteral("/Single.bin"), 50000));
    QVERIFY(QFile::link(there, alias));
    QVERIFY(QDir().mkpath(path(QStringLiteral("empty"))));
    if (!missing) {
        m_qbt.items[kSingle].state = QStringLiteral("stalledUP");
        QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Single.bin"), 50000));
    }
    start(true, 3);
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentMoves(QStringLiteral("ask"));
    m_app->setAgentDelete(QStringLiteral("ask"));

    lines.replace(QStringLiteral("\"X\""), QStringLiteral("\"%1\"").arg(kSingle.left(8)))
        .replace(QStringLiteral("\"Y\""), QStringLiteral("\"%1\"").arg(twin.left(8)))
        .replace(QStringLiteral("\"D\""), QStringLiteral("\"%1\"").arg(there))
        .replace(QStringLiteral("\"A\""), QStringLiteral("\"%1\"").arg(alias))
        .replace(QStringLiteral("\"S\""), QStringLiteral("\"%1/../other\"").arg(there))
        .replace(QStringLiteral("\"E\""),
                 QStringLiteral("\"%1\"").arg(path(QStringLiteral("empty"))));
    const QJsonObject object =
        run(*m_service, planJson(QStringLiteral(R"({"lines":[%1]})").arg(lines), true));
    QCOMPARE(codeOf(object), code);
    QCOMPARE(lineOf(object, refused).value(QLatin1String("would")).toString(),
             QStringLiteral("refused"));
    QVERIFY(lineOf(object, 1 - refused).value(QLatin1String("would")).toString() !=
            QLatin1String("refused"));
    const QJsonArray torrents = lineOf(object, refused).value(QLatin1String("torrents")).toArray();
    QCOMPARE(torrents.size(), 1);
    QCOMPARE(torrents.first().toObject().value(QLatin1String("code")).toString(), code);
}

// #389: the same lines on torrents that never meet pass, and so does a move onto the folder a
// delete before it frees.
void TestAppAgentPlan::aLineThatPointsElsewhereRefusesNothing()
{
    const QString there = path(QStringLiteral("other"));
    const QString twin = QString(40, QLatin1Char('d'));
    Item item = m_qbt.items.value(kSingle);
    item.state = QStringLiteral("stalledUP");
    item.savePath = path(QStringLiteral("third"));
    m_qbt.items.insert(twin, item);
    m_qbt.items[kPack].state = QStringLiteral("stalledUP");
    QVERIFY(writeFile(there + QStringLiteral("/Single.bin"), 50000));
    QVERIFY(writeFile(item.savePath + QStringLiteral("/Single.bin"), 50000));
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/a.txt"), 2000));
    QVERIFY(writeFile(m_qbt.savePath + QStringLiteral("/Unicode Pack/b.txt"), 2226));
    start(true, 3);
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentMoves(QStringLiteral("ask"));
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QString plan =
        QStringLiteral(R"({"lines":[{"action":"locate","torrents":["%1"],"to":"%4"},)"
                       R"({"action":"delete","torrents":["%2"]},)"
                       R"({"action":"move","torrents":["%3"],"to":"%5"}]})")
            .arg(kSingle.left(8), twin.left(8), kPack.left(8), there, item.savePath);
    const QJsonObject object = run(*m_service, planJson(plan, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
}

// #389: a delete's guard never reads a library from before the plan's locate. Its files come to
// where the locate points only after the check, so only the guard at its turn can tell.
void TestAppAgentPlan::aDeleteWaitsToSeeWhereALocatePointed()
{
    using namespace std::chrono_literals;
    const QString twin = QString(40, QLatin1Char('d'));
    const QString there = path(QStringLiteral("other"));
    const QString before = path(QStringLiteral("before"));
    Item item = m_qbt.items.value(kSingle);
    item.state = QStringLiteral("stalledUP");
    item.savePath = before;
    m_qbt.items.insert(twin, item);
    QVERIFY(writeFile(before + QStringLiteral("/Single.bin"), 50000));
    QVERIFY(writeFile(there + QStringLiteral("/Single.bin"), 50000));
    start(true, 3);
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentDelete(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(
        *m_service,
        planJson(QStringLiteral(R"({"lines":[{"action":"locate","torrents":["%1"],"to":"%2"},)"
                                R"({"action":"delete","torrents":["%3"]}]})")
                     .arg(kSingle.left(8), there, twin.left(8))));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    m_qbt.items[twin].savePath = there;
    QTRY_COMPARE(m_app->engine()->torrents()->torrent(twin).savePath, there);
    m_app->engine()->setIntervals(60s, 60s, 60s, 60s); // no poll of its own from here
    QTest::qWait(300);
    ask->allow({QStringLiteral("1:") + twin});
    const QJsonObject object = finish(pending);
    QCOMPARE(lineOf(object, 0).value(QLatin1String("done")).toArray().size(), 1);
    QVERIFY2(m_qbt.items.contains(twin), "the files the locate pointed at were deleted");
    QCOMPARE(m_qbt.deleteFiles, QStringList());
    const QJsonArray failed = lineOf(object, 1).value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QLatin1String("code")).toString(),
             QStringLiteral("shares-files"));
}

void TestAppAgentPlan::aFolderSpelledAnotherWayIsSeen_data()
{
    QTest::addColumn<QString>("spelled"); // under the home of the test
    QTest::newRow("two slashes") << QStringLiteral("/other");
    QTest::newRow("up and down again") << QStringLiteral("lib/../other");
    QTest::newRow("a slash at its end") << QStringLiteral("other/");
}

// #389: the server says the folder its own way, and the lines after the locate go on.
void TestAppAgentPlan::aFolderSpelledAnotherWayIsSeen()
{
    QFETCH(QString, spelled);
    const QString twin = QString(40, QLatin1Char('d'));
    const QString before = path(QStringLiteral("before"));
    Item item = m_qbt.items.value(kSingle);
    item.state = QStringLiteral("stalledUP");
    item.savePath = before;
    m_qbt.items.insert(twin, item);
    QVERIFY(writeFile(before + QStringLiteral("/Single.bin"), 50000));
    QVERIFY(writeFile(path(QStringLiteral("other/Single.bin")), 50000));
    start(true, 3);
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentDelete(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(
        *m_service,
        planJson(QStringLiteral(R"({"lines":[{"action":"locate","torrents":["%1"],"to":"%2"},)"
                                R"({"action":"delete","torrents":["%3"]}]})")
                     .arg(kSingle.left(8), path(spelled), twin.left(8))));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    ask->allow({QStringLiteral("1:") + twin});
    const QJsonObject object = finish(pending);
    QCOMPARE(lineOf(object, 0).value(QLatin1String("done")).toArray().size(), 1);
    QCOMPARE(lineOf(object, 1).value(QLatin1String("done")).toArray().size(), 1);
}

/// kSingle, moved by omaseed from `from` to the library and landed there, a copy of its file still
/// at `from`; `*id` is that move's.
void TestAppAgentPlan::startWithALandedMove(const QString &from, QString *id)
{
    const QString old = from + QStringLiteral("/Single.bin");
    m_qbt.items[kSingle].state = QStringLiteral("stalledUP");
    m_qbt.items[kSingle].savePath = from;
    QVERIFY(writeFile(old, 50000));
    start(true, int(m_qbt.items.size()));
    omaseed::app::MoveController *move = m_app->move();
    QVERIFY(move->startSelection({kSingle}, m_qbt.savePath, QStringLiteral("oneFolder")));
    QTRY_VERIFY_WITH_TIMEOUT(!move->history().isEmpty(), 8000);
    QVERIFY(QFile::copy(old, m_qbt.savePath + QStringLiteral("/Single.bin")));
    QTRY_COMPARE(m_app->engine()->torrents()->torrent(kSingle).savePath, m_qbt.savePath);
    *id = move->history().newest()->id;
}

void TestAppAgentPlan::aMoveBackAndAMoveMeetOnOneFile_data()
{
    QTest::addColumn<bool>("backFirst");
    QTest::newRow("move back, then move") << true;
    QTest::newRow("move, then move back") << false;
}

// #417: a move back lands its torrent's files as a move does. Two of a plan that would land on one
// file are refused together, whichever line is the move back (C56 RF5).
void TestAppAgentPlan::aMoveBackAndAMoveMeetOnOneFile()
{
    QFETCH(bool, backFirst);
    const QString other = QString(40, QLatin1Char('d'));
    const QString there = path(QStringLiteral("other"));
    const QString before = path(QStringLiteral("before"));
    Item item = m_qbt.items.value(kSingle);
    item.state = QStringLiteral("stalledUP");
    item.savePath = before;
    m_qbt.items.insert(other, item);
    QVERIFY(writeFile(before + QStringLiteral("/Single.bin"), 50000));
    QString id;
    startWithALandedMove(there, &id);
    QVERIFY(!id.isEmpty());
    QVERIFY(QFile::remove(there + QStringLiteral("/Single.bin"))); // nothing there yet
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString back = QStringLiteral(R"({"action":"move-back","move":"%1"})").arg(id);
    const QString move = QStringLiteral(R"({"action":"move","torrents":["%1"],"to":"%2"})")
                             .arg(other.left(8), there);
    const QJsonObject object =
        run(*m_service,
            planJson(QStringLiteral(R"({"lines":[%1,%2]})")
                         .arg(backFirst ? back : move, backFirst ? move : back),
                     true));
    QVERIFY2(codeOf(object) == QLatin1String("lands-on-same-file"), qPrintable(messageOf(object)));
    for (int line : {0, 1}) {
        const QJsonObject torrent =
            lineOf(object, line).value(QLatin1String("torrents")).toArray().first().toObject();
        QCOMPARE(lineOf(object, line).value(QLatin1String("would")).toString(),
                 QStringLiteral("refused"));
        QCOMPARE(torrent.value(QLatin1String("code")).toString(),
                 QStringLiteral("lands-on-same-file"));
        QCOMPARE(torrent.value(QLatin1String("path")).toString(),
                 there + QStringLiteral("/Single.bin"));
    }
}

void TestAppAgentPlan::aMoveBackPointsAtTheFilesToo_data()
{
    QTest::addColumn<QString>("lines"); // M the move back of X, Y in X's old folder
    QTest::addColumn<int>("refused");   // the line, -1 for none
    QTest::addColumn<QString>("code");
    const QString back = QStringLiteral(R"({"action":"move-back","move":"M"})");
    const QString shares = QStringLiteral("shares-files");
    QTest::newRow("move back, then delete")
        << back + QStringLiteral(R"(,{"action":"delete","torrents":["Y"]})") << 1 << shares;
    QTest::newRow("move back, then delete the moved")
        << back + QStringLiteral(R"(,{"action":"delete","torrents":["X"]})") << 1 << shares;
    QTest::newRow("move back, then move away")
        << back + QStringLiteral(R"(,{"action":"move","torrents":["Y"],"to":"E"})") << 1
        << QStringLiteral("splits-shared");
    // Its files go first: the move back finds the folder free and moves its own.
    QTest::newRow("delete, then move back")
        << QStringLiteral(R"({"action":"delete","torrents":["Y"]},)") + back << -1 << QString();
}

// #401: a move back points a torrent at its old folder as a move does: a line after it that takes
// the files there from under it is refused at the check.
void TestAppAgentPlan::aMoveBackPointsAtTheFilesToo()
{
    QFETCH(QString, lines);
    QFETCH(int, refused);
    QFETCH(QString, code);
    const QString twin = QString(40, QLatin1Char('d'));
    const QString there = path(QStringLiteral("other"));
    QVERIFY(QDir().mkpath(path(QStringLiteral("empty"))));
    QString id;
    startWithALandedMove(there, &id);
    QVERIFY(!id.isEmpty());
    Item item = m_qbt.items.value(kSingle);
    item.savePath = there;
    m_qbt.items.insert(twin, item);
    QTRY_COMPARE(m_app->engine()->torrents()->count(), 3);
    m_app->setAgentMoves(QStringLiteral("ask"));
    m_app->setAgentDelete(QStringLiteral("ask"));

    lines.replace(QStringLiteral("\"M\""), QStringLiteral("\"%1\"").arg(id))
        .replace(QStringLiteral("\"X\""), QStringLiteral("\"%1\"").arg(kSingle.left(8)))
        .replace(QStringLiteral("\"Y\""), QStringLiteral("\"%1\"").arg(twin.left(8)))
        .replace(QStringLiteral("\"E\""),
                 QStringLiteral("\"%1\"").arg(path(QStringLiteral("empty"))));
    const QJsonObject object =
        run(*m_service, planJson(QStringLiteral(R"({"lines":[%1]})").arg(lines), true));
    QVERIFY2(codeOf(object) == code, qPrintable(messageOf(object)));
    const int back = refused < 0 ? 1 : 0;
    QCOMPARE(lineOf(object, back).value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    // The dry run says where each goes back to.
    const QJsonArray going = lineOf(object, back).value(QLatin1String("torrents")).toArray();
    QCOMPARE(going.size(), 1);
    QCOMPARE(going.first().toObject().value(QLatin1String("to")).toString(), there);
    if (refused < 0) {
        QCOMPARE(lineOf(object, 0).value(QLatin1String("would")).toString(), QStringLiteral("ask"));
        return;
    }
    QCOMPARE(lineOf(object, refused).value(QLatin1String("would")).toString(),
             QStringLiteral("refused"));
    const QJsonArray torrents = lineOf(object, refused).value(QLatin1String("torrents")).toArray();
    QCOMPARE(torrents.size(), 1);
    QCOMPARE(torrents.first().toObject().value(QLatin1String("code")).toString(), code);
    if (code == QLatin1String("shares-files"))
        QVERIFY2(messageOf(object).contains(
                     QStringLiteral("once line 1 (move-back to %1) has run").arg(there)),
                 qPrintable(messageOf(object)));
}

// #417 (C96 MB1): a locate that points a torrent at files, and a move back that would take them
// from under it: the move back is refused at the check, wherever it stands in the plan, naming it.
void TestAppAgentPlan::aMoveBackFromUnderALocateIsRefused()
{
    const QString other = QString(40, QLatin1Char('d'));
    const QString there = path(QStringLiteral("other"));
    Item item = m_qbt.items.value(kSingle); // its files are missing
    item.savePath = path(QStringLiteral("before"));
    m_qbt.items.insert(other, item);
    QString id;
    startWithALandedMove(there, &id);
    QVERIFY(!id.isEmpty());
    QVERIFY(QFile::remove(there + QStringLiteral("/Single.bin"))); // free to go back to
    m_app->setAgentFixes(QStringLiteral("allow"));
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString back = QStringLiteral(R"({"action":"move-back","move":"%1"})").arg(id);
    const QString locate = QStringLiteral(R"({"action":"locate","torrents":["%1"],"to":"%2"})")
                               .arg(other.left(8), m_qbt.savePath);
    for (int at : {0, 1}) {
        const QJsonObject object =
            run(*m_service,
                planJson(QStringLiteral(R"({"lines":[%1,%2]})")
                             .arg(at == 0 ? back : locate, at == 0 ? locate : back),
                         true));
        QVERIFY2(codeOf(object) == QLatin1String("splits-shared"), qPrintable(messageOf(object)));
        QCOMPARE(lineOf(object, 1 - at).value(QLatin1String("would")).toString(),
                 QStringLiteral("run"));
        const QJsonObject torrent =
            lineOf(object, at).value(QLatin1String("torrents")).toArray().first().toObject();
        QCOMPARE(torrent.value(QLatin1String("hash")).toString(), kSingle);
        QCOMPARE(torrent.value(QLatin1String("to")).toString(), there);
        QCOMPARE(torrent.value(QLatin1String("message")).toString(),
                 QStringLiteral("Single.bin would go to %1 and its files with it, from under "
                                "Single.bin (staying in %2)")
                     .arg(there, m_qbt.savePath));
    }
}

void TestAppAgentPlan::aDeleteKnowsWhereAMoveBackWent_data()
{
    QTest::addColumn<bool>("backFirst");
    QTest::newRow("move back, then delete") << true;
    QTest::newRow("delete, then move back") << false;
}

// #401: a delete at its turn counts a move back that ran before it, started or waiting its turn,
// though the server doesn't say its folder yet. The delete's files come to that folder only after
// the check, so only the guard at its turn can tell.
void TestAppAgentPlan::aDeleteKnowsWhereAMoveBackWent()
{
    using namespace std::chrono_literals;
    QFETCH(bool, backFirst);
    const QString twin = QString(40, QLatin1Char('d'));
    const QString there = path(QStringLiteral("other"));
    const QString before = path(QStringLiteral("before"));
    Item item = m_qbt.items.value(kSingle);
    item.state = QStringLiteral("stalledUP");
    item.savePath = before;
    m_qbt.items.insert(twin, item);
    QVERIFY(writeFile(before + QStringLiteral("/Single.bin"), 50000));
    QString id;
    startWithALandedMove(there, &id);
    QVERIFY(!id.isEmpty());
    m_app->setAgentMoves(QStringLiteral("ask"));
    m_app->setAgentDelete(QStringLiteral("ask"));
    const QString back = QStringLiteral(R"({"action":"move-back","move":"%1"})").arg(id);
    const QString gone =
        QStringLiteral(R"({"action":"delete","torrents":["%1"]})").arg(twin.left(8));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending =
        begin(*m_service,
              planJson(QStringLiteral(R"({"lines":[%1,%2]})")
                           .arg(backFirst ? back : gone, backFirst ? gone : back)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    m_qbt.items[twin].savePath = there;
    QTRY_COMPARE(m_app->engine()->torrents()->torrent(twin).savePath, there);
    m_app->engine()->setIntervals(60s, 60s, 60s, 60s); // no poll of its own from here
    QTest::qWait(300);
    // The copy at `there` is a row of its own, the delete's too.
    QVariantList ticks;
    for (const QVariant &group : ask->request().value(QStringLiteral("groups")).toList())
        for (const QVariant &row : group.toMap().value(QStringLiteral("rows")).toList())
            ticks << row.toMap().value(QStringLiteral("key"));
    ask->allow(ticks);
    const QJsonObject object = finish(pending);
    QCOMPARE(lineOf(object, backFirst ? 0 : 1).value(QLatin1String("done")).toArray().size(), 1);
    QVERIFY(m_qbt.items.contains(kSingle));
    QVERIFY(QFile::exists(m_qbt.savePath + QStringLiteral("/Single.bin")));
    if (!backFirst) {
        QCOMPARE(lineOf(object, 0).value(QLatin1String("done")).toArray().size(), 1);
        QVERIFY(!m_qbt.items.contains(twin));
        return;
    }
    QVERIFY2(m_qbt.items.contains(twin), "the files the move back went to were deleted");
    QCOMPARE(m_qbt.deleteFiles, QStringList());
    const QJsonArray failed = lineOf(object, 1).value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QLatin1String("code")).toString(),
             QStringLiteral("shares-files"));
}

QTEST_GUILESS_MAIN(TestAppAgentPlan)
#include "tst_app_agentplan.moc"
