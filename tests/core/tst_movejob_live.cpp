// MoveJob and MoveFeed against the :8081 playground (board 42, DECISIONS C15, #96): a small
// folder with a subfolder save path is moved to another drive (/dev/shm when it is there) and
// every torrent keeps its place below the folder; then a move to a folder qBittorrent can't
// write stops after its first torrent, which qBittorrent answers 200 for and fails in its log
// (docs/42 §1). Before those, a plan made without a view of the disks asks the
// server what is already where the torrents would go (#102, C16 L13). Last, a copy already
// at a destination is used (DECISIONS C61 FT2), and one a byte off checks short and goes
// back (FT5). Everything it adds is removed with its files at the end.

#include "core/Bencode.hpp"
#include "core/MoveFeed.hpp"
#include "core/MoveJob.hpp"
#include "core/MovePlan.hpp"
#include "core/ServerFolder.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/qbt/QbtEngine.hpp"

#include "LiveServer.hpp"
#include "QbtWire.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include <functional>

#include <unistd.h>

using omaseed::core::MoveFeed;
using omaseed::core::MoveJob;
using omaseed::core::MovePlan;
using omaseed::core::QbtClient;
using omaseed::core::QbtEngine;
using omaseed::core::Reply;
using omaseed::core::Result;
using omaseed::core::ServerFolder;
using omaseed::core::SyncEngine;
using omaseed::core::Torrent;
namespace bencode = omaseed::core::bencode;

namespace {

bool answers(const QUrl &url)
{
    QTcpSocket socket;
    socket.connectToHost(url.host(), quint16(url.port(8081)));
    return socket.waitForConnected(1000);
}

template<class T>
Result<T> await(QObject *context, Reply<T> *reply)
{
    Result<T> result{omaseed::core::ApiError(omaseed::core::ApiError::Kind::Unknown,
                                             QStringLiteral("never finished"))};
    QEventLoop loop;
    reply->then(context, [&](const Result<T> &finished) {
        result = finished;
        loop.quit();
    });
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    loop.exec();
    return result;
}

bool waitFor(const std::function<bool()> &done, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!done()) {
        if (clock.elapsed() > timeoutMs)
            return false;
        QTest::qWait(100);
    }
    return true;
}

/// A single-file .torrent of `path`, private so it never leaves the playground.
QByteArray torrentOf(const QString &path, QByteArray *infoHash)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = file.readAll();
    constexpr qint64 piece = 16384;
    QByteArray pieces;
    for (qint64 at = 0; at < data.size(); at += piece)
        pieces += QCryptographicHash::hash(data.mid(at, piece), QCryptographicHash::Sha1);
    const bencode::Dict info{{"length", bencode::Value(qint64(data.size()))},
                             {"name", bencode::Value(QFileInfo(path).fileName().toUtf8())},
                             {"piece length", bencode::Value(piece)},
                             {"pieces", bencode::Value(pieces)},
                             {"private", bencode::Value(qint64(1))}};
    const QByteArray infoBytes = bencode::encode(bencode::Value(info));
    *infoHash = QCryptographicHash::hash(infoBytes, QCryptographicHash::Sha1).toHex();
    return bencode::encode(bencode::Value(bencode::Dict{{"info", bencode::Value(info)}}));
}

} // namespace

class TestMoveJobLive : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void theServerSaysWhatIsAlreadyThere();
    void movesAFolderKeepingItsShape();
    void aSelectionGoesIntoOneFolderAndBack();
    void anUnwritableFolderStopsAfterTheFirst();
    void aCopyAlreadyThereIsUsed();

private:
    void add(const QString &folder, const QString &name, int kib);
    void startEngine();

    QUrl m_url;
    /// The engine under test; its transport (m_client) sets up and checks behind its back.
    QbtEngine m_qbt;
    QbtClient &m_client = *m_qbt.client();
    SyncEngine m_engine;
    QString m_base;  ///< under the playground's downloads
    QString m_other; ///< the other drive
    QString m_root;  ///< the folder that moves
    QStringList m_hashes;
};

void TestMoveJobLive::initTestCase()
{
    m_url = LiveServer::playground();
    if (!answers(m_url))
        QSKIP("the :8081 playground is not answering: scripts/dev/test-server.sh start");
    m_qbt.setBaseUrl(m_url);
    const Result<QJsonObject> prefs = await(this, m_client.appPreferences());
    QVERIFY2(!prefs.isError(), qPrintable(prefs.error().toString()));
    const QString downloads = prefs.value().value(QStringLiteral("save_path")).toString();
    QVERIFY(!downloads.isEmpty());
    const QString tag =
        QStringLiteral("omaseed-movejob-live-%1").arg(QCoreApplication::applicationPid());
    m_base = QDir(downloads).filePath(tag);
    m_root = m_base + QStringLiteral("/archive/games");
    // Another filesystem when there is one, so qBittorrent copies rather than renames.
    m_other = QFileInfo(QStringLiteral("/dev/shm")).isWritable() ? QStringLiteral("/dev/shm/") + tag
                                                                 : m_base + QStringLiteral("/fast");
    QVERIFY(QDir().mkpath(m_root + QStringLiteral("/handheld")));
    QVERIFY(QDir().mkpath(m_other));

    add(m_root, QStringLiteral("movejob-small.bin"), 20);
    add(m_root + QStringLiteral("/handheld"), QStringLiteral("movejob-mid.bin"), 40);
    add(m_root, QStringLiteral("movejob-big.bin"), 80);
    startEngine();
    QVERIFY2(waitFor(
                 [this] {
                     for (const QString &hash : std::as_const(m_hashes)) {
                         if (m_engine.torrents()->indexOfHash(hash) < 0 ||
                             m_engine.torrents()->torrent(hash).progress < 1.0)
                             return false;
                     }
                     return true;
                 },
                 30000),
             "the added torrents never finished their check");
}

void TestMoveJobLive::cleanupTestCase()
{
    if (!m_hashes.isEmpty())
        await(this, m_client.torrentsDelete(m_hashes, true));
    QTest::qWait(500);
    if (!m_other.isEmpty()) {
        QFile::setPermissions(m_other + QStringLiteral("/readonly"),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                  QFileDevice::ExeOwner);
        QDir(m_other).removeRecursively();
    }
    if (!m_base.isEmpty())
        QDir(m_base).removeRecursively();
}

void TestMoveJobLive::add(const QString &folder, const QString &name, int kib)
{
    const QString path = folder + QLatin1Char('/') + name;
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    for (int i = 0; i < kib; ++i)
        file.write(QByteArray(1024, char('a' + (i % 26))));
    file.close();
    QByteArray hash;
    const QByteArray bytes = torrentOf(path, &hash);
    QVERIFY(!bytes.isEmpty());
    QbtClient::AddOptions options;
    options.savepath = folder;
    options.autoTMM = false;
    const Result<QByteArray> added =
        await(this, m_client.torrentsAddFile(name + QStringLiteral(".torrent"), bytes, options));
    QVERIFY2(!added.isError(), qPrintable(added.error().toString()));
    m_hashes << QString::fromLatin1(hash);
}

void TestMoveJobLive::startEngine()
{
    m_engine.setClient(&m_qbt);
    m_engine.setIntervals(std::chrono::milliseconds(300),
                          std::chrono::milliseconds(1000),
                          std::chrono::milliseconds(1000),
                          std::chrono::milliseconds(1000));
    QSignalSpy first(&m_engine, &SyncEngine::firstSyncFinished);
    m_engine.start();
    QVERIFY2(waitFor([&first] { return first.count() > 0; }, 15000), "no first sync");
}

void TestMoveJobLive::theServerSaysWhatIsAlreadyThere()
{
    // A folder on the playground holds a different file named like the biggest torrent's; the
    // handheld folder isn't there at all. No probe: this machine "can't see" the disks.
    const QString target = m_base + QStringLiteral("/remote/games");
    QVERIFY(QDir().mkpath(target));
    QFile stray(target + QStringLiteral("/movejob-big.bin"));
    QVERIFY(stray.open(QIODevice::WriteOnly));
    stray.write("not the torrent's bytes");
    stray.close();

    MovePlan::Input in;
    for (int row = 0; row < m_engine.torrents()->count(); ++row)
        in.torrents << m_engine.torrents()->torrentAt(row);
    in.root = m_root;
    in.newPath = target;
    MovePlan plan = MovePlan::make(in);
    QVERIFY(!plan.seesDisks());
    QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Pending);
    QCOMPARE(plan.needListings(), QStringList({target, target + QStringLiteral("/handheld")}));

    for (const QString &folder : plan.needListings()) {
        const Result<ServerFolder> listed = await(this, m_qbt.folderContent(folder));
        QVERIFY(!listed.isError());
        in.serverFolders.insert(folder, listed.value());
    }
    QCOMPARE(in.serverFolders.value(target).state, ServerFolder::State::Listed);
    QCOMPARE(in.serverFolders.value(target + QStringLiteral("/handheld")).state,
             ServerFolder::State::Missing);
    plan = MovePlan::make(in);
    QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Server);
    QCOMPARE(plan.leftOut().size(), 1);
    QCOMPARE(plan.item(plan.leftOut().constFirst())->name, QStringLiteral("movejob-big.bin"));
    QCOMPARE(plan.toMove().size(), 2);

    // A file's path is no folder: qBittorrent says "Directory does not exist".
    const Result<ServerFolder> file =
        await(this, m_qbt.folderContent(target + QStringLiteral("/movejob-big.bin")));
    QVERIFY(!file.isError());
    QCOMPARE(file.value().state, ServerFolder::State::Missing);
}

void TestMoveJobLive::movesAFolderKeepingItsShape()
{
    MovePlan::Input in;
    for (int row = 0; row < m_engine.torrents()->count(); ++row)
        in.torrents << m_engine.torrents()->torrentAt(row);
    in.root = m_root;
    in.newPath = m_other + QStringLiteral("/games");
    const MovePlan plan = MovePlan::make(in);
    QVERIFY(plan.canMove());
    QCOMPARE(plan.toMove().size(), 3);

    MoveJob job;
    MoveFeed feed(&m_engine, &job);
    QSignalSpy finished(&job, &MoveJob::finished);
    QVERIFY(job.start(plan, QStringLiteral("playground")));
    QVERIFY2(
        waitFor([&finished] { return finished.count() > 0; }, 60000),
        qPrintable(QStringLiteral("state %1, %2 moved").arg(int(job.state())).arg(job.moved())));
    QCOMPARE(job.state(), MoveJob::State::Done);
    QCOMPARE(job.moved(), 3);
    QCOMPARE(job.failed(), 0);
    for (const QString &hash : std::as_const(m_hashes)) {
        const Torrent &torrent = m_engine.torrents()->torrent(hash);
        const QString expected = torrent.name == QLatin1String("movejob-mid.bin")
                                     ? m_other + QStringLiteral("/games/handheld")
                                     : m_other + QStringLiteral("/games");
        QCOMPARE(torrent.savePath, expected);
        QVERIFY(QFile::exists(expected + QLatin1Char('/') + torrent.name));
    }
    job.closeSummary();
    QCOMPARE(job.state(), MoveJob::State::Idle);
}

// DECISIONS C16 L1, L11 (#103): a selection into one folder, then each back to its own place,
// on a real qBittorrent.
void TestMoveJobLive::aSelectionGoesIntoOneFolderAndBack()
{
    QStringList chosen;
    QList<Torrent> torrents;
    for (int row = 0; row < m_engine.torrents()->count(); ++row) {
        const Torrent &torrent = m_engine.torrents()->torrentAt(row);
        torrents << torrent;
        if (m_hashes.contains(torrent.hash) && torrent.name != QLatin1String("movejob-small.bin"))
            chosen << torrent.hash;
    }
    QCOMPARE(chosen.size(), 2);
    MovePlan::Input in;
    in.torrents = torrents;
    in.hashes = chosen;
    in.rule = MovePlan::Rule::OneFolder;
    in.newPath = m_other + QStringLiteral("/one");
    MovePlan plan = MovePlan::make(in);
    QVERIFY(plan.canMove());
    QCOMPARE(plan.savePaths().size(), 2);

    MoveJob job;
    MoveFeed feed(&m_engine, &job);
    QSignalSpy finished(&job, &MoveJob::finished);
    const QJsonObject spec{{QStringLiteral("kind"), QStringLiteral("selection")},
                           {QStringLiteral("title"), QStringLiteral("2 torrents")}};
    QVERIFY(job.start(plan, QStringLiteral("playground"), false, 0, spec));
    QVERIFY(job.isQuiet());
    QVERIFY(waitFor([&finished] { return finished.count() > 0; }, 60000));
    QCOMPARE(job.moved(), 2);
    for (const QString &hash : std::as_const(chosen))
        QCOMPARE(m_engine.torrents()->torrent(hash).savePath, m_other + QStringLiteral("/one"));

    // L11: each to where it was.
    MovePlan::Input back;
    for (int row = 0; row < m_engine.torrents()->count(); ++row)
        back.torrents << m_engine.torrents()->torrentAt(row);
    back.hashes = job.movedFrom().keys();
    back.rule = MovePlan::Rule::EachOwn;
    back.targets = job.movedFrom();
    back.expectedAt = job.movedTo();
    plan = MovePlan::make(back);
    QVERIFY(plan.canMove());
    job.closeSummary();
    finished.clear();
    QVERIFY(job.start(plan,
                      QStringLiteral("playground"),
                      false,
                      0,
                      {{QStringLiteral("kind"), QStringLiteral("back")}}));
    QVERIFY(waitFor([&finished] { return finished.count() > 0; }, 60000));
    QCOMPARE(job.moved(), 2);
    for (const QString &hash : std::as_const(chosen)) {
        const Torrent &torrent = m_engine.torrents()->torrent(hash);
        const QString expected = torrent.name == QLatin1String("movejob-mid.bin")
                                     ? m_other + QStringLiteral("/games/handheld")
                                     : m_other + QStringLiteral("/games");
        QCOMPARE(torrent.savePath, expected);
    }
    job.closeSummary();
}

void TestMoveJobLive::anUnwritableFolderStopsAfterTheFirst()
{
    if (::geteuid() == 0)
        QSKIP("qBittorrent running as root writes everywhere");
    const QString readonly = m_other + QStringLiteral("/readonly");
    QVERIFY(QDir().mkpath(readonly));
    QVERIFY(QFile::setPermissions(readonly, QFileDevice::ReadOwner | QFileDevice::ExeOwner));

    const auto run = [this](const QString &newPath, MoveJob &job) {
        MovePlan::Input in;
        for (int row = 0; row < m_engine.torrents()->count(); ++row)
            in.torrents << m_engine.torrents()->torrentAt(row);
        in.root = m_other + QStringLiteral("/games");
        in.newPath = newPath;
        const MovePlan plan = MovePlan::make(in);
        QVERIFY(plan.canMove());
        QSignalSpy paused(&job, &MoveJob::pausedItself);
        job.start(plan, QStringLiteral("playground"));
        QVERIFY2(waitFor([&paused] { return paused.count() > 0; }, 30000),
                 "the refusal never reached the job");
        QCOMPARE(job.pauseReason(), MoveJob::PauseReason::FirstFailed);
        QCOMPARE(job.failed(), 1);
        QCOMPARE(job.waiting(), 2); // nothing else was sent
    };

    {
        // A folder it can't create: setLocation answers 409.
        MoveJob job;
        MoveFeed feed(&m_engine, &job);
        run(readonly + QStringLiteral("/games"), job);
        QCOMPARE(job.entries().constFirst().causeKey, QStringLiteral("cantCreate"));
        job.end();
    }
    {
        // A folder that is there but can't be written: 200, then the log.
        const QString there = readonly + QStringLiteral("/there");
        QFile::setPermissions(
            readonly, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(QDir().mkpath(there));
        QVERIFY(QFile::setPermissions(there, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        MoveJob job;
        MoveFeed feed(&m_engine, &job);
        run(there, job);
        const MoveJob::Entry &first = job.entries().constFirst();
        QVERIFY2(first.causeKey == QLatin1String("noAccess") ||
                     first.causeKey == QLatin1String("readOnly"),
                 qPrintable(first.causeKey + QStringLiteral(": ") + first.reason));
        QVERIFY(first.line.startsWith(QStringLiteral("Failed to move torrent")));
        job.end();
        QFile::setPermissions(
            there, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
    // Every torrent is still whole at the old place.
    for (const QString &hash : std::as_const(m_hashes)) {
        const Torrent &torrent = m_engine.torrents()->torrent(hash);
        QVERIFY2(torrent.savePath.startsWith(m_other + QStringLiteral("/games")),
                 qPrintable(torrent.savePath));
        QVERIFY(QFile::exists(torrent.savePath + QLatin1Char('/') + torrent.name));
    }
}

// DECISIONS C61 FT2, FT5 (#330): a torrent whose copy is already at its destination is
// stopped, re-pointed there, rechecked and started again, nothing copied; one whose copy there
// is a byte off at the same size checks short and is pointed back, rechecked and started.
void TestMoveJobLive::aCopyAlreadyThereIsUsed()
{
    const auto torrentNamed = [this](const QString &name) {
        for (const QString &hash : std::as_const(m_hashes)) {
            if (m_engine.torrents()->torrent(hash).name == name)
                return m_engine.torrents()->torrent(hash);
        }
        return Torrent();
    };
    const auto lay = [](const Torrent &torrent, const QString &folder, bool flip) {
        QVERIFY(QDir().mkpath(folder));
        const QString to = folder + QLatin1Char('/') + torrent.name;
        QVERIFY(QFile::copy(torrent.savePath + QLatin1Char('/') + torrent.name, to));
        if (flip) {
            QFile file(to);
            QVERIFY(file.open(QIODevice::ReadWrite));
            file.seek(100);
            const char byte = file.read(1).at(0);
            file.seek(100);
            file.write(QByteArray(1, char(byte ^ 0x1)));
        }
    };
    const auto planOf = [](const Torrent &torrent, const QString &to) {
        const QJsonObject item{{QStringLiteral("hash"), torrent.hash},
                               {QStringLiteral("name"), torrent.name},
                               {QStringLiteral("from"), torrent.savePath},
                               {QStringLiteral("to"), to},
                               {QStringLiteral("bytes"), torrent.size},
                               {QStringLiteral("kind"), QStringLiteral("useCopy")},
                               {QStringLiteral("copyFiles"),
                                QJsonArray{QJsonObject{{QStringLiteral("path"), torrent.name},
                                                       {QStringLiteral("size"), torrent.size}}}},
                               {QStringLiteral("copyBytes"), torrent.size}};
        return QJsonObject{{QStringLiteral("root"), torrent.savePath},
                           {QStringLiteral("newPath"), to},
                           {QStringLiteral("items"), QJsonArray{item}},
                           {QStringLiteral("spec"),
                            QJsonObject{{QStringLiteral("kind"), QStringLiteral("selection")},
                                        {QStringLiteral("title"), torrent.name},
                                        {QStringLiteral("useCopies"), true}}}};
    };

    // The whole copy: used, checked 100 %, the source copy left for the app to delete.
    const Torrent small = torrentNamed(QStringLiteral("movejob-small.bin"));
    QVERIFY(!small.hash.isEmpty());
    const QString from = small.savePath;
    const QString copy = m_base + QStringLiteral("/copy");
    lay(small, copy, false);
    {
        MoveJob job;
        MoveFeed feed(&m_engine, &job);
        QSignalSpy checked(&job, &MoveJob::copyChecked);
        QVERIFY(job.startJson(planOf(small, copy), QStringLiteral("playground")));
        QVERIFY2(waitFor([&checked] { return checked.count() > 0; }, 60000),
                 qPrintable(QStringLiteral("step %1").arg(int(job.entries().constFirst().step))));
        QCOMPARE(job.entries().constFirst().step, MoveJob::Step::Checked);
        QCOMPARE(job.summary().copiesChecked, 1);
        QCOMPARE(job.state(), MoveJob::State::Done);
        const Torrent &there = m_engine.torrents()->torrent(small.hash);
        QCOMPARE(there.savePath, copy);
        QCOMPARE(there.progress, 1.0);
        QVERIFY(QFile::exists(from + QStringLiteral("/movejob-small.bin")));
        // It ran before (seeding), so it runs again.
        QVERIFY(waitFor(
            [this, &small] {
                const auto phase = m_engine.torrents()->torrent(small.hash).status.phase;
                return phase != omaseed::core::TorrentPhase::Stopped;
            },
            15000));
    }

    // A byte off at the same size: short, pointed back, rechecked there, started again.
    const Torrent big = torrentNamed(QStringLiteral("movejob-big.bin"));
    QVERIFY(!big.hash.isEmpty());
    const QString bigFrom = big.savePath;
    const QString off = m_base + QStringLiteral("/copy-off");
    lay(big, off, true);
    {
        MoveJob job;
        MoveFeed feed(&m_engine, &job);
        QSignalSpy shorts(&job, &MoveJob::copyShort);
        QSignalSpy checked(&job, &MoveJob::copyChecked);
        QVERIFY(job.startJson(planOf(big, off), QStringLiteral("playground")));
        QVERIFY2(waitFor([&shorts] { return shorts.count() > 0; }, 60000),
                 qPrintable(QStringLiteral("step %1").arg(int(job.entries().constFirst().step))));
        const MoveJob::Entry &entry = job.entries().constFirst();
        QCOMPARE(entry.step, MoveJob::Step::Short);
        QVERIFY2(entry.checkedPercent < 100, qPrintable(entry.reason));
        QVERIFY(waitFor([&job] { return job.entries().constFirst().backStage == 0; }, 60000));
        QCOMPARE(checked.count(), 0);
        const Torrent &back = m_engine.torrents()->torrent(big.hash);
        QCOMPARE(back.savePath, bigFrom);
        QVERIFY(waitFor(
            [this, &big] {
                const Torrent &now = m_engine.torrents()->torrent(big.hash);
                return now.progress >= 1.0 &&
                       now.status.phase != omaseed::core::TorrentPhase::Stopped;
            },
            15000));
        QVERIFY(QFile::exists(off + QStringLiteral("/movejob-big.bin"))); // left as found
    }
}

QTEST_GUILESS_MAIN(TestMoveJobLive)

#include "tst_movejob_live.moc"
