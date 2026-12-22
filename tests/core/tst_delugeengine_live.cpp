// DelugeEngine against the real deluge-web test server (#87, E6): deluged 2.2 with deluge-web
// on :8086, started by scripts/dev/test-server.sh start --deluge (C14 E11), the Label plugin
// on. Proves that what the fake deluge-web in tst_delugeengine checks is what a real 2.2 takes:
// every call's method, params and option names are accepted, and each change shows up on the
// server and in the poll. Adds one fixture torrent of its own (multi_file_v1_unicode.torrent,
// paused, into a folder of the test's), one made here (three files of one byte, two folders with
// one's name at the start of the other's), a magnet nobody has, one whose metadata
// scripts/dev/metadata-peer.py has, and one label, and removes them
// again; the server's other torrents are only read. QSKIPs when nothing listens on :8086 or
// DELUGE_TEST_PASS isn't in the environment (set -a; . ~/.config/omaseed/dev.env; set +a).

#include "LiveServer.hpp"

#include "core/Bencode.hpp"
#include "core/engines/deluge/DelugeEngine.hpp"
#include "core/engines/deluge/DelugeRpc.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QVersionNumber>

#include "FakeHttp.hpp"

#ifndef OMASEED_FIXTURES_DIR
#error "OMASEED_FIXTURES_DIR must be defined by CMake"
#endif

using namespace omaseed::core;
using fakehttp::await;

namespace {

bool listening(quint16 port)
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    return socket.waitForConnected(1000);
}

QByteArray fixtureBytes(const char *name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

QString fixtureHash(const char *name)
{
    const QJsonArray all = QJsonDocument::fromJson(fixtureBytes("fixtures.json")).array();
    for (const QJsonValue &value : all) {
        if (value.toObject().value(QStringLiteral("file")).toString() == QLatin1String(name))
            return value.toObject().value(QStringLiteral("infoHashV1")).toString();
    }
    qFatal("no hash for %s", name);
}

const char *const kTorrent = "multi_file_v1_unicode.torrent";
const QString kLabel = QStringLiteral("omaseed-live");

/// The info dictionary of a torrent of `name`, a file of `bytes` at each path, whose data nobody
/// has.
QByteArray madeInfo(const QString &name, const QStringList &paths, qint64 bytes = 1)
{
    bencode::List files;
    for (const QString &path : paths) {
        bencode::List parts;
        for (const QString &part : path.split(QLatin1Char('/')))
            parts.append(part.toUtf8());
        files.append(bencode::Dict{{"length", bytes}, {"path", parts}});
    }
    constexpr qint64 kPiece = 16 * 1024;
    const qint64 pieces = (bytes * paths.size() + kPiece - 1) / kPiece;
    return bencode::encode(bencode::Dict{{"files", files},
                                         {"name", name.toUtf8()},
                                         {"piece length", kPiece},
                                         {"pieces", QByteArray(pieces * 20, 'x')}});
}

QString hashOf(const QByteArray &info)
{
    return QString::fromLatin1(QCryptographicHash::hash(info, QCryptographicHash::Sha1).toHex());
}

QString password()
{
    return QProcessEnvironment::systemEnvironment().value(QStringLiteral("DELUGE_TEST_PASS"));
}

} // namespace

class TestDelugeEngineLive : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void probesTheRealDaemon();
    void signsInAgainAndLatchesARefusal();
    void pollsAndSeesAnAdd();
    void actionsReachTheDaemon();
    void aFolderRenameLeavesSiblingsOfItsPrefix();
    void aMagnetIsLookedUpWithoutAnAdd();
    void stoppedOnceItsListIsInStaysStopped();
    void aMagnetsChoicesReachTheDaemon();
    void aPaddedTorrentsChoicesLandOnTheFiles();
    void removeShowsInThePoll();
    void settingsReadAndWriteCoreConf();

private:
    template<class T>
    T ok(Reply<T> *reply)
    {
        const Result<T> result = await(this, reply, 20000);
        if (result.isError())
            qWarning("%s", qPrintable(result.error().toString()));
        [&]() { QVERIFY2(result.isValid(), qPrintable(result.error().toString())); }();
        return result.value();
    }
    TorrentPatch row();
    QStringList paths(const QString &hash)
    {
        QStringList out;
        for (const ContentFile &file : ok(m_engine->files(hash)))
            out.append(file.path);
        return out;
    }
    std::unique_ptr<DelugeEngine> makeEngine(const QString &password);

    std::unique_ptr<DelugeEngine> m_engine;
    QTemporaryDir m_dir;
    QString m_hash;
    int m_cursor = 0;
};

std::unique_ptr<DelugeEngine> TestDelugeEngineLive::makeEngine(const QString &password)
{
    auto engine = std::make_unique<DelugeEngine>();
    engine->setBaseUrl(
        LiveServer::fromEnv("OMASEED_DELUGE_URL", QStringLiteral("http://127.0.0.1:8086")));
    engine->setCredentials(QString(), password);
    engine->setTimeout(std::chrono::seconds(15));
    return engine;
}

void TestDelugeEngineLive::initTestCase()
{
    if (!listening(8086))
        QSKIP("no deluge-web on :8086: scripts/dev/test-server.sh start --deluge");
    if (password().isEmpty())
        QSKIP("no DELUGE_TEST_PASS: set -a; . ~/.config/omaseed/dev.env; set +a");
    m_engine = makeEngine(password());
    m_hash = fixtureHash(kTorrent);
    QVERIFY(m_dir.isValid());
    ok(m_engine->probe());
    // A leftover of an earlier run goes first.
    ok(m_engine->remove({m_hash}, true));
    await(this, m_engine->removeCategories({kLabel}), 20000);
}

void TestDelugeEngineLive::cleanupTestCase()
{
    if (!m_engine)
        return;
    await(this, m_engine->remove({m_hash}, true), 20000);
    await(this, m_engine->removeCategories({kLabel}), 20000);
}

TorrentPatch TestDelugeEngineLive::row()
{
    const QList<TorrentPatch> rows = ok(m_engine->torrents({m_hash}));
    return rows.isEmpty() ? TorrentPatch() : rows.first();
}

void TestDelugeEngineLive::probesTheRealDaemon()
{
    const ServerInfo info = ok(m_engine->probe());
    QVERIFY2(QVersionNumber::fromString(info.version) >= QVersionNumber(2, 1),
             qPrintable(info.version));
    QVERIFY(!m_engine->libtorrentVersion().isEmpty());
    QVERIFY(m_engine->labelPlugin()); // the test server turns it on
    QVERIFY(m_engine->daemonConnected());
    QCOMPARE(m_engine->rpc()->endpoint().path(), QStringLiteral("/json"));
    QVERIFY(m_engine->features(info).categories);

    const QList<DelugeHost> hosts = ok(m_engine->hosts());
    QVERIFY(!hosts.isEmpty());
    QVERIFY(std::any_of(hosts.cbegin(), hosts.cend(), [](const DelugeHost &host) {
        return host.status == QLatin1String("Connected") && !host.version.isEmpty();
    }));
}

void TestDelugeEngineLive::signsInAgainAndLatchesARefusal()
{
    // deluge-web forgets the session (its timeout, a restart): the next call signs in again.
    ok(m_engine->rpc()->call(QStringLiteral("auth.delete_session")));
    ok(m_engine->globalLimits());
    QVERIFY(m_engine->rpc()->signedIn());

    // A wrong password: refused once, then not sent again.
    const std::unique_ptr<DelugeEngine> wrong = makeEngine(QStringLiteral("not the password"));
    const Result<ServerInfo> refused = await(this, wrong->probe(), 20000);
    QCOMPARE(refused.error().kind(), ApiError::Kind::Unauthorized);
    QVERIFY(wrong->rpc()->loginRefused());
    QCOMPARE(await(this, wrong->globalLimits(), 20000).error().kind(),
             ApiError::Kind::Unauthorized);
}

void TestDelugeEngineLive::pollsAndSeesAnAdd()
{
    const SyncDelta first = ok(m_engine->sync(0));
    QVERIFY(first.full);
    QVERIFY(first.cursor.has_value());
    QVERIFY(first.serverState.has_value());
    QVERIFY(first.serverState->dlSpeed.has_value());
    QVERIFY(first.serverState->dlSession.has_value());
    m_cursor = *first.cursor;
    for (const TorrentPatch &p : first.torrents)
        QVERIFY(p.hash != m_hash);

    // A label of the test's own, moving finished torrents into a folder.
    const QString done = m_dir.filePath(QStringLiteral("done"));
    ok(m_engine->createCategory(QStringLiteral("OMASEED-live"), done));

    AddOptions options;
    options.savePath = m_dir.path();
    options.stopped = true;
    options.category = kLabel;
    options.dlLimit = 300 * 1024;
    options.sequentialDownload = true;
    // #387: with one the daemon refuses beside it, which takes nothing from this one: its label
    // and limit are checked below.
    const AddResult added =
        ok(m_engine->addMany({{QStringLiteral("bad.torrent"), QByteArrayLiteral("not a torrent")},
                              {QString::fromLatin1(kTorrent), fixtureBytes(kTorrent)}},
                             {},
                             options));
    QCOMPARE(added.addedIds, QStringList({m_hash}));
    QCOMPARE(added.missing, 1);
    QVERIFY(added.why.isError());
    qInfo().noquote() << "refused:" << added.why.toString();

    // The next poll has it, whole, its content path from its files, and the label.
    const SyncDelta next = ok(m_engine->sync(m_cursor));
    QVERIFY(!next.full);
    m_cursor = *next.cursor;
    const auto it = std::find_if(next.torrents.cbegin(),
                                 next.torrents.cend(),
                                 [this](const auto &p) { return p.hash == m_hash; });
    QVERIFY(it != next.torrents.cend());
    QCOMPARE(it->values.status.phase, TorrentPhase::Stopped);
    QCOMPARE(it->values.category, kLabel);
    QCOMPARE(it->values.dlLimit, qint64(300 * 1024));
    QVERIFY(it->values.seqDl);
    // Unfinished, with the label's folder to go to: its save path is that folder.
    QCOMPARE(it->values.savePath, done);
    QCOMPARE(it->values.downloadPath, m_dir.path());
    QVERIFY2(it->values.contentPath.startsWith(m_dir.path() + QLatin1Char('/')),
             qPrintable(it->values.contentPath));
    const auto label = std::find_if(next.categories.cbegin(),
                                    next.categories.cend(),
                                    [](const CategoryPatch &c) { return c.name == kLabel; });
    QVERIFY(label != next.categories.cend());
    QCOMPARE(label->savePath, std::optional<QString>(done));

    // Again: already there, refused.
    QVERIFY(
        ok(m_engine->addFile(QString::fromLatin1(kTorrent), fixtureBytes(kTorrent), {})).refused);
}

void TestDelugeEngineLive::actionsReachTheDaemon()
{
    // The label, off and on again (lower case either way).
    ok(m_engine->setCategory({m_hash}, QString()));
    QCOMPARE(row().values.category, QString());
    ok(m_engine->setCategory({m_hash}, QStringLiteral("Omaseed-Live")));
    QCOMPARE(row().values.category, kLabel);

    // Limits.
    ok(m_engine->setUploadLimit({m_hash}, 120 * 1024));
    ok(m_engine->setShareLimits({m_hash},
                                RatioLimit::of(1.25),
                                MinutesLimit::global(),
                                MinutesLimit::global(),
                                QStringLiteral("Remove")));
    TorrentPatch p = row();
    QCOMPARE(p.values.upLimit, qint64(120 * 1024));
    QCOMPARE(p.values.ratioLimit, RatioLimit::of(1.25));
    QCOMPARE(p.values.shareLimitAction, QStringLiteral("Remove"));
    ok(m_engine->setShareLimits({m_hash}, RatioLimit::global(), {}, {}, std::nullopt));

    // Files: the second one skipped, the first low.
    const QList<ContentFile> before = ok(m_engine->files(m_hash));
    QVERIFY(before.size() >= 2);
    ok(m_engine->setFilePriority(m_hash, {1}, FilePriority::Skip));
    ok(m_engine->setFilePriority(m_hash, {0}, FilePriority::Low));
    const QList<ContentFile> after = ok(m_engine->files(m_hash));
    QCOMPARE(after.at(0).priority, std::optional<int>(int(FilePriority::Low)));
    QCOMPARE(after.at(1).priority, std::optional<int>(int(FilePriority::Skip)));

    // Sequential and first-and-last, flipped.
    const bool sequential = row().values.seqDl;
    ok(m_engine->toggleSequentialDownload({m_hash}));
    QCOMPARE(row().values.seqDl, !sequential);
    const bool firstLast = row().values.firstLastPiecePrio;
    ok(m_engine->toggleFirstLastPiece({m_hash}));
    QCOMPARE(row().values.firstLastPiecePrio, !firstLast);
    ok(m_engine->setSuperSeeding({m_hash}, false));

    // Trackers, replaced whole.
    const qsizetype trackers = ok(m_engine->trackers(m_hash)).size();
    ok(m_engine->addTrackers(m_hash, {QStringLiteral("http://127.0.0.1:9/omaseed-live")}));
    QCOMPARE(ok(m_engine->trackers(m_hash)).size(), trackers + 1);
    ok(m_engine->removeTrackers(m_hash, {QStringLiteral("http://127.0.0.1:9/omaseed-live")}));
    QCOMPARE(ok(m_engine->trackers(m_hash)).size(), trackers);

    // Rename: the name shown (K28), then a file inside it (Deluge renames in the background).
    const QString name = row().values.name;
    ok(m_engine->rename(m_hash, name + QStringLiteral(" renamed")));
    QCOMPARE(row().values.name, name + QStringLiteral(" renamed"));
    const QString first = ok(m_engine->files(m_hash)).at(0).path;
    const QString renamed =
        first.left(first.lastIndexOf(QLatin1Char('/')) + 1) + QStringLiteral("renamed.bin");
    ok(m_engine->renameFile(m_hash, first, renamed));
    QTRY_COMPARE_WITH_TIMEOUT(ok(m_engine->files(m_hash)).at(0).path, renamed, 5000);

    // Set location (nothing on disk to move yet), then start, force and stop.
    QTemporaryDir elsewhere;
    ok(m_engine->setLocation({m_hash}, elsewhere.path()));
    // A move turns the label's move-when-done off: that folder is its folder now.
    QTRY_COMPARE_WITH_TIMEOUT(row().values.savePath, elsewhere.path(), 5000);
    QCOMPARE(row().values.downloadPath, QString());
    QVERIFY(ok(m_engine->stoppedAmong({m_hash})).contains(m_hash));
    ok(m_engine->start({m_hash}));
    QTRY_VERIFY_WITH_TIMEOUT(!ok(m_engine->stoppedAmong({m_hash})).contains(m_hash), 5000);
    ok(m_engine->setForceStart({m_hash}, true));
    QTRY_VERIFY_WITH_TIMEOUT(ok(m_engine->running()).contains(RunningTorrent{m_hash, true}), 5000);
    ok(m_engine->setForceStart({m_hash}, false));
    ok(m_engine->reannounce({m_hash}));
    ok(m_engine->queueDown({m_hash}));
    ok(m_engine->queueUp({m_hash}));
    ok(m_engine->stop({m_hash}));
    QTRY_VERIFY_WITH_TIMEOUT(ok(m_engine->stoppedAmong({m_hash})).contains(m_hash), 5000);
    ok(m_engine->recheck({m_hash}));

    // Details read whole.
    const TorrentProperties properties = ok(m_engine->properties(m_hash));
    QCOMPARE(properties.hash, m_hash);
    QVERIFY(properties.piecesNum > 0);
    QCOMPARE(ok(m_engine->pieceStates(m_hash)).size(), properties.piecesNum);
    ok(m_engine->peers(m_hash, 0));
    QCOMPARE(await(this, m_engine->webSeeds(m_hash)).error().kind(), ApiError::Kind::NotFound);

    // Room and names on the server's disks.
    const FreeSpaceAt room = ok(m_engine->freeSpace(m_dir.filePath(QStringLiteral("not/yet"))));
    QCOMPARE(room.path, m_dir.path());
    QVERIFY(room.bytesFree > 0);
    QCOMPARE(ok(m_engine->folderContent(m_dir.filePath(QStringLiteral("nope")))).state,
             ServerFolder::State::Missing);
    QCOMPARE(ok(m_engine->folderContent(m_dir.path())).state, ServerFolder::State::Listed);

    // The server's limits and settings, put back as they were.
    const GlobalLimits limits = ok(m_engine->globalLimits());
    ok(m_engine->setGlobalLimits(limits));
    QCOMPARE(ok(m_engine->globalLimits()), limits);
    const QVariantMap prefs = ok(m_engine->sessionPreferences());
    QVERIFY(prefs.contains(QStringLiteral("listen_port")));
    ok(m_engine->setSessionPreferences(
        {{QStringLiteral("dht"), prefs.value(QStringLiteral("dht"))}}));
}

// #381: "Season 1" renamed and back, "Season 10" and "Season 1 extras" untouched.
void TestDelugeEngineLive::aFolderRenameLeavesSiblingsOfItsPrefix()
{
    const QByteArray info = madeInfo(QStringLiteral("omaseed live show"),
                                     {QStringLiteral("Season 1/a.mkv"),
                                      QStringLiteral("Season 10/b.mkv"),
                                      QStringLiteral("Season 1 extras/c.mkv")});
    const QString hash = hashOf(info);
    const auto away = qScopeGuard([&]() { await(this, m_engine->remove({hash}, true), 20000); });
    await(this, m_engine->remove({hash}, true), 20000); // an earlier run's
    AddOptions options;
    options.savePath = m_dir.path();
    options.stopped = true;
    ok(m_engine->addFile(QStringLiteral("show.torrent"), "d4:info" + info + "e", options));
    const QString top = QStringLiteral("omaseed live show/");
    const QStringList before = paths(hash);
    QCOMPARE(before.value(0), top + QStringLiteral("Season 1/a.mkv"));
    ok(m_engine->renameFolder(hash, top + QStringLiteral("Season 1"), top + QStringLiteral("S01")));
    QStringList renamed = before;
    renamed[0] = top + QStringLiteral("S01/a.mkv");
    QTRY_COMPARE_WITH_TIMEOUT(paths(hash), renamed, 5000);
    ok(m_engine->renameFolder(hash, top + QStringLiteral("S01"), top + QStringLiteral("Season 1")));
    QTRY_COMPARE_WITH_TIMEOUT(paths(hash), before, 5000);
}

void TestDelugeEngineLive::aMagnetIsLookedUpWithoutAnAdd()
{
    // Nobody has this one: still looking at once, and Deluge's own call waits on the server.
    const FetchedMetadata fetched = ok(m_engine->fetchMetadata(
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=nobody").arg(QString(40, QLatin1Char('c')))));
    QVERIFY(!fetched.ready);
    QCOMPARE(await(this, m_engine->fetchMetadata(QStringLiteral("https://example.org/x.torrent")))
                 .error()
                 .kind(),
             ApiError::Kind::NotFound);
}

// #392: "stop when the metadata comes" is a paused add: it doesn't start.
void TestDelugeEngineLive::stoppedOnceItsListIsInStaysStopped()
{
    const QString hash(40, QLatin1Char('d'));
    const auto away = qScopeGuard([&]() { await(this, m_engine->remove({hash}, true), 20000); });
    await(this, m_engine->remove({hash}, true), 20000);
    AddOptions options;
    options.savePath = m_dir.path();
    options.stopped = false;
    options.stopCondition = StopCondition::MetadataReceived;
    const AddResult added = ok(m_engine->addUrls(
        {QStringLiteral("magnet:?xt=urn:btih:%1&dn=omaseed-live-stopped").arg(hash)}, options));
    QCOMPARE(added.addedIds, QStringList({hash}));
    QTest::qWait(1000);
    QVERIFY(ok(m_engine->stoppedAmong({hash})).contains(hash));
}

// #382: a magnet looked up (a peer here has its metadata and none of its data), one of its three
// files unticked, added started: the daemon doesn't want that file, from the first answer on.
void TestDelugeEngineLive::aMagnetsChoicesReachTheDaemon()
{
    const QByteArray info =
        madeInfo(QStringLiteral("omaseed live magnet"),
                 {QStringLiteral("a.bin"), QStringLiteral("b.bin"), QStringLiteral("c.bin")},
                 64 * 1024);
    const QString hash = hashOf(info);
    const auto away = qScopeGuard([&]() { await(this, m_engine->remove({hash}, true), 20000); });
    await(this, m_engine->remove({hash}, true), 20000);
    QFile torrent(m_dir.filePath(QStringLiteral("magnet.torrent")));
    QVERIFY(torrent.open(QIODevice::WriteOnly));
    torrent.write("d4:info" + info + "e");
    torrent.close();
    QTcpServer free; // a port nobody has
    QVERIFY(free.listen(QHostAddress::LocalHost));
    const QString port = QString::number(free.serverPort());
    free.close();
    QProcess peer;
    peer.start(QStringLiteral("/usr/bin/python3"),
               {QStringLiteral("-I"),
                QStringLiteral(OMASEED_FIXTURES_DIR "/../../scripts/dev/metadata-peer.py"),
                torrent.fileName(),
                port});
    const auto stop = qScopeGuard([&peer]() {
        peer.kill();
        peer.waitForFinished();
    });
    QVERIFY2(peer.waitForReadyRead(5000), peer.readAllStandardError().constData());
    const QString magnet = QString::fromUtf8(peer.readLine()).trimmed() +
                           QStringLiteral("&tr=http%3A%2F%2F127.0.0.1%3A9%2Fone"
                                          "&tr=http%3A%2F%2F127.0.0.1%3A9%2Ftwo");
    QTRY_VERIFY_WITH_TIMEOUT(ok(m_engine->fetchMetadata(magnet)).ready, 30000);

    // #392: added stopped, its files are there to rename.
    AddOptions options;
    options.savePath = m_dir.path();
    options.stopped = true;
    ok(m_engine->addUrls({magnet}, options));
    const QString top = QStringLiteral("omaseed live magnet/");
    QCOMPARE(paths(hash).value(0), top + QStringLiteral("a.bin"));
    ok(m_engine->renameFile(hash, top + QStringLiteral("a.bin"), top + QStringLiteral("one.bin")));
    QTRY_COMPARE_WITH_TIMEOUT(paths(hash).value(0), top + QStringLiteral("one.bin"), 5000);
    ok(m_engine->remove({hash}, true));

    options.stopped.reset();
    options.filePriorities = {FilePriority::Normal, FilePriority::Skip, FilePriority::Normal};
    QCOMPARE(ok(m_engine->addUrls({magnet}, options)).addedIds, QStringList({hash}));
    const auto status = [&]() {
        return ok(m_engine->rpc()->call(QStringLiteral("core.get_torrent_status"),
                                        {hash,
                                         QJsonArray{QStringLiteral("num_pieces"),
                                                    QStringLiteral("total_wanted"),
                                                    QStringLiteral("file_priorities")}}))
            .toObject();
    };
    QTRY_VERIFY_WITH_TIMEOUT(!ok(m_engine->stoppedAmong({hash})).contains(hash), 5000);
    QCOMPARE(status().value(QStringLiteral("num_pieces")).toInt(), 12); // no wait for its list
    // What libtorrent wants, not what Deluge kept of the options: two files of 64 KiB.
    QTRY_COMPARE_WITH_TIMEOUT(
        status().value(QStringLiteral("total_wanted")).toInt(), 2 * 64 * 1024, 5000);
    QCOMPARE(ok(m_engine->files(hash)).at(1).priority, std::optional<int>(int(FilePriority::Skip)));
    QCOMPARE(ok(m_engine->trackers(hash)).size(), 2);
}

// #386: "Padded Pack" is disc/one.bin, its padding, notes.txt: the file unticked is the one the
// daemon skips, its padding counted.
void TestDelugeEngineLive::aPaddedTorrentsChoicesLandOnTheFiles()
{
    const char *const torrent = "multi_file_padded_v1.torrent";
    const QString hash = fixtureHash(torrent);
    const auto away = qScopeGuard([&]() { await(this, m_engine->remove({hash}, true), 20000); });
    await(this, m_engine->remove({hash}, true), 20000); // an earlier run's
    AddOptions options;
    options.savePath = m_dir.path();
    options.stopped = true;
    options.filePriorities = {FilePriority::Normal, FilePriority::Skip};
    ok(m_engine->addFile(QStringLiteral("padded.torrent"), fixtureBytes(torrent), options));
    QHash<QString, int> held;
    for (const ContentFile &file : ok(m_engine->files(hash)))
        held.insert(file.path, file.priority.value_or(-1));
    QCOMPARE(held.size(), 3);
    QCOMPARE(held.value(QStringLiteral("Padded Pack/disc/one.bin")), int(FilePriority::Normal));
    QCOMPARE(held.value(QStringLiteral("Padded Pack/.pad/12768")), int(FilePriority::Normal));
    QCOMPARE(held.value(QStringLiteral("Padded Pack/notes.txt")), int(FilePriority::Skip));
}

void TestDelugeEngineLive::removeShowsInThePoll()
{
    ok(m_engine->remove({m_hash}, true));
    const SyncDelta delta = ok(m_engine->sync(m_cursor));
    QVERIFY2(delta.removedTorrents.contains(m_hash), qPrintable(delta.removedTorrents.join(',')));
    QVERIFY(ok(m_engine->torrents({m_hash})).isEmpty());
    ok(m_engine->removeCategories({kLabel}));
    const QList<CategoryPatch> labels = ok(m_engine->categories());
    QVERIFY(std::none_of(
        labels.cbegin(), labels.cend(), [](const CategoryPatch &c) { return c.name == kLabel; }));
}

// Settings › Deluge (E6): core.conf read whole, a count and the encryption written and read
// back, each put back as it was.
void TestDelugeEngineLive::settingsReadAndWriteCoreConf()
{
    const QVariantMap before = ok(m_engine->sessionPreferences());
    QVERIFY(before.value(QStringLiteral("enabled_plugins"))
                .toStringList()
                .contains(QStringLiteral("Label")));
    QVERIFY(before.contains(QStringLiteral("max_active_seeding")));
    QVERIFY(before.contains(QStringLiteral("encryption")));
    const int seeding = before.value(QStringLiteral("max_active_seeding")).toInt();
    const QString encryption = before.value(QStringLiteral("encryption")).toString();
    const QString other = encryption == QLatin1String("forced") ? QStringLiteral("enabled")
                                                                : QStringLiteral("forced");
    ok(m_engine->setSessionPreferences({{QStringLiteral("max_active_seeding"), seeding + 1},
                                        {QStringLiteral("encryption"), other}}));
    const QVariantMap after = ok(m_engine->sessionPreferences());
    ok(m_engine->setSessionPreferences({{QStringLiteral("max_active_seeding"), seeding},
                                        {QStringLiteral("encryption"), encryption}}));
    QCOMPARE(after.value(QStringLiteral("max_active_seeding")).toInt(), seeding + 1);
    QCOMPARE(after.value(QStringLiteral("encryption")).toString(), other);
    const QVariantMap restored = ok(m_engine->sessionPreferences());
    QCOMPARE(restored.value(QStringLiteral("max_active_seeding")).toInt(), seeding);
    QCOMPARE(restored.value(QStringLiteral("encryption")).toString(), encryption);
}

QTEST_GUILESS_MAIN(TestDelugeEngineLive)
#include "tst_delugeengine_live.moc"
