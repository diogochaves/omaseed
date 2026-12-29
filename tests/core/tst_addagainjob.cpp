// AddAgainJob against a small stand-in qBittorrent: what "add it again" checks and keeps before it
// removes the torrent, and what it leaves when something goes wrong halfway (#389; DECISIONS C17
// D3, C29).

#include "../FakeHttp.hpp"

#include "core/Bencode.hpp"
#include "core/RemovedKeep.hpp"
#include "core/TorrentFile.hpp"
#include "core/engines/qbt/AddAgainJob.hpp"
#include "core/engines/qbt/QbtClient.hpp"
#include "core/engines/qbt/QbtEngine.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <memory>

using namespace omaseed::core;
using fakehttp::FakeServer;
using fakehttp::httpResponse;
using fakehttp::Recorded;

namespace {

QByteArray fixture(const QString &name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// A v2 .torrent whose two 48 KiB files have the same content, so one "pieces root"; `layer` is
/// what its "piece layers" holds: three hashes, or six as torrents/export writes them (#71).
QByteArray duplicateFilesTorrent(const QByteArray &layer)
{
    const QByteArray root(32, 'R');
    const auto leaf = [&root] {
        return bencode::Value(bencode::Dict{
            {QByteArray(),
             bencode::Value(bencode::Dict{{"length", bencode::Value(qint64(3 * 16384))},
                                          {"pieces root", bencode::Value(root)}})}});
    };
    const bencode::Value info(bencode::Dict{
        {"file tree", bencode::Value(bencode::Dict{{"a.bin", leaf()}, {"b.bin", leaf()}})},
        {"meta version", bencode::Value(qint64(2))},
        {"name", bencode::Value(QByteArray("Pair"))},
        {"piece length", bencode::Value(qint64(16384))}});
    return bencode::encode(bencode::Value(bencode::Dict{
        {"info", info},
        {"piece layers", bencode::Value(bencode::Dict{{root, bencode::Value(layer)}})}}));
}

/// A v1 .torrent named "Pack" of three files, "01", "02" and "03", one byte each.
QByteArray packOfThree()
{
    bencode::List files;
    for (const char *name : {"01", "02", "03"})
        files.append(bencode::Value(bencode::Dict{
            {"length", bencode::Value(qint64(1))},
            {"path", bencode::Value(bencode::List{bencode::Value(QByteArray(name))})}}));
    const bencode::Value info(bencode::Dict{{"files", bencode::Value(files)},
                                            {"name", bencode::Value(QByteArray("Pack"))},
                                            {"piece length", bencode::Value(qint64(16384))},
                                            {"pieces", bencode::Value(QByteArray(20, 'p'))}});
    return bencode::encode(bencode::Value(bencode::Dict{{"info", info}}));
}

/// One torrent, there or not; every call but the reads is recorded in `calls`.
class StandIn : public FakeServer
{
public:
    explicit StandIn(const QByteArray &torrent)
        : bytes(torrent)
        , hash(TorrentFile::parse(torrent).torrentId())
        , exported(httpResponse(200, "OK", torrent))
    {
        setHandler([this](const Recorded &request, int) { return answer(request); });
    }

    QByteArray bytes;
    QString hash;
    bool present = true;
    QByteArray exported; ///< torrents/export's whole answer
    QList<int> priorities{0};
    QStringList names;        ///< its files' names, when they matter: an add gives them anew
    QStringList renamedFrom;  ///< the names torrents/renameFile took a file from
    bool takesRenames = true; ///< torrents/renameFile: 409 while false
    QStringList calls;
    QByteArray added; ///< the add's body
    QString state = QStringLiteral("stoppedUP");
    QByteArray deleteAnswer = httpResponse(200, "OK", "Ok.");
    QByteArray addAnswer = httpResponse(200, "OK", "Ok.");
    bool deletes = true;   ///< a delete takes the torrent off the list
    bool adds = true;      ///< an add puts it back
    bool answers = true;   ///< torrents/info: 500 while false
    bool goesDown = false; ///< torrents/info answers 500 once the delete came
    std::function<void()> onDelete;

private:
    static QByteArray json(const QJsonArray &array)
    {
        return httpResponse(200, "OK", QJsonDocument(array).toJson(QJsonDocument::Compact));
    }

    QByteArray answer(const Recorded &request)
    {
        const QString path = QUrl(QString::fromLatin1(request.target)).path().section(u'/', -2);
        if (path == u"app/webapiVersion")
            return httpResponse(200, "OK", "2.15.1");
        if (path == u"torrents/info") {
            if (!answers)
                return httpResponse(500, "Internal Server Error", "");
            if (!present)
                return json(QJsonArray());
            return json(
                QJsonArray{QJsonObject{{QStringLiteral("hash"), hash},
                                       {QStringLiteral("name"), QStringLiteral("Single.bin")},
                                       {QStringLiteral("save_path"), QStringLiteral("/data")},
                                       {QStringLiteral("state"), state}}});
        }
        if (path == u"torrents/files") {
            QJsonArray files;
            for (int i = 0; i < priorities.size(); ++i)
                files.append(
                    QJsonObject{{QStringLiteral("index"), i},
                                {QStringLiteral("name"), names.value(i, QString::number(i))},
                                {QStringLiteral("priority"), priorities.at(i)}});
            return json(files);
        }
        if (path == u"torrents/trackers")
            return json(QJsonArray());
        if (path == u"torrents/export")
            return exported;
        calls << path;
        if (path == u"torrents/delete") {
            present = present && !deletes;
            answers = !goesDown;
            if (onDelete)
                onDelete();
            return deleteAnswer;
        }
        if (path == u"torrents/renameFile") {
            const QUrlQuery form(QString::fromUtf8(request.body));
            const QString from = form.queryItemValue(QStringLiteral("oldPath"), QUrl::FullyDecoded);
            const QString to = form.queryItemValue(QStringLiteral("newPath"), QUrl::FullyDecoded);
            if (!takesRenames || names.contains(to))
                return httpResponse(409, "Conflict", "The file already exists");
            renamedFrom << from;
            // It answers before it renames (research/396-chained-renames).
            QTimer::singleShot(
                60, this, [this, from, to] { names.replace(names.indexOf(from), to); });
        }
        if (path == u"torrents/add") {
            present = adds;
            if (!names.isEmpty())
                names = TorrentsBackup::namesUnder(TorrentFile::parse(bytes),
                                                   request.body.contains("NoSubfolder")
                                                       ? QStringLiteral("NoSubfolder")
                                                       : QStringLiteral("Original"));
            added = request.body;
            return addAnswer;
        }
        return httpResponse(200, "OK", "Ok.");
    }
};

} // namespace

class TestAddAgainJob : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void aDamagedExportRemovesNothing_data();
    void aDamagedExportRemovesNothing();
    void itsWayBackIsOnDiskUntilItIsBack();
    void aLeftoverWantedAgainStays();
    void noWayBackNoRemove();
    void aRefusedAddLeavesAWayBack();
    void aServerThatStopsAnsweringLeavesAWayBack();
    void aRefusedRemoveKeepsNothing();
    void aLostAnswerIsNotTheEnd();
    void aServerSwitchStopsIt();
    void aServerSwitchWhileItIsPutBackStopsIt();
    void aSwitchBeforeTheRemoveIsAnsweredLeavesAWayBack();
    void aSwitchBeforeTheAddIsAnsweredLeavesAWayBack();
    void aSwitchBeforeTheLastStepIsAnsweredIsNotBack();
    void repeatedPieceLayersGoBackWhole();
    void chainedNamesGoBack_data();
    void chainedNamesGoBack();
    void aRefusedNameLeavesItStopped();

private:
    void switchTo(const QUrl &url);
    AddAgainJob::Input input() const;
    AddAgainJob::Outcome run(const AddAgainJob::Input &input);

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<StandIn> m_server;
    std::unique_ptr<QbtEngine> m_engine;
    QStringList m_deleted; ///< the leftovers the job deleted
    std::function<void(const QString &)> m_onStep;
};

void TestAddAgainJob::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_DATA_HOME", m_home->path().toUtf8());
    m_server = std::make_unique<StandIn>(fixture(QStringLiteral("single_file_v1.torrent")));
    m_engine = std::make_unique<QbtEngine>();
    m_engine->setBaseUrl(m_server->url());
    m_engine->setMaxRetries(0);
    m_deleted.clear();
    m_onStep = nullptr;
}

void TestAddAgainJob::cleanup()
{
    m_engine.reset();
    m_server.reset();
    m_home.reset();
}

AddAgainJob::Input TestAddAgainJob::input() const
{
    AddAgainJob::Input input;
    input.hash = m_server->hash;
    input.pollMs = 10;
    input.waitMs = 100;
    input.leftovers = {{0, QStringLiteral("/data/leftover.bin")}};
    return input;
}

AddAgainJob::Outcome TestAddAgainJob::run(const AddAgainJob::Input &input)
{
    AddAgainJob job(m_engine.get());
    QSignalSpy finished(&job, &AddAgainJob::finished);
    connect(&job, &AddAgainJob::step, this, [this](const QString &what) {
        if (m_onStep)
            m_onStep(what);
    });
    AddAgainJob::Input own = input;
    own.remove = [this](const QString &path) {
        m_deleted << path;
        return true;
    };
    job.start(own);
    if (finished.isEmpty())
        finished.wait(10000);
    return finished.value(0).value(0).value<AddAgainJob::Outcome>();
}

void TestAddAgainJob::aDamagedExportRemovesNothing_data()
{
    QTest::addColumn<QByteArray>("answer");
    const QByteArray whole =
        httpResponse(200, "OK", fixture(QStringLiteral("single_file_v1.torrent")));
    // The connection went halfway through the body.
    QTest::newRow("cut") << whole.chopped(20);
    // The same behind a proxy that gives no length, so nothing on the wire says it is short.
    QTest::newRow("cut, no length")
        << "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" +
               fixture(QStringLiteral("single_file_v1.torrent")).chopped(20);
    QTest::newRow("another torrent's")
        << httpResponse(200, "OK", fixture(QStringLiteral("open_movies_v1.torrent")));
}

void TestAddAgainJob::aDamagedExportRemovesNothing()
{
    QFETCH(QByteArray, answer);
    m_server->exported = answer;
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QVERIFY(!outcome.error.isEmpty());
    QCOMPARE(m_server->calls, QStringList());
    QVERIFY(m_server->present);
    QCOMPARE(m_deleted, QStringList());
}

// Its .torrent and its record are on disk before the remove is sent, and until it is back.
void TestAddAgainJob::itsWayBackIsOnDiskUntilItIsBack()
{
    QList<RemovedKeep::Entry> atDelete;
    m_server->onDelete = [&]() { atDelete = RemovedKeep::list(); };
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(atDelete.size(), 1);
    QCOMPARE(atDelete.constFirst().hash, m_server->hash);
    QCOMPARE(atDelete.constFirst().savePath, QStringLiteral("/data"));
    QCOMPARE(m_deleted.size(), 1);
    QCOMPARE(RemovedKeep::list().size(), 0);
}

// C30 F16: file 1 was ticked again since the plan, so the priorities read now say it stays.
void TestAddAgainJob::aLeftoverWantedAgainStays()
{
    m_server->priorities = {0, 1};
    AddAgainJob::Input in = input();
    in.leftovers.insert(1, QStringLiteral("/data/wanted.bin"));
    const AddAgainJob::Outcome outcome = run(in);
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(m_deleted, QStringList{QStringLiteral("/data/leftover.bin")});
}

void TestAddAgainJob::noWayBackNoRemove()
{
    QFile file(m_home->filePath(QStringLiteral("not-a-folder")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    qputenv("XDG_DATA_HOME", file.fileName().toUtf8());
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(m_server->calls, QStringList());
    QCOMPARE(m_deleted, QStringList());
}

void TestAddAgainJob::aRefusedAddLeavesAWayBack()
{
    m_server->adds = false;
    m_server->addAnswer = httpResponse(415, "Unsupported Media Type", "not a valid torrent file");
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    const QList<RemovedKeep::Entry> kept = RemovedKeep::list();
    QCOMPARE(kept.size(), 1);
    const auto contents = RemovedKeep::take(kept.constFirst().id);
    QVERIFY(contents.has_value());
    QCOMPARE(contents->records.constFirst().id, m_server->hash);
}

void TestAddAgainJob::aServerThatStopsAnsweringLeavesAWayBack()
{
    m_server->goesDown = true;
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(m_deleted, QStringList());
    QCOMPARE(RemovedKeep::list().size(), 1);
}

void TestAddAgainJob::aRefusedRemoveKeepsNothing()
{
    m_server->deletes = false;
    m_server->deleteAnswer = httpResponse(400, "Bad Request", "");
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(m_server->calls, QStringList{QStringLiteral("torrents/delete")});
    QCOMPARE(m_deleted, QStringList());
    QCOMPARE(RemovedKeep::list().size(), 0);
}

// The remove or the add reached qBittorrent and only its answer was lost: the list says so.
void TestAddAgainJob::aLostAnswerIsNotTheEnd()
{
    const QByteArray cut = httpResponse(200, "OK", "Ok.").chopped(2);
    m_server->deleteAnswer = cut;
    m_server->addAnswer = cut;
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QVERIFY(m_server->present);
    QCOMPARE(RemovedKeep::list().size(), 0);
}

// Another server on show while the remove is waited on: its empty list is not this one's.
void TestAddAgainJob::aServerSwitchStopsIt()
{
    StandIn other(fixture(QStringLiteral("single_file_v1.torrent")));
    other.present = false;
    m_server->deletes = false;
    m_server->onDelete = [&]() {
        QTimer::singleShot(25, this, [&]() { m_engine->setBaseUrl(other.url()); });
    };
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(other.requests.size(), 0);
    QCOMPARE(m_deleted, QStringList());
    QCOMPARE(RemovedKeep::list().size(), 1);
}

void TestAddAgainJob::aServerSwitchWhileItIsPutBackStopsIt()
{
    StandIn other(fixture(QStringLiteral("single_file_v1.torrent")));
    m_server->state = QStringLiteral("stalledUP");
    m_onStep = [&](const QString &what) {
        if (what == QLatin1String("restoring"))
            m_engine->setBaseUrl(other.url());
    };
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.hash, m_server->hash);
    QCOMPARE(other.requests.size(), 0);
}

// As App::applyServer does it: the login goes first, and cancels what is out while the address is
// still this server's.
void TestAddAgainJob::switchTo(const QUrl &url)
{
    m_engine->clearAuth();
    m_engine->setBaseUrl(url);
}

// #389: qBittorrent takes the remove, and only its answer is dropped by the switch.
void TestAddAgainJob::aSwitchBeforeTheRemoveIsAnsweredLeavesAWayBack()
{
    StandIn other(fixture(QStringLiteral("single_file_v1.torrent")));
    other.present = false;
    m_server->onDelete = [&]() {
        m_server->hold = true;
        QTimer::singleShot(0, this, [&]() { switchTo(other.url()); });
    };
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QVERIFY(!m_server->present);
    QCOMPARE(RemovedKeep::list().size(), 1);
    QCOMPARE(outcome.keptId, RemovedKeep::list().constFirst().id);
    QCOMPARE(outcome.error, QStringLiteral("the server was switched before it was back"));
    QCOMPARE(other.requests.size(), 0);
    QCOMPARE(m_deleted, QStringList());
}

// The add may be in: it isn't called refused.
void TestAddAgainJob::aSwitchBeforeTheAddIsAnsweredLeavesAWayBack()
{
    StandIn other(fixture(QStringLiteral("single_file_v1.torrent")));
    m_onStep = [&](const QString &what) {
        if (what != QLatin1String("adding"))
            return;
        m_server->hold = true;
        QTimer::singleShot(0, this, [&]() { switchTo(other.url()); });
    };
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.error, QStringLiteral("the server was switched before it was back"));
    QCOMPARE(RemovedKeep::list().size(), 1);
    QCOMPARE(outcome.keptId, RemovedKeep::list().constFirst().id);
    QCOMPARE(other.requests.size(), 0);
}

// Its start was still out: it isn't known to run again, so the job says it was cut short.
void TestAddAgainJob::aSwitchBeforeTheLastStepIsAnsweredIsNotBack()
{
    StandIn other(fixture(QStringLiteral("single_file_v1.torrent")));
    m_server->state = QStringLiteral("stalledUP");
    m_onStep = [&](const QString &what) {
        if (what != QLatin1String("starting"))
            return;
        m_server->hold = true;
        QTimer::singleShot(0, this, [&]() { switchTo(other.url()); });
    };
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY(!outcome.ok);
    QCOMPARE(outcome.error, QStringLiteral("the server was switched before it was back"));
    QCOMPARE(outcome.hash, m_server->hash);
    QCOMPARE(RemovedKeep::list().size(), 1);
    QCOMPARE(other.requests.size(), 0);
}

// torrents/export repeats a v2 layer two files share, and torrents/add refuses that (#71).
void TestAddAgainJob::repeatedPieceLayersGoBackWhole()
{
    const QByteArray layer = QByteArray(32, '1') + QByteArray(32, '2') + QByteArray(32, '3');
    const QByteArray good = duplicateFilesTorrent(layer);
    m_server = std::make_unique<StandIn>(good);
    m_server->exported = httpResponse(200, "OK", duplicateFilesTorrent(layer + layer));
    m_engine->setBaseUrl(m_server->url());
    const AddAgainJob::Outcome outcome = run(input());
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QVERIFY(m_server->added.contains(good));
}

void TestAddAgainJob::chainedNamesGoBack_data()
{
    QTest::addColumn<QStringList>("names"); // of the files the .torrent calls 01, 02 and 03
    QTest::addColumn<bool>("seen");         // this machine sees the server's folders
    QTest::addColumn<bool>("taken"); // another's file is called "02", beside the pack's folder
    QTest::addColumn<bool>("goes");  // removed and added again; if not, nothing is sent
    const QStringList chain{
        QStringLiteral("Pack/02"), QStringLiteral("Pack/03"), QStringLiteral("Pack/04")};
    const QStringList swap{
        QStringLiteral("Pack/02"), QStringLiteral("Pack/01"), QStringLiteral("Pack/03")};
    QTest::newRow("a chain") << chain << true << false << true;
    QTest::newRow("a swap") << swap << true << false << true;
    QTest::newRow("no way round") << chain << true << true << false;
    QTest::newRow("a disk nobody sees") << chain << false << false << false;
}

// #410 (research/410-names-already-there): its files are there under their new names, and 02 to 03
// would move the file that is 01's. They go back from names no file has, or it isn't removed.
void TestAddAgainJob::chainedNamesGoBack()
{
    QFETCH(QStringList, names);
    QFETCH(bool, seen);
    QFETCH(bool, taken);
    QFETCH(bool, goes);
    QTemporaryDir data;
    QVERIFY(QDir(data.path()).mkpath(QStringLiteral("Pack")));
    QStringList onDisk = names;
    if (taken)
        onDisk << QStringLiteral("02");
    for (const QString &name : std::as_const(onDisk))
        QVERIFY(QFile(data.filePath(name)).open(QIODevice::WriteOnly));
    m_server = std::make_unique<StandIn>(packOfThree());
    m_server->names = names;
    m_server->priorities = {1, 1, 1};
    m_server->state = QStringLiteral("stalledUP");
    m_engine->setBaseUrl(m_server->url());
    AddAgainJob::Input in = input();
    in.leftovers.clear();
    in.localPathFor = [&](const QString &) { return seen ? data.path() : QString(); };
    const AddAgainJob::Outcome outcome = run(in);
    QCOMPARE(outcome.ok, goes);
    if (!goes) {
        QCOMPARE(m_server->calls, QStringList());
        QCOMPARE(m_server->names, names);
        QCOMPARE(RemovedKeep::list().size(), 0);
        return;
    }
    QVERIFY2(outcome.warnings.isEmpty(), qPrintable(outcome.warnings.join(u"; ")));
    QCOMPARE(m_server->calls.constLast(), QStringLiteral("torrents/start"));
    QTRY_COMPARE(m_server->names, names);
    for (const QString &from : std::as_const(m_server->renamedFrom))
        QVERIFY2(!names.contains(from), qPrintable(from));
}

// Started, it would download the file again under its first name.
void TestAddAgainJob::aRefusedNameLeavesItStopped()
{
    m_server = std::make_unique<StandIn>(packOfThree());
    m_server->names = {
        QStringLiteral("Pack/mine"), QStringLiteral("Pack/02"), QStringLiteral("Pack/03")};
    m_server->priorities = {1, 1, 1};
    m_server->state = QStringLiteral("stalledUP");
    m_server->takesRenames = false;
    m_engine->setBaseUrl(m_server->url());
    AddAgainJob::Input in = input();
    in.leftovers.clear();
    const AddAgainJob::Outcome outcome = run(in);
    QVERIFY(!outcome.ok);
    QVERIFY(!outcome.error.isEmpty());
    QCOMPARE(outcome.hash, m_server->hash);
    QVERIFY(!m_server->calls.contains(QStringLiteral("torrents/start")));
}

QTEST_GUILESS_MAIN(TestAddAgainJob)
#include "tst_addagainjob.moc"
