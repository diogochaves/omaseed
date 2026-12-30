// #293 (DECISIONS C45 V14, V15, V17, V18; C50 GT3): `omaseed do move` and `do move-back`, the
// app's side, against a stand-in qBittorrent whose save paths are a temporary folder this
// machine sees (so the move sheet's own checks run on it): the Moves line off, a move asked in
// the window (where to, how much, the room) and allowed, answering at its start with the job's
// id; the job's record, the story and the strip saying "by an agent"; a plan that can't move
// refused with the sheet's words before anything is asked; move-back of an unknown id refused,
// of a landed one asked; a dry run asking nothing. #324: a torrent whose folder is already at
// the destination is named with why, in the answer, a refusal and a plan. #325: the room at the
// destination counts an incomplete torrent at its full size, per drive and across a plan's lines.
// #320: a move that would take shared files from under a torrent left outside it is refused
// (splits-shared), a plan's naming the line that moves the other; and a torrent whose files had
// already left fails rather than landing with nothing moved. C56 RF5 (#341): two torrents from
// different folders whose moves land on one file are refused together, across a plan's lines.
// C56 RF7: a move paused for room shows what waits and the room in moves, and do's
// move-resume and move-end take the band's choices, under the Moves line, always asked; a dry
// run changes nothing.

#include "core/ActionOutcome.hpp"
#include "core/AgentAnswers.hpp"
#include "core/AgentText.hpp"
#include "core/Format.hpp"
#include "core/FreeSpace.hpp"
#include "core/GlobalState.hpp"
#include "core/MoveHistory.hpp"
#include "core/MoveJob.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/AgentAsk.hpp"
#include "ui/app/AgentDo.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/MoveController.hpp"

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

using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;
using omaseed::app::AgentService;
using omaseed::app::App;

namespace {

const QString kLantern = QStringLiteral("3f9a1c0e") + QString(32, QLatin1Char('a'));
const QString kHarbour = QStringLiteral("3f9a1c0e") + QString(32, QLatin1Char('b'));
constexpr qint64 kFileSize = 4096;

/// Just enough qBittorrent 5 for a move: two complete torrents with a file each under `lib`,
/// their files, the free space of the folder they sit on, and set location (which moves the
/// folder on disk, as qBittorrent does, and the save path with it).
struct Qbt
{
    QString lib;
    QHash<QString, QString> savePath;
    /// #325: a torrent's size when it is incomplete (only kFileSize of it on disk).
    QHash<QString, qint64> fullSize;
    /// The server's free_space_on_disk; -1 reads the temporary folder's drive, -2 leaves it out.
    qint64 freeOnDisk = -1;
    /// C56 RF7: preallocate_all in its preferences; -1 leaves it out.
    int preallocate = -1;
    /// #320: Harbour Bells is the same release as Lantern Festival (another tracker's), so
    /// both name the same folder.
    bool twins = false;
    /// #402: both seed, and one whose folder isn't where it points is in error.
    bool seeding = false;
    /// A torrent whose files aren't where it points is never pointed elsewhere: no answer.
    bool holdsRePoint = false;
    /// What its `stopped` filter answers: those a person stopped, in error or not.
    QStringList stopped;

    QString stateOf(const QString &hash, bool complete) const
    {
        if (!complete)
            return QStringLiteral("stoppedDL");
        if (!seeding)
            return QStringLiteral("stoppedUP");
        return QFileInfo::exists(savePath.value(hash) + QLatin1Char('/') + nameOf(hash))
                   ? QStringLiteral("stalledUP")
                   : QStringLiteral("error");
    }

    QString nameOf(const QString &hash) const
    {
        return hash == kLantern || twins ? QStringLiteral("Lantern Festival")
                                         : QStringLiteral("Harbour Bells");
    }

    QByteArray answer(const Recorded &request)
    {
        const QByteArray target = request.target;
        if (target.startsWith("/api/v2/app/version"))
            return httpResponse(200, "OK", "v5.2.3");
        if (target.startsWith("/api/v2/app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (target.startsWith("/api/v2/app/preferences")) {
            QJsonObject prefs{{QStringLiteral("save_path"), lib}};
            if (preallocate >= 0)
                prefs.insert(QStringLiteral("preallocate_all"), preallocate == 1);
            return httpResponse(200, "OK", QJsonDocument(prefs).toJson());
        }
        if (target.startsWith("/api/v2/sync/maindata")) {
            QJsonObject torrents;
            for (const QString &hash : {kLantern, kHarbour}) {
                const QString name = nameOf(hash);
                const qint64 size = fullSize.value(hash, kFileSize);
                const QString torrentState = stateOf(hash, size <= kFileSize);
                // In error it reads 0 %, whatever it had (research/402-shared-pair).
                const qint64 completed = torrentState == QLatin1String("error") ? 0 : kFileSize;
                torrents.insert(hash,
                                QJsonObject{{QStringLiteral("name"), name},
                                            {QStringLiteral("state"), torrentState},
                                            {QStringLiteral("progress"), double(completed) / size},
                                            {QStringLiteral("size"), size},
                                            {QStringLiteral("completed"), completed},
                                            {QStringLiteral("downloaded"), kFileSize},
                                            {QStringLiteral("total_size"), size},
                                            {QStringLiteral("save_path"), savePath.value(hash)},
                                            {QStringLiteral("content_path"),
                                             savePath.value(hash) + QLatin1Char('/') + name},
                                            {QStringLiteral("added_on"), 1700000000}});
            }
            QJsonObject state{{QStringLiteral("connection_status"), QStringLiteral("connected")}};
            if (freeOnDisk != -2)
                state.insert(QStringLiteral("free_space_on_disk"),
                             freeOnDisk >= 0 ? freeOnDisk : QStorageInfo(lib).bytesAvailable());
            const QJsonObject body{{QStringLiteral("rid"), 1},
                                   {QStringLiteral("full_update"), target.contains("rid=0")},
                                   {QStringLiteral("server_state"), state},
                                   {QStringLiteral("torrents"), torrents}};
            return httpResponse(200, "OK", QJsonDocument(body).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/files")) {
            const QString hash =
                QUrlQuery(QUrl(QString::fromUtf8(target)).query()).queryItemValue("hash");
            const QString name = nameOf(hash);
            const QJsonArray files{
                QJsonObject{{QStringLiteral("index"), 0},
                            {QStringLiteral("name"), name + QStringLiteral("/a.flac")},
                            {QStringLiteral("size"), kFileSize},
                            {QStringLiteral("completed"), kFileSize},
                            {QStringLiteral("downloaded"), kFileSize},
                            {QStringLiteral("progress"), 1.0},
                            {QStringLiteral("priority"), 1}}};
            return httpResponse(200, "OK", QJsonDocument(files).toJson(QJsonDocument::Compact));
        }
        if (target.startsWith("/api/v2/torrents/setLocation")) {
            const QUrlQuery form(QString::fromUtf8(request.body));
            const QString location =
                form.queryItemValue(QStringLiteral("location"), QUrl::FullyDecoded);
            for (const QString &hash :
                 form.queryItemValue(QStringLiteral("hashes")).split(QLatin1Char('|'))) {
                const QString name = nameOf(hash);
                if (holdsRePoint &&
                    !QFileInfo::exists(savePath.value(hash) + QLatin1Char('/') + name))
                    return httpResponse(500, "Internal Server Error", "");
                QDir().rename(savePath.value(hash) + QLatin1Char('/') + name,
                              location + QLatin1Char('/') + name);
                savePath.insert(hash, location);
            }
            return httpResponse(200, "OK", "");
        }
        if (target.startsWith("/api/v2/torrents/info")) {
            QJsonArray rows;
            for (const QString &hash : std::as_const(stopped)) {
                if (target.contains("filter=stopped") && target.contains(hash.toUtf8()))
                    rows.append(QJsonObject{{QStringLiteral("hash"), hash}});
            }
            return httpResponse(200, "OK", QJsonDocument(rows).toJson());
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

QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QJsonObject moveLine(const QStringList &hashes, const QString &to)
{
    return {{QStringLiteral("action"), QStringLiteral("move")},
            {QStringLiteral("torrents"), QJsonArray::fromStringList(hashes)},
            {QStringLiteral("to"), to}};
}

QString dryRunOf(QJsonObject options)
{
    options.insert(QStringLiteral("dryRun"), true);
    return compact(options);
}

QString planOf(const QJsonArray &lines)
{
    return compact(QJsonObject{
        {QStringLiteral("plan"), compact(QJsonObject{{QStringLiteral("lines"), lines}})},
        {QStringLiteral("dryRun"), true}});
}

QString moveJson(const QString &to)
{
    return QString::fromUtf8(
        QJsonDocument(
            QJsonObject{{QStringLiteral("action"), QStringLiteral("move")},
                        {QStringLiteral("torrents"), QJsonArray{QStringLiteral("3f9a1c0ea")}},
                        {QStringLiteral("to"), to}})
            .toJson(QJsonDocument::Compact));
}

} // namespace

class TestAppAgentMove : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void movesOffIsNotAllowed();
    void askedAllowedStartsAJobByAnAgent();
    void anAnswerFromBeforeTheMoveSendsNothingAgain(); // #355
    void aPlanThatCantMoveIsRefused();
    void aMoveWaitsUntilTheDisksAreKnown();
    void moveBack();
    void dryRunAsksNothing();
    void busUsage();
    void aFolderInTheWayIsNamed();
    void noRoomAtFullSize();
    void noRoomAcrossAPlan();
    void noRoomOnlyWherePreallocated();
    void aSharedPairSplitIsRefused();
    void aMoveBackFromUnderAnotherIsRefused(); // #417
    void aMoveWhoseFilesLeftFails();
    void aSharedPairMovesTogether_data();
    void aSharedPairMovesTogether();
    void aDeleteCountsWhereAPairsSecondOneGoes();
    void landingOnOneFileIsRefused();
    void aMovePausedForRoomEndedByAnAgent();
    void aCopyAlreadyThereIsUsed();
    void aPlanUsesTheCopiesInOneAsk();
    void keepSourceKeepsTheCopyAtTheSource();
    void aServerNotOpenedYetKeepsTheCopyAtTheSource();
    void aCopyThatDiffersIsLeftOutWithItsCode();

private:
    /// C61: Lantern Festival's whole copy at `music`, at its size (`size`), and a file no
    /// torrent owns beside its copy at the source.
    void copyAt(const QString &music, qint64 size = kFileSize);
    void start(const omaseed::core::StorageReader &reader = {});
    /// #325: the temporary folder's drive for the library, `music` a drive of its own with
    /// `musicFree` bytes free; the server's figure agrees, so this machine sees its disks.
    void startOnTwoDrives(qint64 musicFree);
    int sent(const QByteArray &path) const;

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_proc;
    std::unique_ptr<FakeServer> m_server;
    Qbt m_qbt;
    std::unique_ptr<App> m_app;
    std::unique_ptr<AgentService> m_service;
};

void TestAppAgentMove::initTestCase()
{
    qputenv("DBUS_SESSION_BUS_ADDRESS", QByteArray("unix:path=/nonexistent/omaseed-no-bus"));
}

void TestAppAgentMove::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    QVERIFY(m_home->isValid());
    for (const char *name :
         {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
        qputenv(name, (m_home->path() + QLatin1Char('/') + QLatin1String(name)).toUtf8());
    for (const char *name : {"OMASEED_API_KEY", "OMASEED_USERNAME", "OMASEED_PASSWORD"})
        qunsetenv(name);
    // The library, and a folder to move to, on the temporary folder's drive.
    m_qbt = Qbt();
    m_qbt.lib = m_home->path() + QStringLiteral("/lib");
    QVERIFY(QDir().mkpath(m_home->path() + QStringLiteral("/music")));
    for (const auto &[hash, name] : {std::pair{kLantern, QStringLiteral("Lantern Festival")},
                                     std::pair{kHarbour, QStringLiteral("Harbour Bells")}}) {
        QVERIFY(QDir().mkpath(m_qbt.lib + QLatin1Char('/') + name));
        QFile file(m_qbt.lib + QLatin1Char('/') + name + QStringLiteral("/a.flac"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(kFileSize, 'x'));
        m_qbt.savePath.insert(hash, m_qbt.lib);
    }
    m_server = std::make_unique<FakeServer>();
    m_server->setHandler([this](const Recorded &request, int) { return m_qbt.answer(request); });
    qputenv("OMASEED_SERVER_URL", m_server->url().toString().toUtf8());
}

void TestAppAgentMove::cleanup()
{
    m_service.reset();
    m_app.reset();
    m_proc.reset();
    m_server.reset();
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

void TestAppAgentMove::start(const omaseed::core::StorageReader &reader)
{
    using namespace std::chrono_literals;
    m_app = std::make_unique<App>();
    if (reader)
        m_app->setStorageReaderForTests(reader);
    m_service = std::make_unique<AgentService>(m_app.get());
    m_app->engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    m_proc = std::make_unique<QTemporaryDir>();
    m_service->agentDo()->setProcRoot(m_proc->path());
    m_app->start();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->engine()->globalState()->connected() &&
                                 m_app->engine()->torrents()->count() == 2,
                             5000);
    if (m_qbt.freeOnDisk == -2)
        return; // whether it sees them isn't known yet
    // This machine sees the server's disks (the free space agrees), so the sheet's checks run:
    // a folder other than the default one is read here.
    const QString music = m_home->path() + QStringLiteral("/music");
    QTRY_COMPARE_WITH_TIMEOUT(m_app->freeSpaceFor(music).value(QStringLiteral("source")).toString(),
                              QStringLiteral("local"),
                              5000);
}

void TestAppAgentMove::startOnTwoDrives(qint64 musicFree)
{
    constexpr qint64 kHomeFree = 1500LL * 1024 * 1024 * 1024;
    m_qbt.freeOnDisk = kHomeFree;
    const QString home = m_home->path();
    const QString music = home + QStringLiteral("/music");
    start([home, music, musicFree](const QString &path) {
        omaseed::core::StorageReading reading;
        const auto drive = [&](const QString &root, qint64 free, quint64 device) {
            reading.valid = true;
            reading.exists = true;
            reading.rootPath = root;
            reading.bytesFree = free;
            reading.bytesTotal = free * 2;
            reading.device = device;
            reading.fileSystem = QStringLiteral("ext4");
        };
        if (path.startsWith(music))
            drive(music, musicFree, 2);
        else if (path.startsWith(home))
            drive(home, kHomeFree, 1);
        return reading;
    });
}

int TestAppAgentMove::sent(const QByteArray &path) const
{
    int count = 0;
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith(path))
            ++count;
    return count;
}

// C50 GT3: the Moves line is off by default.
void TestAppAgentMove::movesOffIsNotAllowed()
{
    start();
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    const QJsonObject object = run(*m_service, moveJson(m_home->path() + QStringLiteral("/music")));
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("Moves is off")),
             qPrintable(messageOf(object)));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// #388: right after a start omaseed doesn't know yet whether it sees the disks. The word waits for
// that, then finds the name already there.
void TestAppAgentMove::aMoveWaitsUntilTheDisksAreKnown()
{
    m_qbt.freeOnDisk = -2; // not said yet
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    QFile there(music + QStringLiteral("/Lantern Festival"));
    QVERIFY(there.open(QIODevice::WriteOnly) && there.write("other") == 5);
    there.close();
    const auto pending = begin(*m_service, dryRunOf(moveLine({kLantern}, music)));
    QTest::qWait(400);
    QVERIFY2(pending->replies == 0, qPrintable(pending->json));
    m_qbt.freeOnDisk = -1;
    const QJsonObject object = finish(pending);
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    const QJsonArray failed = object.value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QVERIFY2(failed.first()
                 .toObject()
                 .value(QLatin1String("message"))
                 .toString()
                 .contains(QStringLiteral("already")),
             qPrintable(compact(object)));
}

// C45 V15, V17: the ask says where, how much and the room; allowed, the job starts and the word
// answers at its start with its id. V18: its record, the story and the strip say by an agent.
void TestAppAgentMove::askedAllowedStartsAJobByAnAgent()
{
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    // A hand-edited allow still asks (C50 GT3).
    m_app->setAgentMoves(QStringLiteral("allow"));
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    QStringList heard;
    m_service->setAsking([&heard](uint pid, const QString &words) {
        heard << QStringLiteral("%1 %2").arg(pid).arg(words);
    });
    const QString music = m_home->path() + QStringLiteral("/music");
    const auto pending = begin(*m_service, moveJson(music));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    // docs/62 §5: the asking CLI (its pid) is told, to say so before it waits.
    QCOMPARE(heard,
             QStringList{QStringLiteral("4242 Asking in omaseed's window… moves always ask.")});
    m_service->setAsking({});
    const QVariantMap request = ask->request();
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to move a torrent"));
    const QVariantList torrents = request.value(QStringLiteral("torrents")).toList();
    QCOMPARE(torrents.size(), 1);
    QCOMPARE(torrents.first().toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("Lantern Festival"));
    QCOMPARE(torrents.first().toMap().value(QStringLiteral("line")).toString(), QString());
    const QString where = request.value(QStringLiteral("where")).toString();
    QVERIFY2(where.startsWith(QStringLiteral("to %1 · 4.0 KB · ").arg(music)) ||
                 where.startsWith(QStringLiteral("to %1 · 4 KB · ").arg(music)),
             qPrintable(where));
    QVERIFY2(where.endsWith(QStringLiteral(" free there")) ||
                 where.endsWith(QStringLiteral("on the same drive")),
             qPrintable(where));
    QVERIFY(request.value(QStringLiteral("note"))
                .toString()
                .contains(QStringLiteral("Moves always ask")));
    QCOMPARE(request.value(QStringLiteral("allowText")).toString(),
             QStringLiteral("allow the move"));
    QCOMPARE(pending->replies, 0);
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);

    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral(
                             "^agent: move on Lantern Festival, allowed in the window")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QCOMPARE(object.value(QLatin1String("asked")).toBool(), true);
    QVERIFY2(object.value(QLatin1String("job")).toString().startsWith(QStringLiteral("j-")),
             qPrintable(QJsonDocument(object).toJson()));
    QCOMPARE(object.value(QLatin1String("to")).toString(), music);
    QCOMPARE(object.value(QLatin1String("done")).toArray().size(), 1);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Moving 1 torrent to %1: omaseed moves follows it").arg(music));
    QTRY_COMPARE_WITH_TIMEOUT(sent("/api/v2/torrents/setLocation"), 1, 5000);
    // The stand-in may have landed it by now: its record then says who, below.
    if (m_app->move()->history().isEmpty())
        QCOMPARE(m_app->move()->job()->spec().value(QStringLiteral("by")).toString(),
                 QStringLiteral("agent"));

    // It lands: the record keeps who started it, the story says so, and the strip.
    QTRY_VERIFY_WITH_TIMEOUT(!m_app->move()->history().isEmpty(), 8000);
    QCOMPARE(m_app->move()->history().newest()->by, QStringLiteral("agent"));
    bool said = false;
    for (const QVariant &line : m_app->torrentStory(kLantern)) {
        const QVariantMap event = line.toMap();
        if (event.value(QStringLiteral("title")).toString().startsWith(QStringLiteral("Moved to")))
            said = event.value(QStringLiteral("detail"))
                       .toString()
                       .endsWith(QStringLiteral("by an agent"));
    }
    QVERIFY(said);
    QTRY_COMPARE_WITH_TIMEOUT(
        m_app->outcomes()->current().value(QStringLiteral("agent")).toString(),
        QStringLiteral("by an agent"),
        5000);
}

// #355: a poll's answer made before the move was sent, and read after it, still has the torrent at
// its old folder. On a busy machine the stand-in's did, and each said it was a full update, which a
// job takes for a restart that lost the move.
void TestAppAgentMove::anAnswerFromBeforeTheMoveSendsNothingAgain()
{
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const auto pending = begin(*m_service, moveJson(m_home->path() + QStringLiteral("/music")));
    QTRY_VERIFY_WITH_TIMEOUT(m_app->agentAsk()->isOpen(), 5000);
    m_server->hold = true;
    QTRY_VERIFY_WITH_TIMEOUT(m_server->heldCount() > 0, 5000);
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^agent: move on Lantern Festival")));
    m_app->agentAsk()->allow();
    QTRY_COMPARE_WITH_TIMEOUT(sent("/api/v2/torrents/setLocation"), 1, 5000);
    m_server->release();
    QCOMPARE(finish(pending).value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QTRY_VERIFY_WITH_TIMEOUT(!m_app->move()->history().isEmpty(), 8000);
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 1);
}

// C15: a check that blocks the sheet's move refuses it, in the sheet's words, before any ask.
void TestAppAgentMove::aPlanThatCantMoveIsRefused()
{
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    const QJsonObject object = run(*m_service, moveJson(m_qbt.lib));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QCOMPARE(messageOf(object), QStringLiteral("Not moved: It is already at %1.").arg(m_qbt.lib));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// C18 D7, PLAN Q7: move-back takes a landed move's id (or 8+ of its first characters); one it
// doesn't keep is refused; a landed one asks, each torrent "back to" where it was.
void TestAppAgentMove::moveBack()
{
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    // Only the refusal in the window is noted: an unknown id is the agent's mistake.
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^agent: move-back on Lantern Festival, "
                                                           "refused in the window")));
    QJsonObject object =
        run(*m_service, QStringLiteral(R"({"action":"move-back","move":"nosuchmove"})"));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY2(messageOf(object).contains(QStringLiteral("keeps no landed move nosuchmove")),
             qPrintable(messageOf(object)));

    // A move of the window's own, landed.
    QVERIFY(m_app->move()->startSelection(
        {kLantern}, m_home->path() + QStringLiteral("/music"), QStringLiteral("oneFolder")));
    QTRY_VERIFY_WITH_TIMEOUT(!m_app->move()->history().isEmpty(), 8000);
    QVERIFY(m_app->move()->history().newest()->by.isEmpty());
    const QString id = m_app->move()->history().newest()->id;

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending =
        begin(*m_service, QStringLiteral(R"({"action":"move-back","move":"%1"})").arg(id.left(8)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(ask->request().value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to move a torrent back"));
    QCOMPARE(ask->request()
                 .value(QStringLiteral("torrents"))
                 .toList()
                 .first()
                 .toMap()
                 .value(QStringLiteral("line"))
                 .toString(),
             QStringLiteral("back to %1").arg(m_qbt.lib));
    QVERIFY(ask->request()
                .value(QStringLiteral("where"))
                .toString()
                .startsWith(QStringLiteral("each back to where it was · ")));
    QCOMPARE(ask->request().value(QStringLiteral("allowText")).toString(),
             QStringLiteral("allow the move back"));
    ask->refuse();
    object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("refused"));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QCOMPARE(m_qbt.savePath.value(kLantern), m_home->path() + QStringLiteral("/music"));
}

// GT5: every check made, nothing asked, nothing sent.
void TestAppAgentMove::dryRunAsksNothing()
{
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    QJsonObject options = QJsonDocument::fromJson(moveJson(music).toUtf8()).object();
    options.insert(QStringLiteral("dryRun"), true);
    const QJsonObject object =
        run(*m_service, QString::fromUtf8(QJsonDocument(options).toJson(QJsonDocument::Compact)));
    QCOMPARE(object.value(QLatin1String("dryRun")).toBool(), true);
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("move would ask in omaseed's window · 1 torrent to %1").arg(music));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// What busctl might send that the CLI never does.
void TestAppAgentMove::busUsage()
{
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    for (const char *options :
         {R"({"action":"move","torrents":["3f9a1c0ea"]})",
          R"({"action":"move","to":"/x"})",
          R"({"action":"move-back"})",
          R"({"action":"move-back","move":"abcdefgh","torrents":["3f9a1c0ea"]})"}) {
        const QJsonObject object = run(*m_service, QString::fromUtf8(options));
        QCOMPARE(codeOf(object), QStringLiteral("usage"));
    }
}

// #324: a torrent whose folder is already at the destination (with files of its own) is left
// out by name and why: in the dry run's skipped[] and outcome, in a refusal, in a plan's line.
void TestAppAgentMove::aFolderInTheWayIsNamed()
{
    const QString music = m_home->path() + QStringLiteral("/music");
    QVERIFY(QDir().mkpath(music + QStringLiteral("/Lantern Festival")));
    {
        QFile shot(music + QStringLiteral("/Lantern Festival/shot.png"));
        QVERIFY(shot.open(QIODevice::WriteOnly));
        shot.write(QByteArray(100, 'p'));
    }
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));

    QJsonObject object = run(*m_service, dryRunOf(moveLine({kLantern, kHarbour}, music)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    const QJsonArray torrents = object.value(QLatin1String("torrents")).toArray();
    QCOMPARE(torrents.size(), 1);
    QCOMPARE(torrents.first().toObject().value(QLatin1String("hash")).toString(), kHarbour);
    const QJsonArray skipped = object.value(QLatin1String("skipped")).toArray();
    QCOMPARE(skipped.size(), 1);
    const QJsonObject left = skipped.first().toObject();
    QCOMPARE(left.value(QLatin1String("hash")).toString(), kLantern);
    QCOMPARE(left.value(QLatin1String("name")).toString(), QStringLiteral("Lantern Festival"));
    QCOMPARE(left.value(QLatin1String("why")).toString(), QStringLiteral("exists-at-destination"));
    QVERIFY2(
        left.value(QLatin1String("message"))
            .toString()
            .startsWith(QStringLiteral("its folder Lantern Festival is already in %1 (a folder "
                                       "of ")
                            .arg(music)),
        qPrintable(left.value(QLatin1String("message")).toString()));
    QVERIFY(left.value(QLatin1String("message"))
                .toString()
                .endsWith(QStringLiteral("move it aside, move, then merge it back")));
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("move would ask in omaseed's window · 1 of 2 torrents to %1 · 1 left "
                            "out: their folder is already there")
                 .arg(music));

    // Alone, it is refused, and the refusal says why for it.
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    object = run(*m_service, compact(moveLine({kLantern}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY2(
        messageOf(object).contains(
            QStringLiteral("left out. Its folder Lantern Festival is already in %1").arg(music)),
        qPrintable(messageOf(object)));
    const QJsonArray failed = object.value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QLatin1String("code")).toString(),
             QStringLiteral("exists-at-destination"));

    // A plan's line carries it, and the plan's last line says it.
    object = run(*m_service, planOf({moveLine({kLantern, kHarbour}, music)}));
    const QJsonObject line = object.value(QLatin1String("lines")).toArray().first().toObject();
    QCOMPARE(line.value(QLatin1String("skipped")).toArray().size(), 1);
    QCOMPARE(line.value(QLatin1String("torrents")).toArray().size(), 1);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Would ask once, for 1 move. 1 torrent left out: each line's skipped "
                            "says why."));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// #325: an incomplete torrent counts at its full size where it lands: 4 KB on disk fits the
// drive, its 50 GiB doesn't, so the dry run and the real run refuse it (no-room) with the drive's
// numbers, before anything is asked.
void TestAppAgentMove::noRoomAtFullSize()
{
    constexpr qint64 kGiB = 1024LL * 1024 * 1024;
    m_qbt.fullSize.insert(kLantern, 50 * kGiB);
    m_qbt.preallocate = 1;
    startOnTwoDrives(10 * kGiB);
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kLantern).size, 50 * kGiB, 5000);
    bool known = false;
    QTRY_VERIFY_WITH_TIMEOUT((m_app->preallocatesForMoves(&known), known), 5000);

    QJsonObject object = run(*m_service, dryRunOf(moveLine({kLantern, kHarbour}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("no-room"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not moved: no room on %1: what lands there needs 50.0 GB (1 "
                                "incomplete torrent counted at full size, pre-allocated")
                     .arg(music)),
             qPrintable(messageOf(object)));
    QVERIFY2(messageOf(object).contains(QStringLiteral("it has 10.0 GB free and you keep 2.00 GB "
                                                       "free")),
             qPrintable(messageOf(object)));
    const QJsonArray room = object.value(QLatin1String("room")).toArray();
    QCOMPARE(room.size(), 1);
    QCOMPARE(room.first().toObject().value(QLatin1String("needs")).toInteger(),
             50 * kGiB + kFileSize);
    QCOMPARE(room.first().toObject().value(QLatin1String("free")).toInteger(), 10 * kGiB);
    QCOMPARE(room.first().toObject().value(QLatin1String("keep")).toInteger(), 2 * kGiB);
    QCOMPARE(room.first().toObject().value(QLatin1String("room")).toInteger(), 8 * kGiB);
    QVERIFY(room.first().toObject().value(QLatin1String("preallocated")).toBool());
    QCOMPARE(object.value(QLatin1String("failed")).toArray().size(), 2);

    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    object = run(*m_service, compact(moveLine({kLantern}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("no-room"));
    QVERIFY(!m_app->agentAsk()->isOpen());

    // The complete one alone fits, and its room says so.
    object = run(*m_service, dryRunOf(moveLine({kHarbour}, music)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(object.value(QLatin1String("room"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("needs"))
                 .toInteger(),
             kFileSize);
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// #325: two lines each fit the drive alone; together they don't, so the plan refuses both.
void TestAppAgentMove::noRoomAcrossAPlan()
{
    constexpr qint64 kGiB = 1024LL * 1024 * 1024;
    m_qbt.fullSize.insert(kLantern, 2 * kGiB);
    m_qbt.fullSize.insert(kHarbour, 2 * kGiB);
    startOnTwoDrives(5 * kGiB);
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).size, 2 * kGiB, 5000);

    QJsonObject object = run(*m_service, planOf({moveLine({kLantern}, music)}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));

    object = run(*m_service, planOf({moveLine({kLantern}, music), moveLine({kHarbour}, music)}));
    QCOMPARE(codeOf(object), QStringLiteral("no-room"));
    const QJsonArray lines = object.value(QLatin1String("lines")).toArray();
    QCOMPARE(lines.size(), 2);
    for (const QJsonValue &value : lines) {
        const QJsonObject line = value.toObject();
        QCOMPARE(line.value(QLatin1String("would")).toString(), QStringLiteral("refused"));
        QCOMPARE(
            line.value(QLatin1String("error")).toObject().value(QLatin1String("code")).toString(),
            QStringLiteral("no-room"));
        const QJsonArray torrents = line.value(QLatin1String("torrents")).toArray();
        QCOMPARE(torrents.size(), 1);
        QVERIFY2(
            torrents.first()
                .toObject()
                .value(QLatin1String("message"))
                .toString()
                .contains(QStringLiteral("(lines 1, 2 of the plan together)")),
            qPrintable(torrents.first().toObject().value(QLatin1String("message")).toString()));
    }
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// C56 RF7 (#325's Done when): a plan that overfills the music drive with an incomplete torrent
// is refused in --dry-run while qBittorrent pre-allocates; with pre-allocation off it fits (the
// torrent counts what it has on disk), and the dry run says each drive's take and what's left.
// A move on the drive it is already on (a rename) adds nothing there.
void TestAppAgentMove::noRoomOnlyWherePreallocated()
{
    constexpr qint64 kGiB = 1024LL * 1024 * 1024;
    m_qbt.fullSize.insert(kLantern, 9 * kGiB);
    m_qbt.preallocate = 0;
    startOnTwoDrives(10 * kGiB);
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kLantern).size, 9 * kGiB, 5000);
    bool known = false;
    QTRY_VERIFY_WITH_TIMEOUT((m_app->preallocatesForMoves(&known), known), 5000);
    QVERIFY(!m_app->preallocatesForMoves());

    // Off: 8 KB lands on music, which has 8 GiB of room beyond what is kept.
    const QString plan = planOf({moveLine({kLantern}, music), moveLine({kHarbour}, music)});
    QJsonObject object = run(*m_service, plan);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QJsonArray room = object.value(QLatin1String("room")).toArray();
    QCOMPARE(room.size(), 1);
    QJsonObject drive = room.first().toObject();
    QCOMPARE(drive.value(QLatin1String("drive")).toString(), music);
    QCOMPARE(drive.value(QLatin1String("needs")).toInteger(), 2 * kFileSize);
    QCOMPARE(drive.value(QLatin1String("room")).toInteger(), 8 * kGiB);
    QCOMPARE(drive.value(QLatin1String("keep")).toInteger(), 2 * kGiB);
    QCOMPARE(drive.value(QLatin1String("lines")).toArray(), (QJsonArray{1, 2}));
    QVERIFY(!drive.value(QLatin1String("preallocated")).toBool());
    omaseed::core::AgentText::TextStyle wide;
    wide.width = 1000;
    const QString text = omaseed::core::AgentText::doPlan(object, wide);
    QVERIFY2(text.contains(QStringLiteral("  %1: takes ").arg(music)) &&
                 text.contains(QStringLiteral(" (1 incomplete as on disk: not pre-allocated), ")) &&
                 text.contains(QStringLiteral(" left beyond the 2.00 GB you keep\n")),
             qPrintable(text));

    // A move on the drive it is on adds nothing there: no room line for the library's drive.
    const QString other = m_home->path() + QStringLiteral("/other");
    QVERIFY(QDir().mkpath(other));
    object = run(*m_service, dryRunOf(moveLine({kLantern}, other)));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY2(object.value(QLatin1String("room")).toArray().isEmpty(), qPrintable(compact(object)));

    // On: the incomplete one counts its 9 GiB and the plan is refused before anything is asked.
    m_qbt.preallocate = 1;
    m_app->serverPrefs()->reload();
    QTRY_VERIFY_WITH_TIMEOUT(m_app->preallocatesForMoves(), 5000);
    object = run(*m_service, plan);
    QCOMPARE(codeOf(object), QStringLiteral("no-room"));
    const QJsonArray lines = object.value(QLatin1String("lines")).toArray();
    QCOMPARE(lines.size(), 2);
    QVERIFY2(lines.first()
                 .toObject()
                 .value(QLatin1String("error"))
                 .toObject()
                 .value(QLatin1String("message"))
                 .toString()
                 .contains(QStringLiteral("counted at full size, pre-allocated")),
             qPrintable(compact(lines.first().toObject())));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// #320, board 26: a move of one torrent of a pair sharing its files refuses before any ask,
// naming the other and where it stays; both in one move would ask. In a plan, a line taking the
// other elsewhere is named with its folder, and the plan runs none.
void TestAppAgentMove::aSharedPairSplitIsRefused()
{
    m_qbt.twins = true;
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    const QString other = m_home->path() + QStringLiteral("/other");
    QVERIFY(QDir().mkpath(other));
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).name,
                              QStringLiteral("Lantern Festival"),
                              5000);

    QJsonObject object = run(*m_service, dryRunOf(moveLine({kLantern}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("splits-shared"));
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not moved: Lantern Festival would go to %1 and its files with "
                                "it, from under Lantern Festival (staying in %2).")
                     .arg(music, m_qbt.lib)),
             qPrintable(messageOf(object)));
    const QJsonArray refused = object.value(QLatin1String("refused")).toArray();
    QCOMPARE(refused.size(), 1);
    QCOMPARE(refused.first().toObject().value(QLatin1String("hash")).toString(), kLantern);
    const QJsonObject with =
        refused.first().toObject().value(QLatin1String("with")).toArray().first().toObject();
    QCOMPARE(with.value(QLatin1String("hash")).toString(), kHarbour);
    QCOMPARE(with.value(QLatin1String("folder")).toString(), m_qbt.lib);

    // The real run refuses the same, nothing asked.
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    object = run(*m_service, compact(moveLine({kLantern}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("splits-shared"));
    QVERIFY(!m_app->agentAsk()->isOpen());

    // Both in one move: they go together, so it would ask.
    object = run(*m_service, dryRunOf(moveLine({kLantern, kHarbour}, music)));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));

    // A plan sending them to two folders: each line refused, naming the other line.
    object = run(*m_service, planOf({moveLine({kLantern}, music), moveLine({kHarbour}, other)}));
    QCOMPARE(codeOf(object), QStringLiteral("splits-shared"));
    const QJsonArray lines = object.value(QLatin1String("lines")).toArray();
    QCOMPARE(lines.size(), 2);
    const QJsonObject first =
        lines.at(0).toObject().value(QLatin1String("torrents")).toArray().first().toObject();
    QCOMPARE(first.value(QLatin1String("hash")).toString(), kLantern);
    QCOMPARE(first.value(QLatin1String("code")).toString(), QStringLiteral("splits-shared"));
    const QJsonObject twin = first.value(QLatin1String("with")).toArray().first().toObject();
    QCOMPARE(twin.value(QLatin1String("line")).toInt(), 2);
    QCOMPARE(twin.value(QLatin1String("to")).toString(), other);
    QVERIFY2(first.value(QLatin1String("message"))
                 .toString()
                 .endsWith(QStringLiteral("(line 2 moves it to %1)").arg(other)),
             qPrintable(first.value(QLatin1String("message")).toString()));
    QCOMPARE(lines.at(1).toObject().value(QLatin1String("would")).toString(),
             QStringLiteral("refused"));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// #417 (C96 MB1): a move back of a torrent whose files one outside that move uses is refused before
// any ask, naming the other; the window's own stays open. In a plan, two lines that split them name
// each other. Once the other is elsewhere, it asks.
void TestAppAgentMove::aMoveBackFromUnderAnotherIsRefused()
{
    m_qbt.twins = true;
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    const QString other = m_home->path() + QStringLiteral("/other");
    QVERIFY(QDir().mkpath(other));
    QVERIFY(m_app->move()->startSelection({kLantern}, music, QStringLiteral("oneFolder")));
    QTRY_VERIFY_WITH_TIMEOUT(!m_app->move()->history().isEmpty(), 8000);
    const QString id = m_app->move()->history().newest()->id;
    m_qbt.savePath.insert(kHarbour, music); // located there, say
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).savePath, music, 8000);
    const int sentBefore = sent("/api/v2/torrents/setLocation");

    const QJsonObject back{{QStringLiteral("action"), QStringLiteral("move-back")},
                           {QStringLiteral("move"), id}};
    QTest::ignoreMessage(
        QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move-back.*would split torrents")));
    for (const QString &options : {dryRunOf(back), compact(back)}) {
        const QJsonObject object = run(*m_service, options);
        QCOMPARE(codeOf(object), QStringLiteral("splits-shared"));
        QVERIFY2(messageOf(object).startsWith(
                     QStringLiteral("Not moved back: Lantern Festival would go to %1 and its files "
                                    "with it, from under Lantern Festival (staying in %2).")
                         .arg(m_qbt.lib, music)),
                 qPrintable(messageOf(object)));
        QVERIFY(!object.contains(QLatin1String("to")));
        const QJsonArray refused = object.value(QLatin1String("refused")).toArray();
        QCOMPARE(refused.size(), 1);
        const QJsonObject torrent = refused.first().toObject();
        QCOMPARE(torrent.value(QLatin1String("hash")).toString(), kLantern);
        QCOMPARE(torrent.value(QLatin1String("to")).toString(), m_qbt.lib);
        const QJsonObject with = torrent.value(QLatin1String("with")).toArray().first().toObject();
        QCOMPARE(with.value(QLatin1String("hash")).toString(), kHarbour);
        QCOMPARE(with.value(QLatin1String("folder")).toString(), music);
    }
    QVERIFY(!m_app->agentAsk()->isOpen());
    QVERIFY(m_app->move()->planBackOf(id).value(QStringLiteral("canMove")).toBool());

    QJsonObject object = run(*m_service, planOf({moveLine({kHarbour}, other), back}));
    QCOMPARE(codeOf(object), QStringLiteral("splits-shared"));
    const QJsonArray lines = object.value(QLatin1String("lines")).toArray();
    QCOMPARE(lines.size(), 2);
    const QStringList folders{m_qbt.lib, other}; // where the other line takes its torrent
    for (int i : {0, 1}) {
        const QJsonObject line = lines.at(i).toObject();
        QCOMPARE(line.value(QLatin1String("would")).toString(), QStringLiteral("refused"));
        const QString message = line.value(QLatin1String("torrents"))
                                    .toArray()
                                    .first()
                                    .toObject()
                                    .value(QLatin1String("message"))
                                    .toString();
        QVERIFY2(message.startsWith(QStringLiteral("Lantern Festival would go to %1 and its files")
                                        .arg(folders.at(1 - i))) &&
                     message.endsWith(
                         QStringLiteral("(line %1 moves it to %2)").arg(2 - i).arg(folders.at(i))),
                 qPrintable(message));
    }
    QCOMPARE(sent("/api/v2/torrents/setLocation"), sentBefore);

    m_qbt.savePath.insert(kHarbour, other);
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).savePath, other, 8000);
    object = run(*m_service, dryRunOf(back));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
}

// #320: a torrent whose files had left its folder before its turn (the one sharing them took
// them elsewhere) isn't sent: it fails, saying where they are, and no landed move is recorded.
void TestAppAgentMove::aMoveWhoseFilesLeftFails()
{
    // The twin moved first, to music, with the files; Lantern still points at lib.
    m_qbt.twins = true;
    const QString music = m_home->path() + QStringLiteral("/music");
    QVERIFY(QDir().rename(m_qbt.lib + QStringLiteral("/Lantern Festival"),
                          music + QStringLiteral("/Lantern Festival")));
    m_qbt.savePath.insert(kHarbour, music);
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString other = m_home->path() + QStringLiteral("/other");
    QVERIFY(QDir().mkpath(other));
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).savePath, music, 5000);

    QSignalSpy notes(m_app->move(), &omaseed::app::MoveController::note);
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, compact(moveLine({kLantern}, other)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));

    QTRY_VERIFY_WITH_TIMEOUT(!notes.isEmpty(), 5000);
    const QList<QVariant> note = notes.first();
    QCOMPARE(note.at(0).toString(),
             QStringLiteral("Lantern Festival didn't move: its files had already left %1: "
                            "Lantern Festival, which shares them, has them in %2")
                 .arg(m_qbt.lib, music));
    QVERIFY(note.at(2).toBool());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
    QVERIFY(m_app->move()->history().isEmpty());
    QCOMPARE(m_app->engine()->torrents()->torrent(kLantern).savePath, m_qbt.lib);
}

// #402 (C55 SF2, amended): both of a pair sharing its files, moved together: the first takes the
// files, so the second is pointed at them there and rechecked, not failed. It is in error by then,
// which says nothing of a person's stop: the server is asked, and one stopped isn't started.
void TestAppAgentMove::aSharedPairMovesTogether_data()
{
    QTest::addColumn<bool>("stopped");
    QTest::newRow("it runs") << false;
    QTest::newRow("a person stopped the second") << true;
}

void TestAppAgentMove::aSharedPairMovesTogether()
{
    QFETCH(const bool, stopped);
    if (stopped)
        m_qbt.stopped << kHarbour;
    m_qbt.twins = true;
    m_qbt.seeding = true;
    const QString music = m_home->path() + QStringLiteral("/music");
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).name,
                              QStringLiteral("Lantern Festival"),
                              5000);
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, compact(moveLine({kLantern, kHarbour}, music)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    ask->allow();
    const QJsonObject object = finish(pending);
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));

    QTRY_VERIFY_WITH_TIMEOUT(!m_app->move()->history().isEmpty(), 8000);
    const omaseed::core::MoveRecord record = *m_app->move()->history().newest();
    QCOMPARE(record.to, (QHash<QString, QString>{{kLantern, music}, {kHarbour, music}}));
    QVERIFY(record.usedCopy.isEmpty()); // no copy of its own to delete or keep
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 2);
    QCOMPARE(sent("/api/v2/torrents/recheck"), 1);
    // Asked as the move ended: the request may still be on its way.
    if (!stopped)
        QTRY_COMPARE_WITH_TIMEOUT(sent("/api/v2/torrents/start"), 1, 5000);
    QCOMPARE(sent("/api/v2/torrents/start"), stopped ? 0 : 1);
    for (const QString &hash : {kLantern, kHarbour})
        QCOMPARE(m_app->engine()->torrents()->torrent(hash).savePath, music);
    QVERIFY(QFile::exists(music + QStringLiteral("/Lantern Festival/a.flac")));

    // #417: and back together: neither is outside that move.
    const QJsonObject back = run(*m_service,
                                 dryRunOf({{QStringLiteral("action"), QStringLiteral("move-back")},
                                           {QStringLiteral("move"), record.id}}));
    QVERIFY2(codeOf(back).isEmpty(), qPrintable(messageOf(back)));
    QCOMPARE(back.value(QLatin1String("torrents")).toArray().size(), 2);
}

// #402: the first of a pair landed with the files and the second waits to be pointed at them, its
// save path still where it was. A delete of the first with its files finds it all the same: the
// window's confirm, an agent's, and the delete itself, which keeps them.
void TestAppAgentMove::aDeleteCountsWhereAPairsSecondOneGoes()
{
    m_qbt.twins = true;
    m_qbt.seeding = true;
    m_qbt.holdsRePoint = true;
    const QString music = m_home->path() + QStringLiteral("/music");
    start();
    m_app->setAgentDelete(QStringLiteral("ask"));
    omaseed::core::TorrentModel *torrents = m_app->engine()->torrents();
    QTRY_COMPARE_WITH_TIMEOUT(
        torrents->torrent(kHarbour).name, QStringLiteral("Lantern Festival"), 5000);
    QVERIFY(
        m_app->move()->startSelection({kLantern, kHarbour}, music, QStringLiteral("oneFolder")));
    const omaseed::core::MoveJob *job = m_app->move()->job();
    QTRY_COMPARE_WITH_TIMEOUT(job->count(omaseed::core::MoveJob::Step::Pointing), 1, 8000);
    const bool lanternFirst = m_qbt.savePath.value(kLantern) == music;
    const QString first = lanternFirst ? kLantern : kHarbour;
    const QString second = lanternFirst ? kHarbour : kLantern;
    QCOMPARE(torrents->torrent(first).savePath, music);
    QCOMPARE(torrents->torrent(second).savePath, m_qbt.lib);

    // The window's confirm.
    QVariantMap shared = m_app->sharedData({first}, true);
    QTRY_VERIFY(!(shared = m_app->sharedData({first})).value(QStringLiteral("pending")).toBool());
    QCOMPARE(shared.value(QStringLiteral("outside")).toStringList(), QStringList{second});

    // An agent's: refused, the other named.
    const QJsonObject object =
        run(*m_service,
            compact(QJsonObject{{QStringLiteral("action"), QStringLiteral("delete")},
                                {QStringLiteral("torrents"), QJsonArray{first}}}));
    QCOMPARE(codeOf(object), QStringLiteral("shares-files"));

    // The delete itself, whatever was asked before it.
    m_app->remove({first}, true);
    QTRY_COMPARE_WITH_TIMEOUT(sent("/api/v2/torrents/delete"), 1, 5000);
    for (const Recorded &request : std::as_const(m_server->requests))
        if (request.target.startsWith("/api/v2/torrents/delete"))
            QVERIFY2(request.body.contains("deleteFiles=false"), request.body.constData());
    QTest::qWait(200);
    QVERIFY(QFile::exists(music + QStringLiteral("/Lantern Festival/a.flac")));
}

// C56 RF5 (#341): the same release from two folders (they share nothing where they are), moved
// to one folder by two lines of a plan: both land on one file, so both lines are refused in the
// dry run, each torrent named with the other's line and the path. One move of both is the same.
// (The pair sharing its folder, moved together, would ask: aSharedPairSplitIsRefused.)
void TestAppAgentMove::landingOnOneFileIsRefused()
{
    m_qbt.twins = true;
    const QString far = m_home->path() + QStringLiteral("/far");
    QVERIFY(QDir().mkpath(far + QStringLiteral("/Lantern Festival")));
    QFile copy(far + QStringLiteral("/Lantern Festival/a.flac"));
    QVERIFY(copy.open(QIODevice::WriteOnly));
    copy.write(QByteArray(kFileSize, 'x'));
    copy.close();
    m_qbt.savePath.insert(kHarbour, far);
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    const QString music = m_home->path() + QStringLiteral("/music");
    const QString path = music + QStringLiteral("/Lantern Festival/a.flac");
    QTRY_COMPARE_WITH_TIMEOUT(m_app->engine()->torrents()->torrent(kHarbour).savePath, far, 5000);

    QJsonObject object =
        run(*m_service, planOf({moveLine({kLantern}, music), moveLine({kHarbour}, music)}));
    QCOMPARE(codeOf(object), QStringLiteral("lands-on-same-file"));
    const QJsonArray lines = object.value(QLatin1String("lines")).toArray();
    QCOMPARE(lines.size(), 2);
    for (int i = 0; i < 2; ++i) {
        const QJsonObject line = lines.at(i).toObject();
        QCOMPARE(line.value(QLatin1String("would")).toString(), QStringLiteral("refused"));
        const QJsonArray torrents = line.value(QLatin1String("torrents")).toArray();
        QCOMPARE(torrents.size(), 1);
        const QJsonObject torrent = torrents.first().toObject();
        QCOMPARE(torrent.value(QLatin1String("hash")).toString(), i == 0 ? kLantern : kHarbour);
        QCOMPARE(torrent.value(QLatin1String("code")).toString(),
                 QStringLiteral("lands-on-same-file"));
        QCOMPARE(torrent.value(QLatin1String("line")).toInt(), i + 1);
        QCOMPARE(torrent.value(QLatin1String("path")).toString(), path);
        const QJsonObject other = torrent.value(QLatin1String("with")).toArray().first().toObject();
        QCOMPARE(other.value(QLatin1String("hash")).toString(), i == 0 ? kHarbour : kLantern);
        QCOMPARE(other.value(QLatin1String("line")).toInt(), 2 - i);
        QCOMPARE(other.value(QLatin1String("folder")).toString(), i == 0 ? far : m_qbt.lib);
        QCOMPARE(torrent.value(QLatin1String("message")).toString(),
                 QStringLiteral("Lantern Festival (line %1) would land on %2, where Lantern "
                                "Festival (line %3) would land too")
                     .arg(i + 1)
                     .arg(path)
                     .arg(2 - i));
    }

    // One move of both: refused the same, before any ask.
    object = run(*m_service, dryRunOf(moveLine({kLantern, kHarbour}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("lands-on-same-file"));
    QCOMPARE(object.value(QLatin1String("refused")).toArray().size(), 2);
    QVERIFY2(messageOf(object).startsWith(
                 QStringLiteral("Not moved: Lantern Festival would land on %1").arg(path)),
             qPrintable(messageOf(object)));

    // Each to its own folder: nothing meets.
    const QString other = m_home->path() + QStringLiteral("/other");
    QVERIFY(QDir().mkpath(other));
    object = run(*m_service, planOf({moveLine({kLantern}, music), moveLine({kHarbour}, other)}));
    QVERIFY2(codeOf(object).isEmpty(), qPrintable(messageOf(object)));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 0);
}

// C56 RF7 (#325): the window's own move pauses before a send that would leave the drive under
// what the person keeps free; moves says what waits and the room, and an agent takes the band's
// choices through do, always asked.
void TestAppAgentMove::aMovePausedForRoomEndedByAnAgent()
{
    constexpr qint64 kGiB = 1024LL * 1024 * 1024;
    // The music drive has room when the move starts; once the first torrent is sent it is down
    // to 1 GiB, under the 2 GiB the person keeps free, so the second waits.
    auto musicFree = std::make_shared<qint64>(10 * kGiB);
    m_qbt.freeOnDisk = 1500 * kGiB;
    const QString home = m_home->path();
    const QString music = home + QStringLiteral("/music");
    m_server->setHandler([this, musicFree](const Recorded &request, int) {
        if (request.target.startsWith("/api/v2/torrents/setLocation"))
            *musicFree = 1024LL * 1024 * 1024;
        return m_qbt.answer(request);
    });
    start([home, music, musicFree](const QString &path) {
        omaseed::core::StorageReading reading;
        reading.valid = true;
        reading.exists = true;
        reading.fileSystem = QStringLiteral("ext4");
        if (path.startsWith(music)) {
            reading.rootPath = music;
            reading.bytesFree = *musicFree;
            reading.device = 2;
        } else if (path.startsWith(home)) {
            reading.rootPath = home;
            reading.bytesFree = 1500 * kGiB;
            reading.device = 1;
        } else {
            reading.valid = false;
        }
        reading.bytesTotal = reading.bytesFree * 2;
        return reading;
    });
    QVERIFY(
        m_app->move()->startSelection({kLantern, kHarbour}, music, QStringLiteral("oneFolder")));
    const omaseed::core::MoveJob *job = m_app->move()->job();
    QTRY_VERIFY_WITH_TIMEOUT(job->state() == omaseed::core::MoveJob::State::Paused &&
                                 job->pauseReason() ==
                                     omaseed::core::MoveJob::PauseReason::NearlyFull,
                             5000);
    const QString id = omaseed::core::AgentAnswers::runningMoveId(job->startedAt());

    // moves: which torrent waits, what it needs, the drive's room and the choices.
    QJsonObject object;
    {
        auto pending = std::make_shared<Pending>();
        m_service->moves(QString(), [pending](const QString &reply) {
            pending->json = reply;
            ++pending->replies;
        });
        object = finish(pending);
    }
    const QJsonObject running = object.value(QLatin1String("running")).toArray().first().toObject();
    QCOMPARE(running.value(QLatin1String("id")).toString(), id);
    QCOMPARE(running.value(QLatin1String("pausedFor")).toString(), QStringLiteral("nearly-full"));
    const QJsonObject room = running.value(QLatin1String("room")).toObject();
    QCOMPARE(room.value(QLatin1String("drive")).toString(), music);
    QCOMPARE(room.value(QLatin1String("free")).toInteger(), 1 * kGiB);
    QCOMPARE(room.value(QLatin1String("keep")).toInteger(), 2 * kGiB);
    const QJsonObject waiting = room.value(QLatin1String("waiting")).toObject();
    const QString waits = waiting.value(QLatin1String("hash")).toString();
    QVERIFY2(waits == kLantern || waits == kHarbour, qPrintable(compact(room)));
    QCOMPARE(waiting.value(QLatin1String("name")).toString(), m_qbt.nameOf(waits));
    QCOMPARE(waiting.value(QLatin1String("needs")).toInteger(), kFileSize);
    QCOMPARE(room.value(QLatin1String("choices")).toArray(),
             (QJsonArray{QStringLiteral("move-resume"), QStringLiteral("move-end")}));

    const QString endJson = QStringLiteral(R"({"action":"move-end","move":"%1"})").arg(id);
    const QString resumeJson = QStringLiteral(R"({"action":"move-resume","move":"%1"})").arg(id);
    const auto stillPaused = [job]() {
        return job->state() == omaseed::core::MoveJob::State::Paused &&
               job->pauseReason() == omaseed::core::MoveJob::PauseReason::NearlyFull;
    };

    // The Moves line off (its default) refuses.
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move-end")));
    object = run(*m_service, endJson);
    QCOMPARE(codeOf(object), QStringLiteral("not-allowed"));
    QVERIFY(!m_app->agentAsk()->isOpen());
    QVERIFY(stillPaused());

    m_app->setAgentMoves(QStringLiteral("ask"));
    // A dry run asks nothing and changes nothing.
    object = run(*m_service, dryRunOf(QJsonDocument::fromJson(endJson.toUtf8()).object()));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(object.value(QLatin1String("move")).toString(), id);
    QCOMPARE(
        object.value(QLatin1String("room")).toObject().value(QLatin1String("keep")).toInteger(),
        2 * kGiB);
    QVERIFY(!m_app->agentAsk()->isOpen());
    QVERIFY(stillPaused());

    // Another id is refused before anything is asked.
    object = run(*m_service, QStringLiteral(R"({"action":"move-end","move":"j-nosuch"})"));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    QVERIFY(!m_app->agentAsk()->isOpen());

    // Asked and refused: still paused.
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^agent: move-end on .*refused in the "
                                                           "window")));
    auto pending = begin(*m_service, endJson);
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    QCOMPARE(ask->request().value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to end a move paused for room"));
    QCOMPARE(ask->request()
                 .value(QStringLiteral("torrents"))
                 .toList()
                 .first()
                 .toMap()
                 .value(QStringLiteral("name"))
                 .toString(),
             m_qbt.nameOf(waits));
    ask->refuse();
    object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("refused"));
    QVERIFY(stillPaused());

    // Resume allowed: the band's resume, and with no more room it pauses again.
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^agent: move-resume on .*allowed in "
                                                           "the window")));
    pending = begin(*m_service, resumeJson);
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    ask->allow();
    object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QVERIFY2(
        object.value(QLatin1String("outcome")).toString().contains(QStringLiteral("paused again")),
        qPrintable(compact(object)));
    QVERIFY(stillPaused());

    // End allowed: the band's end; the waiting one was never sent.
    QTest::ignoreMessage(QtInfoMsg,
                         QRegularExpression(QStringLiteral("^agent: move-end on .*allowed in the "
                                                           "window")));
    pending = begin(*m_service, endJson);
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    ask->allow();
    object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QVERIFY(!job->isActive());
    QCOMPARE(job->state(), omaseed::core::MoveJob::State::Ended);
    QCOMPARE(sent("/api/v2/torrents/setLocation"), 1);
    QCOMPARE(m_qbt.savePath.value(waits), m_qbt.lib);

    // Ended, the id names no running move.
    object = run(*m_service, endJson);
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
}

void TestAppAgentMove::copyAt(const QString &music, qint64 size)
{
    QVERIFY(QDir().mkpath(music + QStringLiteral("/Lantern Festival")));
    QFile copy(music + QStringLiteral("/Lantern Festival/a.flac"));
    QVERIFY(copy.open(QIODevice::WriteOnly));
    copy.write(QByteArray(size, 'x'));
    QFile cover(m_qbt.lib + QStringLiteral("/Lantern Festival/cover.jpg"));
    QVERIFY(cover.open(QIODevice::WriteOnly));
    cover.write(QByteArray(300, 'c'));
}

// DECISIONS C61 FT1, FT4, FT7 (#330): a torrent whose whole copy is already at the destination
// is the move's own: the dry run lists it in copies[] with what its source would lose and keep,
// the room counts it as needing none, the ask says it in a sentence with the bytes, and the
// allowed move starts with `useCopies`, the copy in done[] marked.
void TestAppAgentMove::aCopyAlreadyThereIsUsed()
{
    const QString music = m_home->path() + QStringLiteral("/music");
    copyAt(music);
    // music a drive of its own, so the room there is counted (RF7).
    startOnTwoDrives(10LL * 1024 * 1024 * 1024);
    m_app->setAgentMoves(QStringLiteral("ask"));

    QJsonObject object = run(*m_service, dryRunOf(moveLine({kLantern, kHarbour}, music)));
    QCOMPARE(object.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(object.value(QLatin1String("skipped")).toArray().size(), 0);
    QCOMPARE(object.value(QLatin1String("torrents")).toArray().size(), 2);
    QCOMPARE(object.value(QLatin1String("keepSource")).toBool(), false);
    const QJsonArray copies = object.value(QLatin1String("copies")).toArray();
    QCOMPARE(copies.size(), 1);
    const QJsonObject copy = copies.first().toObject();
    QCOMPARE(copy.value(QLatin1String("hash")).toString(), kLantern);
    QCOMPARE(copy.value(QLatin1String("name")).toString(), QStringLiteral("Lantern Festival"));
    QCOMPARE(copy.value(QLatin1String("from")).toString(), m_qbt.lib);
    QCOMPARE(copy.value(QLatin1String("files")).toInt(), 1);
    QCOMPARE(copy.value(QLatin1String("bytes")).toInteger(), kFileSize);
    QCOMPARE(copy.value(QLatin1String("deletes")).toObject(),
             (QJsonObject{{QStringLiteral("files"), 1}, {QStringLiteral("bytes"), kFileSize}}));
    QCOMPARE(copy.value(QLatin1String("keeps")).toArray(),
             (QJsonArray{
                 QJsonObject{{QStringLiteral("path"), QStringLiteral("Lantern Festival/cover.jpg")},
                             {QStringLiteral("size"), 300}}}));
    QCOMPARE(copy.value(QLatin1String("sharedWith")).toArray(), QJsonArray());
    // RF7: only Harbour Bells lands there.
    const QJsonArray room = object.value(QLatin1String("room")).toArray();
    QCOMPARE(room.size(), 1);
    QCOMPARE(room.first().toObject().value(QLatin1String("needs")).toInteger(), kFileSize);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("move would ask in omaseed's window · 2 torrents to %1 · 1 would be "
                            "pointed at the copy already there and rechecked, its source copy "
                            "deleted once it checks")
                 .arg(music));
    QVERIFY(!m_app->agentAsk()->isOpen());

    // The ask: the copy's line, and the sentence with what goes and what stays.
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, compact(moveLine({kLantern, kHarbour}, music)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantMap request = ask->request();
    QCOMPARE(request.value(QStringLiteral("head")).toString(),
             QStringLiteral("An agent asks to move 2 torrents"));
    bool lined = false;
    for (const QVariant &torrent : request.value(QStringLiteral("torrents")).toList())
        lined = lined || torrent.toMap().value(QStringLiteral("line")).toString() ==
                             QStringLiteral("its copy already there, rechecked");
    QVERIFY(lined);
    const QString said = request.value(QStringLiteral("checks")).toStringList().value(0);
    QVERIFY2(said.startsWith(QStringLiteral("Lantern Festival's files are already in %1, the "
                                            "same names and sizes. omaseed points it there and "
                                            "rechecks; nothing is copied. Once it checks, its 1 "
                                            "file (")
                                 .arg(music)),
             qPrintable(said));
    QVERIFY2(said.endsWith(QStringLiteral(") in %1 are deleted. 1 file no torrent owns stays. If "
                                          "it doesn't check, it goes back, both copies kept.")
                               .arg(m_qbt.lib)),
             qPrintable(said));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    ask->allow();
    object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    QCOMPARE(object.value(QLatin1String("keepSource")).toBool(), false);
    const QJsonArray done = object.value(QLatin1String("done")).toArray();
    QCOMPARE(done.size(), 2);
    QCOMPARE(done.last().toObject().value(QLatin1String("hash")).toString(), kLantern);
    QCOMPARE(done.last().toObject().value(QLatin1String("copy")).toBool(), true);
    QCOMPARE(object.value(QLatin1String("outcome")).toString(),
             QStringLiteral("Moving 2 torrents to %1: omaseed moves follows it · 1 pointed at the "
                            "copy already there and rechecked, its source copy deleted once it "
                            "checks")
                 .arg(music));
    const QJsonObject spec = m_app->move()->job()->spec();
    QCOMPARE(spec.value(QStringLiteral("useCopies")).toBool(), true);
    QVERIFY(!spec.contains(QStringLiteral("keepSource")));
}

// DECISIONS C61 FT4, FT7 (#330's C2): a plan's move line uses the copies already there too. Its
// dry run lists the copy among the line's torrents, nothing left out, and a line of the copy
// alone would run; the window asks once, the copy in a group of its own, "Use the copies in TO
// · 1", its sentence summed; the allowed plan runs as the dry run said, the job on useCopies.
// A line's "keepSource" keeps the source copy.
void TestAppAgentMove::aPlanUsesTheCopiesInOneAsk()
{
    const QString music = m_home->path() + QStringLiteral("/music");
    copyAt(music);
    startOnTwoDrives(10LL * 1024 * 1024 * 1024);
    m_app->setAgentMoves(QStringLiteral("ask"));

    QJsonObject plan = run(*m_service, planOf({moveLine({kLantern, kHarbour}, music)}));
    QVERIFY2(codeOf(plan).isEmpty(), qPrintable(messageOf(plan)));
    QJsonObject line = plan.value(QLatin1String("lines")).toArray().first().toObject();
    QCOMPARE(line.value(QLatin1String("would")).toString(), QStringLiteral("ask"));
    QCOMPARE(line.value(QLatin1String("skipped")).toArray().size(), 0);
    const QJsonArray torrents = line.value(QLatin1String("torrents")).toArray();
    QCOMPARE(torrents.size(), 2);
    QCOMPARE(torrents.last().toObject().value(QLatin1String("hash")).toString(), kLantern);
    QCOMPARE(torrents.last().toObject().value(QLatin1String("copy")).toBool(), true);
    // A line of the copy alone runs too.
    plan = run(*m_service, planOf({moveLine({kLantern}, music)}));
    QVERIFY2(codeOf(plan).isEmpty(), qPrintable(messageOf(plan)));
    // keepSource on the line: the dry run's copy deletes nothing.
    QJsonObject keeping = moveLine({kLantern}, music);
    keeping.insert(QStringLiteral("keepSource"), true);
    plan = run(*m_service, planOf({keeping}));
    QVERIFY2(codeOf(plan).isEmpty(), qPrintable(messageOf(plan)));
    QVERIFY2(plan.value(QLatin1String("lines"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral("its source copy kept")),
             qPrintable(compact(plan)));
    QVERIFY(!m_app->agentAsk()->isOpen());

    // For real: one ask, the move and the copy each a group.
    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending =
        begin(*m_service,
              compact(QJsonObject{
                  {QStringLiteral("plan"),
                   compact(QJsonObject{{QStringLiteral("lines"),
                                        QJsonArray{moveLine({kLantern, kHarbour}, music)}}})}}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantList groups = ask->request().value(QStringLiteral("groups")).toList();
    QCOMPARE(groups.size(), 2);
    const QVariantMap moving = groups.first().toMap();
    QCOMPARE(moving.value(QStringLiteral("head")).toString(),
             QStringLiteral("Move 1 → %1").arg(music));
    QCOMPARE(moving.value(QStringLiteral("rows")).toList().size(), 1);
    const QVariantMap copies = groups.last().toMap();
    QCOMPARE(copies.value(QStringLiteral("head")).toString(),
             QStringLiteral("Use the copies in %1 · 1").arg(music));
    QCOMPARE(copies.value(QStringLiteral("asks")).toBool(), true);
    QCOMPARE(copies.value(QStringLiteral("units")).toString(), QStringLiteral("copies"));
    const QVariantList rows = copies.value(QStringLiteral("rows")).toList();
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.first().toMap().value(QStringLiteral("key")).toString(),
             QStringLiteral("0:") + kLantern);
    QCOMPARE(rows.first().toMap().value(QStringLiteral("line")).toString(),
             QStringLiteral("1 file · %1").arg(omaseed::core::Format::size(kFileSize)));
    QCOMPARE(copies.value(QStringLiteral("more")).toString(),
             QStringLiteral("Points it at the copy there and rechecks it, then deletes its 1 file "
                            "(%1) from %2 once it checks. Files no torrent owns stay (1).")
                 .arg(omaseed::core::Format::size(kFileSize), m_qbt.lib));
    // The move group's lines say no copy: the copies' group does.
    for (const QVariant &check : moving.value(QStringLiteral("checks")).toList())
        QVERIFY2(!check.toString().contains(QStringLiteral("already in")),
                 qPrintable(check.toString()));

    QVariantList ticks;
    for (const QVariant &group : groups)
        for (const QVariant &row : group.toMap().value(QStringLiteral("rows")).toList())
            ticks << row.toMap().value(QStringLiteral("key"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: ")));
    ask->allow(ticks);
    const QJsonObject object = finish(pending);
    QCOMPARE(object.value(QLatin1String("answer")).toString(), QStringLiteral("allowed"));
    line = object.value(QLatin1String("lines")).toArray().first().toObject();
    const QJsonArray done = line.value(QLatin1String("done")).toArray();
    QCOMPARE(done.size(), 2);
    QCOMPARE(done.last().toObject().value(QLatin1String("copy")).toBool(), true);
    QCOMPARE(line.value(QLatin1String("failed")).toArray().size(), 0);
    const QJsonObject spec = m_app->move()->job()->spec();
    QCOMPARE(spec.value(QStringLiteral("useCopies")).toBool(), true);
    QVERIFY(!spec.contains(QStringLiteral("keepSource")));
}

// FT4: --keep-source: nothing would be deleted, the ask says the copy stays, the job keeps it.
void TestAppAgentMove::aServerNotOpenedYetKeepsTheCopyAtTheSource()
{
    // C85 RC1: a saved server never opened may use the source copy, so it isn't deleted; the
    // answer and the ask say why, a plan's window in the copies' own group.
    const QString music = m_home->path() + QStringLiteral("/music");
    copyAt(music);
    startOnTwoDrives(10LL * 1024 * 1024 * 1024);
    m_app->setAgentMoves(QStringLiteral("ask"));
    m_app->addServer({{QStringLiteral("name"), QStringLiteral("attic")},
                      {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:1")},
                      {QStringLiteral("authMode"), QStringLiteral("none")}});
    const QString why =
        QStringLiteral("attic may use these files too: open it once, and omaseed knows.");
    const QJsonObject dry = run(*m_service, dryRunOf(moveLine({kLantern}, music)));
    QCOMPARE(dry.value(QLatin1String("keepSource")).toBool(), true);
    const QJsonObject copy = dry.value(QLatin1String("copies")).toArray().first().toObject();
    QCOMPARE(copy.value(QLatin1String("deletes")).toObject().value(QLatin1String("files")).toInt(),
             0);
    const QString outcome = dry.value(QLatin1String("outcome")).toString();
    QVERIFY2(outcome.endsWith(QStringLiteral(", its source copy kept · ") + why.chopped(1)),
             qPrintable(outcome));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    auto pending = begin(*m_service, compact(moveLine({kLantern}, music)));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QStringList checks = ask->request().value(QStringLiteral("checks")).toStringList();
    QVERIFY(checks.value(0).contains(QStringLiteral(" Its copy in %1 stays. ").arg(m_qbt.lib)));
    QVERIFY(checks.contains(why));
    ask->refuse();
    finish(pending);

    const QJsonObject plan{{QStringLiteral("v"), 1},
                           {QStringLiteral("lines"), QJsonArray{moveLine({kLantern}, music)}}};
    pending = begin(*m_service, compact(QJsonObject{{QStringLiteral("plan"), compact(plan)}}));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QVariantList groups = ask->request().value(QStringLiteral("groups")).toList();
    QCOMPARE(groups.size(), 1);
    QCOMPARE(groups.first().toMap().value(QStringLiteral("action")).toString(),
             QStringLiteral("use-copy"));
    QCOMPARE(groups.first().toMap().value(QStringLiteral("checks")).toStringList(),
             QStringList{why});
    ask->refuse();
    finish(pending);
}

void TestAppAgentMove::keepSourceKeepsTheCopyAtTheSource()
{
    const QString music = m_home->path() + QStringLiteral("/music");
    copyAt(music);
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    QJsonObject line = moveLine({kLantern, kHarbour}, music);
    line.insert(QStringLiteral("keepSource"), true);

    QJsonObject object = run(*m_service, dryRunOf(line));
    QCOMPARE(object.value(QLatin1String("keepSource")).toBool(), true);
    const QJsonObject copy = object.value(QLatin1String("copies")).toArray().first().toObject();
    QCOMPARE(copy.value(QLatin1String("deletes")).toObject(),
             (QJsonObject{{QStringLiteral("files"), 0}, {QStringLiteral("bytes"), 0}}));
    QVERIFY2(object.value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral("its source copy kept")),
             qPrintable(object.value(QLatin1String("outcome")).toString()));

    omaseed::app::AgentAsk *ask = m_app->agentAsk();
    const auto pending = begin(*m_service, compact(line));
    QTRY_VERIFY_WITH_TIMEOUT(ask->isOpen(), 5000);
    const QString said = ask->request().value(QStringLiteral("checks")).toStringList().value(0);
    QVERIFY2(said.contains(QStringLiteral("Its copy in %1 stays (--keep-source).").arg(m_qbt.lib)),
             qPrintable(said));
    QVERIFY2(!said.contains(QStringLiteral("deleted")), qPrintable(said));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    ask->allow();
    object = finish(pending);
    QCOMPARE(object.value(QLatin1String("keepSource")).toBool(), true);
    const QJsonObject spec = m_app->move()->job()->spec();
    QCOMPARE(spec.value(QStringLiteral("useCopies")).toBool(), true);
    QCOMPARE(spec.value(QStringLiteral("keepSource")).toBool(), true);

    // --keep-source is a move's alone.
    const QJsonObject usage =
        run(*m_service,
            QStringLiteral(R"({"action":"recheck","torrents":["3f9a1c0ea"],"keepSource":true})"));
    QCOMPARE(codeOf(usage), QStringLiteral("usage"));
}

// FT1: a copy at another size is left out with its code and the difference, in a refusal's
// failed[].
void TestAppAgentMove::aCopyThatDiffersIsLeftOutWithItsCode()
{
    const QString music = m_home->path() + QStringLiteral("/music");
    copyAt(music, kFileSize - 1);
    start();
    m_app->setAgentMoves(QStringLiteral("ask"));
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("^agent: move")));
    QJsonObject object = run(*m_service, compact(moveLine({kLantern}, music)));
    QCOMPARE(codeOf(object), QStringLiteral("refused"));
    const QJsonArray failed = object.value(QLatin1String("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QLatin1String("code")).toString(),
             QStringLiteral("differs-at-destination"));
    QVERIFY2(failed.first()
                 .toObject()
                 .value(QLatin1String("message"))
                 .toString()
                 .startsWith(QStringLiteral("its files there differ (0 of 1 at their sizes; ")),
             qPrintable(compact(object)));
    QVERIFY(object.value(QLatin1String("copies")).isUndefined());

    // Beside a torrent that moves, it is skipped, and the outcome says why in words.
    object = run(*m_service, dryRunOf(moveLine({kLantern, kHarbour}, music)));
    QCOMPARE(object.value(QLatin1String("copies")).toArray().size(), 0);
    QCOMPARE(object.value(QLatin1String("skipped"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("why"))
                 .toString(),
             QStringLiteral("differs-at-destination"));
    QVERIFY2(object.value(QLatin1String("outcome"))
                 .toString()
                 .endsWith(QStringLiteral("1 left out: a copy is there at other sizes")),
             qPrintable(object.value(QLatin1String("outcome")).toString()));
}

QTEST_GUILESS_MAIN(TestAppAgentMove)
#include "tst_app_agentmove.moc"
