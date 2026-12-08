// TransmissionTorrentsExport against the real Transmission test server (#88, docs/DECISIONS.md
// C40 X3): transmission-daemon 4.1 on :8085 (scripts/dev/test-server.sh start --transmission).
// Adds one fixture torrent of its own (nested_library_v1.torrent, stopped, into a folder of the
// test's, with a label, a limit and a renamed file), exports the daemon's torrents and reads
// the file back: the daemon is on this machine, so its .torrent is read where it says; under a
// folder that doesn't hold it the torrent goes in as its link. The server's other torrents are
// only read; the test's own is removed. Last, DECISIONS C66: a torrent of its own in RAM, short
// of 100 % and checked with "Add .part to unfinished files" on, so its unfinished file is named
// .part; an export with its names back leaves the file named as the torrent names it, and the
// setting on again (put back as the playground had it whatever happens).
// QSKIPs when nothing listens on :8085.

#include "LiveServer.hpp"

#include "core/Bencode.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/TorrentsImportPlan.hpp"
#include "core/engines/transmission/TransmissionEngine.hpp"
#include "core/engines/transmission/TransmissionRpc.hpp"
#include "core/engines/transmission/TransmissionTorrentsExport.hpp"
#include "core/engines/transmission/TransmissionTranslate.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#include <optional>

#include "FakeHttp.hpp"

#ifndef OMASEED_FIXTURES_DIR
#error "OMASEED_FIXTURES_DIR must be defined by CMake"
#endif

using namespace omaseed::core;
using fakehttp::await;

namespace {

using Export = TransmissionTorrentsExport;

bool listening(quint16 port)
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    return socket.waitForConnected(1000);
}

const char *const kTorrent = "nested_library_v1.torrent";

QByteArray fixtureBytes()
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(kTorrent));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", kTorrent);
    return file.readAll();
}

} // namespace

class TestTransmissionTorrentsExportLive : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void theDaemonsTorrentFilesAreReadHere();
    void exportsAndReadsBack();
    void underAnotherFolderItIsALink();
    void unfinishedFilesAreNamedBack();

private:
    QJsonObject call(const QString &method, const QJsonObject &params = {});
    QJsonObject row(const QString &hash, const QStringList &fields);
    bool partialNames();
    template<class T>
    T ok(Reply<T> *reply)
    {
        const Result<T> result = await(this, reply, 20000);
        [&]() { QVERIFY2(result.isValid(), qPrintable(result.error().toString())); }();
        return result.value();
    }
    Export::Outcome run(const QString &path, const QString &torrentsFolder = {});

    std::unique_ptr<TransmissionEngine> m_engine;
    QTemporaryDir m_dir;
    QString m_hash;
    QString m_renamedFrom;
    QString m_renamedTo;
    std::optional<bool> m_partialWas; ///< the playground's rename_partial_files, put back after
    QString m_shortHash;              ///< C66's torrent, removed after
};

QJsonObject TestTransmissionTorrentsExportLive::call(const QString &method,
                                                     const QJsonObject &params)
{
    const Result<QJsonObject> result = await(this, m_engine->rpc()->call(method, params), 30000);
    [&]() { QVERIFY2(result.isValid(), qPrintable(method + u": " + result.error().toString())); }();
    return result.value();
}

QJsonObject TestTransmissionTorrentsExportLive::row(const QString &hash, const QStringList &fields)
{
    return TransmissionTranslate::rows(
               call(QStringLiteral("torrent_get"),
                    {{QStringLiteral("ids"), QJsonArray{hash}},
                     {QStringLiteral("fields"), QJsonArray::fromStringList(fields)}}))
        .value(0);
}

bool TestTransmissionTorrentsExportLive::partialNames()
{
    return call(QStringLiteral("session_get"),
                {{QStringLiteral("fields"), QJsonArray{QStringLiteral("rename_partial_files")}}})
        .value(QStringLiteral("rename_partial_files"))
        .toBool();
}

void TestTransmissionTorrentsExportLive::initTestCase()
{
    if (!listening(8085))
        QSKIP("no Transmission on :8085: scripts/dev/test-server.sh start --transmission");
    m_engine = std::make_unique<TransmissionEngine>();
    m_engine->setBaseUrl(
        LiveServer::fromEnv("OMASEED_TRANSMISSION_URL", QStringLiteral("http://127.0.0.1:8085")));
    m_engine->setTimeout(std::chrono::seconds(15));
    QVERIFY(m_dir.isValid());
    const TorrentFile parsed = TorrentFile::parse(fixtureBytes());
    QVERIFY(parsed.isValid());
    m_hash = parsed.infoHashV1;
    // A leftover of an earlier run goes first.
    ok(m_engine->remove({m_hash}, true));

    AddOptions options;
    options.savePath = m_dir.filePath(QStringLiteral("data"));
    options.stopped = true;
    options.tags = {QStringLiteral("omaseed-export-live"), QStringLiteral("second")};
    options.dlLimit = 300000;
    const AddResult added =
        ok(m_engine->addFile(QString::fromLatin1(kTorrent), fixtureBytes(), options));
    QCOMPARE(added.addedIds, QStringList({m_hash}));
    const QList<ContentFile> files = ok(m_engine->files(m_hash));
    QVERIFY(!files.isEmpty());
    m_renamedFrom = files.at(0).path;
    m_renamedTo = m_renamedFrom.left(m_renamedFrom.lastIndexOf(QLatin1Char('/')) + 1) +
                  QStringLiteral("renamed for the export.bin");
    ok(m_engine->renameFile(m_hash, m_renamedFrom, m_renamedTo));
    m_partialWas = partialNames();
}

void TestTransmissionTorrentsExportLive::cleanupTestCase()
{
    if (!m_engine)
        return;
    await(this, m_engine->remove({m_hash}, true), 20000);
    if (!m_shortHash.isEmpty())
        await(this, m_engine->remove({m_shortHash}, false), 20000);
    if (m_partialWas)
        call(QStringLiteral("session_set"),
             {{QStringLiteral("rename_partial_files"), *m_partialWas}});
}

Export::Outcome TestTransmissionTorrentsExportLive::run(const QString &path,
                                                        const QString &torrentsFolder)
{
    Export exporter(m_engine.get());
    exporter.setTorrentsFolder(torrentsFolder);
    QSignalSpy finished(&exporter, &Export::finished);
    exporter.start(
        path, QStringLiteral("playground"), m_engine->baseUrl().toString(), QStringLiteral("test"));
    if (!finished.wait(60000))
        return {};
    return finished.at(0).at(0).value<Export::Outcome>();
}

void TestTransmissionTorrentsExportLive::theDaemonsTorrentFilesAreReadHere()
{
    const Export::Reach reach = ok(Export::reach(m_engine.get()));
    QVERIFY2(reach.readable, qPrintable(reach.daemonFolder));
    QVERIFY(reach.tried >= 1);
    QVERIFY(reach.daemonFolder.endsWith(QStringLiteral("/torrents")));
    // The same folder, named: still there. A folder without them: not.
    QVERIFY(ok(Export::reach(m_engine.get(), reach.daemonFolder)).readable);
    QVERIFY(!ok(Export::reach(m_engine.get(), m_dir.path())).readable);
}

void TestTransmissionTorrentsExportLive::exportsAndReadsBack()
{
    const QString path = m_dir.filePath(QStringLiteral("playground.omaseed-torrents"));
    const Export::Outcome outcome = run(path);
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QVERIFY(outcome.torrents >= 1);

    QString error;
    const auto contents = TorrentsBackup::read(path, &error);
    QVERIFY2(contents.has_value(), qPrintable(error));
    QCOMPARE(contents->manifest.engine, EngineKind::Transmission);
    QVERIFY2(contents->manifest.version.startsWith(QStringLiteral("4.")),
             qPrintable(contents->manifest.version));
    QVERIFY(!contents->manifest.version.contains(QLatin1Char(' ')));
    QVERIFY(!contents->manifest.savePath.isEmpty());
    QVERIFY(contents->manifest.tags.contains(QStringLiteral("omaseed-export-live")));
    QCOMPARE(contents->records.size(), outcome.torrents);

    const auto it = std::find_if(contents->records.cbegin(),
                                 contents->records.cend(),
                                 [this](const TorrentRecord &r) { return r.id == m_hash; });
    QVERIFY(it != contents->records.cend());
    QVERIFY(!it->isMagnet());
    QCOMPARE(it->infohashV1, m_hash);
    QCOMPARE(it->savePath, m_dir.filePath(QStringLiteral("data")));
    QCOMPARE(it->category, QString());
    QCOMPARE(it->tags, QStringList({"omaseed-export-live", "second"}));
    QCOMPARE(it->state, QStringLiteral("stopped"));
    QVERIFY(it->queuePosition >= 1); // nothing of it is here
    QCOMPARE(it->dlLimit, qint64(300000));
    QCOMPARE(it->upLimit, qint64(0));
    QCOMPARE(it->layout, QStringLiteral("Original"));
    QCOMPARE(it->renamed, QList<TorrentRecord::Rename>({{0, m_renamedFrom, m_renamedTo}}));
    const TorrentFile fixture = TorrentFile::parse(fixtureBytes());
    QCOMPARE(it->trackers, fixture.trackers());

    // Its .torrent is the torrent's, with the names it came with.
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const TorrentFile stored =
        TorrentFile::parse(TorrentsBackup::torrentBytes(&file, *contents, m_hash));
    QVERIFY(stored.isValid());
    QCOMPARE(stored.infoHashV1, m_hash);
    QCOMPARE(TorrentsBackup::namesUnder(stored, QStringLiteral("Original")).at(0), m_renamedFrom);
}

void TestTransmissionTorrentsExportLive::underAnotherFolderItIsALink()
{
    const QString path = m_dir.filePath(QStringLiteral("links.omaseed-torrents"));
    const Export::Outcome outcome = run(path, m_dir.path());
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(outcome.magnets, outcome.torrents);
    const auto contents = TorrentsBackup::read(path);
    QVERIFY(contents.has_value());
    QVERIFY(contents->torrents.isEmpty());
    const auto it = std::find_if(contents->records.cbegin(),
                                 contents->records.cend(),
                                 [this](const TorrentRecord &r) { return r.id == m_hash; });
    QVERIFY(it != contents->records.cend());
    QVERIFY(it->isMagnet());
    QVERIFY2(it->magnet.startsWith(QStringLiteral("magnet:?xt=urn:btih:") + m_hash),
             qPrintable(it->magnet));
    QCOMPARE(it->tags, QStringList({"omaseed-export-live", "second"}));
    QVERIFY(it->renamed.isEmpty());
}

void TestTransmissionTorrentsExportLive::unfinishedFilesAreNamedBack()
{
    // Two 16 KiB files, one piece each, in RAM where there is some (C63); the second one's
    // bytes are not the torrent's, so a check ends at 50 % and names it .part.
    QTemporaryDir ram(QDir(QStringLiteral("/dev/shm")).exists()
                          ? QStringLiteral("/dev/shm/omaseed-live-XXXXXX")
                          : QDir::tempPath() + QStringLiteral("/omaseed-live-XXXXXX"));
    QVERIFY(ram.isValid());
    const QString top = QStringLiteral("omaseed-nameback-live");
    constexpr qint64 piece = 16384;
    QVERIFY(QDir().mkpath(ram.filePath(top)));
    bencode::List list;
    QByteArray pieces;
    for (int i = 0; i < 2; ++i) {
        QByteArray content;
        for (QByteArray block = "omaseed-nameback-live-" + QByteArray::number(i);
             content.size() < piece;) {
            block = QCryptographicHash::hash(block, QCryptographicHash::Sha256);
            content += block;
        }
        content.truncate(piece);
        pieces += QCryptographicHash::hash(content, QCryptographicHash::Sha1);
        QFile file(ram.filePath(top + QStringLiteral("/%1.bin").arg(i)));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(i == 0 ? content : QByteArray(piece, 'x')), piece);
        file.close();
        // An hour old, as a library's are (C65, #363).
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-3600),
                                 QFileDevice::FileModificationTime));
        list.append(bencode::Value(bencode::Dict{
            {"length", bencode::Value(piece)},
            {"path",
             bencode::Value(bencode::List{bencode::Value(QByteArray::number(i) + ".bin")})}}));
    }
    // Private, so it never leaves the playground.
    const bencode::Dict info{{"files", bencode::Value(list)},
                             {"name", bencode::Value(top.toUtf8())},
                             {"piece length", bencode::Value(piece)},
                             {"pieces", bencode::Value(pieces)},
                             {"private", bencode::Value(qint64(1))}};
    const QByteArray bytes = bencode::encode(bencode::Value(
        bencode::Dict{{"announce", bencode::Value(QByteArray("http://127.0.0.1:9/announce"))},
                      {"info", bencode::Value(info)}}));
    const TorrentFile parsed = TorrentFile::parse(bytes);
    QVERIFY(parsed.isValid());
    m_shortHash = parsed.infoHashV1;
    await(this, m_engine->remove({m_shortHash}, false), 20000);

    // Added paused with the setting on, then checked: 50 %, its second file named .part.
    call(QStringLiteral("session_set"), {{QStringLiteral("rename_partial_files"), true}});
    const QJsonObject added =
        call(QStringLiteral("torrent_add"),
             {{QStringLiteral("metainfo"), QString::fromLatin1(bytes.toBase64())},
              {QStringLiteral("paused"), true},
              {QStringLiteral("download_dir"), ram.path()}});
    QVERIFY(added.contains(QStringLiteral("torrent_added")));
    const QStringList fields{QStringLiteral("status"), QStringLiteral("percent_done")};
    // Stopped, with a percent (-1: any) once the check is over.
    const auto settled = [&](double done) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 30000) {
            const QJsonObject t = row(m_shortHash, fields);
            if (t.value(QStringLiteral("status")).toInt() == 0 &&
                (done < 0 ||
                 qFuzzyCompare(t.value(QStringLiteral("percent_done")).toDouble(), done)))
                return true;
            QTest::qWait(100);
        }
        return false;
    };
    // Transmission's own check on the add first, which old files pass whole (C65).
    QVERIFY(settled(-1));
    call(QStringLiteral("torrent_verify"), {{QStringLiteral("ids"), QJsonArray{m_shortHash}}});
    QTest::qWait(300);
    QVERIFY(settled(0.5));
    const QString named = ram.filePath(top + QStringLiteral("/1.bin"));
    QVERIFY(QFile::exists(named + QStringLiteral(".part")));
    QVERIFY(!QFile::exists(named));

    // Counted, seen here: this machine's paths are the daemon's.
    const Export::LocalPathFor here = [](const QString &path) { return path; };
    const Export::PartialFiles files = ok(Export::partialFiles(m_engine.get(), here));
    QVERIFY(files.renamePartialFiles);
    QVERIFY(files.partHashes.contains(m_shortHash));

    // The export with its names back: the setting off for the check, on again after.
    const QString journal = ram.filePath(QStringLiteral("imports/playground.json"));
    const QString path = ram.filePath(QStringLiteral("nameback.omaseed-torrents"));
    Export exporter(m_engine.get());
    exporter.setNameBack(true);
    exporter.setJournalPath(journal);
    exporter.setLocalPathFor(here);
    exporter.setPollMs(200);
    QSignalSpy finished(&exporter, &Export::finished);
    exporter.start(path,
                   QStringLiteral("playground"),
                   m_engine->baseUrl().toString(),
                   QStringLiteral("test"),
                   {m_shortHash});
    QVERIFY(finished.wait(60000));
    const Export::Outcome outcome = finished.at(0).at(0).value<Export::Outcome>();
    QVERIFY2(outcome.ok, qPrintable(outcome.error));
    QCOMPARE(outcome.torrents, 1);
    QCOMPARE(outcome.namedBack, 1);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QVERIFY(partialNames());
    QVERIFY(!TorrentsImportPlan::Journal::load(journal).partialNamesOff.isValid());

    // Still 50 %, its files named as the torrent names them, the record reading that check.
    QCOMPARE(row(m_shortHash, fields).value(QStringLiteral("percent_done")).toDouble(), 0.5);
    QTest::qWait(500); // anything the setting's return would rename, given a moment
    QVERIFY(QFile::exists(named));
    QVERIFY(!QFile::exists(named + QStringLiteral(".part")));
    QVERIFY(QFile::exists(ram.filePath(top + QStringLiteral("/0.bin"))));
    const auto contents = TorrentsBackup::read(path);
    QVERIFY(contents.has_value());
    QCOMPARE(contents->records.size(), 1);
    QCOMPARE(contents->records.at(0).progress, 0.5);

    QVERIFY(await(this, m_engine->remove({m_shortHash}, false), 20000).isValid());
    m_shortHash.clear();
}

QTEST_GUILESS_MAIN(TestTransmissionTorrentsExportLive)
#include "tst_transmissiontorrentsexport_live.moc"
