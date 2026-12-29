// #294 (DECISIONS C50 GT2, C45 V15, V17): `omaseed do locate <hash…> --to FOLDER`, the app's
// side, against a stand-in qBittorrent whose save paths are a temporary folder this machine
// sees: every file found → set location (nothing moved) and a recheck, automatic management's
// going off said; a short find → not-found with found and files, nothing sent; a torrent whose
// files aren't missing refused; qBittorrent's incomplete folder refused (PLAN Q10); the ask
// showing the folder and the find; a path map rewriting FOLDER, and a FOLDER it doesn't cover
// refused; a dry run sending nothing.

#include "core/ActionOutcome.hpp"
#include "core/GlobalState.hpp"
#include "core/PauseHold.hpp"
#include "core/Server.hpp"
#include "core/ServerStore.hpp"
#include "core/StateFile.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/MoveController.hpp"
#include "ui/i18n/Translations.hpp"

#include "FakeHttp.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <chrono>
#include <memory>
#include <utility>

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::AgentService;
using omaseed::app::App;

namespace {

const QString kLantern = QStringLiteral("71ad02bc") + QString(32, QLatin1Char('a'));
const QString kHarbour = QStringLiteral("e50f9a13") + QString(32, QLatin1Char('b'));
constexpr qint64 kFileSize = 4096;

/// One torrent as the stand-in keeps it.
struct Item
{
    QString name;
    QString state = QStringLiteral("missingFiles");
    QString savePath; ///< as the server says it
    QString downloadPath;
    double progress = 1.0;
    bool autoTmm = false;
    QStringList files;     ///< relative to the save path
    double reads = 1.0;    ///< what a check of its files reads
    int checks = 0;        ///< the polls its check still takes, -1 for ever
    bool completed = true; ///< it was whole once (completion_on)
    // What a recheck of a stopped one does (research/415-point-in-error, `asked`): it runs for the
    // check, and is stopped again at its end, but not by an error in it.
    bool stopAfter = false;
    bool unreadable = false; ///< its check ends in error
    double slow = 0;         ///< its check reads this much more at each poll, and doesn't end
};

/// Just enough qBittorrent 5 for a locate: two torrents, their files, set location (recorded,
/// moving nothing: the files are already where it points) and recheck.
struct Qbt
{
    QString savePath;             ///< the default save path, as the server says it
    QString localSavePath;        ///< the same folder on this machine (its free space)
    bool unfinishedNames = false; ///< "Append .!qB to unfinished files"
    QHash<QString, Item> items;
    QStringList stopped; ///< the ones that are stopped
    QStringList unread;  ///< ran with less than its files whole, after a check
    bool refusesLocation = false;

    // The stop, the check and the start as measured (research/415-point-in-error).
    void settle(const QString &hash)
    {
        Item &item = items[hash];
        const bool isStopped = stopped.contains(hash);
        item.state = (isStopped ? QStringLiteral("stopped") : QStringLiteral("stalled")) +
                     (item.progress >= 1 ? QStringLiteral("UP") : QStringLiteral("DL"));
        if (!isStopped && item.progress < 1)
            unread << hash;
    }
    void act(const QString &word, const QString &hash)
    {
        Item &item = items[hash];
        const bool failed =
            item.state == QLatin1String("error") || item.state == QLatin1String("missingFiles");
        if (word == QLatin1String("stop")) {
            if (!stopped.contains(hash))
                stopped << hash;
            item.checks = 0; // cut, it says less than 100 % (research/415-point-in-error, `cut`)
            item.stopAfter = false;
            if (!failed)
                settle(hash);
        } else if (word == QLatin1String("start")) {
            if (item.checks > 0)
                return; // lost during a stopped one's check
            stopped.removeAll(hash);
            item.checks = item.checks < 0 ? 1 : 0; // it ends the check of one in error
            if (item.checks == 0)
                settle(hash);
        } else if (word == QLatin1String("recheck")) {
            const bool ends = item.state != QLatin1String("error") || stopped.contains(hash);
            item.checks = ends ? 2 : -1;
            item.stopAfter = stopped.removeAll(hash) > 0 || item.stopAfter;
            item.state = QStringLiteral("checkingUP");
            item.progress = 0;
        }
    }
    void poll()
    {
        for (auto it = items.begin(); it != items.end(); ++it) {
            if (it->checks <= 0)
                continue;
            if (it->slow > 0) {
                it->progress += it->slow;
                continue;
            }
            it->progress = it->reads * 0.95;
            if (--it->checks > 0)
                continue;
            if (it->unreadable) {
                it->state = QStringLiteral("error");
                it->progress = 0;
                continue;
            }
            if (std::exchange(it->stopAfter, false))
                stopped << it.key();
            it->progress = it->reads;
            settle(it.key());
        }
    }

    QByteArray answer(const Recorded &request)
    {
        const QByteArray target = request.target;
        if (target.startsWith("/api/v2/app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (target.startsWith("/api/v2/app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (target.startsWith("/api/v2/app/preferences"))
            return httpResponse(200,
                                "OK",
                                QJsonDocument(QJsonObject{{QStringLiteral("save_path"), savePath},
                                                          {QStringLiteral("incomplete_files_ext"),
                                                           unfinishedNames}})
                                    .toJson());
        for (const char *word : {"stop", "start", "recheck"}) {
            if (target == QByteArray("/api/v2/torrents/") + word) {
                const QUrlQuery form(QString::fromUtf8(request.body));
                for (const QString &hash :
                     form.queryItemValue(QStringLiteral("hashes"), QUrl::FullyDecoded)
                         .split(QLatin1Char('|')))
                    act(QString::fromLatin1(word), hash);
                return httpResponse(200, "OK", "");
            }
        }
        if (target.startsWith("/api/v2/sync/maindata")) {
            // Whole for a new session only, as qBittorrent: a whole list says it started again.
            const bool whole = target.endsWith("rid=0") || !target.contains("rid=");
            poll();
            QJsonObject torrents;
            for (auto it = items.cbegin(); it != items.cend(); ++it) {
                const Item &item = it.value();
                const qint64 size = kFileSize * item.files.size();
                torrents.insert(
                    it.key(),
                    QJsonObject{{QStringLiteral("name"), item.name},
                                {QStringLiteral("state"), item.state},
                                {QStringLiteral("progress"), item.progress},
                                {QStringLiteral("size"), size},
                                {QStringLiteral("total_size"), size},
                                {QStringLiteral("save_path"), item.savePath},
                                {QStringLiteral("download_path"), item.downloadPath},
                                {QStringLiteral("auto_tmm"), item.autoTmm},
                                {QStringLiteral("content_path"),
                                 item.savePath + QLatin1Char('/') + item.name},
                                {QStringLiteral("completion_on"), item.completed ? 1700000500 : -1},
                                {QStringLiteral("added_on"), 1700000000}});
            }
            const QJsonObject body{
                {QStringLiteral("rid"), 1},
                {QStringLiteral("full_update"), whole},
                {QStringLiteral("server_state"),
                 QJsonObject{{QStringLiteral("connection_status"), QStringLiteral("connected")},
                             {QStringLiteral("free_space_on_disk"),
                              QStorageInfo(localSavePath).bytesAvailable()}}},
                {QStringLiteral("torrents"), torrents}};
            return httpResponse(200, "OK", QJsonDocument(body).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/files")) {
            const QString hash =
                QUrlQuery(QUrl(QString::fromUtf8(target)).query()).queryItemValue("hash");
            const Item item = items.value(hash);
            QJsonArray files;
            int index = 0;
            for (const QString &path : item.files)
                files.append(QJsonObject{{QStringLiteral("index"), index++},
                                         {QStringLiteral("name"), path},
                                         {QStringLiteral("size"), kFileSize},
                                         {QStringLiteral("progress"), item.progress},
                                         {QStringLiteral("priority"), 1}});
            return httpResponse(200, "OK", QJsonDocument(files).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/setLocation")) {
            if (refusesLocation)
                return httpResponse(409, "Conflict", "Cannot write to directory");
            const QUrlQuery form(QString::fromUtf8(request.body));
            const QString location =
                form.queryItemValue(QStringLiteral("location"), QUrl::FullyDecoded);
            for (const QString &hash :
                 form.queryItemValue(QStringLiteral("hashes")).split(QLatin1Char('|'))) {
                items[hash].savePath = location;
                items[hash].autoTmm = false;
            }
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/info")) {
            // qBittorrent's own test of the stop: the state says only "error".
            QJsonArray rows;
            if (target.contains("filter=stopped"))
                for (const QString &hash : stopped)
                    rows.append(QJsonObject{{QStringLiteral("hash"), hash}});
            if (target.contains("filter=running"))
                for (auto it = items.cbegin(); it != items.cend(); ++it)
                    if (!stopped.contains(it.key()))
                        rows.append(QJsonObject{{QStringLiteral("hash"), it.key()}});
            return httpResponse(200, "OK", QJsonDocument(rows).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/categories"))
            return httpResponse(200, "OK", "{}");
        if (target.startsWith("/api/v2/log/") || target.startsWith("/api/v2/torrents/tags"))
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

QString locateJson(const QString &hash, const QString &to, bool dryRun = false)
{
    QJsonObject object{{QStringLiteral("action"), QStringLiteral("locate")},
                       {QStringLiteral("torrents"), QJsonArray{hash.left(8)}},
                       {QStringLiteral("to"), to}};
    if (dryRun)
        object.insert(QStringLiteral("dryRun"), true);
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

bool writeFile(const QString &path, qint64 size = kFileSize)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QByteArray(size, 'x'));
    return true;
}

} // namespace

class TestAppAgentLocate : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void fixesOffIsNotAllowed();
    void foundRepointsAndRechecks();
    void itRunsOnlyOnceReadWhole_data();
    void itRunsOnlyOnceReadWhole();
    void aQuitBeforeTheStartIsMadeGood();
    void aPauseAndAResumeDontRunAShortOne_data();
    void aPauseAndAResumeDontRunAShortOne();
    void aRefusedFolderStartsOnlyWhatRan_data();
    void aRefusedFolderStartsOnlyWhatRan();
    void aStopThatARecheckHidHolds_data();
    void aStopThatARecheckHidHolds();
    void aStoppedOneBeingCheckedIsNotHeld();
    void aStopFromElsewhereDuringTheCheckHolds();
    void aRecheckPressedTooEarlyIsNoPersonsStop_data();
    void aRecheckPressedTooEarlyIsNoPersonsStop();
    void aStartedOneIsNoLongerKeptAsStopped();
    void aRemovedServersStoppedOnesAreSaid();
    void aRecheckAfterAMoveOutlivesAQuit();
    void aRecheckInErrorEnds_data();
    void aRecheckInErrorEnds();
    void noneFoundIsNotFound();
    void partialFindIsNotFound();
    void unfinishedNamesAreFound();
    void filesNotMissingIsRefused();
    void incompleteFolderIsRefused();
    void askShowsTheFolderAndTheFind();
    void dryRunSendsNothing();
    void oneFileIsSaidSingular();
    void pathMapRewritesTheFolder();

private:
    void start(bool viaEnv = true);
    /// The server saved, for start(false): what omaseed keeps of it outlives the App.
    void saveServer();
    int sent(const QByteArray &path) const;
    /// kLantern's slow check reads on.
    bool midCheck() const
    {
        const Item item = m_qbt.items.value(kLantern);
        return item.checks > 0 && item.progress > 0.03;
    }
    /// The stops, re-points, rechecks and starts sent, in order.
    QStringList asked() const;
    /// kLantern's story, "title | detail" each.
    QStringList story() const;
    QString path(const QString &rel) const { return m_home->path() + QLatin1Char('/') + rel; }

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentLocate::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
    QVERIFY(omaseed::i18n::installTranslations(QCoreApplication::instance())); // as main() does
}

void TestAppAgentLocate::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    QVERIFY(m_home->isValid());
    for (const char *name :
         {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
        qputenv(name, (m_home->path() + QLatin1Char('/') + QLatin1String(name)).toUtf8());
    for (const char *name : {"OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD"})
        qunsetenv(name);
    // The library the torrents say they're in (their files gone from it), and the folder the
    // agent found them in.
    m_qbt = Qbt();
    m_qbt.savePath = path(QStringLiteral("lib"));
    m_qbt.localSavePath = m_qbt.savePath;
    QVERIFY(QDir().mkpath(m_qbt.savePath));
    QVERIFY(QDir().mkpath(path(QStringLiteral("empty"))));
    Item lantern;
    lantern.name = QStringLiteral("Lantern Festival");
    lantern.savePath = m_qbt.savePath;
    lantern.autoTmm = true;
    lantern.files = {QStringLiteral("Lantern Festival/a.flac"),
                     QStringLiteral("Lantern Festival/b.flac")};
    Item harbour;
    harbour.name = QStringLiteral("Harbour Bells");
    harbour.savePath = m_qbt.savePath;
    harbour.files = {QStringLiteral("Harbour Bells/01.flac"),
                     QStringLiteral("Harbour Bells/02.flac"),
                     QStringLiteral("Harbour Bells/03.flac")};
    m_qbt.items.insert(kLantern, lantern);
    m_qbt.items.insert(kHarbour, harbour);
    for (const QString &file : lantern.files)
        QVERIFY(writeFile(path(QStringLiteral("found/") + file)));
    // Harbour Bells: two of three found.
    QVERIFY(writeFile(path(QStringLiteral("found/Harbour Bells/01.flac"))));
    QVERIFY(writeFile(path(QStringLiteral("found/Harbour Bells/03.flac"))));
    m_server = std::make_unique<FakeServer>();
    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
}

void TestAppAgentLocate::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

void TestAppAgentLocate::saveServer()
{
    omaseed::core::Server server;
    server.id = QStringLiteral("home");
    server.name = QStringLiteral("home");
    server.url = m_server->url();
    omaseed::core::ServerStore store;
    QVERIFY(store.add(server));
}

void TestAppAgentLocate::start(bool viaEnv)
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
                                 m_app->engine()->torrents()->count() == 2,
                             5000);
    // This machine sees the server's disks (the free space agrees).
    QTRY_VERIFY_WITH_TIMEOUT(m_app->freeSpaceProbe().seesServerDisks(), 5000);
}

int TestAppAgentLocate::sent(const QByteArray &prefix) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(prefix))
            ++count;
    return count;
}

// C50 GT3: locate is a fix, and the Fixes line is off by default.
void TestAppAgentLocate::fixesOffIsNotAllowed()
{
    start();
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: locate")));
    const QJsonObject object = run(*m_service, locateJson(kLantern, path(QStringLiteral("found"))));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// GT2: every file found → set location over them and a recheck; the answer says found, files,
// rechecking, and that qBittorrent turned automatic management off.
void TestAppAgentLocate::foundRepointsAndRechecks()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString found = path(QStringLiteral("found"));
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^agent: locate on Lantern Festival")));
    const QJsonObject object = run(*m_service, locateJson(kLantern, found));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("action")).toString(), QStringLiteral("locate"));
    QCOMPARE(object.value(QLatin1String("to")).toString(), found);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("not-asked"));
    const QJsonArray done = object.value(QLatin1String("done")).toArray();
    QCOMPARE(done.size(), 1);
    const QJsonObject line = done.first().toObject();
    QCOMPARE(line.value(QLatin1String("found")).toInt(), 2);
    QCOMPARE(line.value(QLatin1String("files")).toInt(), 2);
    QVERIFY(line.value(QLatin1String("rechecking")).toBool());
    QVERIFY(line.value(QLatin1String("managementOff")).toBool());
    const QString outcome = object.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.startsWith(QStringLiteral("Located · Lantern Festival · rechecking")),
             qPrintable(outcome));
    QVERIFY2(outcome.contains(QStringLiteral("Automatic management went off")),
             qPrintable(outcome));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 1);
    QTRY_COMPARE_WITH_TIMEOUT(sent("/api/v2/torrents/recheck"), 1, 3000);
    // Nothing moved on disk.
    QVERIFY(QFile::exists(found + QStringLiteral("/Lantern Festival/a.flac")));
    QCOMPARE(m_qbt.items.value(kLantern).savePath, found);

    // #297: the story says it was located, by an agent; the polls that see the new save path
    // add no "moved outside omaseed" line.
    const auto titles = [this]() {
        QStringList out;
        for (const QVariant &event : m_app->torrentStory(kLantern))
            out << event.toMap().value(QStringLiteral("title")).toString() + QStringLiteral(" | ") +
                       event.toMap().value(QStringLiteral("detail")).toString();
        return out;
    };
    QTRY_VERIFY_WITH_TIMEOUT(
        titles().contains(QStringLiteral("Located in %1 | nothing moved · by an agent").arg(found)),
        3000);
    QTest::qWait(500); // five polls
    const QStringList story = titles();
    QVERIFY2(!story.join(QLatin1Char('\n')).contains(QStringLiteral("moved outside omaseed")),
             qPrintable(story.join(QLatin1Char('\n'))));
}

QStringList TestAppAgentLocate::asked() const
{
    QStringList out;
    for (const Recorded &request : std::as_const(m_server->requests)) {
        const QString word = QString::fromUtf8(request.target).section(QLatin1Char('/'), -1);
        if (request.method == "POST" &&
            (word == QLatin1String("stop") || word == QLatin1String("start") ||
             word == QLatin1String("setLocation") || word == QLatin1String("recheck")))
            out << word;
    }
    return out;
}

QStringList TestAppAgentLocate::story() const
{
    QStringList out;
    for (const QVariant &event : m_app->torrentStory(kLantern))
        out << event.toMap().value(QStringLiteral("title")).toString() + QStringLiteral(" | ") +
                   event.toMap().value(QStringLiteral("detail")).toString();
    return out;
}

void TestAppAgentLocate::itRunsOnlyOnceReadWhole_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<bool>("stopped");
    QTest::addColumn<double>("reads");
    QTest::addColumn<QStringList>("words");
    QTest::addColumn<QString>("ends");
    const QStringList pointed{QStringLiteral("setLocation"), QStringLiteral("recheck")};
    const QStringList halted = QStringList{QStringLiteral("stop")} + pointed;
    const QStringList started = halted + QStringList{QStringLiteral("start")};
    const QString error = QStringLiteral("error");
    const QString missing = QStringLiteral("missingFiles");
    const QString seeding = QStringLiteral("stalledUP"); // it hasn't noticed
    const QString seeds = seeding;
    const QString off = QStringLiteral("stoppedUP");
    const QString cut = QStringLiteral("stoppedDL");
    QTest::newRow("in error") << error << false << 1.0 << started << seeds;
    QTest::newRow("in error, a changed file") << error << false << 0.938 << halted << cut;
    QTest::newRow("in error, stopped by a person") << error << true << 1.0 << pointed << off;
    QTest::newRow("missing its files") << missing << false << 1.0 << started << seeds;
    QTest::newRow("missing, a changed file") << missing << false << 0.938 << halted << cut;
    QTest::newRow("missing, stopped by a person") << missing << true << 1.0 << pointed << off;
    QTest::newRow("still seeding") << seeding << false << 1.0 << started << seeds;
    QTest::newRow("still seeding, a changed file") << seeding << false << 0.938 << halted << cut;
}

// DECISIONS C88 PE1: LocateCheck compares names and sizes, so the files may be changed ones: the
// torrent never runs over them until the check has read them whole.
void TestAppAgentLocate::itRunsOnlyOnceReadWhole()
{
    QFETCH(QString, state);
    QFETCH(bool, stopped);
    QFETCH(double, reads);
    QFETCH(QStringList, words);
    QFETCH(QString, ends);
    m_qbt.items[kLantern].state = state;
    m_qbt.items[kLantern].reads = reads;
    if (stopped)
        m_qbt.stopped << kLantern;
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    QSignalSpy footer(m_app.get(), &App::actionFailed);
    const QString found = path(QStringLiteral("found"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, found));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kLantern).state, ends, 8000);
    QTest::qWait(700); // seven polls: nothing more is asked
    QCOMPARE(m_qbt.unread, QStringList());
    QCOMPARE(asked(), words);
    const QString outcome = object.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.startsWith(QStringLiteral("Located · Lantern Festival · rechecking · ") +
                                (stopped ? QStringLiteral("stays stopped")
                                         : QStringLiteral("starts if complete"))),
             qPrintable(outcome));
    const QString line = QStringLiteral("Checked 93 % in %1 | stays stopped").arg(found);
    QCOMPARE(story().contains(line), reads < 1);
    QCOMPARE(footer.count(), reads < 1 ? 1 : 0);
    if (reads < 1)
        QCOMPARE(footer.first().at(1).toString(),
                 QStringLiteral("Lantern Festival: checked 93 % in %1 · stays stopped").arg(found));
}

// omaseed stopped it, so a quit before the check ends doesn't leave it so: the next one checks it
// again (that check may have been cut) and starts it.
void TestAppAgentLocate::aQuitBeforeTheStartIsMadeGood()
{
    saveServer();
    start(false);
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, path(QStringLiteral("found"))));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    m_service.reset();
    m_app.reset();
    QVERIFY(!asked().contains(QStringLiteral("start")));
    start(false);
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kLantern).state, QStringLiteral("stalledUP"), 8000);
    QCOMPARE(asked().last(), QStringLiteral("start"));
    QCOMPARE(m_qbt.unread, QStringList());
}

void TestAppAgentLocate::aPauseAndAResumeDontRunAShortOne_data()
{
    QTest::addColumn<bool>("pausedFirst");
    QTest::addColumn<double>("reads");
    QTest::newRow("paused during the check") << false << 0.938;
    QTest::newRow("paused before") << true << 0.938;
    QTest::newRow("paused during the check, whole") << false << 1.0;
    QTest::newRow("paused before, whole") << true << 1.0;
}

// C88 PE1 with C36 M10: one that is being checked is in what Pause Torrents holds, and is started
// after it only if its files were read whole.
void TestAppAgentLocate::aPauseAndAResumeDontRunAShortOne()
{
    QFETCH(bool, pausedFirst);
    QFETCH(double, reads);
    m_qbt.items[kLantern].reads = reads;
    m_qbt.items[kLantern].slow = pausedFirst ? 0 : 0.01;
    saveServer();
    start(false);
    m_app->setAgentFixes(QStringLiteral("allow"));
    const auto pause = [this]() {
        QVERIFY(m_app->pauseTorrents({}));
        QTRY_VERIFY(m_app->pauseHold()->held() && !m_app->pauseHold()->busy());
    };
    if (pausedFirst)
        pause();
    const QString found = path(QStringLiteral("found"));
    QVERIFY(codeOf(run(*m_service, locateJson(kLantern, found))).isEmpty());
    if (!pausedFirst) {
        QTRY_VERIFY_WITH_TIMEOUT(midCheck(), 5000);
        pause();
        m_qbt.items[kLantern].slow = 0;
    }
    QTRY_VERIFY_WITH_TIMEOUT(m_qbt.items.value(kLantern).state.startsWith("stopped"), 8000);
    if (reads < 1)
        QTRY_VERIFY_WITH_TIMEOUT(
            story().contains(QStringLiteral("Checked 93 % in %1 | stays stopped").arg(found)),
            5000);
    QTest::qWait(500);
    QVERIFY(!asked().contains(QStringLiteral("start")));
    m_app->resumeTorrents({});
    QTRY_VERIFY(!m_app->pauseHold()->held() && !m_app->pauseHold()->busy());
    if (reads < 1) {
        QTest::qWait(500);
        QCOMPARE(m_qbt.items.value(kLantern).state, QStringLiteral("stoppedDL"));
        QVERIFY(m_qbt.stopped.contains(kLantern));
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(
            m_qbt.items.value(kLantern).state, QStringLiteral("stalledUP"), 5000);
    }
    QCOMPARE(m_qbt.unread, QStringList());
}

void TestAppAgentLocate::aRefusedFolderStartsOnlyWhatRan_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<QStringList>("words");
    const QStringList halted{QStringLiteral("stop"), QStringLiteral("setLocation")};
    QTest::newRow("in error") << QStringLiteral("error") << halted;
    QTest::newRow("missing") << QStringLiteral("missingFiles") << halted;
    QTest::newRow("seeding") << QStringLiteral("stalledUP")
                             << halted + QStringList{QStringLiteral("start")};
}

// C88 PE1: in error it wrote nothing; a start would clear that and download where it was.
void TestAppAgentLocate::aRefusedFolderStartsOnlyWhatRan()
{
    QFETCH(QString, state);
    QFETCH(QStringList, words);
    m_qbt.items[kLantern].state = state;
    m_qbt.refusesLocation = true;
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, path(QStringLiteral("found"))));
    const QString outcome = object.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.startsWith(QStringLiteral("Not located · Lantern Festival")),
             qPrintable(outcome));
    QTRY_COMPARE(asked().size(), words.size());
    QTest::qWait(500);
    QCOMPARE(asked(), words);
    QCOMPARE(story().contains(
                 QStringLiteral("Couldn't be checked in %1 | stays stopped").arg(m_qbt.savePath)),
             state != QLatin1String("stalledUP"));
}

void TestAppAgentLocate::aStopThatARecheckHidHolds_data()
{
    QTest::addColumn<bool>("quits");
    QTest::newRow("") << false;
    QTest::newRow("omaseed quit in between") << true;
}

// C88 PE1 (research/415-point-in-error, `askederror`): a person stopped it, a recheck ended in
// error, and qBittorrent says no more that it is stopped.
void TestAppAgentLocate::aStopThatARecheckHidHolds()
{
    QFETCH(bool, quits);
    saveServer();
    Item &item = m_qbt.items[kLantern];
    item.state = QStringLiteral("stoppedUP");
    item.unreadable = true;
    m_qbt.stopped << kLantern;
    start(false);
    m_app->recheck({kLantern});
    const auto shown = [this]() {
        return m_app->engine()->torrents()->torrent(kLantern).status.phase;
    };
    QTRY_COMPARE_WITH_TIMEOUT(shown(), omaseed::core::TorrentPhase::Errored, 5000);
    QVERIFY(!m_qbt.stopped.contains(kLantern));
    if (quits) {
        m_service.reset();
        m_app.reset();
        start(false);
        QTRY_COMPARE_WITH_TIMEOUT(shown(), omaseed::core::TorrentPhase::Errored, 5000);
    }
    m_qbt.items[kLantern].unreadable = false; // the drive is back
    m_app->recheck({kLantern});
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kLantern).state, QStringLiteral("stoppedUP"), 8000);
    QTest::qWait(700);
    QCOMPARE(m_qbt.items.value(kLantern).state, QStringLiteral("stoppedUP"));
    QVERIFY(!asked().contains(QStringLiteral("start")));
}

// The same while it is checked: a pause doesn't take it for one that runs.
void TestAppAgentLocate::aStoppedOneBeingCheckedIsNotHeld()
{
    Item &item = m_qbt.items[kLantern];
    item.state = QStringLiteral("stoppedUP");
    item.slow = 0.01;
    m_qbt.stopped << kLantern;
    saveServer();
    start(false);
    m_app->recheck({kLantern});
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kLantern).status.phase,
                              omaseed::core::TorrentPhase::Checking,
                              5000);
    QVERIFY(m_app->pauseTorrents({}));
    QTRY_VERIFY(!m_app->pauseHold()->busy());
    QVERIFY(!m_app->pauseHold()->hashes().contains(kLantern));
}

// C88 RU 3: a person stopped it in another client: qBittorrent says how far it had read.
void TestAppAgentLocate::aStopFromElsewhereDuringTheCheckHolds()
{
    m_qbt.items[kLantern].slow = 0.01;
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString found = path(QStringLiteral("found"));
    QVERIFY(codeOf(run(*m_service, locateJson(kLantern, found))).isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kLantern).status.phase ==
                                     omaseed::core::TorrentPhase::Checking &&
                                 m_app->engine()->torrents()->torrent(kLantern).progress > 0.05,
                             5000);
    m_qbt.items[kLantern].slow = 0;
    m_qbt.act(QStringLiteral("stop"), kLantern);
    const int percent = int(m_qbt.items.value(kLantern).progress * 100);
    QTRY_VERIFY_WITH_TIMEOUT(
        story().contains(
            QStringLiteral("Checked %1 % in %2 | stays stopped").arg(percent).arg(found)),
        8000);
    QTest::qWait(500);
    QCOMPARE(asked().count(QStringLiteral("recheck")), 1);
    QVERIFY(!asked().contains(QStringLiteral("start")));
    QVERIFY(m_qbt.stopped.contains(kLantern));
}

void TestAppAgentLocate::aRecheckPressedTooEarlyIsNoPersonsStop_data()
{
    QTest::addColumn<bool>("quits");
    QTest::addColumn<bool>("afterAMove");
    QTest::newRow("") << false << false;
    QTest::newRow("omaseed quit in between") << true << false;
    QTest::newRow("the next one after a move") << false << true;
}

// C88 RU 1: its drive still away, the recheck ends in error, stopped by omaseed. The next one, the
// drive back, starts it.
void TestAppAgentLocate::aRecheckPressedTooEarlyIsNoPersonsStop()
{
    QFETCH(bool, quits);
    QFETCH(bool, afterAMove);
    using omaseed::core::TorrentPhase;
    saveServer();
    m_qbt.items[kLantern].state = QStringLiteral("error");
    m_qbt.items[kLantern].unreadable = true;
    start(false);
    m_app->recheck({kLantern});
    QTRY_VERIFY_WITH_TIMEOUT(
        story().contains(
            QStringLiteral("Couldn't be checked in %1 | stays stopped").arg(m_qbt.savePath)),
        8000);
    m_qbt.stopped << kLantern; // as one stopped again under its error
    const auto known = [this]() { return m_app->engine()->torrents()->stoppedUnder(kLantern); };
    QTRY_VERIFY(known().value_or(false));
    if (quits) {
        m_service.reset();
        m_app.reset();
        start(false);
        QTRY_VERIFY(known().value_or(false));
    }
    m_qbt.items[kLantern].unreadable = false; // the drive is back
    if (afterAMove)
        m_app->move()->recheckListed(
            {QVariantMap{{QStringLiteral("hash"), kLantern}, {QStringLiteral("starts"), true}}});
    else
        m_app->recheck({kLantern});
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kLantern).state, QStringLiteral("stalledUP"), 8000);
}

// state.json's stops under an error (C88 RU 1): one started since is no longer among them, or a
// later recheck of it would leave it stopped.
void TestAppAgentLocate::aStartedOneIsNoLongerKeptAsStopped()
{
    saveServer();
    for (const QString &hash : {kLantern, kHarbour}) {
        m_qbt.items[hash].state = QStringLiteral("error");
        m_qbt.stopped << hash;
    }
    start(false);
    const auto kept = []() {
        QStringList out = omaseed::core::StateFile::readSection(QStringLiteral("stoppedUnder"))
                              .value(QStringLiteral("home"))
                              .toVariant()
                              .toStringList();
        out.sort();
        return out;
    };
    QTRY_COMPARE(kept(), (QStringList{kLantern, kHarbour}));
    m_qbt.act(QStringLiteral("start"), kLantern);
    QTRY_COMPARE(kept(), QStringList{kHarbour});
}

// Its server removed while omaseed has it stopped for its check: nothing will start it there.
void TestAppAgentLocate::aRemovedServersStoppedOnesAreSaid()
{
    saveServer();
    m_qbt.items[kLantern].state = QStringLiteral("error");
    m_qbt.items[kLantern].slow = 0.01;
    start(false);
    m_app->recheck({kLantern});
    QTRY_VERIFY_WITH_TIMEOUT(midCheck(), 5000);
    const auto kept = [](const char *section) {
        return omaseed::core::StateFile::readSection(QLatin1String(section))
            .contains(QStringLiteral("home"));
    };
    QVERIFY(kept("checkedStart"));
    QVERIFY(m_app->removeServer(QStringLiteral("home")));
    QTRY_COMPARE(m_app->outcomes()->current().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("1 torrent stopped for its check stays stopped"));
    const QVariantMap said = m_app->outcomes()->current();
    QCOMPARE(said.value(QStringLiteral("line")).toString(), QStringLiteral("home was removed"));
    QVERIFY(!kept("checkedStart"));
    QVERIFY(!kept("stoppedUnder"));
}

// C88 PE3: a recheck after a move stops one in error, as any other; so it is started after a quit.
void TestAppAgentLocate::aRecheckAfterAMoveOutlivesAQuit()
{
    saveServer();
    m_qbt.items[kLantern].state = QStringLiteral("error");
    m_qbt.items[kLantern].slow = 0.01;
    start(false);
    m_app->move()->recheckListed(
        {QVariantMap{{QStringLiteral("hash"), kLantern}, {QStringLiteral("starts"), true}}});
    QTRY_VERIFY_WITH_TIMEOUT(midCheck(), 5000);
    m_service.reset();
    m_app.reset();
    m_qbt.items[kLantern].slow = 0;
    start(false);
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kLantern).state, QStringLiteral("stalledUP"), 8000);
    QCOMPARE(m_qbt.unread, QStringList());
}

void TestAppAgentLocate::aRecheckInErrorEnds_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<bool>("stopped");
    QTest::addColumn<bool>("completed");
    QTest::addColumn<double>("reads");
    QTest::addColumn<QStringList>("words");
    QTest::addColumn<QString>("ends");
    const QStringList plain{QStringLiteral("recheck")};
    const QStringList halted = QStringList{QStringLiteral("stop")} + plain;
    const QStringList started = halted + QStringList{QStringLiteral("start")};
    const QString error = QStringLiteral("error");
    const QString missing = QStringLiteral("missingFiles");
    const QString seeds = QStringLiteral("stalledUP");
    const QString downloads = QStringLiteral("stalledDL");
    const QString off = QStringLiteral("stoppedUP");
    const QString cut = QStringLiteral("stoppedDL");
    QTest::newRow("whole") << error << false << true << 1.0 << started << seeds;
    QTest::newRow("changed files") << error << false << true << 0.938 << halted << cut;
    QTest::newRow("was downloading") << error << false << false << 0.6 << started << downloads;
    QTest::newRow("stopped by a person") << error << true << true << 1.0 << plain << off;
    QTest::newRow("missing, whole") << missing << false << true << 1.0 << started << seeds;
    QTest::newRow("missing, changed") << missing << false << true << 0.938 << halted << cut;
    QTest::newRow("seeding") << seeds << false << true << 1.0 << plain << seeds;
}

// #418: qBittorrent never ends the recheck of a torrent in error that nobody stopped; and one that
// wasn't downloading doesn't begin to over files that turn out changed.
void TestAppAgentLocate::aRecheckInErrorEnds()
{
    QFETCH(QString, state);
    QFETCH(bool, stopped);
    QFETCH(bool, completed);
    QFETCH(double, reads);
    QFETCH(QStringList, words);
    QFETCH(QString, ends);
    Item &item = m_qbt.items[kLantern];
    item.state = state;
    item.progress = state == QLatin1String("stalledUP") ? 1 : 0; // as qBittorrent says it (#415)
    item.completed = completed;
    item.reads = reads;
    if (stopped)
        m_qbt.stopped << kLantern;
    start();
    QSignalSpy outcomes(m_app->outcomes(), &omaseed::core::ActionOutcomes::currentChanged);
    m_app->recheck({kLantern});
    QTRY_COMPARE_WITH_TIMEOUT(asked(), words, 8000);
    QTRY_COMPARE_WITH_TIMEOUT(m_qbt.items.value(kLantern).state, ends, 8000);
    QTest::qWait(700);
    QCOMPARE(asked(), words);
    if (completed)
        QCOMPARE(m_qbt.unread, QStringList());
    QVERIFY(outcomes.count() > 0);
    QCOMPARE(
        story().contains(QStringLiteral("Checked 93 % in %1 | stays stopped").arg(m_qbt.savePath)),
        reads < 1 && completed);
}

// docs/67 §2: found 0 → not-found (exit 5), found and files on the line, nothing sent.
void TestAppAgentLocate::noneFoundIsNotFound()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QString empty = path(QStringLiteral("empty"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, empty));
    QCOMPARE(codeOf(object), QStringLiteral("not-found"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not located: found 0 of 2 files in %1.").arg(empty)),
             qPrintable(messageOf(object)));
    QVERIFY2(messageOf(object).contains(QStringLiteral("“Lantern Festival/”")),
             qPrintable(messageOf(object)));
    const QJsonArray failed = object.value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QLatin1String("code")).toString(),
             QStringLiteral("not-found"));
    QCOMPARE(failed.first().toObject().value(QLatin1String("found")).toInt(), 0);
    QCOMPARE(failed.first().toObject().value(QLatin1String("files")).toInt(), 2);
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
}

void TestAppAgentLocate::partialFindIsNotFound()
{
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object = run(*m_service, locateJson(kHarbour, path(QStringLiteral("found"))));
    QCOMPARE(codeOf(object), QStringLiteral("not-found"));
    QCOMPARE(messageOf(object),
             QStringLiteral("Not located: found 2 of 3 files; 1 missing, the first "
                            "“02.flac”. A recheck there would download them again."));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// #389: an unfinished file named NAME.!qB is found while qBittorrent names them so; with the
// setting off it looks for NAME alone, so a recheck there wouldn't find it.
void TestAppAgentLocate::unfinishedNamesAreFound()
{
    m_qbt.items[kLantern].progress = 0.5;
    const QString found = path(QStringLiteral("found"));
    const QString file = found + QStringLiteral("/Lantern Festival/b.flac");
    QVERIFY(QFile::rename(file, file + QStringLiteral(".!qB")));
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    QCOMPARE(codeOf(run(*m_service, locateJson(kLantern, found))), QStringLiteral("not-found"));

    m_qbt.unfinishedNames = true;
    m_app->serverPrefs()->reload();
    QTRY_VERIFY(m_app->serverPrefs()->value(QStringLiteral("incomplete_files_ext")).toBool());
    const QJsonObject object = run(*m_service, locateJson(kLantern, found));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(m_qbt.items.value(kLantern).savePath, found);

    // A finished file has its own name: NAME.!qB isn't it.
    m_qbt.items[kLantern].progress = 1.0;
    m_qbt.items[kLantern].savePath = m_qbt.savePath;
    m_qbt.items[kLantern].state = QStringLiteral("missingFiles");
    QTRY_COMPARE(m_app->engine()->torrents()->torrent(kLantern).savePath, m_qbt.savePath);
    QCOMPARE(codeOf(run(*m_service, locateJson(kLantern, found))), QStringLiteral("not-found"));
}

// GT2: a torrent whose files are all where it is isn't missing them: that's a move.
void TestAppAgentLocate::filesNotMissingIsRefused()
{
    m_qbt.items[kLantern].state = QStringLiteral("stoppedUP");
    for (const QString &file : m_qbt.items.value(kLantern).files)
        QVERIFY(writeFile(m_qbt.savePath + QLatin1Char('/') + file));
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, path(QStringLiteral("found"))));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("aren't missing")) &&
                 messageOf(object).contains(QStringLiteral("omaseed do move 71ad02bc")),
             qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);

    // DECISIONS C61 (GT2's words): the refusal says what the move would find there. Some of
    // its files: only those; all at another size: they differ; a whole copy: the move uses it.
    const QStringList files = m_qbt.items.value(kLantern).files;
    const QString found = path(QStringLiteral("copy-there"));
    QVERIFY(writeFile(found + QLatin1Char('/') + files.first()));
    QCOMPARE(messageOf(run(*m_service, locateJson(kLantern, found))),
             QStringLiteral("Not located: Lantern Festival's files aren't missing: they are in "
                            "%1. Putting them in %2 is a move, and only 1 of its %3 files are "
                            "there.")
                 .arg(m_qbt.savePath, found)
                 .arg(files.size()));
    for (const QString &file : files)
        QVERIFY(writeFile(found + QLatin1Char('/') + file, kFileSize - 1));
    QCOMPARE(messageOf(run(*m_service, locateJson(kLantern, found))),
             QStringLiteral("Not located: Lantern Festival's files aren't missing: they are in "
                            "%1. Putting them in %2 is a move, and its files there differ: 0 of "
                            "%3 at their sizes.")
                 .arg(m_qbt.savePath, found)
                 .arg(files.size()));
    for (const QString &file : files)
        QVERIFY(writeFile(found + QLatin1Char('/') + file));
    QCOMPARE(messageOf(run(*m_service, locateJson(kLantern, found))),
             QStringLiteral("Not located: Lantern Festival's files aren't missing: they are in "
                            "%1. Putting them in %2 is a move, and its whole copy is there "
                            "already: omaseed do move 71ad02bc --to %2 points it there and "
                            "rechecks it, nothing copied.")
                 .arg(m_qbt.savePath, found));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// PLAN Q10: a torrent not complete with its own incomplete folder is the window's.
void TestAppAgentLocate::incompleteFolderIsRefused()
{
    m_qbt.items[kLantern].downloadPath = path(QStringLiteral("incomplete"));
    m_qbt.items[kLantern].progress = 0.5;
    start();
    m_app->setAgentFixes(QStringLiteral("allow"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, path(QStringLiteral("found"))));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("incomplete folder")),
             qPrintable(messageOf(object)));
}

// C45 V17: the ask shows the folder, found N of N and automatic management going off.
void TestAppAgentLocate::askShowsTheFolderAndTheFind()
{
    start();
    m_app->setAgentFixes(QStringLiteral("ask"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const QString found = path(QStringLiteral("found"));
    const auto pending = begin(*m_service, locateJson(kLantern, found));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantMap request = ask->request();
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to locate a torrent"));
    const QVariantList torrents = request.value(QStringLiteral("torrents")).toList();
    QCOMPARE(torrents.size(), 1);
    const QString line = torrents.first().toMap().value(QStringLiteral("line")).toString();
    QVERIFY2(line.startsWith(QStringLiteral("found 2 of 2 files · ")) &&
                 line.endsWith(QStringLiteral("was in %1").arg(m_qbt.savePath)),
             qPrintable(line));
    QCOMPARE(request.value(QStringLiteral("where")).toString(),
             QStringLiteral("in %1 · nothing moves, then a recheck").arg(found));
    QVERIFY(request.value(QStringLiteral("checks"))
                .toStringList()
                .join(QLatin1Char(' '))
                .contains(QStringLiteral("Automatic management goes off for it")));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
    QTest::ignoreMessage(
        QtInfoMsg,
        QRegularExpression(QStringLiteral("^agent: locate on Lantern Festival, allowed in the "
                                          "window")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 1);
    QTRY_COMPARE_WITH_TIMEOUT(sent("/api/v2/torrents/recheck"), 1, 3000);
}

// GT5: the find runs, nothing is sent.
void TestAppAgentLocate::dryRunSendsNothing()
{
    start();
    m_app->setAgentFixes(QStringLiteral("ask"));
    const QJsonObject object =
        run(*m_service, locateJson(kLantern, path(QStringLiteral("found")), true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY(object.value(QLatin1String("dryRun")).toBool());
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    const QJsonObject line = object.value(QLatin1String("torrents")).toArray().first().toObject();
    QCOMPARE(line.value(QLatin1String("found")).toInt(), 2);
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
    QCOMPARE(sent("/api/v2/torrents/recheck"), 0);
}

// C41: one file is "found 1 of 1 file", in the dry run's outcome and in the ask.
void TestAppAgentLocate::oneFileIsSaidSingular()
{
    m_qbt.items[kLantern].files = {QStringLiteral("Lantern Festival/a.flac")};
    start();
    m_app->setAgentFixes(QStringLiteral("ask"));
    const QString to = path(QStringLiteral("found"));
    const QJsonObject object = run(*m_service, locateJson(kLantern, to, true));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    const QString outcome = object.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.endsWith(QStringLiteral(" · found 1 of 1 file in %1").arg(to)),
             qPrintable(outcome));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, locateJson(kLantern, to));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QString line = ask->request()
                             .value(QStringLiteral("torrents"))
                             .toList()
                             .first()
                             .toMap()
                             .value(QStringLiteral("line"))
                             .toString();
    QVERIFY2(line.startsWith(QStringLiteral("found 1 of 1 file · ")), qPrintable(line));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: locate")));
    ask->refuse();
    QCOMPARE(codeOf(finish(pending)), QStringLiteral("refused"));
}

// C14 E11: FOLDER is the server's path; the path map gives this machine's. A FOLDER no
// mapping covers can't be checked: refused.
void TestAppAgentLocate::pathMapRewritesTheFolder()
{
    m_qbt.savePath = QStringLiteral("/srv/media/lib");
    for (Item &item : m_qbt.items)
        item.savePath = m_qbt.savePath;
    {
        omaseed::core::Server server;
        server.id = QStringLiteral("nas");
        server.name = QStringLiteral("nas");
        server.url = m_server->url();
        server.pathMap.append({QStringLiteral("/srv/media"), m_home->path()});
        omaseed::core::ServerStore store;
        QVERIFY(store.add(server));
    }
    start(false);
    m_app->setAgentFixes(QStringLiteral("allow"));

    QJsonObject object = run(*m_service, locateJson(kLantern, QStringLiteral("/elsewhere/found")));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("can't see /elsewhere/found")),
             qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);

    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: locate")));
    object = run(*m_service, locateJson(kLantern, QStringLiteral("/srv/media/found")));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 1);
    QCOMPARE(m_qbt.items.value(kLantern).savePath, QStringLiteral("/srv/media/found"));
}

QTEST_GUILESS_MAIN(TestAppAgentLocate)
#include "tst_app_agentlocate.moc"
