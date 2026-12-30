// FreeSkippedJob when qBittorrent itself holds the skipped files (#118, #210), without a server:
// a fake engine answers for a stopped torrent of three skipped files, and a pretend /proc says
// qbittorrent-nox has them open. The job starts and stops the torrent once, the stop only once
// the torrent reads as started: a stop sent before libtorrent resumed it pauses nothing, and the
// files stay open. Then qBittorrent lets go and the files go. If it never lets go, they stay,
// named.
// tst_skipped_ntfs3_live does the same on a real disk against the playground.

#include "core/CheckedStart.hpp"
#include "core/PauseHold.hpp"
#include "core/SkippedJobs.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/EngineClient.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace omaseed::core;

namespace {

constexpr qint64 kMiB = 1024LL * 1024;
const QString kHash = QStringLiteral("0123456789abcdef0123456789abcdef01234567");

/// A reply that settles with `value` on the next turn of the event loop.
template<class T>
Reply<T> *later(QObject *parent, Result<T> value)
{
    auto *reply = new Reply<T>(parent);
    QTimer::singleShot(0, reply, [reply, value]() { reply->complete(value); });
    return reply;
}

#define OMASEED_FAKE(type, signature)                                                              \
    Reply<type> *signature override                                                                \
    {                                                                                              \
        return unsupported<type>(QStringLiteral(#signature));                                      \
    }

/// The torrent: stopped, a.bin wanted, b.bin, c.bin and d.bin skipped. `calls` records the
/// start, its taking effect ("started"), the stop and the files calls in order; `onStop` runs
/// when a stop pauses it.
class FakeEngine : public EngineClient
{
public:
    using EngineClient::EngineClient;

    QStringList calls;
    std::function<void()> onStop;
    std::function<void(const QString &)> onCall; ///< each server call, as `calls` names it
    QStringList failing;                         ///< the calls answered with a timeout
    QByteArray pieces;                           ///< pieceStates' answer
    bool neverStops = false;                     ///< a stop is taken and pauses nothing

    QUrl baseUrl() const override { return {}; }
    void setBaseUrl(const QUrl &) override {}
    void setApiKey(const QString &) override {}
    bool hasApiKey() const override { return false; }
    void setCredentials(const QString &, const QString &) override {}
    void clearAuth() override {}
    void allowLoginAgain() override {}
    void setPinnedCertificate(const QString &) override {}
    void setTimeout(std::chrono::milliseconds) override {}
    int maxRetries() const override { return 0; }
    void setMaxRetries(int) override {}
    void cancelAll() override {}
    QUrl reachableUrl(const QUrl &base) const override { return base; }
    EngineFeatures features(const ServerInfo &) const override { return {}; }

    Reply<QList<TorrentPatch>> *torrents(const QStringList &) override
    {
        // libtorrent resumes it a few reads after the start is answered.
        if (m_startingIn > 0 && --m_startingIn == 0) {
            m_resumed = true;
            calls.append(QStringLiteral("started"));
        }
        TorrentStatus status;
        status.phase = m_resumed || neverStops ? TorrentPhase::Downloading : TorrentPhase::Stopped;
        return later<QList<TorrentPatch>>(this,
                                          QList<TorrentPatch>{TorrentPatch(kHash).set(
                                              &Torrent::status, TorrentField::Status, status)});
    }
    Reply<QList<ContentFile>> *files(const QString &) override
    {
        calls.append(QStringLiteral("files"));
        called();
        if (failing.contains(calls.constLast()))
            return later<QList<ContentFile>>(this, timedOut());
        QList<ContentFile> list;
        int index = 0;
        for (const char *name : {"a.bin", "b.bin", "c.bin", "d.bin"}) {
            ContentFile file;
            file.index = index;
            file.path = QStringLiteral("t/") + QLatin1String(name);
            file.size = 16 * kMiB;
            file.priority = index == 0 ? int(FilePriority::Normal) : int(FilePriority::Skip);
            file.pieces = std::pair{index * 16, index * 16 + 15};
            list.append(file);
            ++index;
        }
        return later<QList<ContentFile>>(this, list);
    }
    Reply<QByteArray> *pieceStates(const QString &) override
    {
        return later<QByteArray>(this, pieces);
    }
    void called()
    {
        if (onCall)
            onCall(calls.constLast());
    }
    Reply<Done> *start(const QStringList &) override
    {
        calls.append(QStringLiteral("start"));
        called();
        if (failing.contains(calls.constLast()))
            return later<Done>(this, timedOut());
        m_startingIn = 3;
        return later<Done>(this, Done{});
    }
    Reply<Done> *stop(const QStringList &) override
    {
        calls.append(QStringLiteral("stop"));
        called();
        if (failing.contains(calls.constLast()))
            return later<Done>(this, timedOut());
        // A stop before libtorrent resumed it pauses nothing: the files stay open.
        if (m_resumed && onStop)
            onStop();
        m_resumed = false;
        m_startingIn = 0;
        return later<Done>(this, Done{});
    }

    OMASEED_FAKE(ServerInfo, probe())
    OMASEED_FAKE(SyncDelta, sync(int))
    OMASEED_FAKE(QStringList, stoppedAmong(const QStringList &))
    OMASEED_FAKE(QList<RunningTorrent>, running())
    OMASEED_FAKE(QList<CategoryPatch>, categories())
    OMASEED_FAKE(QStringList, tags())
    OMASEED_FAKE(TorrentProperties, properties(const QString &))
    OMASEED_FAKE(QList<TrackerEntry>, trackers(const QString &))
    OMASEED_FAKE(PeersDelta, peers(const QString &, int))
    OMASEED_FAKE(QStringList, webSeeds(const QString &))
    OMASEED_FAKE(Done, startAll())
    OMASEED_FAKE(Done, stopAll())
    OMASEED_FAKE(Done, setForceStart(const QStringList &, bool))
    OMASEED_FAKE(Done, recheck(const QStringList &))
    OMASEED_FAKE(Done, reannounce(const QStringList &))
    OMASEED_FAKE(Done, rename(const QString &, const QString &))
    OMASEED_FAKE(Done, setLocation(const QStringList &, const QString &))
    OMASEED_FAKE(Done, renameFile(const QString &, const QString &, const QString &))
    OMASEED_FAKE(Done, renameFolder(const QString &, const QString &, const QString &))
    OMASEED_FAKE(Done, setFilePriority(const QString &, const QList<int> &, FilePriority))
    OMASEED_FAKE(Done, queueUp(const QStringList &))
    OMASEED_FAKE(Done, queueDown(const QStringList &))
    OMASEED_FAKE(Done, toggleSequentialDownload(const QStringList &))
    OMASEED_FAKE(Done, toggleFirstLastPiece(const QStringList &))
    OMASEED_FAKE(Done, setSuperSeeding(const QStringList &, bool))
    OMASEED_FAKE(Done, setAutoManagement(const QStringList &, bool))
    OMASEED_FAKE(Done, remove(const QStringList &, bool))
    OMASEED_FAKE(Done, addTrackers(const QString &, const QStringList &))
    OMASEED_FAKE(Done, removeTrackers(const QString &, const QStringList &))
    OMASEED_FAKE(Done, addWebSeeds(const QString &, const QStringList &))
    OMASEED_FAKE(Done, removeWebSeeds(const QString &, const QStringList &))
    OMASEED_FAKE(Done, addPeers(const QStringList &, const QStringList &))
    OMASEED_FAKE(Done, banPeers(const QStringList &))
    OMASEED_FAKE(Done, setCategory(const QStringList &, const QString &))
    OMASEED_FAKE(Done, createCategory(const QString &, const QString &))
    OMASEED_FAKE(Done, removeCategories(const QStringList &))
    OMASEED_FAKE(Done, addTags(const QStringList &, const QStringList &))
    OMASEED_FAKE(Done, removeTags(const QStringList &, const QStringList &))
    OMASEED_FAKE(Done, createTags(const QStringList &))
    OMASEED_FAKE(Done, deleteTags(const QStringList &))
    OMASEED_FAKE(Done, setDownloadLimit(const QStringList &, qint64))
    OMASEED_FAKE(Done, setUploadLimit(const QStringList &, qint64))
    OMASEED_FAKE(Done,
                 setShareLimits(const QStringList &,
                                RatioLimit,
                                MinutesLimit,
                                MinutesLimit,
                                const std::optional<QString> &))
    OMASEED_FAKE(GlobalLimits, globalLimits())
    OMASEED_FAKE(Done, setGlobalLimits(const GlobalLimits &))
    OMASEED_FAKE(Done, toggleAltSpeed())
    OMASEED_FAKE(Done, setAltSpeed(bool))
    OMASEED_FAKE(AddResult, addUrls(const QStringList &, const AddOptions &))
    OMASEED_FAKE(AddResult, addFile(const QString &, const QByteArray &, const AddOptions &))
    OMASEED_FAKE(AddResult,
                 addMany(const QList<AddFile> &, const QStringList &, const AddOptions &))

private:
    static ApiError timedOut() { return {ApiError::Kind::Timeout, QStringLiteral("timed out")}; }

    int m_startingIn = 0; ///< reads left until a start takes effect
    bool m_resumed = false;
};

} // namespace

class TestFreeSkippedJob : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void theStopWaitsForTheStartAndTheFilesGo();
    void filesQbittorrentNeverLetsGoStayNamed();
    void aFailureStartsItAgain_data();
    void aFailureStartsItAgain();
    void aServerSwitchEndsItAtAnyStep_data();
    void aServerSwitchEndsItAtAnyStep();
    void aPauseOrAStopInBetweenHolds_data();
    void aPauseOrAStopInBetweenHolds();
    void aSwitchBeforeItsCheckKeepsIt_data();
    void aSwitchBeforeItsCheckKeepsIt();
    void aCheckWithNoAnswerIsKept_data();
    void aCheckWithNoAnswerIsKept();
    void nothingIsStartedToLetGoDuringAPause();
    void anotherRecheckTakesTheClientsPlace();
    void aFileAnotherPathReachesStays_data();
    void aFileAnotherPathReachesStays();

private:
    FreeSkippedJob::Input input();
    /// The pretend /proc: one process, qbittorrent-nox, with the three skipped files open.
    void holdOpen();
    void letGo();

    QTemporaryDir m_dir;
    QString m_root; ///< the save path; the torrent's content is m_root + "t"
    QString m_proc;
    QStringList m_removed;
};

void TestFreeSkippedJob::init()
{
    QVERIFY(m_dir.isValid());
    m_root = m_dir.filePath(QStringLiteral("save")) + QLatin1Char('/');
    m_proc = m_dir.filePath(QStringLiteral("proc"));
    QDir().mkpath(m_root + QStringLiteral("t"));
    m_removed.clear();
    holdOpen();
}

FreeSkippedJob::Input TestFreeSkippedJob::input()
{
    FreeSkippedJob::Input in;
    in.hash = kHash;
    in.name = QStringLiteral("t");
    in.running = false;
    in.torrentSize = 64 * kMiB;
    const QString root = m_root;
    in.localPathOf = [root](const QString &path) { return root + path; };
    in.contentLocal = m_root + QStringLiteral("t");
    in.procRoot = m_proc;
    in.reader = [](const QString &) { return 16 * kMiB; }; // created at full length (#116)
    in.remove = [this](const QString &path) {
        m_removed.append(path);
        return true;
    };
    in.pollMs = 10;
    in.stopTimeoutMs = 400;
    return in;
}

void TestFreeSkippedJob::holdOpen()
{
    const QString fd = m_proc + QStringLiteral("/4242/fd");
    QVERIFY(QDir().mkpath(fd));
    QFile comm(m_proc + QStringLiteral("/4242/comm"));
    QVERIFY(comm.open(QIODevice::WriteOnly));
    comm.write("qbittorrent-nox\n");
    int n = 10;
    for (const char *name : {"b.bin", "c.bin", "d.bin"}) {
        const QString file = m_root + QStringLiteral("t/") + QLatin1String(name);
        QFile touch(file);
        QVERIFY(touch.open(QIODevice::WriteOnly));
        QFile::remove(fd + QLatin1Char('/') + QString::number(n));
        QVERIFY(QFile::link(file, fd + QLatin1Char('/') + QString::number(n++)));
    }
}

void TestFreeSkippedJob::letGo()
{
    QDir(m_proc + QStringLiteral("/4242/fd")).removeRecursively();
}

void TestFreeSkippedJob::theStopWaitsForTheStartAndTheFilesGo()
{
    FakeEngine engine;
    // The start takes effect three reads after its answer; only a stop after that lets go.
    engine.onStop = [this]() { letGo(); };
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    job.start(input());
    QVERIFY(finished.wait(5000));
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QVERIFY2(outcome.openBy.isEmpty(), qPrintable(outcome.openBy.join(QLatin1Char(','))));
    QCOMPARE(outcome.deleted, 3);
    QCOMPARE(outcome.kept, 0);
    QCOMPARE(m_removed.size(), 3);
    // One cycle, the stop once the start took effect.
    QCOMPARE(engine.calls.count(QStringLiteral("start")), 1);
    QCOMPARE(engine.calls.count(QStringLiteral("stop")), 1);
    QVERIFY(engine.calls.indexOf(QStringLiteral("start")) <
            engine.calls.indexOf(QStringLiteral("started")));
    QVERIFY(engine.calls.indexOf(QStringLiteral("started")) <
            engine.calls.indexOf(QStringLiteral("stop")));
}

void TestFreeSkippedJob::filesQbittorrentNeverLetsGoStayNamed()
{
    FakeEngine engine;
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    job.start(input());
    QVERIFY(finished.wait(5000));
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(outcome.deleted, 0);
    QCOMPARE(outcome.kept, 3);
    QCOMPARE(outcome.openBy, QStringList(3, QStringLiteral("qbittorrent-nox")));
    QVERIFY(m_removed.isEmpty());
    QCOMPARE(engine.calls.count(QStringLiteral("start")), 1);
}

void TestFreeSkippedJob::aFailureStartsItAgain_data()
{
    QTest::addColumn<bool>("running");
    QTest::addColumn<QStringList>("failing");
    QTest::addColumn<bool>("neverStops");
    QTest::addColumn<bool>("unseen");
    QTest::addColumn<QStringList>("calls");
    QTest::addColumn<QString>("error");
    const QString stop = QStringLiteral("stop");
    const QString files = QStringLiteral("files");
    const QString start = QStringLiteral("start");
    const QString unread = QStringLiteral("couldn't read its files: ");
    QTest::newRow("its files not read") << true << QStringList{files} << false << false
                                        << QStringList{stop, files, start} << unread;
    QTest::newRow("it doesn't stop")
        << true << QStringList() << true << false << QStringList{stop, start}
        << QStringLiteral("it didn't stop within 0 s");
    QTest::newRow("its files unseen")
        << true << QStringList() << false << true << QStringList{stop, files, start}
        << QStringLiteral("this machine can't see its files");
    // The stop's answer never came: it may have been taken all the same.
    QTest::newRow("the stop unanswered")
        << true << QStringList{stop} << false << false << QStringList{stop, start}
        << QStringLiteral("couldn't stop it: ");
    // Not started by the failure when it wasn't running before.
    QTest::newRow("stopped before")
        << false << QStringList{files} << false << false << QStringList{files} << unread;
    QTest::newRow("not started again either") << true << QStringList{files, start} << false << false
                                              << QStringList{stop, files, start} << unread;
}

// #389: a torrent stopped for it is started again when a step after the stop fails.
void TestFreeSkippedJob::aFailureStartsItAgain()
{
    QFETCH(bool, running);
    QFETCH(QStringList, failing);
    QFETCH(bool, neverStops);
    QFETCH(bool, unseen);
    QFETCH(QStringList, calls);
    QFETCH(QString, error);
    FakeEngine engine;
    engine.failing = failing;
    engine.neverStops = neverStops;
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    FreeSkippedJob::Input in = input();
    in.running = running;
    in.stopTimeoutMs = 50;
    if (unseen)
        in.localPathOf = [](const QString &) { return QString(); };
    job.start(in);
    QVERIFY(finished.wait(5000));
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY(!outcome.ok);
    QVERIFY2(outcome.error.startsWith(error), qPrintable(outcome.error));
    QCOMPARE(outcome.error.contains(QStringLiteral("; couldn't start it again: ")),
             failing.contains(QStringLiteral("start")));
    QCOMPARE(outcome.started,
             calls.contains(QStringLiteral("start")) && !failing.contains(QStringLiteral("start")));
    QCOMPARE(engine.calls, calls);
    QVERIFY(m_removed.isEmpty());
}

void TestFreeSkippedJob::aServerSwitchEndsItAtAnyStep_data()
{
    QTest::addColumn<bool>("running");
    QTest::addColumn<QString>("at");
    QTest::addColumn<QString>("error");
    const QString nothing = QStringLiteral("the server was switched, so nothing was deleted");
    QTest::newRow("reading its files") << false << QStringLiteral("files") << nothing;
    QTest::newRow("started so it lets go")
        << false << QStringLiteral("start")
        << nothing + QStringLiteral("; it may have been left running there");
    QTest::newRow("stopping it")
        << true << QStringLiteral("stop")
        << nothing + QStringLiteral("; it starts again when omaseed is back on that server");
}

// #385, DECISIONS C70: with the server left while an answer is out, the answer goes no further.
void TestFreeSkippedJob::aServerSwitchEndsItAtAnyStep()
{
    QFETCH(bool, running);
    QFETCH(QString, at);
    QFETCH(QString, error);
    ServerSessions sessions;
    CheckedStart checks;
    checks.setServer(QStringLiteral("home"));
    FakeEngine engine;
    engine.onCall = [&](const QString &call) {
        if (call != at)
            return;
        QCOMPARE(checks.startsBackOn(QStringLiteral("home"), kHash), running); // before the stop
        sessions.next();
        checks.leaveServer();
        checks.setServer(QStringLiteral("other"));
    };
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    FreeSkippedJob::Input in = input();
    in.running = running;
    in.session = sessions.current();
    in.checks = &checks;
    job.start(in);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.error, error);
    QCOMPARE(engine.calls.constLast(), at);
    QTest::qWait(50);
    QCOMPARE(engine.calls.constLast(), at);
    QVERIFY(m_removed.isEmpty());
    QCOMPARE(finished.count(), 1);
}

// DECISIONS C96 PT3 (#420): what happened between its stop and its start.
void TestFreeSkippedJob::aPauseOrAStopInBetweenHolds_data()
{
    QTest::addColumn<QString>("what");
    QTest::addColumn<bool>("pieces");
    QTest::addColumn<QStringList>("calls");
    QTest::addColumn<bool>("waits");
    const QStringList none{QStringLiteral("stop"), QStringLiteral("files")};
    QTest::newRow("nothing") << QString() << false << none + QStringList{QStringLiteral("start")}
                             << false;
    QTest::newRow("a pause") << QStringLiteral("pause") << false << none << true;
    QTest::newRow("others' pause, from before")
        << QStringLiteral("others") << false << none + QStringList{QStringLiteral("start")}
        << false;
    QTest::newRow("a pause, pieces gone") << QStringLiteral("pause") << true << none << true;
    QTest::newRow("a person's stop") << QStringLiteral("stop") << false << none << false;
}

void TestFreeSkippedJob::aPauseOrAStopInBetweenHolds()
{
    QFETCH(QString, what);
    QFETCH(bool, pieces);
    QFETCH(QStringList, calls);
    QFETCH(bool, waits);
    letGo();
    const QString home = QStringLiteral("home");
    PauseHold hold;
    hold.setServer(home);
    CheckedStart checks;
    checks.setServer(home);
    checks.setPauseHold(&hold);
    if (what == QLatin1String("others"))
        hold.setStore({{home, QJsonObject{{QStringLiteral("hashes"), QJsonArray{"bb"}}}}});
    FakeEngine engine;
    if (pieces)
        engine.pieces = QByteArray(64, char(2));
    engine.onCall = [&](const QString &call) {
        if (call != QLatin1String("files"))
            return;
        if (what == QLatin1String("pause"))
            hold.setStore(
                {{home, QJsonObject{{QStringLiteral("hashes"), QJsonArray{QJsonValue(kHash)}}}}});
        else if (what == QLatin1String("stop"))
            checks.leave({kHash});
    };
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    FreeSkippedJob::Input in = input();
    in.running = true;
    in.checks = &checks;
    job.start(in);
    QVERIFY(finished.wait(5000));
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(outcome.deleted, 3);
    QCOMPARE(outcome.rechecked, pieces);
    QCOMPARE(engine.calls, calls);
    QCOMPARE(checks.waits(kHash), waits);
    QCOMPARE(checks.reads(kHash), waits && pieces);
}

// C96 PT5: it lost pieces, and its server is left before its recheck is answered.
void TestFreeSkippedJob::aSwitchBeforeItsCheckKeepsIt_data()
{
    QTest::addColumn<bool>("atStart");
    QTest::addColumn<bool>("switches");
    QTest::newRow("its start unanswered") << true << true;
    QTest::newRow("its recheck unanswered") << false << true;
    QTest::newRow("no switch") << false << false;
}

void TestFreeSkippedJob::aSwitchBeforeItsCheckKeepsIt()
{
    QFETCH(bool, atStart);
    QFETCH(bool, switches);
    letGo();
    const QString home = QStringLiteral("home");
    ServerSessions sessions;
    CheckedStart checks;
    checks.setServer(home);
    const auto leave = [&] {
        sessions.next();
        checks.leaveServer();
        checks.setServer(QStringLiteral("other"));
    };
    FakeEngine engine;
    engine.pieces = QByteArray(64, char(2));
    engine.onCall = [&](const QString &call) {
        if (atStart && call == QLatin1String("start"))
            leave();
    };
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    FreeSkippedJob::Input in = input();
    in.running = true;
    in.session = sessions.current();
    in.checks = &checks;
    in.recheck = [&](const std::function<void(const Result<Done> &)> &answer) {
        if (switches)
            leave();
        answer(Done{});
    };
    job.start(in);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QCOMPARE(m_removed.size(), 3);
    QCOMPARE(finished.first().first().value<FreeSkippedJob::Outcome>().ok, !switches);
    QCOMPARE(checks.startsBackOn(home, kHash), switches);
    QCOMPARE(checks.store().value(home).toObject().value(kHash).toObject().contains(
                 QStringLiteral("fills")),
             switches);
}

// C96 PT5: it lost pieces and runs; only an answer from the server ends the note of it.
void TestFreeSkippedJob::aCheckWithNoAnswerIsKept_data()
{
    QTest::addColumn<ApiError>("error");
    QTest::addColumn<bool>("kept");
    QTest::newRow("timed out") << ApiError(ApiError::Kind::Timeout, QStringLiteral("timed out"))
                               << true;
    QTest::newRow("refused") << ApiError::fromHttpStatus(409, QStringLiteral("no")) << false;
}

void TestFreeSkippedJob::aCheckWithNoAnswerIsKept()
{
    QFETCH(ApiError, error);
    QFETCH(bool, kept);
    letGo();
    CheckedStart checks;
    checks.setServer(QStringLiteral("home"));
    FakeEngine engine;
    engine.pieces = QByteArray(64, char(2));
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    FreeSkippedJob::Input in = input();
    in.running = true;
    in.checks = &checks;
    in.recheck = [&](const std::function<void(const Result<Done> &)> &answer) { answer(error); };
    job.start(in);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY(!outcome.ok);
    QVERIFY(outcome.started);
    QCOMPARE(outcome.error.contains(QStringLiteral("omaseed asks again")), kept);
    QCOMPARE(checks.reads(kHash), kept);
}

// A pause isn't broken for files qBittorrent still has open: they stay, named.
void TestFreeSkippedJob::nothingIsStartedToLetGoDuringAPause()
{
    const QString home = QStringLiteral("home");
    PauseHold hold;
    hold.setServer(home);
    hold.setStore({{home, QJsonObject{{QStringLiteral("hashes"), QJsonArray{kHash}}}}});
    CheckedStart checks;
    checks.setServer(home);
    checks.setPauseHold(&hold);
    FakeEngine engine;
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    FreeSkippedJob::Input in = input();
    in.checks = &checks;
    job.start(in);
    QVERIFY(finished.wait(5000));
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY(outcome.ok);
    QCOMPARE(outcome.openBy.size(), 3);
    QCOMPARE(engine.calls, QStringList{QStringLiteral("files")});
}

// #398, DECISIONS C68: another torrent is on b.bin, saved by another path to the same folder. It
// stays; the two only this torrent has go.
// #415: one in error is rechecked by whoever can stop it first; its answer is the job's.
void TestFreeSkippedJob::anotherRecheckTakesTheClientsPlace()
{
    letGo();
    for (const bool refused : {false, true}) {
        FakeEngine engine;
        engine.pieces = QByteArray(64, char(2)); // downloaded: their going needs the recheck
        FreeSkippedJob job(&engine);
        QSignalSpy finished(&job, &FreeSkippedJob::finished);
        FreeSkippedJob::Input in = input();
        int asked = 0;
        in.recheck = [&](const std::function<void(const Result<Done> &)> &answer) {
            ++asked;
            if (refused)
                answer(ApiError(ApiError::Kind::Timeout, QStringLiteral("timed out")));
            else
                answer(Done{});
        };
        job.start(in);
        QVERIFY(finished.wait(5000));
        const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
        QCOMPARE(asked, 1);
        QCOMPARE(outcome.deleted, 3);
        QCOMPARE(outcome.rechecked, !refused);
        QCOMPARE(outcome.ok, !refused);
        QCOMPARE(engine.calls, QStringList{QStringLiteral("files")});
    }
}

void TestFreeSkippedJob::aFileAnotherPathReachesStays_data()
{
    QTest::addColumn<QString>("one");
    QTest::addColumn<QString>("two");
    const QString root = qEnvironmentVariable("OMASEED_TEST_POOL_FS");
    const auto in = [&root](const char *name) {
        return root.isEmpty() ? QString() : root + QLatin1Char('/') + QLatin1String(name);
    };
    const QString data = m_dir.filePath(QStringLiteral("data"));
    QVERIFY(QDir().mkpath(data));
    const QString alias = m_dir.filePath(QStringLiteral("alias"));
    QVERIFY(QFileInfo(alias).isSymLink() || QFile::link(data, alias));
    QTest::newRow("symlink") << data << alias;
    QTest::newRow("bind") << in("drive") << in("bound");
    QTest::newRow("pool") << in("drive") << in("pool");
    QTest::newRow("drive") << in("pool") << in("drive");
}

void TestFreeSkippedJob::aFileAnotherPathReachesStays()
{
    QFETCH(QString, one);
    QFETCH(QString, two);
    if (one.isEmpty())
        QSKIP("needs OMASEED_TEST_POOL_FS (ctest's tst_freeskippedjob_pool sets one up)");
    letGo();
    // One folder a row: an overlay caches names.
    const QString name = QStringLiteral("/save-") + QLatin1String(QTest::currentDataTag());
    const QString save = one + name;
    QVERIFY(QDir().mkpath(save + QStringLiteral("/t")));
    for (const char *file : {"b.bin", "c.bin", "d.bin"}) {
        QFile out(save + QStringLiteral("/t/") + QLatin1String(file));
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(file);
    }
    FreeSkippedJob::Input in = input();
    in.localPathOf = [save](const QString &path) { return save + QLatin1Char('/') + path; };
    in.contentLocal = save + QStringLiteral("/t");
    in.sharedRoots = {two + name + QStringLiteral("/t/b.bin")};
    in.folders = {save, two + name};
    FakeEngine engine;
    FreeSkippedJob job(&engine);
    QSignalSpy finished(&job, &FreeSkippedJob::finished);
    job.start(in);
    QVERIFY(finished.wait(5000));
    const auto outcome = finished.first().first().value<FreeSkippedJob::Outcome>();
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    m_removed.sort();
    QCOMPARE(m_removed,
             (QStringList{save + QStringLiteral("/t/c.bin"), save + QStringLiteral("/t/d.bin")}));
    QCOMPARE(outcome.kept, 1);
}

QTEST_GUILESS_MAIN(TestFreeSkippedJob)

#include "tst_freeskippedjob.moc"
