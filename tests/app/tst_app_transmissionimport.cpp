// Importing a torrents file into a Transmission, in the app (#88; docs/57 §5, §6;
// docs/DECISIONS.md C40 X1, X4–X8): App on a fake Transmission (FakeTransmission) that holds
// what it is handed, as tst_transmissiontorrentsimport's does. The read and the run pick
// Transmission's importer; the sheet's data name the labels a qBittorrent's category and tags
// become and what Transmission can't keep; the result says it again, names the torrents it
// couldn't put where the file says, counts the links and ends with the server they are still
// on; and the links are finished from the journal later: calmly on a poll, and after a
// connect. With v2 and hybrid torrents (C62 XC1-XC4, #257): the red and yellow lines counted
// from the .torrents, recounted as a save-path row changes, and the result naming them. And
// Transmission's "Add .part to unfinished files" (C64, #354): the sheet's line and its switch,
// the setting held off through the run, each result line, and the later put-back's strip.

#include "FakeTransmission.hpp"

#include "core/ActionOutcome.hpp"
#include "core/Bencode.hpp"
#include "core/Format.hpp"
#include "core/FreeSpace.hpp"
#include "core/GlobalState.hpp"
#include "core/ServerStore.hpp"
#include "core/SyncEngine.hpp"
#include "core/TarArchive.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/transmission/TransmissionTorrentsImport.hpp"
#include "ui/app/App.hpp"
#include "ui/i18n/Translations.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <memory>

using omaseed::app::App;
using namespace fakehttp;
using namespace faketransmission;
using namespace omaseed::core;

namespace {

using Import = TransmissionTorrentsImport;

const char *const kPack = "multi_file_v1_unicode.torrent";
const char *const kSingle = "single_file_v1.torrent";
const QString kLinkHash = QStringLiteral("88").repeated(20);
constexpr qint64 kPiece = 16384;
namespace bencode = omaseed::core::bencode;

bencode::Value pathOf(const QList<QByteArray> &parts)
{
    bencode::List list;
    for (const QByteArray &part : parts)
        list.append(bencode::Value(part));
    return bencode::Value(list);
}

/// A hybrid .torrent named `name`, of 16 KiB pieces, with a BEP-47 pad file `.pad/<size>`
/// after each file that doesn't end on a piece boundary (libtorrent's layout). Its v2 "file
/// tree" is left out: the parser reads the v1 list.
QByteArray hybrid(const QByteArray &name, const QList<qint64> &sizes)
{
    bencode::List files;
    qint64 total = 0;
    for (qsizetype i = 0; i < sizes.size(); ++i) {
        files.append(
            bencode::Value(bencode::Dict{{"length", bencode::Value(sizes.at(i))},
                                         {"path", pathOf({QByteArray::number(i) + ".bin"})}}));
        total += sizes.at(i);
        if (const qint64 pad = (kPiece - sizes.at(i) % kPiece) % kPiece; pad > 0) {
            files.append(
                bencode::Value(bencode::Dict{{"attr", bencode::Value(QByteArray("p"))},
                                             {"length", bencode::Value(pad)},
                                             {"path", pathOf({".pad", QByteArray::number(pad)})}}));
            total += pad;
        }
    }
    const bencode::Dict info{
        {"files", bencode::Value(files)},
        {"meta version", bencode::Value(qint64(2))},
        {"name", bencode::Value(name)},
        {"piece length", bencode::Value(kPiece)},
        {"pieces", bencode::Value(QByteArray(int((total + kPiece - 1) / kPiece) * 20, 'p'))}};
    return bencode::encode(bencode::Value(bencode::Dict{{"info", bencode::Value(info)}}));
}

/// A v2-only .torrent of two files: a "file tree", no "pieces".
QByteArray v2Only(const QByteArray &name)
{
    const auto leaf = [](qint64 length) {
        return bencode::Value(bencode::Dict{
            {QByteArray(),
             bencode::Value(bencode::Dict{{"length", bencode::Value(length)},
                                          {"pieces root", bencode::Value(QByteArray(32, 'r'))}})}});
    };
    const bencode::Value info(bencode::Dict{
        {"file tree",
         bencode::Value(bencode::Dict{{"a.bin", leaf(20000)}, {"b.bin", leaf(30000)}})},
        {"meta version", bencode::Value(qint64(2))},
        {"name", bencode::Value(name)},
        {"piece length", bencode::Value(kPiece)}});
    return bencode::encode(bencode::Value(bencode::Dict{{"info", info}}));
}

QByteArray torrentBytes(const char *name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

/// A record for the torrent `bytes`: complete and started, in /data.
TorrentRecord recordOfBytes(const QByteArray &bytes)
{
    const TorrentFile parsed = TorrentFile::parse(bytes);
    if (!parsed.isValid())
        qFatal("a test .torrent does not parse");
    TorrentRecord r;
    r.id = parsed.torrentId();
    r.infohashV1 = parsed.infoHashV1;
    r.name = parsed.name;
    r.size = parsed.totalSize;
    r.progress = 1;
    r.savePath = QStringLiteral("/data");
    r.state = QStringLiteral("started");
    return r;
}

/// A record for the torrent of `fixtureName`: complete and started, in /data.
TorrentRecord recordOf(const char *fixtureName)
{
    return recordOfBytes(torrentBytes(fixtureName));
}

TorrentRecord linkRecord()
{
    TorrentRecord r;
    r.id = kLinkHash;
    r.infohashV1 = kLinkHash;
    r.name = QStringLiteral("a link");
    r.savePath = QStringLiteral("/data");
    r.state = QStringLiteral("started");
    r.priorities = {1, 0};
    r.magnet = QStringLiteral("magnet:?xt=urn:btih:%1&dn=a+link").arg(kLinkHash);
    return r;
}

QStringList strings(const QJsonValue &array)
{
    QStringList out;
    for (const QJsonValue &v : array.toArray())
        out.append(v.toString());
    return out;
}

/// The sheet's can't-be-kept lines' words, or their marks.
QStringList lineField(const QVariant &lines, const QString &key)
{
    QStringList out;
    for (const QVariant &line : lines.toList())
        out.append(line.toMap().value(key).toString());
    return out;
}
QStringList texts(const QVariant &lines)
{
    return lineField(lines, QStringLiteral("text"));
}
QStringList marks(const QVariant &lines)
{
    return lineField(lines, QStringLiteral("mark"));
}

/// One torrent as the fake daemon holds it.
struct Held
{
    QString name;
    QStringList files;
    QStringList labels;
    bool metadata = true;
    bool running = false;
    int checks = 1; ///< polls it still shows as checking: one on a paused add
};

} // namespace

class TestAppTransmissionImport : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();
    void cleanup();

    void aQbittorrentsFileGoesIntoATransmission();
    void aTransmissionsOwnFileIsNoCrossing();
    void linksAreFinishedCalmlyAndAfterAConnect();
    void sheetCountsHybrids();
    void sheetSaysWhatTheFileLeftOut();
    void sheetRecountsOnRows();
    void resultNamesCantAdd();
    void firstRowSkipsUnusedDefault();
    void sheetOffersToKeepNames();
    void keepNamesHoldsTheSettingThroughTheImport();
    void keepNamesOffLeavesTheSetting();
    void resultSaysWhatBecameOfTheSetting_data();
    void resultSaysWhatBecameOfTheSetting();
    void cutOffImportPutsTheSettingBackLater();
    void aSwitchEndsTheImportAndKeepsItsJournal();
    void aSwitchDuringThePutBackKeepsTheLinks();

private:
    QJsonObject answer(const QString &method, const QJsonObject &params);
    /// Writes a file "attic" exported; `torrents` are fixture names by record id.
    QString write(const QList<TorrentRecord> &records,
                  const QHash<QString, const char *> &torrents,
                  EngineKind engine);
    /// The same with the .torrents' bytes by record id.
    QString writeBytes(const QList<TorrentRecord> &records,
                       const QHash<QString, QByteArray> &torrents,
                       EngineKind engine);
    /// C62 (#257): a qBittorrent's file of five torrents in /srv/data (a hybrid with padding,
    /// one whose padding repeats a name, a v2-only one, a pack saved without its top folder,
    /// a plain one), and `app` on "seedbox" with /srv mapped to `local`, its disks seen.
    QString hybridsFile(App &app, const QString &local);
    /// Saves the daemon as "seedbox" and starts `app` on it.
    bool startOn(App &app);
    /// Polls quickly and waits for the daemon's first answer.
    bool connected(App &app);
    /// #385: another Transmission, empty, saved and switched to.
    bool switchToOther(App &app, FakeServer &server, FakeTransmission &daemon);
    /// Reads `path` for the sheet: its info, or `{error}`.
    QVariantMap read(App &app, const QString &path);
    /// "ok: …" or "failed: …", the import's result.
    QString import(App &app, const QVariantMap &choice = {});
    /// The importer's own torrent_get calls (the app's polls ask for a table).
    int looks() const;
    /// C64: a qBittorrent's file of a complete torrent and one exported at half.
    QString halfDoneFile();
    /// The daemon's rename_partial_files, as session_get answers it.
    bool partialOn() const;
    /// Each session_set of rename_partial_files, in order: "off" or "on".
    QStringList partialSets() const;

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<FakeServer> m_server;
    std::unique_ptr<FakeTransmission> m_daemon;
    PollAnswers m_poll;
    QHash<QString, Held> m_held;
    QStringList m_order;
    QString m_freeLocal;   ///< free_space answered from this folder's drive; "" the fixture's
    int m_leftOut = 0;     ///< the file's manifest's
    QString m_defaultSave; ///< the file's default save path; "" the first record's
    int m_checks = 1;      ///< polls a torrent shows as checking after its add or torrent_verify
    bool m_refusePartial = false; ///< session_set of rename_partial_files answers an error
    bool m_keepPartialOn = false; ///< it answers, but the setting stays on (someone else's)
};

void TestAppTransmissionImport::initTestCase()
{
    // The `%n` lines read as people read them (DECISIONS C41).
    omaseed::i18n::installTranslations(QCoreApplication::instance());
}

void TestAppTransmissionImport::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_DATA_HOME", m_home->filePath(QStringLiteral("data")).toUtf8());
    m_poll = PollAnswers();
    m_poll.torrents.clear();
    m_held.clear();
    m_order.clear();
    m_freeLocal.clear();
    m_defaultSave.clear();
    m_checks = 1;
    m_refusePartial = false;
    m_keepPartialOn = false;
    m_server = std::make_unique<FakeServer>();
    m_daemon = std::make_unique<FakeTransmission>();
    m_server->setHandler(m_daemon->handler());
    m_daemon->answer = [this](const QString &method, const QJsonObject &params) {
        return answer(method, params);
    };
}

void TestAppTransmissionImport::cleanup()
{
    m_daemon.reset();
    m_server.reset();
    m_home.reset();
}

QJsonObject TestAppTransmissionImport::answer(const QString &method, const QJsonObject &params)
{
    const QStringList ids = strings(params.value(QStringLiteral("ids")));
    if (method == QLatin1String("torrent_add")) {
        Held held;
        QString hash;
        if (params.contains(QStringLiteral("metainfo"))) {
            const TorrentFile parsed = TorrentFile::parse(QByteArray::fromBase64(
                params.value(QStringLiteral("metainfo")).toString().toLatin1()));
            hash = parsed.infoHashV1;
            held.name = parsed.name;
            held.files = TorrentsBackup::namesUnder(parsed, QStringLiteral("Original"));
        } else {
            hash = params.value(QStringLiteral("filename"))
                       .toString()
                       .section(QStringLiteral("btih:"), 1)
                       .left(40);
            held.name = hash;
            held.metadata = false;
            held.checks = 0;
        }
        held.labels = strings(params.value(QStringLiteral("labels")));
        if (held.metadata)
            held.checks = m_checks;
        m_held.insert(hash, held);
        m_order.append(hash);
        return {{QStringLiteral("torrent_added"),
                 QJsonObject{{QStringLiteral("hash_string"), hash},
                             {QStringLiteral("id"), 1},
                             {QStringLiteral("name"), held.name}}}};
    }
    // The app's polls ask for a table; the importer for objects, about what it added.
    if (method == QLatin1String("torrent_get") && !params.contains(QStringLiteral("format"))) {
        QJsonArray rows;
        for (const QString &hash : std::as_const(m_order)) {
            if (params.contains(QStringLiteral("ids")) && !ids.contains(hash))
                continue;
            Held &held = m_held[hash];
            QJsonArray files;
            for (const QString &name : std::as_const(held.files))
                files.append(QJsonObject{{QStringLiteral("name"), name}});
            const bool checking = held.checks > 0;
            if (checking &&
                strings(params.value(QStringLiteral("fields"))).contains(QStringLiteral("status")))
                --held.checks;
            rows.append(
                QJsonObject{{QStringLiteral("hash_string"), hash},
                            {QStringLiteral("files"), files},
                            {QStringLiteral("metadata_percent_complete"), held.metadata ? 1 : 0},
                            {QStringLiteral("status"),
                             checking       ? 2
                             : held.running ? 6
                                            : 0},
                            {QStringLiteral("left_until_done"), checking ? 1000 : 0}});
        }
        return {{QStringLiteral("torrents"), rows}};
    }
    if (method == QLatin1String("torrent_verify")) {
        for (const QString &hash : ids)
            m_held[hash].checks = m_checks;
        return {};
    }
    if (method == QLatin1String("session_set") &&
        params.contains(QStringLiteral("rename_partial_files"))) {
        if (m_refusePartial)
            return {{QStringLiteral("__error"),
                     fixture("error_not_absolute.json").value(QStringLiteral("error"))}};
        const bool on = params.value(QStringLiteral("rename_partial_files")).toBool();
        if (on || !m_keepPartialOn)
            m_poll.sessionGet.insert(QStringLiteral("rename_partial_files"), on);
        return {};
    }
    if (method == QLatin1String("torrent_start")) {
        for (const QString &hash : ids)
            m_held[hash].running = true;
        return {};
    }
    // C62 (#257): the daemon's folder is this machine's, so omaseed sees its disks.
    if (method == QLatin1String("free_space") && !m_freeLocal.isEmpty())
        return {{QStringLiteral("path"), params.value(QStringLiteral("path"))},
                {QStringLiteral("size_bytes"), QStorageInfo(m_freeLocal).bytesAvailable()},
                {QStringLiteral("total_size"), QStorageInfo(m_freeLocal).bytesTotal()}};
    return m_poll.answer(method, params);
}

QString TestAppTransmissionImport::write(const QList<TorrentRecord> &records,
                                         const QHash<QString, const char *> &torrents,
                                         EngineKind engine)
{
    QHash<QString, QByteArray> bytes;
    for (auto it = torrents.cbegin(); it != torrents.cend(); ++it)
        bytes.insert(it.key(), torrentBytes(it.value()));
    return writeBytes(records, bytes, engine);
}

QString TestAppTransmissionImport::writeBytes(const QList<TorrentRecord> &records,
                                              const QHash<QString, QByteArray> &torrents,
                                              EngineKind engine)
{
    TorrentsManifest manifest;
    manifest.created = QDateTime(QDate(2026, 11, 11), QTime(10, 0), QTimeZone::UTC);
    manifest.appVersion = QStringLiteral("test");
    manifest.serverName = QStringLiteral("attic");
    manifest.serverUrl = QStringLiteral("http://attic.test:8080");
    manifest.engine = engine;
    manifest.version =
        engine == EngineKind::Qbittorrent ? QStringLiteral("v5.3.0") : QStringLiteral("4.1.3");
    manifest.savePath = !m_defaultSave.isEmpty() ? m_defaultSave
                        : records.isEmpty() || records.constFirst().savePath.isEmpty()
                            ? QStringLiteral("/data")
                            : records.constFirst().savePath;
    manifest.count = int(records.size());
    manifest.leftOut = m_leftOut;
    const QString path = m_home->filePath(QStringLiteral("attic.omaseed-torrents"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        qFatal("cannot write %s", qPrintable(path));
    TarWriter writer(&file);
    bool ok = writer.add(TorrentsBackup::kManifest, QJsonDocument(manifest.toJson()).toJson(), 0);
    for (const TorrentRecord &r : records) {
        ok = ok &&
             writer.add(TorrentsBackup::recordEntry(r.id), QJsonDocument(r.toJson()).toJson(), 0);
        if (!r.isMagnet())
            ok = ok && writer.add(TorrentsBackup::torrentEntry(r.id), torrents.value(r.id), 0);
    }
    if (!ok || !writer.finish())
        qFatal("cannot write %s", qPrintable(path));
    return path;
}

bool TestAppTransmissionImport::connected(App &app)
{
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    return QTest::qWaitFor([&app]() { return app.engine()->globalState()->connected(); }, 5000);
}

bool TestAppTransmissionImport::startOn(App &app)
{
    QUrl url = m_server->url();
    url.setPath(QStringLiteral("/transmission/web/"));
    if (!connected(app) && app.transmissionEngine() != nullptr)
        return false;
    const QString id = app.addServer(QVariantMap{
        {QStringLiteral("name"), QStringLiteral("seedbox")},
        {QStringLiteral("url"), url.toString()},
        {QStringLiteral("authMode"), QStringLiteral("none")},
        {QStringLiteral("engine"), QStringLiteral("transmission")},
    });
    return !id.isEmpty() && QTest::qWaitFor(
                                [&app]() {
                                    return app.transmissionEngine() != nullptr &&
                                           app.engine()->globalState()->connected();
                                },
                                5000);
}

QVariantMap TestAppTransmissionImport::read(App &app, const QString &path)
{
    QSignalSpy spy(&app, &App::torrentsImportRead);
    const QString error = app.readTorrentsImport(path);
    if (!error.isEmpty())
        return {{QStringLiteral("error"), error}};
    if (!spy.wait(5000))
        return {{QStringLiteral("error"), QStringLiteral("never read")}};
    return spy.at(0).at(0).toMap();
}

QString TestAppTransmissionImport::import(App &app, const QVariantMap &choice)
{
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport(choice);
    if (finished.isEmpty() && !finished.wait(20000))
        return QStringLiteral("never finished");
    return (finished.at(0).at(1).toBool() ? QStringLiteral("ok: ") : QStringLiteral("failed: ")) +
           finished.at(0).at(0).toString();
}

int TestAppTransmissionImport::looks() const
{
    int n = 0;
    for (const Call &call : m_daemon->calls)
        n += call.method == QLatin1String("torrent_get") &&
                     !call.params.contains(QStringLiteral("format"))
                 ? 1
                 : 0;
    return n;
}

// C40 X1, X4, X5, X8: a qBittorrent's file. The sheet's data and the result are made the same
// way as on a qBittorrent, by Transmission's importer.
void TestAppTransmissionImport::aQbittorrentsFileGoesIntoATransmission()
{
    TorrentRecord single = recordOf(kSingle);
    single.category = QStringLiteral("music");
    single.tags = {QStringLiteral("flac")};
    single.seedingTimeLimit = 600;
    // Without its top folder on qBittorrent: Transmission has no such layout.
    TorrentRecord pack = recordOf(kPack);
    pack.category = QStringLiteral("music");
    pack.layout = QStringLiteral("NoSubfolder");
    pack.autoTmm = true;
    const QString path = write({single, pack, linkRecord()},
                               {{single.id, kSingle}, {pack.id, kPack}},
                               EngineKind::Qbittorrent);

    App app;
    QVERIFY(startOn(app));
    QCOMPARE(app.qbtEngine(), nullptr);
    // The server the file came from, saved: the result's last line names it (X8).
    Server attic;
    attic.id = Server::newId();
    attic.name = QStringLiteral("attic");
    attic.url = QUrl(QStringLiteral("http://attic.test:8080"));
    QVERIFY(app.servers()->add(attic));

    const QVariantMap info = read(app, path);
    QVERIFY2(info.value(QStringLiteral("ok")).toBool(),
             qPrintable(info.value(QStringLiteral("error")).toString()));
    QCOMPARE(info.value(QStringLiteral("title")).toString(),
             QStringLiteral("Import 3 torrents into seedbox"));
    QVERIFY2(info.value(QStringLiteral("sub"))
                 .toString()
                 .endsWith(QStringLiteral(", attic.omaseed-torrents · qBittorrent 5.3.0")),
             qPrintable(info.value(QStringLiteral("sub")).toString()));
    QCOMPARE(info.value(QStringLiteral("crossing")).toBool(), true);
    QCOMPARE(info.value(QStringLiteral("importCount")).toInt(), 3);
    // X4: the category, then the tags, each a label; nothing is created first.
    QCOMPARE(info.value(QStringLiteral("namesTitle")).toString(), QStringLiteral("labels"));
    const QVariantList names = info.value(QStringLiteral("names")).toList();
    QCOMPARE(names.size(), 2);
    QCOMPARE(names.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("music"));
    QCOMPARE(names.at(0).toMap().value(QStringLiteral("kind")).toString(),
             QStringLiteral("category"));
    QCOMPARE(names.at(0).toMap().value(QStringLiteral("to")).toString(),
             QStringLiteral("label music"));
    QCOMPARE(names.at(1).toMap().value(QStringLiteral("kind")).toString(), QStringLiteral("tag"));
    QCOMPARE(names.at(1).toMap().value(QStringLiteral("to")).toString(),
             QStringLiteral("label flac"));
    QCOMPARE(info.value(QStringLiteral("created")).toString(), QString());
    // X5: what Transmission can't keep, counted; the pack saved without its top folder first
    // (C62 XC3, XC4).
    QCOMPARE(info.value(QStringLiteral("lostTitle")).toString(),
             QStringLiteral("can't be kept on Transmission"));
    const QStringList lost{
        QStringLiteral("1 is saved without its top folder: Transmission keeps one, so it stays "
                       "stopped"),
        QStringLiteral("1 has a seeding-time limit: Transmission has none"),
        QStringLiteral("1 is managed automatically by its category's folder: it keeps the folder "
                       "it is in")};
    QCOMPARE(texts(info.value(QStringLiteral("losses"))), lost);
    QCOMPARE(marks(info.value(QStringLiteral("losses"))),
             QStringList({"yellow", "yellow", "yellow"}));
    QCOMPARE(info.value(QStringLiteral("kept")).toString(), QString());

    QCOMPARE(import(app),
             QStringLiteral("failed: Imported into seedbox: 2 torrents, 1 link. After the check: "
                            "1 started, 1 left stopped. 1 is saved without its top folder: "
                            "Transmission keeps one, so it stays stopped: %1. 1 came as a link: "
                            "it is checked once its details arrive. %2. %3. They are still on "
                            "attic. Unfinished ones stay stopped here until you stop or remove "
                            "them there.")
                 .arg(pack.name, lost.at(1), lost.at(2)));
    QVERIFY(app.torrentsBackupRunning().isEmpty());
    QCOMPARE(m_held.value(single.infohashV1).labels, QStringList({"music", "flac"}));
    QVERIFY(m_held.value(single.infohashV1).running);
    QVERIFY(!m_held.value(pack.infohashV1).running);
    QVERIFY(!m_held.value(kLinkHash).running);
    app.engine()->stop();
}

// A Transmission's own file: no crossing, the head names its engine, and its links may be
// torrents whose .torrent files the export couldn't read (C40 X3).
void TestAppTransmissionImport::aTransmissionsOwnFileIsNoCrossing()
{
    const TorrentRecord single = recordOf(kSingle);
    const QString path =
        write({single, linkRecord()}, {{single.id, kSingle}}, EngineKind::Transmission);
    App app;
    QVERIFY(startOn(app));
    const QVariantMap info = read(app, path);
    QVERIFY(info.value(QStringLiteral("ok")).toBool());
    QCOMPARE(info.value(QStringLiteral("crossing")).toBool(), false);
    QVERIFY2(info.value(QStringLiteral("sub"))
                 .toString()
                 .endsWith(QStringLiteral("(Transmission 4.1.3), attic.omaseed-torrents.")),
             qPrintable(info.value(QStringLiteral("sub")).toString()));
    QVERIFY(info.value(QStringLiteral("names")).toList().isEmpty());
    const QVariantMap links = info.value(QStringLiteral("plan")).toList().at(2).toMap();
    QCOMPARE(links.value(QStringLiteral("label")).toString(),
             QStringLiteral("links, without their .torrent files"));
    QCOMPARE(links.value(QStringLiteral("count")).toInt(), 1);
    // No saved server it came from, nothing lost, nothing misplaced: the plain words.
    QCOMPARE(import(app),
             QStringLiteral("ok: Imported into seedbox: 1 torrent, 1 link. After the check: 1 "
                            "started. 1 came as a link: it is checked once its details arrive."));
    app.engine()->stop();
}

// C40 X7: the links wait in the journal. A poll looks at them no more often than the
// interval, a look that finds no details says nothing, and a later start finishes them once
// the daemon answers: one strip.
void TestAppTransmissionImport::linksAreFinishedCalmlyAndAfterAConnect()
{
    const QString path = write({linkRecord()}, {}, EngineKind::Transmission);
    QString journal;
    {
        App app;
        QVERIFY(startOn(app));
        journal = Import::Journal::pathFor(app.servers()->servers().constFirst().id);
        QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
        QCOMPARE(import(app),
                 QStringLiteral("ok: Imported into seedbox: 1 link. 1 came as a link: it is "
                                "checked once its details arrive."));
        QCOMPARE(Import::linksWaiting(journal), 1);

        // The polls go on, and the journal is left alone for the interval (a minute).
        const int before = looks();
        QTest::qWait(450);
        QCOMPARE(looks(), before);
        // The interval over: one look. Its details are not there, so nothing is said.
        app.setLinksInterval(std::chrono::milliseconds(50));
        QVERIFY(QTest::qWaitFor([this, before]() { return looks() > before; }, 5000));
        QTest::qWait(150);
        QVERIFY(app.outcomes()->current().isEmpty());
        QCOMPARE(Import::linksWaiting(journal), 1);
        QVERIFY(!m_held.value(kLinkHash).running);
        app.engine()->stop();
    }

    // Its details arrive while omaseed is closed.
    m_held[kLinkHash].metadata = true;
    m_held[kLinkHash].files = QStringList{"it/a.bin", "it/b.bin"};
    m_daemon->calls.clear();
    App app;
    QVERIFY(connected(app));
    QVERIFY(QTest::qWaitFor([&app]() { return !app.outcomes()->current().isEmpty(); }, 5000));
    const QVariantMap strip = app.outcomes()->current();
    QCOMPARE(strip.value(QStringLiteral("headline")).toString(),
             QStringLiteral("1 imported link got its details and was checked."));
    QCOMPARE(strip.value(QStringLiteral("kind")).toString(), QStringLiteral("done"));
    // Its file choices, its check, and its start: it was started at export.
    QStringList sent;
    for (const Call &call : m_daemon->calls) {
        if (call.method != QLatin1String("torrent_get") &&
            strings(call.params.value(QStringLiteral("ids"))).contains(kLinkHash))
            sent.append(call.method);
    }
    QCOMPARE(sent, QStringList({"torrent_set", "torrent_verify", "torrent_start"}));
    QVERIFY(m_held.value(kLinkHash).running);
    QCOMPARE(Import::linksWaiting(journal), 0);
    // Nothing waits: the polls ask no more.
    const int after = looks();
    app.setLinksInterval(std::chrono::milliseconds(50));
    QTest::qWait(400);
    QCOMPARE(looks(), after);
    app.engine()->stop();
}

QString TestAppTransmissionImport::hybridsFile(App &app, const QString &local)
{
    const QList<QByteArray> bytes{hybrid("hy", {20000, 50000, 70000}),
                                  hybrid("dup", {100000, 100000, 10}),
                                  v2Only("v2"),
                                  torrentBytes(kPack),
                                  torrentBytes(kSingle)};
    QList<TorrentRecord> records;
    QHash<QString, QByteArray> torrents;
    for (const QByteArray &b : bytes) {
        TorrentRecord r = recordOfBytes(b);
        r.savePath = QStringLiteral("/srv/data");
        if (b == bytes.at(3))
            r.layout = QStringLiteral("NoSubfolder"); // C62 XC4: no top folder
        records.append(r);
        torrents.insert(r.id, b);
    }
    const QString path = writeBytes(records, torrents, EngineKind::Qbittorrent);

    // "seedbox", /srv on it being `local` here, and its free space this machine's (C14 E11).
    QDir().mkpath(local + QStringLiteral("/data"));
    m_freeLocal = local;
    m_poll.sessionGet.insert(QStringLiteral("download_dir"), QStringLiteral("/srv/data"));
    Server server;
    server.id = Server::newId();
    server.name = QStringLiteral("seedbox");
    QUrl url = m_server->url();
    url.setPath(QStringLiteral("/transmission/web/"));
    server.url = url;
    server.engine = EngineKind::Transmission;
    server.pathMap.append({QStringLiteral("/srv"), local});
    {
        ServerStore store;
        if (!store.add(server))
            return QString();
    }
    if (!connected(app) || app.transmissionEngine() == nullptr ||
        !QTest::qWaitFor([&app]() { return app.freeSpaceProbe().seesServerDisks(); }, 5000))
        return QString();
    return path;
}

// C62 XC1, XC2 b, XC3, XC4: the lines counted from the .torrents, heaviest first, red only for
// what can't be added; the import count and the plan leave those out.
void TestAppTransmissionImport::sheetCountsHybrids()
{
    App app;
    const QString local = m_home->filePath(QStringLiteral("srv"));
    const QString path = hybridsFile(app, local);
    QVERIFY(!path.isEmpty());
    const QVariantMap info = read(app, path);
    QVERIFY2(info.value(QStringLiteral("ok")).toBool(),
             qPrintable(info.value(QStringLiteral("error")).toString()));
    const QString pads = Format::size(12768 + 15536 + 11920);
    QCOMPARE(texts(info.value(QStringLiteral("losses"))),
             QStringList({QStringLiteral("2 can't be added: Transmission reads no v2-only "
                                         "torrent, nor a hybrid whose padding repeats a name"),
                          QStringLiteral("1 has padding between its files: Transmission counts "
                                         "it, and qBittorrent never writes it. omaseed "
                                         "writes it beside its files (zeros, %1, sparse) so its "
                                         "check passes")
                              .arg(pads),
                          QStringLiteral("1 is saved without its top folder: Transmission keeps "
                                         "one, so it stays stopped")}));
    QCOMPARE(marks(info.value(QStringLiteral("losses"))), QStringList({"red", "yellow", "yellow"}));
    // Five in the file, two left out.
    QCOMPARE(info.value(QStringLiteral("importCount")).toInt(), 3);
    QVariantMap left;
    for (const QVariant &row : info.value(QStringLiteral("plan")).toList()) {
        if (row.toMap().value(QStringLiteral("key")) == QLatin1String("cantAdd"))
            left = row.toMap();
    }
    QCOMPARE(left.value(QStringLiteral("label")).toString(), QStringLiteral("left out, see below"));
    QCOMPARE(left.value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(info.value(QStringLiteral("leftOut")).toString(), QString());
    app.engine()->stop();
}

// #422: how many damaged torrents the file left out, as its manifest counts them.
void TestAppTransmissionImport::sheetSaysWhatTheFileLeftOut()
{
    const auto said = [this](int count) {
        App app;
        m_leftOut = count;
        const QString path = hybridsFile(app, m_home->filePath(QStringLiteral("srv")));
        m_leftOut = 0;
        const QString line = read(app, path).value(QStringLiteral("leftOut")).toString();
        app.engine()->stop();
        return line;
    };
    QCOMPARE(said(1),
             QStringLiteral("1 torrent isn't in this file: its .torrent file was damaged when it "
                            "was made"));
    QCOMPARE(
        said(3),
        QStringLiteral("3 torrents aren't in this file: their .torrent files were damaged when "
                       "it was made"));
}

// #349: the padding is written only where omaseed sees the folder, so a row sending the
// torrents elsewhere turns the padded line into the stopped-short one, and back.
void TestAppTransmissionImport::sheetRecountsOnRows()
{
    App app;
    const QString local = m_home->filePath(QStringLiteral("srv"));
    const QString path = hybridsFile(app, local);
    QVERIFY(!path.isEmpty());
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    const auto row = [](const QString &to) {
        return QVariantList{QVariantMap{{QStringLiteral("from"), QStringLiteral("/srv/data")},
                                        {QStringLiteral("to"), to}}};
    };
    const QString shortLine =
        QStringLiteral("1 has padding between its files: Transmission counts it, and "
                       "qBittorrent never writes it. It stays stopped short of 100 %; started, it "
                       "fetches it from peers");
    QStringList lines = texts(app.torrentsImportLosses(row(QStringLiteral("/elsewhere"))));
    QCOMPARE(lines.size(), 4);
    QCOMPARE(lines.at(1), shortLine);
    // C64: short, so a Transmission naming unfinished files .part would rename it.
    QVERIFY2(lines.at(3).startsWith(QStringLiteral("1 will stay short of 100 %")),
             qPrintable(lines.at(3)));
    lines = texts(app.torrentsImportLosses(row(QStringLiteral("/srv/other"))));
    QVERIFY2(lines.at(1).contains(QStringLiteral("omaseed writes it beside its files")),
             qPrintable(lines.at(1)));
    app.engine()->stop();
}

// C62 XC1, XC2 b, XC4: the result names what wasn't sent, what got its padding and what has
// no top folder, never as Not done; the padding is on disk, of the sizes the .torrent says.
void TestAppTransmissionImport::resultNamesCantAdd()
{
    App app;
    const QString local = m_home->filePath(QStringLiteral("srv"));
    const QString path = hybridsFile(app, local);
    QVERIFY(!path.isEmpty());
    // The hybrid's folder is there, as its data is (the pads go only where it is, C62 XC2).
    QVERIFY(QDir().mkpath(local + QStringLiteral("/data/hy")));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    const QString pack = TorrentFile::parse(torrentBytes(kPack)).name;
    const QString text = import(app);
    QVERIFY2(text.contains(QStringLiteral("Imported into seedbox: 3 torrents.")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral(
                 "2 weren't sent: Transmission can't add them (v2-only or a hybrid whose "
                 "padding repeats a name): dup, v2.")),
             qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("1 torrent got its padding written (zeros, %1, sparse): "
                                          "hy.")
                               .arg(Format::size(12768 + 15536 + 11920))),
             qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("1 is saved without its top folder: Transmission keeps "
                                          "one, so it stays stopped: %1.")
                               .arg(pack)),
             qPrintable(text));
    QVERIFY2(!text.contains(QStringLiteral("Not done")), qPrintable(text));
    QVERIFY2(!text.contains(QStringLiteral("not where the file says")), qPrintable(text));
    // Never sent; the padded one in, its pads written.
    QCOMPARE(m_held.size(), 3);
    for (const int size : {12768, 15536, 11920})
        QCOMPARE(QFileInfo(local + QStringLiteral("/data/hy/.pad/%1").arg(size)).size(), size);
    app.engine()->stop();
}

// C62 XC5 (#259): no path map, and no torrent under the file's default save path: the one row
// starts from the folder most of them are in.
void TestAppTransmissionImport::firstRowSkipsUnusedDefault()
{
    TorrentRecord single = recordOf(kSingle);
    single.savePath = QStringLiteral("/mnt/media/music");
    TorrentRecord pack = recordOf(kPack);
    pack.savePath = QStringLiteral("/mnt/media/music");
    TorrentRecord link = linkRecord();
    link.savePath = QStringLiteral("/mnt/media/films");
    m_defaultSave = QStringLiteral("/data");
    const QString path = write(
        {link, single, pack}, {{single.id, kSingle}, {pack.id, kPack}}, EngineKind::Qbittorrent);

    App app;
    QVERIFY(startOn(app));
    const QVariantMap info = read(app, path);
    QVERIFY2(info.value(QStringLiteral("ok")).toBool(),
             qPrintable(info.value(QStringLiteral("error")).toString()));
    const QVariantList paths = info.value(QStringLiteral("paths")).toList();
    QCOMPARE(paths.size(), 1);
    QCOMPARE(paths.constFirst().toMap().value(QStringLiteral("from")).toString(),
             QStringLiteral("/mnt/media/music"));
    QCOMPARE(paths.constFirst().toMap().value(QStringLiteral("to")).toString(), QString());
}

QString TestAppTransmissionImport::halfDoneFile()
{
    const TorrentRecord whole = recordOf(kPack);
    TorrentRecord half = recordOf(kSingle);
    half.progress = 0.5;
    half.state = QStringLiteral("stopped");
    return write({whole, half}, {{whole.id, kPack}, {half.id, kSingle}}, EngineKind::Qbittorrent);
}

bool TestAppTransmissionImport::partialOn() const
{
    return m_poll.sessionGet.value(QStringLiteral("rename_partial_files")).toBool();
}

QStringList TestAppTransmissionImport::partialSets() const
{
    QStringList out;
    for (const Call &call : m_daemon->calls) {
        if (call.method == QLatin1String("session_set") &&
            call.params.contains(QStringLiteral("rename_partial_files")))
            out.append(call.params.value(QStringLiteral("rename_partial_files")).toBool()
                           ? QStringLiteral("on")
                           : QStringLiteral("off"));
    }
    return out;
}

namespace {
const QString kPartialLine =
    QStringLiteral("1 will stay short of 100 %: Transmission names its unfinished files .part, "
                   "and qBittorrent would then no longer find them");
}

// C64: the line, yellow, with its switch, only while the daemon names unfinished files .part
// (or a journal of ours holds that off) and something would end short.
void TestAppTransmissionImport::sheetOffersToKeepNames()
{
    const QString path = halfDoneFile();
    App app;
    QVERIFY(startOn(app));
    QVERIFY(partialOn());
    QVariantMap info = read(app, path);
    QVERIFY2(info.value(QStringLiteral("ok")).toBool(),
             qPrintable(info.value(QStringLiteral("error")).toString()));
    QVariantList lines = info.value(QStringLiteral("losses")).toList();
    QCOMPARE(texts(lines), QStringList({kPartialLine}));
    QCOMPARE(marks(lines), QStringList({"yellow"}));
    QCOMPARE(lines.constFirst().toMap().value(QStringLiteral("toggle")).toString(),
             QStringLiteral("keepNames"));
    // Recounted with the rows, the switch with it.
    lines = app.torrentsImportLosses(info.value(QStringLiteral("paths")).toList()).toList();
    QCOMPARE(lineField(lines, QStringLiteral("toggle")), QStringList({"keepNames"}));

    // Off on the daemon: nothing to say.
    m_poll.sessionGet.insert(QStringLiteral("rename_partial_files"), false);
    info = read(app, path);
    QVERIFY(info.value(QStringLiteral("losses")).toList().isEmpty());
    QVERIFY(!info.value(QStringLiteral("kept")).toString().isEmpty());

    // Off, but held so by an import of ours that was cut off: it is on for whoever uses it.
    Import::Journal journal;
    journal.key = QStringLiteral("held");
    journal.partialNamesOff = QDateTime::currentDateTimeUtc();
    QVERIFY(journal.save(Import::Journal::pathFor(app.servers()->servers().constFirst().id)));
    info = read(app, path);
    QCOMPARE(texts(info.value(QStringLiteral("losses"))), QStringList({kPartialLine}));
    app.engine()->stop();
}

// C64: the switch on (the default): off before the first add, on again after the check, and
// the result says so.
void TestAppTransmissionImport::keepNamesHoldsTheSettingThroughTheImport()
{
    const QString path = halfDoneFile();
    App app;
    QVERIFY(startOn(app));
    QVERIFY(read(app, path).value(QStringLiteral("ok")).toBool());
    m_daemon->calls.clear();
    const QString text = import(app);
    QVERIFY2(text.contains(QStringLiteral(
                 "Add .part to unfinished files was off during the import and is on again: 1 "
                 "short of 100 % keeps its files' names. A recheck while it is on names them "
                 ".part again (Settings › Transmission › Downloads and files).")),
             qPrintable(text));
    QCOMPARE(partialSets(), QStringList({"off", "on"}));
    QVERIFY(partialOn());
    QVERIFY(!Import::holdsPartialNames(
        Import::Journal::pathFor(app.servers()->servers().constFirst().id)));
    app.engine()->stop();
}

// C64: the switch off: the setting is left alone and the result says nothing of it; with
// nothing to end short, the run doesn't touch it either.
void TestAppTransmissionImport::keepNamesOffLeavesTheSetting()
{
    App app;
    QVERIFY(startOn(app));
    QVERIFY(read(app, halfDoneFile()).value(QStringLiteral("ok")).toBool());
    m_daemon->calls.clear();
    QString text = import(app, {{QStringLiteral("keepNames"), false}});
    QVERIFY2(!text.contains(QStringLiteral("Add .part")), qPrintable(text));
    QVERIFY(partialSets().isEmpty());

    m_held.clear();
    m_order.clear();
    const TorrentRecord whole = recordOf(kPack);
    QVERIFY(read(app, write({whole}, {{whole.id, kPack}}, EngineKind::Qbittorrent))
                .value(QStringLiteral("ok"))
                .toBool());
    m_daemon->calls.clear();
    text = import(app);
    QVERIFY2(!text.contains(QStringLiteral("Add .part")), qPrintable(text));
    QVERIFY(partialSets().isEmpty());
    QVERIFY(partialOn());
    app.engine()->stop();
}

void TestAppTransmissionImport::resultSaysWhatBecameOfTheSetting_data()
{
    QTest::addColumn<QString>("daemon");
    QTest::addColumn<QString>("line");
    QTest::newRow("changed meanwhile")
        << QStringLiteral("keeps it on")
        << QStringLiteral("Add .part to unfinished files was turned on again during the import, "
                          "not by omaseed: 1 short of 100 % may have files named .part.");
    QTest::newRow("not turned off")
        << QStringLiteral("refuses")
        << QStringLiteral("Add .part to unfinished files couldn't be turned off (");
}

// C64: what the daemon did with the setting, said once, never as Not done.
void TestAppTransmissionImport::resultSaysWhatBecameOfTheSetting()
{
    QFETCH(QString, daemon);
    QFETCH(QString, line);
    m_keepPartialOn = daemon == QLatin1String("keeps it on");
    m_refusePartial = daemon == QLatin1String("refuses");
    App app;
    QVERIFY(startOn(app));
    QVERIFY(read(app, halfDoneFile()).value(QStringLiteral("ok")).toBool());
    const QString text = import(app);
    QVERIFY2(text.contains(line), qPrintable(text));
    if (m_refusePartial)
        QVERIFY2(text.contains(QStringLiteral("): 1 short of 100 % may have files named .part.")),
                 qPrintable(text));
    QVERIFY2(!text.contains(QStringLiteral("Not done")), qPrintable(text));
    QVERIFY(partialOn());
    app.engine()->stop();
}

// C64: cut off while its torrents check, the import leaves the setting off and says so; the
// journal keeps it, and a later look puts it back once nothing checks, with one strip.
void TestAppTransmissionImport::cutOffImportPutsTheSettingBackLater()
{
    m_checks = 1000;
    App app;
    QVERIFY(startOn(app));
    const QString journal = Import::Journal::pathFor(app.servers()->servers().constFirst().id);
    QVERIFY(read(app, halfDoneFile()).value(QStringLiteral("ok")).toBool());
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport({});
    QVERIFY(QTest::qWaitFor(
        [&app]() { return app.torrentsBackupProgress().startsWith(QStringLiteral("checking")); },
        10000));
    app.cancelTorrentsBackup();
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    const QString text = finished.at(0).at(0).toString();
    QVERIFY2(text.contains(QStringLiteral(
                 "Add .part to unfinished files is still off: the import stopped while files "
                 "were being checked. omaseed turns it back on once they are done; it is in "
                 "Settings › Transmission › Downloads and files.")),
             qPrintable(text));
    QVERIFY(!partialOn());
    QVERIFY(Import::holdsPartialNames(journal));

    // The checks end; the next look puts it back.
    for (Held &held : m_held)
        held.checks = 0;
    app.setLinksInterval(std::chrono::milliseconds(50));
    QVERIFY(QTest::qWaitFor([&app]() { return !app.outcomes()->current().isEmpty(); }, 5000));
    QCOMPARE(app.outcomes()->current().value(QStringLiteral("headline")).toString(),
             QStringLiteral("Transmission's Add .part to unfinished files is on again (it was off "
                            "while omaseed checked files)."));
    QVERIFY(partialOn());
    QVERIFY(!Import::holdsPartialNames(journal));
    app.engine()->stop();
}

bool TestAppTransmissionImport::switchToOther(App &app,
                                              FakeServer &server,
                                              FakeTransmission &daemon)
{
    server.setHandler(daemon.handler());
    daemon.answer = [this](const QString &method, const QJsonObject &params) {
        if (method == QLatin1String("torrent_get") && !params.contains(QStringLiteral("format")))
            return QJsonObject{{QStringLiteral("torrents"), QJsonArray()}};
        return m_poll.answer(method, params);
    };
    QUrl url = server.url();
    url.setPath(QStringLiteral("/transmission/web/"));
    const QString id = app.addServer({{QStringLiteral("name"), QStringLiteral("other")},
                                      {QStringLiteral("url"), url.toString()},
                                      {QStringLiteral("authMode"), QStringLiteral("none")},
                                      {QStringLiteral("engine"), QStringLiteral("transmission")}});
    return app.setDefaultServer(id) &&
           QTest::qWaitFor([&app]() { return app.engine()->globalState()->connected(); }, 5000);
}

// #385 (DECISIONS C70): switched away while its torrents check. The run ends with its server: the
// other one is asked nothing of it, and the journal keeps the torrents, the link and the setting
// held off for the first.
void TestAppTransmissionImport::aSwitchEndsTheImportAndKeepsItsJournal()
{
    m_checks = 1000;
    App app;
    QVERIFY(startOn(app));
    const QString journal = Import::Journal::pathFor(app.servers()->servers().constFirst().id);
    QVERIFY(read(app, halfDoneFile()).value(QStringLiteral("ok")).toBool());
    QSignalSpy finished(&app, &App::torrentsImportFinished);
    app.applyTorrentsImport({});
    QVERIFY(QTest::qWaitFor(
        [&app]() { return app.torrentsBackupProgress().startsWith(QStringLiteral("checking")); },
        10000));
    FakeServer server;
    FakeTransmission daemon;
    QVERIFY(switchToOther(app, server, daemon));
    QVERIFY(!finished.isEmpty() || finished.wait(5000));
    const QString text = finished.at(0).at(0).toString();
    QVERIFY2(text.startsWith(QStringLiteral("Imported into seedbox: 2 torrents. ")) &&
                 text.contains(QStringLiteral("Stopped after 2 of 2. ")),
             qPrintable(text));
    QTest::qWait(2500); // past the importer's poll
    for (const Call &call : std::as_const(daemon.calls))
        QVERIFY2(call.method != QLatin1String("session_set") &&
                     (call.method != QLatin1String("torrent_get") ||
                      call.params.contains(QStringLiteral("format"))),
                 qPrintable(call.method));
    QCOMPARE(Import::Journal::load(journal).stages.size(), 2);
    QVERIFY(Import::holdsPartialNames(journal));
    app.engine()->stop();
}

// #385 (DECISIONS C70): switched away while the setting a cut-off import held off is being put
// back. The links come next in that look; they are the first server's, and the other, which has
// none of them, would read as having lost them.
void TestAppTransmissionImport::aSwitchDuringThePutBackKeepsTheLinks()
{
    App app;
    QVERIFY(startOn(app));
    const QString journal = Import::Journal::pathFor(app.servers()->servers().constFirst().id);
    QVERIFY(read(app, write({linkRecord()}, {}, EngineKind::Transmission))
                .value(QStringLiteral("ok"))
                .toBool());
    QVERIFY(import(app).startsWith(QStringLiteral("ok: ")));
    QCOMPARE(Import::linksWaiting(journal), 1);
    Import::Journal held = Import::Journal::load(journal);
    held.partialNamesOff = QDateTime::currentDateTimeUtc();
    QVERIFY(held.save(journal));

    // The put-back's own torrent_get is held.
    m_daemon->answer = [this](const QString &method, const QJsonObject &params) {
        if (method == QLatin1String("torrent_get") && !params.contains(QStringLiteral("format")))
            m_server->hold = true;
        return answer(method, params);
    };
    app.setLinksInterval(std::chrono::milliseconds(50));
    QTRY_VERIFY_WITH_TIMEOUT(m_server->hold, 5000);
    app.setLinksInterval(std::chrono::minutes(1));
    FakeServer server;
    FakeTransmission daemon;
    QVERIFY(switchToOther(app, server, daemon));
    QTest::qWait(500);
    QCOMPARE(Import::linksWaiting(journal), 1);
    QVERIFY(Import::holdsPartialNames(journal));
    app.engine()->stop();
}

QTEST_MAIN(TestAppTransmissionImport)
#include "tst_app_transmissionimport.moc"
