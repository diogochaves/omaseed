// TransmissionTorrentsImport (#88, docs/DECISIONS.md C40 X4–X7, C9): a TorrentsBackup file laid
// onto a Transmission, against the tests' fake daemon (FakeTransmission) given a small state
// of its own: the torrents it was handed, their files as it names them, a check that takes a
// poll. The plan, each torrent_add argument, the torrent_set that follows, labels from a
// qBittorrent's file and from a Transmission's, a duplicate, renames before a verify, the
// rename that would replace a file, names Transmission can't give, start only when complete
// and started, "leave them stopped", a link and its later finishing, stop and resume through
// the journal, the daemon gone mid-run, and what can't be kept in the outcome. With the
// .torrents' shapes (C62 XC1, XC2 b; #257): what Transmission refuses never sent, a hybrid's
// padding written before its add (a few KiB, sparse, in a temporary folder: C63 W1), kept
// stopped on a conflict or out of sight, and written under a renamed top folder.

#include "FakeTransmission.hpp"

#include "core/Bencode.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentShapes.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/transmission/TransmissionEngine.hpp"
#include "core/engines/transmission/TransmissionRpc.hpp"
#include "core/engines/transmission/TransmissionTorrentsImport.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <optional>
#include <utility>

using namespace fakehttp;
using namespace faketransmission;
using namespace omaseed::core;

namespace {

using Import = TransmissionTorrentsImport;

QByteArray torrentBytes(const char *name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

const char *const kPack = "multi_file_v1_unicode.torrent";
const char *const kSingle = "single_file_v1.torrent";
const char *const kNested = "nested_library_v1.torrent";
const QString kLinkHash = QStringLiteral("88").repeated(20);

/// A record for the torrent of `fixtureName`: complete and started, in /data.
TorrentRecord recordOf(const char *fixtureName)
{
    const TorrentFile parsed = TorrentFile::parse(torrentBytes(fixtureName));
    if (!parsed.isValid())
        qFatal("fixture %s does not parse", fixtureName);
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

constexpr qint64 kPiece = 16384;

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

/// A v2-only .torrent of one file: a "file tree", no "pieces".
QByteArray v2Only(const QByteArray &name)
{
    const bencode::Value leaf(bencode::Dict{
        {QByteArray(),
         bencode::Value(bencode::Dict{{"length", bencode::Value(qint64(20000))},
                                      {"pieces root", bencode::Value(QByteArray(32, 'r'))}})}});
    const bencode::Value info(
        bencode::Dict{{"file tree", bencode::Value(bencode::Dict{{"a.bin", leaf}})},
                      {"meta version", bencode::Value(qint64(2))},
                      {"name", bencode::Value(name)},
                      {"piece length", bencode::Value(kPiece)}});
    return bencode::encode(bencode::Value(bencode::Dict{{"info", info}}));
}

/// A record for `bytes`' torrent: complete and started, in /remote/data.
TorrentRecord recordOfBytes(const QByteArray &bytes)
{
    const TorrentFile parsed = TorrentFile::parse(bytes);
    if (!parsed.isValid())
        qFatal("a built .torrent does not parse");
    TorrentRecord r;
    r.id = parsed.torrentId();
    r.infohashV1 = parsed.isV2Only() ? QString() : parsed.infoHashV1;
    r.infohashV2 = parsed.infoHashV2;
    r.name = parsed.name;
    r.size = parsed.totalSize;
    r.progress = 1;
    r.savePath = QStringLiteral("/remote/data");
    r.state = QStringLiteral("started");
    return r;
}

/// The pad files in `top`'s `.pad/`, by name.
QStringList padsIn(const QString &top)
{
    return QDir(top + QStringLiteral("/.pad")).entryList(QDir::Files, QDir::Name);
}

TorrentRecord linkRecord()
{
    TorrentRecord r;
    r.id = kLinkHash;
    r.infohashV1 = kLinkHash;
    r.name = QStringLiteral("a link");
    r.savePath = QStringLiteral("/data");
    r.state = QStringLiteral("started");
    r.magnet = QStringLiteral("magnet:?xt=urn:btih:%1&dn=a+link").arg(kLinkHash);
    return r;
}

QStringList namesOf(const char *fixtureName)
{
    return TorrentsBackup::namesUnder(TorrentFile::parse(torrentBytes(fixtureName)),
                                      QStringLiteral("Original"));
}

QStringList strings(const QJsonValue &array)
{
    QStringList out;
    for (const QJsonValue &v : array.toArray())
        out.append(v.toString());
    return out;
}

QList<int> ints(const QJsonValue &array)
{
    QList<int> out;
    for (const QJsonValue &v : array.toArray())
        out.append(v.toInt());
    return out;
}

/// The files as the daemon lists them: the .torrent's names with its padding in place, which
/// Transmission and Deluge count (scripts/dev/research/383-padding-indexes).
QStringList daemonNames(const TorrentFile &parsed)
{
    const QStringList files = TorrentsBackup::namesUnder(parsed, QStringLiteral("Original"));
    QStringList names;
    qsizetype pad = 0;
    for (qsizetype i = 0; i < files.size(); ++i) {
        while (names.size() < parsed.numbers.toListed(int(i)))
            names.append(parsed.name + QLatin1Char('/') + parsed.padFiles.at(pad++).path);
        names.append(files.at(i));
    }
    for (; pad < parsed.padFiles.size(); ++pad)
        names.append(parsed.name + QLatin1Char('/') + parsed.padFiles.at(pad).path);
    return names;
}

/// One torrent as the fake daemon holds it.
struct Held
{
    QString name;
    QStringList files;
    QString downloadDir;
    QStringList labels;
    bool metadata = true;
    bool running = false;
    int checks = 1;  ///< polls it still shows as checking: one on a paused add
    qint64 left = 0; ///< left_until_done once checked
    /// torrent_verify was asked. Until then its add-time check read every piece present, as
    /// Transmission 4.1's does on files older than a few seconds (#363, DECISIONS C65).
    bool verified = false;
    QJsonObject params; ///< its torrent_add
    qint64 addedAt = 0;
};

} // namespace

class TestTransmissionTorrentsImport : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void thePlanHasNothingToCreate();
    void labelsTheCategoryFirst();
    void theAddsParams();
    void whatTheAddIgnoresGoesInASet();
    void renameStepsTopFolderFirst();
    void namesTransmissionCantGive();

    void addsPausedThenSetsLimitsAndStartsTheComplete();
    void aQbittorrentsCategoryIsTheFirstLabel();
    void aDuplicateIsAlreadyThere();
    void aTorrentTheDaemonRefusesIsNamed();
    void renamesAreSentBeforeAVerify();
    void aRenameThatWouldReplaceAFileIsNotSent();
    void namesThatChaseEachOtherOnDisk_data(); // #422
    void namesThatChaseEachOtherOnDisk();
    void namesThatChaseEachOtherStayWhereTheyCouldMoveAnotherFile();
    void namesThatChaseEachOtherInTheIncompleteFolder_data();
    void namesThatChaseEachOtherInTheIncompleteFolder();
    void aTorrentWithoutItsTopFolderIsLeftStopped();
    void leaveThemStoppedStillChecks();
    void theQueueIsPutBackInOrder();
    void aLinkWaitsInTheJournalAndIsFinishedLater();
    void stopAndResumeThroughTheJournal();
    void aDaemonGoneKeepsTheJournal();
    void stoppedBeforeItsAddsAreAnswered_data();
    void stoppedBeforeItsAddsAreAnswered();
    void aTorrentAddedByHandIsNotTheImports_data();
    void aTorrentAddedByHandIsNotTheImports();
    void aStartNeverTakenIsAskedAgain_data();
    void aStartNeverTakenIsAskedAgain();
    void aCheckTheDaemonLostIsAskedAgain_data();
    void aCheckTheDaemonLostIsAskedAgain();
    void anEarlierRunsLateAddIsFinished_data();
    void anEarlierRunsLateAddIsFinished();

    void refusedNeverSent();
    void padsWrittenBeforeAdd();
    void padConflictKeepsStopped();
    void bitCometPaddingIsWrittenToo(); // #386
    void unseenHybridStaysShort();
    void renamedTopFolderGetsThePads();
    // #383, #386: a record's numbers leave the padding out, Transmission's count it
    void anOlderExportsPaddingRenamesNothing();
    void prioritiesLandOnTheRealFiles();
    void prioritiesThatFitNothingAreSaid();
    void aLinksNumbersAreTheRealFiles();

    // DECISIONS C64: "Add .part to unfinished files" off during a crossing
    void partialNamesOffBeforeTheFirstAddAndBackAfterTheLastCheck();
    void untouchedWhenAlreadyOffOrNotAsked();
    void leaveThemStoppedStillWaitsForTheChecks();
    void cancelledWhileCheckingLeavesItOffInTheJournal();
    void cancelledAfterTheChecksPutsItBack();
    void aResumedRunKeepsTheJournalsWas();
    void turnedOnMeanwhileIsLeftAndSaid();
    void aRefusedSessionSetGoesOn();
    void theHoldIsSaidBeforeItIsSent_data();
    void theHoldIsSaidBeforeItIsSent();
    void aHoldNeverTakenIsSentAgain();
    void putBackLaterOnceNothingChecks();

private:
    QJsonObject answer(const QString &method, const QJsonObject &params);
    /// Writes the file and reads it back; `torrents` are fixture names by record id.
    TorrentsBackup::Contents write(const QList<TorrentRecord> &records,
                                   const QHash<QString, const char *> &torrents,
                                   EngineKind engine = EngineKind::Transmission);
    Import::Options options() const;
    Import::Outcome run(const TorrentsBackup::Contents &contents,
                        const Import::Plan &plan,
                        const Import::Options &options,
                        const std::function<void(Import &, const QString &, int)> &onProgress = {});
    Import::Outcome finishLinks(const Import::Options &options);
    QList<Call> callsOf(const QString &method) const;
    QStringList methodsFor(const QString &hash) const;
    /// The session calls and adds, in order: "session_get", "session_set false|true", "add".
    QStringList sessionAndAdds() const;
    /// A file from a qBittorrent: `short` unfinished at export (its check ends 500 bytes
    /// short), `whole` complete.
    TorrentsBackup::Contents crossing(TorrentRecord *shortOne, TorrentRecord *whole);
    /// putBackPartialNames() on `journalPath`; nullopt when it said nothing.
    std::optional<Import::Outcome> putBackLater(const QString &journalPath);
    /// This machine's view of /remote/data, for `localPathFor`.
    Import::Options seeing(const QString &local) const;

    std::unique_ptr<FakeServer> m_server;
    std::unique_ptr<FakeTransmission> m_daemon;
    std::unique_ptr<TransmissionEngine> m_engine;
    QTemporaryDir m_dir;
    QHash<QString, Held> m_held;
    QStringList m_order;              ///< the daemon's queue
    QHash<QString, qint64> m_leftOf;  ///< hash -> left_until_done its check finds
    QStringList m_refuse;             ///< torrent names whose add the daemon refuses
    std::function<void()> m_added;    ///< runs as a torrent_add arrives, before its answer
    bool m_down = false;              ///< every request answers 500
    int m_addsTaken = 0;              ///< torrent_adds that arrived, those answered 500 too
    QHash<QString, QByteArray> m_raw; ///< built .torrents by record id, beside the fixtures
    QString m_padsWatch;              ///< a top folder whose .pad/ each torrent_add notes
    QStringList m_padsAtAdd;          ///< what was in it at the last torrent_add
    bool m_incomplete = false;        ///< the daemon's incomplete_dir_enabled
    bool m_partial = false;           ///< the daemon's rename_partial_files
    bool m_refusePartial = false;     ///< a session_set of it answers an error
    int m_checksOnAdd = 1;            ///< Held::checks of each torrent_add
    int m_checksOnVerify = 1;         ///< Held::checks of each torrent_verify
    QList<bool> m_heldAtAdd;          ///< whether the journal held it off at each torrent_add
    QList<bool> m_verifiedHeld;       ///< the same at each torrent_verify
    bool m_checkingAtPutBack = false; ///< something was checking when it went back on
    QString m_journalWatch;           ///< the journal m_heldAtAdd reads
};

void TestTransmissionTorrentsImport::init()
{
    QVERIFY(m_dir.isValid());
    QDir(m_dir.filePath(QStringLiteral("imports"))).removeRecursively();
    QDir(m_dir.filePath(QStringLiteral("seen"))).removeRecursively();
    QDir(m_dir.filePath(QStringLiteral("elsewhere"))).removeRecursively();
    m_held.clear();
    m_order.clear();
    m_leftOf.clear();
    m_refuse.clear();
    m_added = {};
    m_down = false;
    m_addsTaken = 0;
    m_raw.clear();
    m_padsWatch.clear();
    m_padsAtAdd.clear();
    m_incomplete = false;
    m_partial = false;
    m_refusePartial = false;
    m_checksOnAdd = 1;
    m_checksOnVerify = 1;
    m_heldAtAdd.clear();
    m_verifiedHeld.clear();
    m_checkingAtPutBack = false;
    m_journalWatch = options().journalPath;
    m_server = std::make_unique<FakeServer>();
    m_daemon = std::make_unique<FakeTransmission>();
    m_daemon->answer = [this](const QString &method, const QJsonObject &params) {
        return answer(method, params);
    };
    const FakeServer::Handler daemon = m_daemon->handler();
    m_server->setHandler([this, daemon](const Recorded &request, int n) {
        if (request.body.contains("\"torrent_add\""))
            ++m_addsTaken;
        if (m_down)
            return httpResponse(500, "Internal Server Error", "down");
        const QByteArray said = daemon(request, n);
        return m_down ? httpResponse(500, "Internal Server Error", "down") : said;
    });
    m_engine = std::make_unique<TransmissionEngine>();
    m_engine->setBaseUrl(m_server->url());
    m_engine->setTimeout(std::chrono::seconds(5));
    m_engine->rpc()->setMaxRetries(0);
}

void TestTransmissionTorrentsImport::cleanup()
{
    m_engine.reset();
    m_daemon.reset();
    m_server.reset();
}

QJsonObject TestTransmissionTorrentsImport::answer(const QString &method, const QJsonObject &params)
{
    const QStringList ids = strings(params.value(QStringLiteral("ids")));
    if (method == QLatin1String("session_get"))
        return {{QStringLiteral("units"), QJsonObject{{QStringLiteral("speed_bytes"), 1000}}},
                {QStringLiteral("incomplete_dir"), QStringLiteral("/remote/unfinished")},
                {QStringLiteral("incomplete_dir_enabled"), m_incomplete},
                {QStringLiteral("rename_partial_files"), m_partial}};
    if (method == QLatin1String("session_set") &&
        params.contains(QStringLiteral("rename_partial_files"))) {
        const bool on = params.value(QStringLiteral("rename_partial_files")).toBool();
        if (m_refusePartial)
            return {{QStringLiteral("__error"),
                     fixture("error_not_absolute.json").value(QStringLiteral("error"))}};
        if (on)
            m_checkingAtPutBack = std::any_of(
                m_held.cbegin(), m_held.cend(), [](const Held &h) { return h.checks > 0; });
        m_partial = on;
        return {};
    }
    if (method == QLatin1String("torrent_add")) {
        m_heldAtAdd.append(Import::Journal::load(m_journalWatch).partialNamesOff.isValid());
        if (!m_padsWatch.isEmpty())
            m_padsAtAdd = padsIn(m_padsWatch);
        Held held;
        QString hash;
        if (params.contains(QStringLiteral("metainfo"))) {
            const TorrentFile parsed = TorrentFile::parse(QByteArray::fromBase64(
                params.value(QStringLiteral("metainfo")).toString().toLatin1()));
            hash = parsed.infoHashV1;
            held.name = parsed.name;
            held.files = daemonNames(parsed);
        } else {
            const QString link = params.value(QStringLiteral("filename")).toString();
            hash = link.section(QStringLiteral("btih:"), 1).left(40);
            held.name = hash;
            held.metadata = false;
            held.checks = 0;
        }
        if (m_refuse.contains(held.name))
            return {{QStringLiteral("__error"),
                     fixture("error_not_absolute.json").value(QStringLiteral("error"))}};
        const QJsonObject said{{QStringLiteral("hash_string"), hash},
                               {QStringLiteral("id"), 1},
                               {QStringLiteral("name"), held.name}};
        const auto arrived = qScopeGuard([this] {
            if (const auto hook = std::exchange(m_added, {}))
                hook();
        });
        if (m_held.contains(hash))
            return {{QStringLiteral("torrent_duplicate"), said}};
        held.addedAt = QDateTime::currentSecsSinceEpoch();
        held.downloadDir = params.value(QStringLiteral("download_dir")).toString();
        held.labels = strings(params.value(QStringLiteral("labels")));
        held.left = m_leftOf.value(hash, 0);
        held.params = params;
        if (held.metadata)
            held.checks = m_checksOnAdd;
        m_held.insert(hash, held);
        m_order.append(hash);
        return {{QStringLiteral("torrent_added"), said}};
    }
    if (method == QLatin1String("torrent_get")) {
        const QStringList fields = strings(params.value(QStringLiteral("fields")));
        QJsonArray rows;
        for (const QString &hash : std::as_const(m_order)) {
            if (params.contains(QStringLiteral("ids")) && !ids.contains(hash))
                continue;
            Held &held = m_held[hash];
            QJsonObject row{{QStringLiteral("hash_string"), hash}};
            if (fields.contains(QStringLiteral("files"))) {
                QJsonArray files;
                for (const QString &name : std::as_const(held.files))
                    files.append(QJsonObject{{QStringLiteral("name"), name}});
                row.insert(QStringLiteral("files"), files);
            }
            if (fields.contains(QStringLiteral("added_date"))) {
                row.insert(QStringLiteral("added_date"), held.addedAt);
                row.insert(QStringLiteral("download_dir"), held.downloadDir);
            }
            if (fields.contains(QStringLiteral("metadata_percent_complete")))
                row.insert(QStringLiteral("metadata_percent_complete"), held.metadata ? 1 : 0);
            if (fields.contains(QStringLiteral("status"))) {
                const bool checking = held.checks > 0;
                if (checking)
                    --held.checks;
                row.insert(QStringLiteral("status"), checking ? 2 : held.running ? 6 : 0);
                row.insert(QStringLiteral("left_until_done"),
                           checking        ? 1000
                           : held.verified ? held.left
                                           : 0);
            }
            rows.append(row);
        }
        return {{QStringLiteral("torrents"), rows}};
    }
    if (method == QLatin1String("torrent_rename_path")) {
        const QString path = params.value(QStringLiteral("path")).toString();
        const QString name = params.value(QStringLiteral("name")).toString();
        const QString to = path.left(path.lastIndexOf(QLatin1Char('/')) + 1) + name;
        for (const QString &hash : ids) {
            for (QString &file : m_held[hash].files) {
                if (file == path)
                    file = to;
                else if (file.startsWith(path + QLatin1Char('/')))
                    file = to + file.mid(path.size());
            }
        }
        return {{QStringLiteral("path"), path}, {QStringLiteral("name"), name}};
    }
    if (method == QLatin1String("torrent_verify")) {
        for (const QString &hash : ids) {
            m_held[hash].checks = m_checksOnVerify;
            m_held[hash].verified = true;
            m_verifiedHeld.append(Import::Journal::load(m_journalWatch).partialNamesOff.isValid());
        }
    } else if (method == QLatin1String("torrent_start")) {
        for (const QString &hash : ids)
            m_held[hash].running = true;
    } else if (method == QLatin1String("torrent_set") &&
               params.contains(QStringLiteral("queue_position"))) {
        for (const QString &hash : ids) {
            m_order.removeAll(hash);
            m_order.insert(
                qBound(0, params.value(QStringLiteral("queue_position")).toInt(), m_order.size()),
                hash);
        }
    }
    return {};
}

TorrentsBackup::Contents
TestTransmissionTorrentsImport::write(const QList<TorrentRecord> &records,
                                      const QHash<QString, const char *> &torrents,
                                      EngineKind engine)
{
    TorrentsManifest manifest;
    manifest.created = QDateTime(QDate(2026, 11, 11), QTime(10, 0), QTimeZone::UTC);
    manifest.appVersion = QStringLiteral("test");
    manifest.serverName = QStringLiteral("source");
    manifest.serverUrl = QStringLiteral("http://source:9091");
    manifest.engine = engine;
    manifest.version = QStringLiteral("4.1.3");
    manifest.savePath = QStringLiteral("/data");
    manifest.count = int(records.size());
    const QString path = m_dir.filePath(QStringLiteral("t.omaseed-torrents"));
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            qFatal("cannot write %s", qPrintable(path));
        TarWriter writer(&file);
        bool ok =
            writer.add(TorrentsBackup::kManifest, QJsonDocument(manifest.toJson()).toJson(), 0);
        for (const TorrentRecord &r : records) {
            ok = ok && writer.add(TorrentsBackup::recordEntry(r.id),
                                  QJsonDocument(r.toJson()).toJson(),
                                  0);
            if (!r.isMagnet())
                ok = ok && writer.add(TorrentsBackup::torrentEntry(r.id),
                                      m_raw.contains(r.id) ? m_raw.value(r.id)
                                                           : torrentBytes(torrents.value(r.id)),
                                      0);
        }
        if (!ok || !writer.finish())
            qFatal("cannot write %s", qPrintable(path));
    }
    QString error;
    const auto contents = TorrentsBackup::read(path, &error);
    if (!contents)
        qFatal("cannot read the file back: %s", qPrintable(error));
    return *contents;
}

Import::Options TestTransmissionTorrentsImport::options() const
{
    Import::Options o;
    o.journalPath = m_dir.filePath(QStringLiteral("imports/fake.json"));
    o.pollMs = 10;
    return o;
}

Import::Outcome TestTransmissionTorrentsImport::run(
    const TorrentsBackup::Contents &contents,
    const Import::Plan &plan,
    const Import::Options &options,
    const std::function<void(Import &, const QString &, int)> &onProgress)
{
    Import import(m_engine.get());
    QSignalSpy finished(&import, &Import::finished);
    if (onProgress)
        connect(&import, &Import::progress, &import, [&](const QString &phase, int done, int) {
            onProgress(import, phase, done);
        });
    import.start(contents, plan, options);
    if (finished.isEmpty() && !finished.wait(20000))
        qFatal("the import never finished");
    return finished.at(0).at(0).value<Import::Outcome>();
}

Import::Outcome TestTransmissionTorrentsImport::finishLinks(const Import::Options &options)
{
    Import import(m_engine.get());
    QSignalSpy finished(&import, &Import::finished);
    import.finishLinks(options);
    if (!finished.wait(20000))
        qFatal("finishLinks never finished");
    return finished.at(0).at(0).value<Import::Outcome>();
}

QList<Call> TestTransmissionTorrentsImport::callsOf(const QString &method) const
{
    QList<Call> out;
    for (const Call &call : m_daemon->calls) {
        if (call.method == method)
            out.append(call);
    }
    return out;
}

QStringList TestTransmissionTorrentsImport::methodsFor(const QString &hash) const
{
    QStringList out;
    for (const Call &call : m_daemon->calls) {
        if (call.method != QLatin1String("torrent_get") &&
            strings(call.params.value(QStringLiteral("ids"))).contains(hash))
            out.append(call.method);
    }
    return out;
}

QStringList TestTransmissionTorrentsImport::sessionAndAdds() const
{
    QStringList out;
    for (const Call &call : m_daemon->calls) {
        if (call.method == QLatin1String("session_set") &&
            call.params.contains(QStringLiteral("rename_partial_files")))
            out.append(call.params.value(QStringLiteral("rename_partial_files")).toBool()
                           ? QStringLiteral("session_set true")
                           : QStringLiteral("session_set false"));
        else if (call.method == QLatin1String("session_get"))
            out.append(call.method);
        else if (call.method == QLatin1String("torrent_add"))
            out.append(QStringLiteral("add"));
        else if (call.method == QLatin1String("torrent_verify"))
            out.append(QStringLiteral("verify"));
    }
    return out;
}

TorrentsBackup::Contents TestTransmissionTorrentsImport::crossing(TorrentRecord *shortOne,
                                                                  TorrentRecord *whole)
{
    *shortOne = recordOf(kSingle);
    shortOne->progress = 0.5;
    m_leftOf.insert(shortOne->infohashV1, 500);
    *whole = recordOf(kPack);
    return write({*shortOne, *whole},
                 {{shortOne->id, kSingle}, {whole->id, kPack}},
                 EngineKind::Qbittorrent);
}

std::optional<Import::Outcome>
TestTransmissionTorrentsImport::putBackLater(const QString &journalPath)
{
    Import import(m_engine.get());
    QSignalSpy said(&import, &Import::partialNamesPutBack);
    import.putBackPartialNames(journalPath);
    if (!said.isEmpty())
        qFatal("putBackPartialNames answered inside the call");
    if (!said.wait(Import::holdsPartialNames(journalPath) ? 20000 : 200))
        return std::nullopt;
    return said.at(0).at(0).value<Import::Outcome>();
}

// ---- the pure half --------------------------------------------------------------------------

void TestTransmissionTorrentsImport::thePlanHasNothingToCreate()
{
    TorrentRecord pack = recordOf(kPack);
    pack.category = QStringLiteral("films");
    pack.tags = {QStringLiteral("hd")};
    pack.seedingTimeLimit = 600;
    pack.autoTmm = true;
    TorrentRecord single = recordOf(kSingle);
    TorrentRecord nested = recordOf(kNested);
    nested.shareLimitAction = QStringLiteral("Remove");
    const TorrentsBackup::Contents contents =
        write({pack, single, nested, linkRecord()},
              {{pack.id, kPack}, {single.id, kSingle}, {nested.id, kNested}},
              EngineKind::Qbittorrent);

    Import::Here here;
    here.ids = {single.infohashV1, nested.infohashV1};
    Import::Journal journal;
    journal.key = Import::Journal::keyFor(contents.manifest);
    journal.stages.insert(nested.id, QStringLiteral("check"));
    const Import::Plan plan = Import::plan(contents, here, journal);
    QCOMPARE(plan.add, QList<int>{0});
    QCOMPARE(plan.skipped, QList<int>{1});
    QCOMPARE(plan.finish, QList<int>{2});
    QCOMPARE(plan.magnets, QList<int>{3});
    QCOMPARE(plan.addBytes, pack.size);
    // A label is there once a torrent carries it.
    QVERIFY(plan.categories.isEmpty());
    QVERIFY(plan.tags.isEmpty());

    // C40 X5: what a Transmission can't keep of those it sends or finishes.
    using Loss = LibraryCrossing::Loss;
    using Kind = LibraryCrossing::LossKind;
    QCOMPARE(
        Import::losses(contents, plan),
        QList<Loss>(
            {{Kind::SeedingTimeLimit, 1}, {Kind::ShareLimitAction, 1}, {Kind::AutoManagement, 1}}));
    // Nothing is lost between two Transmissions.
    TorrentsBackup::Contents own = contents;
    own.manifest.engine = EngineKind::Transmission;
    QVERIFY(Import::losses(own, plan).isEmpty());
}

void TestTransmissionTorrentsImport::labelsTheCategoryFirst()
{
    TorrentRecord r = recordOf(kSingle);
    r.category = QStringLiteral("films");
    r.tags = {QStringLiteral("hd"), QStringLiteral("films"), QStringLiteral("a, b")};
    TorrentsManifest manifest;
    // A qBittorrent's file (C40 X4): the category, then the tags; no label twice, no comma.
    QCOMPARE(Import::labelsHere(manifest, r), QStringList({"films", "hd", "a b"}));
    // A Transmission's: its labels, in its order.
    manifest.engine = EngineKind::Transmission;
    r.category.clear();
    r.tags = {QStringLiteral("second"), QStringLiteral("first")};
    QCOMPARE(Import::labelsHere(manifest, r), QStringList({"second", "first"}));
    // A Deluge's one label.
    manifest.engine = EngineKind::Deluge;
    r.category = QStringLiteral("music");
    r.tags.clear();
    QCOMPARE(Import::labelsHere(manifest, r), QStringList({"music"}));
}

void TestTransmissionTorrentsImport::theAddsParams()
{
    TorrentRecord r = recordOf(kPack);
    r.priorities = {0, 6, 2, 1, 7};
    r.sequential = true;
    r.dlLimit = 5000; // the add ignores it: not sent there
    const QByteArray bytes = torrentBytes(kPack);
    const QJsonObject p =
        Import::addParams(r, QStringLiteral("/there"), {QStringLiteral("x")}, bytes);
    QCOMPARE(p.value(QStringLiteral("paused")).toBool(), true);
    QCOMPARE(QByteArray::fromBase64(p.value(QStringLiteral("metainfo")).toString().toLatin1()),
             bytes);
    QCOMPARE(p.value(QStringLiteral("download_dir")).toString(), QStringLiteral("/there"));
    QCOMPARE(strings(p.value(QStringLiteral("labels"))), QStringList({"x"}));
    QCOMPARE(ints(p.value(QStringLiteral("files_unwanted"))), QList<int>({0}));
    QCOMPARE(ints(p.value(QStringLiteral("priority_high"))), QList<int>({1, 4}));
    QCOMPARE(ints(p.value(QStringLiteral("priority_low"))), QList<int>({2}));
    QCOMPARE(p.value(QStringLiteral("sequential_download")).toBool(), true);
    QVERIFY(!p.contains(QStringLiteral("filename")));
    QVERIFY(!p.contains(QStringLiteral("download_limit")));

    // Nothing said where the record says nothing: an empty list is every file to Transmission.
    const QJsonObject plain = Import::addParams(recordOf(kSingle), QString(), {}, bytes);
    QCOMPARE(plain.keys(), QStringList({"metainfo", "paused"}));

    // A link: by its magnet, with no file choices (it has no files yet).
    TorrentRecord link = linkRecord();
    link.priorities = {0, 1};
    const QJsonObject l = Import::addParams(link, QStringLiteral("/there"), {}, QByteArray());
    QCOMPARE(l.value(QStringLiteral("filename")).toString(), link.magnet);
    QCOMPARE(l.value(QStringLiteral("paused")).toBool(), true);
    QVERIFY(!l.contains(QStringLiteral("metainfo")));
    QVERIFY(!l.contains(QStringLiteral("files_unwanted")));
}

void TestTransmissionTorrentsImport::whatTheAddIgnoresGoesInASet()
{
    TorrentRecord r = recordOf(kSingle);
    QVERIFY(Import::limitParams(r, 1000).isEmpty()); // -2: the session's, as a new torrent is
    r.dlLimit = 300000;
    r.upLimit = 1500;
    r.ratioLimit = 1.5;
    r.inactiveSeedingTimeLimit = 44;
    r.seedingTimeLimit = 600; // no place in a Transmission
    QJsonObject p = Import::limitParams(r, 1000);
    QCOMPARE(p.value(QStringLiteral("download_limit")).toInt(), 300);
    QCOMPARE(p.value(QStringLiteral("download_limited")).toBool(), true);
    QCOMPARE(p.value(QStringLiteral("upload_limit")).toInt(), 2); // rounded up: still a limit
    QCOMPARE(p.value(QStringLiteral("upload_limited")).toBool(), true);
    QCOMPARE(p.value(QStringLiteral("seed_ratio_mode")).toInt(), 1);
    QCOMPARE(p.value(QStringLiteral("seed_ratio_limit")).toDouble(), 1.5);
    QCOMPARE(p.value(QStringLiteral("seed_idle_mode")).toInt(), 1);
    QCOMPARE(p.value(QStringLiteral("seed_idle_limit")).toInt(), 44);
    QCOMPARE(p.size(), 8);
    // The daemon's own unit.
    QCOMPARE(Import::limitParams(r, 1024).value(QStringLiteral("download_limit")).toInt(), 293);

    r = recordOf(kSingle);
    r.ratioLimit = -1;
    r.inactiveSeedingTimeLimit = -1;
    p = Import::limitParams(r, 1000);
    QCOMPARE(p.value(QStringLiteral("seed_ratio_mode")).toInt(), 2);
    QCOMPARE(p.value(QStringLiteral("seed_idle_mode")).toInt(), 2);
    QCOMPARE(p.size(), 2);
}

void TestTransmissionTorrentsImport::renameStepsTopFolderFirst()
{
    using Step = Import::RenameStep;
    const QStringList current{"Top/a.bin", "Top/sub/b.bin", "Top/sub/c.bin"};
    // The research's case: the top folder, then a file under its new name.
    QCOMPARE(Import::renameSteps(
                 current, {"Top Renamed/a.bin", "Top Renamed/sub/B.bin", "Top Renamed/sub/c.bin"}),
             QList<Step>({{"Top", "Top Renamed"}, {"Top Renamed/sub/b.bin", "B.bin"}}));
    // A folder below, once for all its files.
    QCOMPARE(Import::renameSteps(current, {"Top/a.bin", "Top/disc/b.bin", "Top/disc/c.bin"}),
             QList<Step>({{"Top/sub", "disc"}}));
    QCOMPARE(Import::renameSteps(current, current), QList<Step>());
    QCOMPARE(Import::renameSteps({"one.bin"}, {"other.bin"}),
             QList<Step>({{"one.bin", "other.bin"}}));

    // What torrent_rename_path can't do: another depth, a folder split in two, two made one,
    // a name already another file's.
    QVERIFY(!Import::renameSteps(current, {"a.bin", "sub/b.bin", "sub/c.bin"}));
    QVERIFY(!Import::renameSteps({"one.bin"}, {"one/one.bin"}));
    QVERIFY(!Import::renameSteps(current, {"Top/a.bin", "Top/x/b.bin", "Top/y/c.bin"}));
    QVERIFY(!Import::renameSteps({"T/x/a", "T/y/b"}, {"T/z/a", "T/z/b"}));
    QVERIFY(!Import::renameSteps(current, {"Top/a.bin", "Top/sub/c.bin", "Top/sub/b.bin"}));
    QVERIFY(!Import::renameSteps(current, {"Top/a.bin"}));
}

void TestTransmissionTorrentsImport::namesTransmissionCantGive()
{
    const TorrentFile pack = TorrentFile::parse(torrentBytes(kPack));
    const QStringList own = namesOf(kPack);
    QVERIFY(pack.multiFile && own.size() >= 2);
    TorrentRecord r = recordOf(kPack);

    // Its own layout and one rename: that file's new name, the rest as they are.
    const QString renamed =
        own.at(1).section(QLatin1Char('/'), 0, -2) + QStringLiteral("/new name");
    r.renamed = {{1, own.at(1), renamed}};
    QStringList wanted = own;
    wanted[1] = renamed;
    QCOMPARE(Import::namesWanted(r, &pack, own), wanted);
    // Read again after the rename was made (a resumed run): nothing left to do.
    QCOMPARE(Import::renameSteps(wanted, *Import::namesWanted(r, &pack, wanted)),
             QList<Import::RenameStep>());

    // qBittorrent's "NoSubfolder": the files without the top folder. Transmission has no
    // such layout, and no rename moves a file up.
    r.renamed.clear();
    r.layout = QStringLiteral("NoSubfolder");
    const auto flat = Import::namesWanted(r, &pack, own);
    QVERIFY(flat.has_value());
    QCOMPARE(flat->at(0), own.at(0).section(QLatin1Char('/'), 1));
    QVERIFY(!Import::renameSteps(own, *flat));

    // A single file in a folder of its own ("Subfolder"): the same.
    const TorrentFile single = TorrentFile::parse(torrentBytes(kSingle));
    TorrentRecord s = recordOf(kSingle);
    s.layout = QStringLiteral("Subfolder");
    QVERIFY(
        !Import::renameSteps(namesOf(kSingle), *Import::namesWanted(s, &single, namesOf(kSingle))));

    // A link has no .torrent: the daemon's names with the record's renames, under the
    // .torrent's own layout only.
    TorrentRecord link = linkRecord();
    link.renamed = {{0, QStringLiteral("x/a"), QStringLiteral("x/b")}};
    QCOMPARE(Import::namesWanted(link, nullptr, {"x/a", "x/c"}), QStringList({"x/b", "x/c"}));
    link.layout = QStringLiteral("NoSubfolder");
    QVERIFY(!Import::namesWanted(link, nullptr, {"x/a", "x/c"}));
}

// ---- the run --------------------------------------------------------------------------------

void TestTransmissionTorrentsImport::addsPausedThenSetsLimitsAndStartsTheComplete()
{
    TorrentRecord pack = recordOf(kPack); // complete, started, with limits and choices
    pack.tags = {QStringLiteral("films"), QStringLiteral("hd")};
    pack.priorities = QList<int>(namesOf(kPack).size(), 1);
    pack.priorities[0] = 0;
    pack.dlLimit = 300000;
    pack.ratioLimit = 2;
    pack.sequential = true;
    TorrentRecord single = recordOf(kSingle); // complete here, but stopped at export
    single.state = QStringLiteral("stopped");
    TorrentRecord nested = recordOf(kNested); // started, and its files are not all here
    const TorrentsBackup::Contents contents = write(
        {pack, single, nested}, {{pack.id, kPack}, {single.id, kSingle}, {nested.id, kNested}});
    m_leftOf.insert(nested.infohashV1, 4096);

    Import::Options o = options();
    o.rows = {{QStringLiteral("/data"), QStringLiteral("/mnt/there"), QString()}};
    QStringList phases;
    const Import::Outcome outcome = run(
        contents, Import::plan(contents, {}), o, [&phases](Import &, const QString &phase, int) {
            if (!phases.contains(phase))
                phases.append(phase);
        });
    QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
    QVERIFY2(outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.added, 3);
    QCOMPARE(outcome.started, 1);
    QCOMPARE(outcome.leftStopped, 2);
    QCOMPARE(outcome.magnets, 0);
    QVERIFY(outcome.losses.isEmpty());
    QCOMPARE(phases, QStringList({"adding", "checking"}));

    // One torrent_add each, paused, into the folder the rows give.
    QCOMPARE(callsOf(QStringLiteral("torrent_add")).size(), 3);
    const QJsonObject added = m_held.value(pack.infohashV1).params;
    QCOMPARE(added.value(QStringLiteral("paused")).toBool(), true);
    QCOMPARE(added.value(QStringLiteral("download_dir")).toString(), QStringLiteral("/mnt/there"));
    QCOMPARE(strings(added.value(QStringLiteral("labels"))), QStringList({"films", "hd"}));
    QCOMPARE(ints(added.value(QStringLiteral("files_unwanted"))), QList<int>({0}));
    QCOMPARE(added.value(QStringLiteral("sequential_download")).toBool(), true);
    QCOMPARE(QByteArray::fromBase64(added.value(QStringLiteral("metainfo")).toString().toLatin1()),
             torrentBytes(kPack));
    QVERIFY(m_held.value(single.infohashV1).params.value(QStringLiteral("paused")).toBool());

    // What the add ignores, in a torrent_set of its own; none for a record without limits.
    const QList<Call> sets = callsOf(QStringLiteral("torrent_set"));
    QCOMPARE(sets.size(), 1);
    QCOMPARE(strings(sets.at(0).params.value(QStringLiteral("ids"))),
             QStringList({pack.infohashV1}));
    QCOMPARE(sets.at(0).params.value(QStringLiteral("download_limit")).toInt(), 300);
    QCOMPARE(sets.at(0).params.value(QStringLiteral("seed_ratio_limit")).toDouble(), 2.0);

    // DECISIONS C65: Transmission's own check never counts (the fake's, like 4.1's on older
    // files, reads every piece present); each torrent is asked one, after its add and its
    // set. Only the complete one that was started starts: the unfinished one read 100 %
    // until its check.
    const QList<Call> verifies = callsOf(QStringLiteral("torrent_verify"));
    QCOMPARE(verifies.size(), 3);
    QStringList verified;
    for (const Call &call : verifies)
        verified += strings(call.params.value(QStringLiteral("ids")));
    verified.sort();
    QStringList hashes{pack.infohashV1, single.infohashV1, nested.infohashV1};
    hashes.sort();
    QCOMPARE(verified, hashes);
    QCOMPARE(methodsFor(pack.infohashV1),
             QStringList({"torrent_set", "torrent_verify", "torrent_start"}));
    QCOMPARE(methodsFor(nested.infohashV1), QStringList({"torrent_verify"}));
    QVERIFY(callsOf(QStringLiteral("torrent_rename_path")).isEmpty());
    QVERIFY(m_held.value(pack.infohashV1).running);
    QVERIFY(!m_held.value(single.infohashV1).running);
    QVERIFY(!m_held.value(nested.infohashV1).running);
    // Nothing left for a next run.
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::aQbittorrentsCategoryIsTheFirstLabel()
{
    TorrentRecord r = recordOf(kSingle);
    r.category = QStringLiteral("films");
    r.tags = {QStringLiteral("hd"), QStringLiteral("a,b")};
    r.seedingTimeLimit = 600;
    r.downloadPath = QStringLiteral("/incomplete");
    const TorrentsBackup::Contents contents =
        write({r}, {{r.id, kSingle}}, EngineKind::Qbittorrent);
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(m_held.value(r.infohashV1).labels, QStringList({"films", "hd", "a b"}));
    // C40 X5: the result repeats what the sheet said can't be kept; none of it was sent.
    using Loss = LibraryCrossing::Loss;
    using Kind = LibraryCrossing::LossKind;
    QCOMPARE(outcome.losses,
             QList<Loss>({{Kind::SeedingTimeLimit, 1}, {Kind::IncompleteFolder, 1}}));
    QCOMPARE(m_held.value(r.infohashV1).downloadDir, QStringLiteral("/data"));
    QVERIFY(callsOf(QStringLiteral("torrent_set")).isEmpty());
}

void TestTransmissionTorrentsImport::aDuplicateIsAlreadyThere()
{
    const TorrentRecord pack = recordOf(kPack);
    const TorrentRecord single = recordOf(kSingle);
    const TorrentsBackup::Contents contents =
        write({pack, single}, {{pack.id, kPack}, {single.id, kSingle}});
    // It came to the daemon after the plan was made.
    Held there;
    there.name = QStringLiteral("there already");
    there.labels = {QStringLiteral("its own")};
    m_held.insert(pack.infohashV1, there);
    m_order.append(pack.infohashV1);

    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.added, 1);
    QCOMPARE(outcome.started, 1);
    // Nothing of the import touched it.
    QCOMPARE(methodsFor(pack.infohashV1), QStringList());
    QCOMPARE(m_held.value(pack.infohashV1).labels, QStringList({"its own"}));
    QVERIFY(!m_held.value(pack.infohashV1).running);
    QVERIFY(!QFile::exists(options().journalPath));
}

void TestTransmissionTorrentsImport::aTorrentTheDaemonRefusesIsNamed()
{
    const TorrentRecord pack = recordOf(kPack);
    const TorrentRecord single = recordOf(kSingle);
    const TorrentsBackup::Contents contents =
        write({pack, single}, {{pack.id, kPack}, {single.id, kSingle}});
    m_refuse = {pack.name};
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    // One torrent's trouble: named, and the run goes on (docs/24 §7).
    QVERIFY(outcome.complete);
    QCOMPARE(outcome.added, 1);
    QCOMPARE(outcome.errors.size(), 1);
    QVERIFY2(outcome.errors.at(0).startsWith(pack.name + QStringLiteral(" was not added")),
             qPrintable(outcome.errors.at(0)));
    QVERIFY(m_held.value(single.infohashV1).running);
    QVERIFY(!QFile::exists(options().journalPath));
}

void TestTransmissionTorrentsImport::renamesAreSentBeforeAVerify()
{
    const QStringList own = namesOf(kPack);
    const QString top = own.at(0).section(QLatin1Char('/'), 0, 0);
    TorrentRecord r = recordOf(kPack);
    // The top folder renamed (every file's name changes), and one file in it.
    for (int i = 0; i < own.size(); ++i) {
        QString to = QStringLiteral("Top Renamed/") + own.at(i).section(QLatin1Char('/'), 1);
        if (i == 0)
            to = to.section(QLatin1Char('/'), 0, -2) + QStringLiteral("/first renamed");
        r.renamed.append({i, own.at(i), to});
    }
    const TorrentsBackup::Contents contents = write({r}, {{r.id, kPack}});
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.started, 1);
    QVERIFY(outcome.refused.isEmpty() && outcome.misplaced.isEmpty());

    // Added, renamed (the top folder first, the file by the path it has by then), checked
    // once more, and only then started.
    QCOMPARE(
        methodsFor(r.infohashV1),
        QStringList(
            {"torrent_rename_path", "torrent_rename_path", "torrent_verify", "torrent_start"}));
    const QList<Call> renames = callsOf(QStringLiteral("torrent_rename_path"));
    QCOMPARE(renames.at(0).params.value(QStringLiteral("path")).toString(), top);
    QCOMPARE(renames.at(0).params.value(QStringLiteral("name")).toString(),
             QStringLiteral("Top Renamed"));
    QCOMPARE(renames.at(1).params.value(QStringLiteral("path")).toString(),
             QStringLiteral("Top Renamed/") + own.at(0).section(QLatin1Char('/'), 1));
    QCOMPARE(renames.at(1).params.value(QStringLiteral("name")).toString(),
             QStringLiteral("first renamed"));
    QStringList wanted;
    for (const TorrentRecord::Rename &rename : std::as_const(r.renamed))
        wanted.append(rename.to);
    QCOMPARE(m_held.value(r.infohashV1).files, wanted);
}

void TestTransmissionTorrentsImport::aRenameThatWouldReplaceAFileIsNotSent()
{
    const QStringList own = namesOf(kPack);
    TorrentRecord r = recordOf(kPack);
    const QString to = own.at(0).section(QLatin1Char('/'), 0, -2) + QStringLiteral("/taken.bin");
    r.renamed = {{0, own.at(0), to}};
    r.savePath = QStringLiteral("/remote/data");
    TorrentRecord free = recordOf(kSingle);
    free.renamed = {{0, namesOf(kSingle).at(0), QStringLiteral("free.bin")}};
    free.savePath = QStringLiteral("/remote/data");
    const TorrentsBackup::Contents contents = write({r, free}, {{r.id, kPack}, {free.id, kSingle}});

    // This machine sees the daemon's folder, and both the old and the new name are in it
    // (DECISIONS C9). Of the other torrent only the new name is: the expected case.
    const QString local = m_dir.filePath(QStringLiteral("seen"));
    for (const QString &name : {own.at(0), to, QStringLiteral("free.bin")}) {
        QVERIFY(QDir().mkpath(QFileInfo(local + QLatin1Char('/') + name).absolutePath()));
        QFile file(local + QLatin1Char('/') + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
    }
    Import::Options o = options();
    o.localPathFor = [local](const QString &path) {
        return path == QLatin1String("/remote/data") ? local : QString();
    };
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.refused, QStringList({r.name}));
    QCOMPARE(outcome.started, 1);
    QCOMPARE(outcome.leftStopped, 1);
    // Not sent, and never started, though its check (C65) found it complete.
    QCOMPARE(methodsFor(r.infohashV1), QStringList({"torrent_verify"}));
    QCOMPARE(m_held.value(r.infohashV1).files, own);
    QVERIFY(!m_held.value(r.infohashV1).running);
    QCOMPARE(methodsFor(free.infohashV1),
             QStringList({"torrent_rename_path", "torrent_verify", "torrent_start"}));

    // Where the disk can't be seen the rename is sent (#64's rule).
    init();
    o.localPathFor = {};
    const Import::Outcome blind = run(contents, Import::plan(contents, {}), o);
    QVERIFY(blind.refused.isEmpty());
    QCOMPARE(blind.started, 2);
}

// #422, C96 TR1: which renames that chase each other may go, by what the folder holds.
void TestTransmissionTorrentsImport::namesThatChaseEachOtherOnDisk_data()
{
    QTest::addColumn<QStringList>("current");
    QTest::addColumn<QStringList>("wanted");
    QTest::addColumn<QStringList>("disk");
    QTest::addColumn<bool>("stay");
    const QStringList from{"T/2", "T/3", "T/4"};
    const QStringList to{"T/1", "T/2", "T/3"};
    QTest::newRow("first names") << from << to << QStringList{"T/2", "T/3", "T/4"} << false;
    QTest::newRow("new names") << from << to << to << true;
    QTest::newRow("new names, the first absent") << from << to << QStringList{"T/2", "T/3"} << true;
    QTest::newRow("new names, only another's") << from << to << QStringList{"T/3"} << true;
    QTest::newRow("another's, unfinished") << from << to << QStringList{"T/2.part"} << true;
    QTest::newRow("unfinished, first names")
        << from << to << QStringList{"T/2", "T/3", "T/4.part"} << false;
    QTest::newRow("nothing there") << from << to << QStringList() << false;
    QTest::newRow("a run cut halfway goes on")
        << QStringList{"T/1", "T/3", "T/4"} << to << QStringList{"T/1", "T/3", "T/4"} << false;
    const QStringList folders{"T/b/x", "T/c/x"};
    const QStringList moved{"T/a/x", "T/b/x"};
    QTest::newRow("folders, first names") << folders << moved << folders << false;
    QTest::newRow("folders, the first absent") << folders << moved << QStringList{"T/b/x"} << true;
    QTest::newRow("under a renamed folder")
        << from << QStringList{"U/1", "U/2", "U/3"} << QStringList{"U/2", "U/3"} << true;
    QTest::newRow("no chase") << from << QStringList{"T/5", "T/6", "T/7"} << QStringList{"T/5"}
                              << false;
    QTest::newRow("beside a rename not done yet")
        << QStringList{"T/s/2", "T/s/3", "T/n"} << QStringList{"T/s/1", "T/s/2", "T/m"}
        << QStringList{"T/s/2", "T/m"} << true;
}

void TestTransmissionTorrentsImport::namesThatChaseEachOtherOnDisk()
{
    QFETCH(const QStringList, current);
    QFETCH(const QStringList, wanted);
    QFETCH(const QStringList, disk);
    QFETCH(const bool, stay);
    QTemporaryDir seen;
    for (const QString &name : disk) {
        QVERIFY(QDir().mkpath(QFileInfo(seen.filePath(name)).absolutePath()));
        QFile file(seen.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const auto steps = Import::renameSteps(current, wanted);
    QVERIFY(steps);
    QCOMPARE(Import::chaseOnDisk(*steps, seen.path()), stay);
    // Unseen, any name that chases another stays.
    QCOMPARE(Import::chaseOnDisk(*steps, QString()),
             qstrcmp(QTest::currentDataTag(), "no chase") != 0);
}

// #422: the run. None of them is sent, the torrent stays stopped and is named.
void TestTransmissionTorrentsImport::namesThatChaseEachOtherStayWhereTheyCouldMoveAnotherFile()
{
    const QStringList own = namesOf(kNested);
    const QString folder = own.at(0).section(QLatin1Char('/'), 0, -2);
    QCOMPARE(own.at(4).section(QLatin1Char('/'), 0, -2), folder);
    TorrentRecord r = recordOf(kNested);
    r.renamed = {{0, own.at(0), folder + QStringLiteral("/0 first")}, {4, own.at(4), own.at(0)}};
    r.savePath = QStringLiteral("/remote/data");
    const TorrentsBackup::Contents contents = write({r}, {{r.id, kNested}});
    const QString local = m_dir.filePath(QStringLiteral("seen"));
    const auto put = [&local](const QString &name) {
        QVERIFY(QDir().mkpath(QFileInfo(local + QLatin1Char('/') + name).absolutePath()));
        QFile file(local + QLatin1Char('/') + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
    };
    for (const bool sees : {true, false}) {
        init();
        put(own.at(0)); // the second file, under its new name; the first one was skipped
        Import::Options o = options();
        if (sees)
            o.localPathFor = [local](const QString &) { return local; };
        const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
        QVERIFY(outcome.complete && outcome.errors.isEmpty());
        QCOMPARE(outcome.refused, QStringList({r.name}));
        QCOMPARE(outcome.leftStopped, 1);
        QCOMPARE(methodsFor(r.infohashV1), QStringList({"torrent_verify"}));
        QVERIFY(!m_held.value(r.infohashV1).running);
    }
    // Under the .torrent's own names they go, the daemon moving each file as it answers.
    init();
    m_daemon->answer = [this, local](const QString &method, const QJsonObject &params) {
        if (method == QLatin1String("torrent_rename_path")) {
            const QFileInfo from(local + QLatin1Char('/') +
                                 params.value(QStringLiteral("path")).toString());
            QFile::rename(from.filePath(),
                          from.dir().filePath(params.value(QStringLiteral("name")).toString()));
        }
        return answer(method, params);
    };
    put(own.at(0));
    put(own.at(4));
    Import::Options o = options();
    o.localPathFor = [local](const QString &) { return local; };
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY(outcome.refused.isEmpty());
    QCOMPARE(outcome.started, 1);
    QCOMPARE(callsOf(QStringLiteral("torrent_rename_path")).size(), 2);
}

// C96 TR1: with an incomplete folder on, that is where the unfinished files are.
void TestTransmissionTorrentsImport::namesThatChaseEachOtherInTheIncompleteFolder_data()
{
    QTest::addColumn<int>("holds"); ///< the file there under the first one's old name: 0, 4 or none
    QTest::addColumn<bool>("sees");
    QTest::addColumn<bool>("sent");
    QTest::newRow("another file there") << 4 << true << false;
    QTest::newRow("under their first names") << 0 << true << true;
    QTest::newRow("nothing there") << -1 << true << true;
    QTest::newRow("out of sight") << -1 << false << false;
}

void TestTransmissionTorrentsImport::namesThatChaseEachOtherInTheIncompleteFolder()
{
    QFETCH(const int, holds);
    QFETCH(const bool, sees);
    QFETCH(const bool, sent);
    const QStringList own = namesOf(kNested);
    const QString folder = own.at(0).section(QLatin1Char('/'), 0, -2);
    TorrentRecord r = recordOf(kNested);
    r.renamed = {{0, own.at(0), folder + QStringLiteral("/0 first")}, {4, own.at(4), own.at(0)}};
    r.savePath = QStringLiteral("/remote/data");
    const TorrentsBackup::Contents contents = write({r}, {{r.id, kNested}});
    const QString seen = m_dir.filePath(QStringLiteral("seen"));
    const QString there = m_dir.filePath(QStringLiteral("elsewhere"));
    QVERIFY(QDir().mkpath(seen) && QDir().mkpath(there));
    // Renamed there already, 4 has 0's name and 0 is absent.
    const QStringList names = holds < 0    ? QStringList()
                              : holds == 0 ? QStringList{own.at(0), own.at(4)}
                                           : QStringList{own.at(0)};
    for (const QString &name : names) {
        QVERIFY(QDir().mkpath(QFileInfo(there + QLatin1Char('/') + name).absolutePath()));
        QFile file(there + QLatin1Char('/') + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    m_daemon->answer = [this, there](const QString &method, const QJsonObject &params) {
        if (method == QLatin1String("torrent_rename_path")) {
            const QFileInfo from(there + QLatin1Char('/') +
                                 params.value(QStringLiteral("path")).toString());
            QFile::rename(from.filePath(),
                          from.dir().filePath(params.value(QStringLiteral("name")).toString()));
        }
        return answer(method, params);
    };
    m_incomplete = true;
    Import::Options o = options();
    o.localPathFor = [=](const QString &path) {
        return path == QLatin1String("/remote/data") ? seen : sees ? there : QString();
    };
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.refused, sent ? QStringList() : QStringList{r.name});
    QCOMPARE(callsOf(QStringLiteral("torrent_rename_path")).size(), sent ? 2 : 0);
}

void TestTransmissionTorrentsImport::aTorrentWithoutItsTopFolderIsLeftStopped()
{
    TorrentRecord r = recordOf(kPack);
    r.layout = QStringLiteral("NoSubfolder"); // a qBittorrent's, moved out of its folder
    const TorrentRecord single = recordOf(kSingle);
    const TorrentsBackup::Contents contents =
        write({r, single}, {{r.id, kPack}, {single.id, kSingle}}, EngineKind::Qbittorrent);
    // Its files are not under the names Transmission looks for: the check finds none.
    m_leftOf.insert(r.infohashV1, r.size);
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.added, 2);
    QCOMPARE(outcome.misplaced, QStringList({r.name}));
    QCOMPARE(outcome.started, 1);
    QCOMPARE(outcome.leftStopped, 1);
    // Added, nothing guessed: no rename, no start; checked as every add is (C65).
    QCOMPARE(methodsFor(r.infohashV1), QStringList({"torrent_verify"}));
    QVERIFY(m_held.contains(r.infohashV1));

    // Even were it found complete, it stays stopped: its files are not where the file says.
    init();
    const Import::Outcome again = run(contents, Import::plan(contents, {}), options());
    QCOMPARE(again.misplaced, QStringList({r.name}));
    QVERIFY(!m_held.value(r.infohashV1).running);
}

void TestTransmissionTorrentsImport::leaveThemStoppedStillChecks()
{
    const QStringList own = namesOf(kSingle);
    TorrentRecord renamed = recordOf(kSingle);
    renamed.renamed = {{0, own.at(0), QStringLiteral("other name")}};
    const TorrentRecord pack = recordOf(kPack);
    const TorrentsBackup::Contents contents =
        write({renamed, pack}, {{renamed.id, kSingle}, {pack.id, kPack}});
    Import::Options o = options();
    o.check = false;
    QStringList phases;
    const Import::Outcome outcome = run(
        contents, Import::plan(contents, {}), o, [&phases](Import &, const QString &phase, int) {
            if (!phases.contains(phase))
                phases.append(phase);
        });
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.added, 2);
    QCOMPARE(outcome.started, 0);
    QCOMPARE(outcome.leftStopped, 2);
    QCOMPARE(phases, QStringList({"adding"}));
    // The names are still put right, and each is asked its check (C65), once; nothing is
    // waited for or started.
    QCOMPARE(m_held.value(renamed.infohashV1).files, QStringList({"other name"}));
    QCOMPARE(callsOf(QStringLiteral("torrent_verify")).size(), 2);
    QVERIFY(m_held.value(renamed.infohashV1).verified);
    QVERIFY(m_held.value(pack.infohashV1).verified);
    QVERIFY(callsOf(QStringLiteral("torrent_start")).isEmpty());
    for (const Call &call : callsOf(QStringLiteral("torrent_get")))
        QVERIFY(!strings(call.params.value(QStringLiteral("fields")))
                     .contains(QStringLiteral("status")));
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::theQueueIsPutBackInOrder()
{
    // Three unfinished ones, exported as second, first and third in the queue, and one that
    // was complete (no place in it).
    TorrentRecord a = recordOf(kPack);
    a.queuePosition = 2;
    TorrentRecord b = recordOf(kSingle);
    b.queuePosition = 1;
    TorrentRecord c = recordOf(kNested);
    c.queuePosition = 3;
    TorrentRecord d = recordOf("open_movies_v1.torrent");
    const TorrentsBackup::Contents contents =
        write({a, d, b, c},
              {{a.id, kPack}, {b.id, kSingle}, {c.id, kNested}, {d.id, "open_movies_v1.torrent"}});
    for (const TorrentRecord &r : {a, b, c})
        m_leftOf.insert(r.infohashV1, 100);
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    // Each to the end, in the exported order: the complete one first, then b, a, c.
    QStringList moved;
    for (const Call &call : callsOf(QStringLiteral("torrent_set"))) {
        QCOMPARE(call.params.value(QStringLiteral("queue_position")).toInt(), 3);
        moved += strings(call.params.value(QStringLiteral("ids")));
    }
    QCOMPARE(moved, QStringList({b.infohashV1, a.infohashV1, c.infohashV1}));
    QCOMPARE(m_order, QStringList({d.infohashV1, b.infohashV1, a.infohashV1, c.infohashV1}));
}

void TestTransmissionTorrentsImport::aLinkWaitsInTheJournalAndIsFinishedLater()
{
    TorrentRecord link = linkRecord();
    link.tags = {QStringLiteral("m")};
    link.priorities = {1, 0};
    link.renamed = {{0, QStringLiteral("it/a.bin"), QStringLiteral("it/A renamed.bin")}};
    link.upLimit = 2000;
    const TorrentRecord single = recordOf(kSingle);
    TorrentsBackup::Contents contents = write({link, single}, {{single.id, kSingle}});
    // A link's file choices come through the file (a Transmission writes them when it can't
    // read the .torrent), and its renames when the engine knew them anyway (a Deluge does).
    QCOMPARE(contents.records.at(0).priorities, link.priorities);
    QCOMPARE(contents.records.at(0).renamed, link.renamed);
    const Import::Options o = options();
    const Import::Plan plan = Import::plan(contents, {});
    QCOMPARE(plan.magnets, QList<int>{0});

    const Import::Outcome outcome = run(contents, plan, o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    // C40 X7: added by its link, stopped, counted apart.
    QCOMPARE(outcome.added, 1);
    QCOMPARE(outcome.magnets, 1);
    QCOMPARE(outcome.linksWaiting, 1);
    QCOMPARE(outcome.started, 1); // the other torrent
    const Held held = m_held.value(kLinkHash);
    QCOMPARE(held.params.value(QStringLiteral("filename")).toString(), link.magnet);
    QCOMPARE(held.params.value(QStringLiteral("paused")).toBool(), true);
    QCOMPARE(held.labels, QStringList({"m"}));
    QCOMPARE(held.downloadDir, QStringLiteral("/data"));
    QVERIFY(!held.running);
    // Its limits are set at once; its file choices, names and check have to wait (C65
    // checks the torrent beside it at once).
    QCOMPARE(methodsFor(kLinkHash), QStringList({"torrent_set"}));
    QCOMPARE(methodsFor(single.infohashV1), QStringList({"torrent_verify", "torrent_start"}));
    QCOMPARE(callsOf(QStringLiteral("torrent_set"))
                 .at(0)
                 .params.value(QStringLiteral("upload_limit"))
                 .toInt(),
             2);

    // The journal keeps it past the run, without its link (a passkey may be in it).
    QCOMPARE(Import::linksWaiting(o.journalPath), 1);
    const Import::Journal journal = Import::Journal::load(o.journalPath);
    QVERIFY(journal.stages.isEmpty());
    QVERIFY(journal.links.contains(kLinkHash));
    QFile file(o.journalPath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(!file.readAll().contains("magnet:"));
    // The same file read again: it is there already, and stays waiting.
    Import::Here here;
    here.ids = {kLinkHash, single.infohashV1};
    const Import::Plan again = Import::plan(contents, here, journal);
    QCOMPARE(again.count(), 0);

    // Its details have not arrived: nothing is done, it keeps waiting.
    m_daemon->calls.clear();
    Import::Outcome later = finishLinks(o);
    QVERIFY(later.complete);
    QCOMPARE(later.finished, 0);
    QCOMPARE(later.linksWaiting, 1);
    QCOMPARE(methodsFor(kLinkHash), QStringList());

    // They arrive (someone started it), and it turns out complete on disk.
    m_held[kLinkHash].metadata = true;
    m_held[kLinkHash].files = QStringList{"it/a.bin", "it/b.bin"};
    m_daemon->calls.clear();
    later = finishLinks(o);
    QVERIFY2(later.complete && later.errors.isEmpty(), qPrintable(later.errors.join(u"; ")));
    QCOMPARE(later.finished, 1);
    QCOMPARE(later.linksWaiting, 0);
    QCOMPARE(later.started, 1);
    // Its file choices, its rename, its check, then its start: it was started at export.
    QCOMPARE(
        methodsFor(kLinkHash),
        QStringList({"torrent_set", "torrent_rename_path", "torrent_verify", "torrent_start"}));
    QCOMPARE(ints(callsOf(QStringLiteral("torrent_set"))
                      .at(0)
                      .params.value(QStringLiteral("files_unwanted"))),
             QList<int>({1}));
    QCOMPARE(m_held.value(kLinkHash).files, QStringList({"it/A renamed.bin", "it/b.bin"}));
    QVERIFY(m_held.value(kLinkHash).running);
    QVERIFY(!QFile::exists(o.journalPath));
    QCOMPARE(Import::linksWaiting(o.journalPath), 0);

    // A link removed from the daemon before its details came leaves the journal.
    init();
    QCOMPARE(run(contents, plan, o).linksWaiting, 1);
    m_held.remove(kLinkHash);
    m_order.removeAll(kLinkHash);
    later = finishLinks(o);
    QVERIFY(later.complete);
    QCOMPARE(later.linksWaiting, 0);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::stopAndResumeThroughTheJournal()
{
    const QStringList own = namesOf(kSingle);
    TorrentRecord first = recordOf(kSingle);
    first.renamed = {{0, own.at(0), QStringLiteral("renamed.bin")}};
    first.queuePosition = 1; // sent first
    const TorrentRecord second = recordOf(kPack);
    const TorrentRecord third = recordOf(kNested);
    const TorrentsBackup::Contents contents = write(
        {first, second, third}, {{first.id, kSingle}, {second.id, kPack}, {third.id, kNested}});
    Import::Options o = options();
    o.batch = 1;

    // Stopped once the first batch is in and through its steps.
    const Import::Outcome stopped =
        run(contents, Import::plan(contents, {}), o, [](Import &import, const QString &, int done) {
            if (done == 1)
                import.cancel();
        });
    QVERIFY(stopped.cancelled);
    QVERIFY(!stopped.complete);
    QCOMPARE(stopped.added, 1);
    QCOMPARE(stopped.started, 0);
    QCOMPARE(m_held.size(), 1);
    QVERIFY(!m_held.value(first.infohashV1).running);
    // What was added stays, and the journal says how far it got.
    Import::Journal journal = Import::Journal::load(o.journalPath);
    QCOMPARE(journal.key, Import::Journal::keyFor(contents.manifest));
    QCOMPARE(journal.stages.value(first.id), QStringLiteral("check"));

    // The same file again: that one is finished, not skipped; the rest is added.
    Import::Here here;
    here.ids = {first.infohashV1};
    const Import::Plan plan = Import::plan(contents, here, journal);
    QCOMPARE(plan.finish, QList<int>{0});
    QCOMPARE(plan.add, (QList<int>{1, 2}));
    m_daemon->calls.clear();
    const Import::Outcome resumed = run(contents, plan, o);
    QVERIFY2(resumed.complete && resumed.errors.isEmpty(), qPrintable(resumed.errors.join(u"; ")));
    QCOMPARE(resumed.finished, 1);
    QCOMPARE(resumed.added, 2);
    QCOMPARE(resumed.started, 3);
    QCOMPARE(callsOf(QStringLiteral("torrent_add")).size(), 2);
    QVERIFY(m_held.value(first.infohashV1).running);
    // Its check was asked before the stop ("check"): waited for, not asked twice (C65).
    QCOMPARE(methodsFor(first.infohashV1), QStringList({"torrent_start"}));
    QVERIFY(!QFile::exists(o.journalPath));

    // Stopped between an add and its steps (the journal says "added"): the steps run again,
    // each from what the daemon has by then.
    init();
    journal = Import::Journal{Import::Journal::keyFor(contents.manifest), {}};
    journal.stages.insert(first.id, QStringLiteral("added"));
    QVERIFY(journal.save(o.journalPath));
    Held half;
    half.files = own;
    half.checks = 0;
    m_held.insert(first.infohashV1, half);
    m_order.append(first.infohashV1);
    const Import::Outcome finished = run(contents, Import::plan(contents, here, journal), o);
    QVERIFY2(finished.complete && finished.errors.isEmpty(),
             qPrintable(finished.errors.join(u"; ")));
    QCOMPARE(finished.finished, 1);
    QCOMPARE(methodsFor(first.infohashV1),
             QStringList({"torrent_rename_path", "torrent_verify", "torrent_start"}));
    QCOMPARE(m_held.value(first.infohashV1).files, QStringList({"renamed.bin"}));

    // Cut off after an unfinished one's add, before its check (C65): resumed with "leave
    // them stopped", it is still asked its check, once, and not started.
    init();
    TorrentRecord unfinished = recordOf(kPack);
    unfinished.progress = 0.5;
    const TorrentsBackup::Contents alone = write({unfinished}, {{unfinished.id, kPack}});
    journal = Import::Journal{Import::Journal::keyFor(alone.manifest), {}};
    journal.stages.insert(unfinished.id, QStringLiteral("added"));
    QVERIFY(journal.save(o.journalPath));
    Held added;
    added.files = namesOf(kPack);
    added.checks = 0;
    added.left = 4096; // what a real check finds; its add-time one read it whole
    m_held.insert(unfinished.infohashV1, added);
    m_order.append(unfinished.infohashV1);
    Import::Here there;
    there.ids = {unfinished.infohashV1};
    Import::Options stopped2 = o;
    stopped2.check = false;
    const Import::Outcome later = run(alone, Import::plan(alone, there, journal), stopped2);
    QVERIFY2(later.complete && later.errors.isEmpty(), qPrintable(later.errors.join(u"; ")));
    QCOMPARE(later.finished, 1);
    QCOMPARE(methodsFor(unfinished.infohashV1), QStringList({"torrent_verify"}));
    QVERIFY(!m_held.value(unfinished.infohashV1).running);

    // Another file's journal is not this file's: nothing of it is "unfinished" here.
    Import::Journal other = journal;
    other.key = QStringLiteral("another export");
    QCOMPARE(Import::plan(contents, here, other).skipped, QList<int>{0});
}

void TestTransmissionTorrentsImport::aDaemonGoneKeepsTheJournal()
{
    const TorrentRecord first = recordOf(kSingle);
    const TorrentRecord second = recordOf(kPack);
    const TorrentsBackup::Contents contents =
        write({first, second}, {{first.id, kSingle}, {second.id, kPack}});
    Import::Options o = options();
    o.batch = 1;
    const Import::Outcome outcome =
        run(contents, Import::plan(contents, {}), o, [this](Import &, const QString &, int done) {
            if (done == 1)
                m_down = true;
        });
    QVERIFY(!outcome.complete);
    QVERIFY(!outcome.cancelled);
    QCOMPARE(outcome.added, 1);
    QCOMPARE(outcome.errors.size(), 1);
    // The one that got in is kept for the next run of this file.
    const Import::Journal journal = Import::Journal::load(o.journalPath);
    QCOMPARE(journal.stages.keys(), QStringList({first.id}));

    m_down = false;
    Import::Here here;
    here.ids = {first.infohashV1};
    const Import::Outcome resumed = run(contents, Import::plan(contents, here, journal), o);
    QVERIFY2(resumed.complete && resumed.errors.isEmpty(), qPrintable(resumed.errors.join(u"; ")));
    QCOMPARE(resumed.finished, 1);
    QCOMPARE(resumed.added, 1);
    QCOMPARE(resumed.started, 2);
    QVERIFY(!QFile::exists(o.journalPath));
}

// #387: an add the daemon takes while the import stops, or whose answer never comes, is in the
// journal before it is sent: the next run of the file finishes it, where it was counted as there
// already, stopped for good under its old names.
void TestTransmissionTorrentsImport::stoppedBeforeItsAddsAreAnswered_data()
{
    QTest::addColumn<bool>("stopped");
    QTest::newRow("stopped") << true;
    QTest::newRow("its answer lost") << false;
}

void TestTransmissionTorrentsImport::stoppedBeforeItsAddsAreAnswered()
{
    QFETCH(bool, stopped);
    TorrentRecord first = recordOf(kSingle);
    first.renamed = {{0, namesOf(kSingle).at(0), QStringLiteral("renamed.bin")}};
    first.queuePosition = 1; // sent first
    const TorrentRecord second = recordOf(kPack);
    TorrentRecord link = linkRecord();
    const TorrentsBackup::Contents contents =
        write({first, second, link}, {{first.id, kSingle}, {second.id, kPack}});
    const Import::Options o = options();
    QByteArray onDisk; // the journal as the first add arrives
    bool cancelled = false;
    {
        Import import(m_engine.get());
        QSignalSpy finished(&import, &Import::finished);
        m_added = [&] {
            m_server->lateMs = 100; // the others get there after the run is over
            QFile journal(o.journalPath);
            if (journal.open(QIODevice::ReadOnly))
                onDisk = journal.readAll();
            if (stopped)
                import.cancel();
            else
                m_down = true;
        };
        import.start(contents, Import::plan(contents, {}), o);
        QVERIFY(finished.count() == 1 || finished.wait(20000));
        cancelled = finished.at(0).at(0).value<Import::Outcome>().cancelled;
    }
    QCOMPARE(cancelled, stopped);
    QVERIFY(m_held.contains(first.infohashV1));
    // The requests already on their way arrive all the same: before the daemon is back, or one
    // would add its torrent then.
    QTRY_COMPARE(m_addsTaken, 3);
    QCOMPARE(m_held.size(), stopped ? 3 : 1);
    m_down = false;
    m_server->lateMs = 0;

    Import::Here here;
    for (auto it = m_held.cbegin(); it != m_held.cend(); ++it)
        here.ids.insert(it.key());
    const int arrived = int(m_held.size());
    m_daemon->calls.clear();
    const Import::Outcome resumed =
        run(contents, Import::plan(contents, here, Import::Journal::load(o.journalPath)), o);
    QVERIFY2(resumed.complete && resumed.errors.isEmpty(), qPrintable(resumed.errors.join(u"; ")));
    QCOMPARE(resumed.finished, arrived);
    QCOMPARE(resumed.added + resumed.magnets, 3 - arrived);
    QCOMPARE(resumed.started, 2);
    QCOMPARE(resumed.linksWaiting, 1);
    QCOMPARE(methodsFor(first.infohashV1),
             QStringList({"torrent_rename_path", "torrent_verify", "torrent_start"}));
    QCOMPARE(methodsFor(second.infohashV1), QStringList({"torrent_verify", "torrent_start"}));
    QCOMPARE(m_held.value(first.infohashV1).files, QStringList({"renamed.bin"}));
    QVERIFY2(onDisk.contains(first.id.toLatin1()), "sent before the journal was written");
    const Import::Journal left = Import::Journal::load(o.journalPath);
    QVERIFY(left.stages.isEmpty());
    QCOMPARE(left.links.keys(), QStringList({link.id}));
}

// #387: the journal's word that an add was sent doesn't make the torrent the import's. One the
// person had, or added since, is left as it is: not renamed, checked or started.
void TestTransmissionTorrentsImport::aTorrentAddedByHandIsNotTheImports_data()
{
    QTest::addColumn<bool>("before"); // there before the add, which so changes nothing
    QTest::addColumn<int>("added");   // when it was added, in seconds from now
    QTest::addColumn<bool>("running");
    QTest::addColumn<QString>("folder");
    const QString same = QStringLiteral("/data");
    QTest::newRow("there before the add") << true << -3600 << false << same;
    QTest::newRow("added later") << false << 3600 << false << same;
    QTest::newRow("running") << false << 0 << true << same;
    QTest::newRow("in another folder") << false << 0 << false << QStringLiteral("/other");
}

void TestTransmissionTorrentsImport::aTorrentAddedByHandIsNotTheImports()
{
    QFETCH(bool, before);
    QFETCH(int, added);
    QFETCH(bool, running);
    QFETCH(QString, folder);
    TorrentRecord single = recordOf(kSingle);
    single.renamed = {{0, namesOf(kSingle).at(0), QStringLiteral("renamed.bin")}};
    const TorrentsBackup::Contents contents = write({single}, {{single.id, kSingle}});
    const Import::Options o = options();
    Held there;
    there.files = namesOf(kSingle);
    there.checks = 0;
    there.labels = {QStringLiteral("own")};
    there.downloadDir = folder;
    there.addedAt = QDateTime::currentSecsSinceEpoch() + added;
    if (running)
        there.running = true;
    const auto byHand = [&] {
        m_held.insert(single.infohashV1, there);
        m_order = QStringList{single.infohashV1};
    };
    // An earlier run's word about it goes too: that torrent was removed since.
    Import::Journal journal{Import::Journal::keyFor(contents.manifest), {}};
    journal.stages.insert(single.id, QStringLiteral("check"));
    QVERIFY(journal.save(o.journalPath));
    if (before)
        byHand();
    {
        Import import(m_engine.get());
        QSignalSpy finished(&import, &Import::finished);
        m_added = [&] {
            if (!before) {
                m_held.clear(); // it never got there
                m_order.clear();
            }
            import.cancel();
        };
        import.start(contents, Import::plan(contents, {}), o);
        QVERIFY(finished.count() == 1 || finished.wait(20000));
    }
    if (!before)
        byHand();

    Import::Here here;
    here.ids = {single.infohashV1};
    m_daemon->calls.clear();
    const Import::Outcome again =
        run(contents, Import::plan(contents, here, Import::Journal::load(o.journalPath)), o);
    QVERIFY2(again.complete && again.errors.isEmpty(), qPrintable(again.errors.join(u"; ")));
    QCOMPARE(again.finished + again.added + again.started, 0);
    QCOMPARE(methodsFor(single.infohashV1), QStringList());
    QCOMPARE(m_held.value(single.infohashV1).files, namesOf(kSingle));
    QCOMPARE(m_held.value(single.infohashV1).running, running);
    QVERIFY(!QFile::exists(o.journalPath));
}

// #387: an add an earlier run never heard back from reached the daemon after this run's plan was
// made: this run's own add is a duplicate, and the torrent is still the import's.
void TestTransmissionTorrentsImport::anEarlierRunsLateAddIsFinished_data()
{
    QTest::addColumn<int>("added"); // when it was added, in seconds from now
    QTest::addColumn<bool>("ours");
    QTest::newRow("the earlier run's") << -600 << true;
    QTest::newRow("the person's") << -3600 << false;
}

void TestTransmissionTorrentsImport::anEarlierRunsLateAddIsFinished()
{
    QFETCH(int, added);
    QFETCH(bool, ours);
    TorrentRecord single = recordOf(kSingle);
    single.renamed = {{0, namesOf(kSingle).at(0), QStringLiteral("renamed.bin")}};
    const TorrentsBackup::Contents contents = write({single}, {{single.id, kSingle}});
    const Import::Options o = options();
    Import::Journal journal{Import::Journal::keyFor(contents.manifest), {}};
    journal.sending.insert(single.id, QDateTime::currentDateTimeUtc().addSecs(-600));
    QVERIFY(journal.save(o.journalPath));
    const Import::Plan plan = Import::plan(contents, {}, journal);
    QCOMPARE(plan.add.size(), 1);
    Held there;
    there.files = namesOf(kSingle);
    there.downloadDir = QStringLiteral("/data");
    there.checks = 0;
    there.addedAt = QDateTime::currentSecsSinceEpoch() + added;
    m_held.insert(single.infohashV1, there);
    m_order = QStringList{single.infohashV1};

    const Import::Outcome outcome = run(contents, plan, o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.added, 0);
    QCOMPARE(outcome.finished, ours ? 1 : 0);
    QCOMPARE(outcome.started, ours ? 1 : 0);
    QCOMPARE(m_held.value(single.infohashV1).files,
             ours ? QStringList({"renamed.bin"}) : namesOf(kSingle));
    QVERIFY(!QFile::exists(o.journalPath));
}

// A start the daemon never took, the run stopped or the daemon lost as it was asked for, is asked
// for again by the next run: the journal keeps the torrent until it is answered.
void TestTransmissionTorrentsImport::aStartNeverTakenIsAskedAgain_data()
{
    QTest::addColumn<bool>("stopped");
    QTest::newRow("stopped") << true;
    QTest::newRow("the daemon lost") << false;
}

void TestTransmissionTorrentsImport::aStartNeverTakenIsAskedAgain()
{
    QFETCH(bool, stopped);
    const TorrentRecord single = recordOf(kSingle);
    const TorrentsBackup::Contents contents = write({single}, {{single.id, kSingle}});
    const Import::Options o = options();
    {
        Import import(m_engine.get());
        QSignalSpy finished(&import, &Import::finished);
        m_daemon->answer = [&](const QString &method, const QJsonObject &params) -> QJsonObject {
            if (method != QLatin1String("torrent_start"))
                return answer(method, params);
            if (stopped)
                import.cancel();
            else
                m_down = true;
            return {};
        };
        import.start(contents, Import::plan(contents, {}), o);
        QVERIFY(finished.count() == 1 || finished.wait(20000));
        const auto outcome = finished.at(0).at(0).value<Import::Outcome>();
        QVERIFY(!outcome.complete);
        QCOMPARE(outcome.started, 0);
    }
    m_down = false;
    m_daemon->answer = [this](const QString &method, const QJsonObject &params) {
        return answer(method, params);
    };
    QVERIFY(!m_held.value(single.infohashV1).running);

    Import::Here here;
    here.ids = {single.infohashV1};
    const Import::Outcome again =
        run(contents, Import::plan(contents, here, Import::Journal::load(o.journalPath)), o);
    QVERIFY2(again.complete && again.errors.isEmpty(), qPrintable(again.errors.join(u"; ")));
    QCOMPARE(again.started, 1);
    QVERIFY(!(!m_held.value(single.infohashV1).running));
    QVERIFY(!QFile::exists(o.journalPath));
}

// #393: a check asked of Transmission is gone with its restart, and the torrent then reads the
// 100 % its add gave it, unread (research/379-cut-verify).
void TestTransmissionTorrentsImport::aCheckTheDaemonLostIsAskedAgain_data()
{
    QTest::addColumn<QString>("when");
    QTest::newRow("before the import is run again") << QStringLiteral("between");
    QTest::newRow("the same, left stopped") << QStringLiteral("stopped");
    QTest::newRow("before a link is finished again") << QStringLiteral("link");
    QTest::newRow("between two polls") << QStringLiteral("polls");
}

void TestTransmissionTorrentsImport::aCheckTheDaemonLostIsAskedAgain()
{
    QFETCH(QString, when);
    TorrentRecord single = recordOf(kSingle);
    const QString hash = single.infohashV1;
    Import::Options o = options();
    Import::Outcome outcome;
    const auto lost = [this, hash] { // verified no more, and 100 % again
        m_held[hash].checks = 0;
        m_held[hash].verified = false;
        m_held[hash].left = 500; // what a check that ends finds
    };
    if (when == QLatin1String("polls")) {
        const TorrentsBackup::Contents contents = write({single}, {{single.id, kSingle}});
        m_checksOnVerify = 1000;
        outcome =
            run(contents, Import::plan(contents, {}), o, [&](Import &, const QString &phase, int) {
                if (phase == QLatin1String("checking") && m_checksOnVerify == 1000) {
                    m_checksOnVerify = 1;
                    lost();
                    m_daemon->expireNext = 1; // a daemon started again has another session id
                }
            });
    } else {
        Held held;
        held.files = namesOf(kSingle);
        m_held.insert(hash, held);
        m_order.append(hash);
        lost();
        Import::Journal journal;
        if (when == QLatin1String("link")) {
            single.magnet = QStringLiteral("magnet:?xt=urn:btih:") + hash;
            TorrentRecord kept = single;
            kept.magnet.clear();
            journal.links.insert(single.id,
                                 {{QStringLiteral("stage"), QStringLiteral("check")},
                                  {QStringLiteral("hash"), hash},
                                  {QStringLiteral("savePath"), single.savePath},
                                  {QStringLiteral("record"), kept.toJson()}});
            QVERIFY(journal.save(o.journalPath));
            outcome = finishLinks(o);
        } else {
            const TorrentsBackup::Contents contents = write({single}, {{single.id, kSingle}});
            journal.key = Import::Journal::keyFor(contents.manifest);
            journal.stages.insert(single.id, QStringLiteral("check"));
            QVERIFY(journal.save(o.journalPath));
            Import::Here here;
            here.ids = {hash};
            o.check = when != QLatin1String("stopped");
            if (!o.check) { // the daemon lost as it is asked: the next run asks again
                m_daemon->answer = [this](const QString &method, const QJsonObject &params) {
                    m_down = m_down || method == QLatin1String("torrent_verify");
                    return m_down ? QJsonObject() : answer(method, params);
                };
                QVERIFY(!run(contents, Import::plan(contents, here, journal), o).complete);
                QCOMPARE(Import::Journal::load(o.journalPath).stages, journal.stages);
                m_down = false;
                m_daemon->answer = [this](const QString &method, const QJsonObject &params) {
                    return answer(method, params);
                };
                m_daemon->calls.clear();
            }
            outcome = run(contents, Import::plan(contents, here, journal), o);
        }
    }
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(methodsFor(hash).count(QStringLiteral("torrent_verify")),
             when == QLatin1String("polls") ? 2 : 1);
    QCOMPARE(outcome.started, 0);
    QVERIFY(!m_held.value(hash).running);
    QVERIFY(!QFile::exists(o.journalPath));
}

// ---- shapes (C62 XC1, XC2 b; #257) ------------------------------------------------------------

Import::Options TestTransmissionTorrentsImport::seeing(const QString &local) const
{
    Import::Options o = options();
    o.localPathFor = [local](const QString &path) {
        return path == QLatin1String("/remote/data") ? local : QString();
    };
    return o;
}

void TestTransmissionTorrentsImport::refusedNeverSent()
{
    const QByteArray v2 = v2Only("v2");
    const QByteArray repeats = hybrid("dup", {100000, 100000, 10}); // two pads of one size
    const TorrentRecord a = recordOfBytes(v2);
    const TorrentRecord b = recordOfBytes(repeats);
    const TorrentRecord single = recordOf(kSingle);
    m_raw.insert(a.id, v2);
    m_raw.insert(b.id, repeats);
    const TorrentsBackup::Contents contents =
        write({a, b, single}, {{single.id, kSingle}}, EngineKind::Qbittorrent);
    const LibraryCrossing::Shapes shapes = TorrentShapes::read(contents);
    QCOMPARE(shapes.size(), 3);

    const Import::Plan plan = Import::plan(contents, {}, {}, shapes);
    QCOMPARE(plan.cantAdd, QList<int>({0, 1}));
    QCOMPARE(plan.add, QList<int>({2}));
    QCOMPARE(plan.addBytes, single.size);
    QVERIFY(plan.pads.isEmpty());
    // Without the shapes the plan is as it was: all three sent.
    QCOMPARE(Import::plan(contents, {}).add, QList<int>({0, 1, 2}));

    const Import::Outcome outcome = run(contents, plan, options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.cantAdd, QStringList({a.name, b.name}));
    QCOMPARE(outcome.added, 1);
    QCOMPARE(callsOf(QStringLiteral("torrent_add")).size(), 1);
    QCOMPARE(m_held.keys(), QStringList({single.infohashV1}));
    // Never journalled: a later run plans them the same way, not as unfinished.
    const Import::Journal journal = Import::Journal::load(options().journalPath);
    QVERIFY(!journal.stages.contains(a.id));
    QVERIFY(!journal.stages.contains(b.id));
}

void TestTransmissionTorrentsImport::padsWrittenBeforeAdd()
{
    const QByteArray bytes = hybrid("hy", {20000, 50000, 70000});
    const TorrentRecord r = recordOfBytes(bytes);
    m_raw.insert(r.id, bytes);
    const TorrentsBackup::Contents contents = write({r}, {}, EngineKind::Qbittorrent);
    const LibraryCrossing::Shapes shapes = TorrentShapes::read(contents);
    const Import::Plan plan = Import::plan(contents, {}, {}, shapes);
    QCOMPARE(plan.pads.value(r.id), shapes.value(r.id).pads);

    const QString local = m_dir.filePath(QStringLiteral("seen"));
    const QString top = local + QStringLiteral("/hy");
    QVERIFY(QDir().mkpath(top));
    m_padsWatch = top;
    const Import::Outcome outcome = run(contents, plan, seeing(local));
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.padded, QStringList({r.name}));
    QVERIFY(outcome.shortHybrids.isEmpty());
    QCOMPARE(outcome.started, 1);
    // There before the add, each the size its .torrent says, all zeros.
    const QStringList want{"11920", "12768", "15536"};
    QCOMPARE(m_padsAtAdd, want);
    for (const TorrentFileEntry &pad : shapes.value(r.id).pads) {
        QFile in(top + QLatin1Char('/') + pad.path);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QCOMPARE(in.readAll(), QByteArray(int(pad.size), '\0'));
    }
    QVERIFY(m_held.value(r.infohashV1).running);
}

// BitComet's padding, a name and no `attr`: qBittorrent never wrote it either, and Transmission's
// check wants it as it does a hybrid's.
void TestTransmissionTorrentsImport::bitCometPaddingIsWrittenToo()
{
    const QByteArray pad("_____padding_file_0_if you see this file");
    const auto entry = [](const QByteArray &name, qint64 size) {
        return bencode::Value(
            bencode::Dict{{"length", bencode::Value(size)}, {"path", pathOf({name})}});
    };
    const bencode::Dict info{
        {"files",
         bencode::Value(bencode::List{entry("a.bin", 100), entry(pad, 16284), entry("b.bin", 50)})},
        {"name", bencode::Value(QByteArray("bc"))},
        {"piece length", bencode::Value(kPiece)},
        {"pieces", bencode::Value(QByteArray(2 * 20, 'p'))}};
    const QByteArray bytes =
        bencode::encode(bencode::Value(bencode::Dict{{"info", bencode::Value(info)}}));
    TorrentRecord r = recordOfBytes(bytes);
    r.priorities = {1, 0};
    m_raw.insert(r.id, bytes);
    const TorrentsBackup::Contents contents = write({r}, {}, EngineKind::Qbittorrent);
    const LibraryCrossing::Shapes shapes = TorrentShapes::read(contents);

    const QString local = m_dir.filePath(QStringLiteral("seen"));
    QVERIFY(QDir().mkpath(local + QStringLiteral("/bc")));
    const Import::Outcome outcome =
        run(contents, Import::plan(contents, {}, {}, shapes), seeing(local));
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.padded, QStringList({r.name}));
    QFile in(local + QStringLiteral("/bc/") + QString::fromUtf8(pad));
    QVERIFY(in.open(QIODevice::ReadOnly));
    QCOMPARE(in.readAll(), QByteArray(16284, '\0'));
    // b.bin is the one unticked: Transmission's third.
    const QJsonObject sent = callsOf(QStringLiteral("torrent_add")).constFirst().params;
    QCOMPARE(sent.value(QStringLiteral("files_unwanted")).toArray(), (QJsonArray{2}));
}

void TestTransmissionTorrentsImport::padConflictKeepsStopped()
{
    const QByteArray bytes = hybrid("hy", {20000, 50000, 70000});
    const TorrentRecord r = recordOfBytes(bytes);
    m_raw.insert(r.id, bytes);
    const TorrentsBackup::Contents contents = write({r}, {}, EngineKind::Qbittorrent);
    const Import::Plan plan = Import::plan(contents, {}, {}, TorrentShapes::read(contents));

    const QString local = m_dir.filePath(QStringLiteral("seen"));
    const QString top = local + QStringLiteral("/hy");
    QVERIFY(QDir().mkpath(top + QStringLiteral("/.pad")));
    QByteArray data(12768, '\0');
    data[100] = 'x';
    {
        QFile taken(top + QStringLiteral("/.pad/12768"));
        QVERIFY(taken.open(QIODevice::WriteOnly));
        taken.write(data);
    }
    const Import::Outcome outcome = run(contents, plan, seeing(local));
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.added, 1);
    QVERIFY(outcome.padded.isEmpty());
    QCOMPARE(outcome.shortHybrids, QStringList({r.name}));
    QCOMPARE(outcome.started, 0);
    QCOMPARE(outcome.leftStopped, 1);
    // Nothing written beside the file that was there, and that file left as it was.
    QCOMPARE(padsIn(top), QStringList({"12768"}));
    QFile in(top + QStringLiteral("/.pad/12768"));
    QVERIFY(in.open(QIODevice::ReadOnly));
    QCOMPARE(in.readAll(), data);
    // Complete as the fake daemon finds it, and still never started.
    QVERIFY(m_held.contains(r.infohashV1));
    QVERIFY(!m_held.value(r.infohashV1).running);
}

void TestTransmissionTorrentsImport::unseenHybridStaysShort()
{
    const QByteArray bytes = hybrid("hy", {20000, 50000});
    const TorrentRecord r = recordOfBytes(bytes);
    m_raw.insert(r.id, bytes);
    const TorrentsBackup::Contents contents = write({r}, {}, EngineKind::Qbittorrent);
    const Import::Plan plan = Import::plan(contents, {}, {}, TorrentShapes::read(contents));

    // No path map reaches the daemon's folder: nothing is written anywhere.
    const QString elsewhere = m_dir.filePath(QStringLiteral("elsewhere"));
    QVERIFY(QDir().mkpath(elsewhere + QStringLiteral("/hy")));
    const Import::Outcome outcome = run(contents, plan, options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.shortHybrids, QStringList({r.name}));
    QVERIFY(outcome.padded.isEmpty());
    QCOMPARE(outcome.started, 0);
    QVERIFY(!m_held.value(r.infohashV1).running);
    QVERIFY(padsIn(elsewhere + QStringLiteral("/hy")).isEmpty());

    // A folder seen here but not the torrent's top folder: the same.
    init();
    m_raw.insert(r.id, bytes);
    const Import::Outcome missing = run(contents, plan, seeing(elsewhere + QStringLiteral("/no")));
    QCOMPARE(missing.shortHybrids, QStringList({r.name}));
    QVERIFY(!QFileInfo::exists(elsewhere + QStringLiteral("/no")));

    // With no shapes passed, as before C62: added, started, nothing said.
    init();
    m_raw.insert(r.id, bytes);
    const Import::Outcome before = run(contents, Import::plan(contents, {}), options());
    QVERIFY(before.shortHybrids.isEmpty() && before.padded.isEmpty() && before.cantAdd.isEmpty());
    QCOMPARE(before.started, 1);
}

void TestTransmissionTorrentsImport::renamedTopFolderGetsThePads()
{
    const QByteArray bytes = hybrid("hy", {20000, 50000});
    TorrentRecord r = recordOfBytes(bytes);
    // The source renamed the top folder: the data is in Other/, as Transmission will be told.
    r.renamed = {{0, QStringLiteral("hy/0.bin"), QStringLiteral("Other/0.bin")},
                 {1, QStringLiteral("hy/1.bin"), QStringLiteral("Other/1.bin")}};
    m_raw.insert(r.id, bytes);
    const TorrentsBackup::Contents contents = write({r}, {}, EngineKind::Qbittorrent);
    const Import::Plan plan = Import::plan(contents, {}, {}, TorrentShapes::read(contents));

    const QString local = m_dir.filePath(QStringLiteral("seen"));
    QVERIFY(QDir().mkpath(local + QStringLiteral("/Other")));
    m_padsWatch = local + QStringLiteral("/Other");
    const Import::Outcome outcome = run(contents, plan, seeing(local));
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.padded, QStringList({r.name}));
    QCOMPARE(m_padsAtAdd, QStringList({"12768", "15536"}));
    QVERIFY(!QFileInfo::exists(local + QStringLiteral("/hy")));
    // The top folder renamed on the daemon, then checked and started.
    QCOMPARE(m_held.value(r.infohashV1).files,
             QStringList({"Other/0.bin", "Other/.pad/12768", "Other/1.bin", "Other/.pad/15536"}));
    QCOMPARE(methodsFor(r.infohashV1),
             QStringList({"torrent_rename_path", "torrent_verify", "torrent_start"}));
}

// ---- padding in the daemon's numbers (#383, #386) ---------------------------------------------

void TestTransmissionTorrentsImport::anOlderExportsPaddingRenamesNothing()
{
    const QByteArray bytes = hybrid("hy", {20000, 30000, 5000});
    TorrentRecord r = recordOfBytes(bytes);
    // What an older omaseed made of the daemon's list: each file "renamed" to the entry at its
    // place, and the padding with it.
    r.renamed = {{1, QStringLiteral("hy/1.bin"), QStringLiteral("hy/.pad/12768")},
                 {2, QStringLiteral("hy/2.bin"), QStringLiteral("hy/1.bin")}};
    m_raw.insert(r.id, bytes);
    TorrentsBackup::Contents contents = write({r}, {});
    Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QVERIFY(callsOf(QStringLiteral("torrent_rename_path")).isEmpty());
    QVERIFY(outcome.misplaced.isEmpty());
    QCOMPARE(outcome.started, 1);

    // A rename among them that is real: the names past the ones it holds are lost, so none is
    // guessed, and the result says so.
    init();
    m_raw.insert(r.id, bytes);
    r.renamed.prepend({0, QStringLiteral("hy/0.bin"), QStringLiteral("hy/first.bin")});
    contents = write({r}, {});
    outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY(callsOf(QStringLiteral("torrent_rename_path")).isEmpty());
    QCOMPARE(outcome.errors.size(), 1);
    QVERIFY2(outcome.errors.at(0).startsWith(QStringLiteral("hy: its files' names")),
             qPrintable(outcome.errors.at(0)));
}

void TestTransmissionTorrentsImport::prioritiesLandOnTheRealFiles()
{
    // 0.bin, .pad/12768, 1.bin, .pad/2768, 2.bin, .pad/11384 as Transmission numbers them.
    const QByteArray bytes = hybrid("hy", {20000, 30000, 5000});
    TorrentRecord r = recordOfBytes(bytes);
    r.priorities = {6, 0, 1};
    m_raw.insert(r.id, bytes);
    Import::Outcome outcome;
    const auto sent = [&] {
        const TorrentsBackup::Contents contents = write({r}, {}, EngineKind::Qbittorrent);
        outcome = run(contents, Import::plan(contents, {}), options());
        return m_held.value(r.infohashV1).params;
    };
    QJsonObject params = sent();
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    // A file's padding goes with it: 1.bin's holds its last piece, which would be fetched.
    QCOMPARE(ints(params.value(QStringLiteral("files_unwanted"))), QList<int>({2, 3}));
    QCOMPARE(ints(params.value(QStringLiteral("priority_high"))), QList<int>({0, 1}));

    // An older omaseed's export from a Transmission counted the padding: read as it was meant.
    init();
    m_raw.insert(r.id, bytes);
    r.priorities = {1, 1, 0, 1, 1, 1};
    params = sent();
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(ints(params.value(QStringLiteral("files_unwanted"))), QList<int>({2, 3}));
}

void TestTransmissionTorrentsImport::prioritiesThatFitNothingAreSaid()
{
    const QByteArray bytes = hybrid("hy", {20000, 30000, 5000});
    TorrentRecord r = recordOfBytes(bytes);
    r.priorities = {1, 0, 1, 0}; // neither 3 files nor 6 entries
    m_raw.insert(r.id, bytes);
    const TorrentsBackup::Contents contents = write({r}, {});
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QVERIFY(outcome.complete);
    QVERIFY(!m_held.value(r.infohashV1).params.contains(QStringLiteral("files_unwanted")));
    QCOMPARE(outcome.errors.size(), 1);
    QVERIFY2(outcome.errors.at(0).startsWith(QStringLiteral("hy: its file choices")),
             qPrintable(outcome.errors.at(0)));
}

void TestTransmissionTorrentsImport::aLinksNumbersAreTheRealFiles()
{
    TorrentRecord link = linkRecord();
    link.priorities = {1, 0};
    link.renamed = {{1, QStringLiteral("hy/1.bin"), QStringLiteral("hy/new.bin")}};
    const TorrentsBackup::Contents contents = write({link}, {});
    Import::Outcome outcome = run(contents, Import::plan(contents, {}), options());
    QCOMPARE(outcome.linksWaiting, 1);
    m_held[kLinkHash].metadata = true;
    m_held[kLinkHash].files = {"hy/0.bin", "hy/.pad/12768", "hy/1.bin", "hy/.pad/2768"};
    outcome = finishLinks(options());
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(m_held.value(kLinkHash).files,
             QStringList({"hy/0.bin", "hy/.pad/12768", "hy/new.bin", "hy/.pad/2768"}));
    QList<int> unwanted;
    for (const Call &call : callsOf(QStringLiteral("torrent_set")))
        unwanted += ints(call.params.value(QStringLiteral("files_unwanted")));
    QCOMPARE(unwanted, QList<int>({2, 3}));
}

// ---- C64: "Add .part to unfinished files" off during a crossing -----------------------------

void TestTransmissionTorrentsImport::partialNamesOffBeforeTheFirstAddAndBackAfterTheLastCheck()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    Import::Options o = options();
    o.keepNames = true;
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QCOMPARE(outcome.shortNamed, 1);
    QCOMPARE(outcome.started, 1);
    QCOMPARE(outcome.leftStopped, 1);
    // Off before the first add, held through each torrent's own check (C65), back on after
    // the last one.
    QCOMPARE(sessionAndAdds(),
             QStringList({"session_get",
                          "session_set false",
                          "add",
                          "add",
                          "verify",
                          "verify",
                          "session_get",
                          "session_set true"}));
    QCOMPARE(m_heldAtAdd, QList<bool>({true, true}));
    QCOMPARE(m_verifiedHeld, QList<bool>({true, true}));
    QVERIFY(!m_checkingAtPutBack);
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::untouchedWhenAlreadyOffOrNotAsked()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    Import::Options o = options();
    o.keepNames = true;
    // Already off: nothing to turn off, nothing to put back; the short one is still counted.
    Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY(outcome.complete);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::Untouched);
    QCOMPARE(outcome.shortNamed, 1);
    QVERIFY(callsOf(QStringLiteral("session_set")).isEmpty());
    QVERIFY(!m_partial);

    // On, and not asked: left on, and not even read.
    init();
    contents = crossing(&shortOne, &whole);
    m_partial = true;
    o.keepNames = false;
    outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY(outcome.complete);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::Untouched);
    QVERIFY(callsOf(QStringLiteral("session_set")).isEmpty());
    QVERIFY(
        !strings(
             callsOf(QStringLiteral("session_get")).at(0).params.value(QStringLiteral("fields")))
             .contains(QStringLiteral("rename_partial_files")));
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::leaveThemStoppedStillWaitsForTheChecks()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    m_checksOnAdd = 0;    // Transmission's own check of a paused add: over before a poll
    m_checksOnVerify = 3; // the check asked of each (C65), three polls long
    Import::Options o = options();
    o.keepNames = true;
    o.check = false;
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QCOMPARE(outcome.leftStopped, 2);
    QCOMPARE(outcome.started, 0);
    // Each was asked its check with the setting held off, and it went back on only once
    // those checks were over; nothing started.
    QCOMPARE(m_verifiedHeld, QList<bool>({true, true}));
    QVERIFY(!m_checkingAtPutBack);
    QVERIFY(callsOf(QStringLiteral("torrent_start")).isEmpty());
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::cancelledWhileCheckingLeavesItOffInTheJournal()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    m_checksOnAdd = 20;
    Import::Options o = options();
    o.keepNames = true;
    const Import::Outcome outcome =
        run(contents, Import::plan(contents, {}), o, [](Import &import, const QString &phase, int) {
            if (phase == QLatin1String("checking"))
                import.cancel();
        });
    QVERIFY(outcome.cancelled);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::StillOff);
    QVERIFY(!m_partial);
    QVERIFY(callsOf(QStringLiteral("session_set")).size() == 1);
    // The journal keeps it, for a later run or putBackPartialNames().
    QVERIFY(Import::holdsPartialNames(o.journalPath));
    QVERIFY(Import::Journal::load(o.journalPath).partialNamesOff.isValid());
}

void TestTransmissionTorrentsImport::cancelledAfterTheChecksPutsItBack()
{
    TorrentRecord shortOne = recordOf(kSingle);
    shortOne.progress = 0.5;
    m_leftOf.insert(shortOne.infohashV1, 500);
    const TorrentsBackup::Contents contents =
        write({shortOne}, {{shortOne.id, kSingle}}, EngineKind::Qbittorrent);
    m_partial = true;
    Import::Options o = options();
    o.keepNames = true;
    const Import::Outcome outcome = run(contents,
                                        Import::plan(contents, {}),
                                        o,
                                        [](Import &import, const QString &phase, int done) {
                                            if (phase == QLatin1String("checking") && done == 1)
                                                import.cancel();
                                        });
    QVERIFY(outcome.cancelled);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QVERIFY(m_partial);
    QVERIFY(!m_checkingAtPutBack);
    QVERIFY(!Import::holdsPartialNames(o.journalPath));
}

void TestTransmissionTorrentsImport::aResumedRunKeepsTheJournalsWas()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    Import::Options o = options();
    o.keepNames = true;
    // An earlier run turned it off and was cut off; the daemon says off now.
    const QDateTime at(QDate(2026, 12, 1), QTime(9, 30), QTimeZone::UTC);
    Import::Journal journal{Import::Journal::keyFor(contents.manifest), {}};
    journal.partialNamesOff = at;
    QVERIFY(journal.save(o.journalPath));
    QVERIFY(Import::holdsPartialNames(o.journalPath));
    QCOMPARE(Import::Journal::load(o.journalPath).partialNamesOff, at);
    QDateTime during;
    const Import::Outcome outcome =
        run(contents,
            Import::plan(contents, {}, journal),
            o,
            [&during, &o](Import &, const QString &phase, int) {
                if (phase == QLatin1String("adding") && !during.isValid())
                    during = Import::Journal::load(o.journalPath).partialNamesOff;
            });
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(during, at);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QCOMPARE(
        sessionAndAdds(),
        QStringList(
            {"session_get", "add", "add", "verify", "verify", "session_get", "session_set true"}));
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::turnedOnMeanwhileIsLeftAndSaid()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    Import::Options o = options();
    o.keepNames = true;
    const Import::Outcome outcome =
        run(contents, Import::plan(contents, {}), o, [this](Import &, const QString &phase, int) {
            if (phase == QLatin1String("checking"))
                m_partial = true; // someone, in Settings
        });
    QVERIFY(outcome.complete);
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::ChangedMeanwhile);
    QCOMPARE(outcome.shortNamed, 1);
    QCOMPARE(callsOf(QStringLiteral("session_set")).size(), 1); // only the turn off
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::aRefusedSessionSetGoesOn()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    m_refusePartial = true;
    Import::Options o = options();
    o.keepNames = true;
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}), o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::NotTurnedOff);
    QVERIFY(!outcome.partialNamesWhy.isEmpty());
    QCOMPARE(outcome.added, 2);
    QCOMPARE(outcome.shortNamed, 1);
    QCOMPARE(m_heldAtAdd, QList<bool>({false, false}));
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

// #393: cut off with the session_set on its way, the setting stayed off for good and nothing said
// so.
void TestTransmissionTorrentsImport::theHoldIsSaidBeforeItIsSent_data()
{
    QTest::addColumn<bool>("stopped");
    QTest::newRow("stopped") << true;
    QTest::newRow("the answer lost") << false;
}

void TestTransmissionTorrentsImport::theHoldIsSaidBeforeItIsSent()
{
    QFETCH(bool, stopped);
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    Import::Options o = options();
    o.keepNames = true;
    bool held = false;
    Import import(m_engine.get());
    QSignalSpy finished(&import, &Import::finished);
    m_daemon->answer = [&](const QString &method, const QJsonObject &params) {
        const QJsonObject said = answer(method, params);
        if (method == QLatin1String("session_set") && !m_partial) {
            held = Import::holdsPartialNames(o.journalPath);
            if (stopped)
                import.cancel();
            else
                m_down = true;
        }
        return said;
    };
    import.start(contents, Import::plan(contents, {}), o);
    QVERIFY(finished.count() == 1 || finished.wait(20000));
    QVERIFY(held); // killed here, the next look would still know
    QCOMPARE(finished.at(0).at(0).value<Import::Outcome>().added, 0);
    if (stopped) {
        QVERIFY(m_partial);
        QVERIFY(!QFile::exists(o.journalPath));
        return;
    }
    QVERIFY(!m_partial);
    QVERIFY(Import::holdsPartialNames(o.journalPath));
    m_down = false;
    const std::optional<Import::Outcome> said = putBackLater(o.journalPath);
    QVERIFY(said.has_value());
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

// The journal says it before it is sent, so it may never have got there: the daemon's word counts.
void TestTransmissionTorrentsImport::aHoldNeverTakenIsSentAgain()
{
    TorrentRecord shortOne;
    TorrentRecord whole;
    const TorrentsBackup::Contents contents = crossing(&shortOne, &whole);
    m_partial = true;
    Import::Options o = options();
    o.keepNames = true;
    Import::Journal journal{Import::Journal::keyFor(contents.manifest), {}};
    journal.partialNamesOff = QDateTime::currentDateTimeUtc();
    QVERIFY(journal.save(o.journalPath));
    const Import::Outcome outcome = run(contents, Import::plan(contents, {}, journal), o);
    QVERIFY2(outcome.complete && outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
    QCOMPARE(outcome.partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QCOMPARE(sessionAndAdds().value(1), QStringLiteral("session_set false"));
    QVERIFY(m_partial);
    QVERIFY(!QFile::exists(o.journalPath));
}

void TestTransmissionTorrentsImport::putBackLaterOnceNothingChecks()
{
    const QString path = options().journalPath;
    // Nothing held: nothing said.
    QVERIFY(!putBackLater(path).has_value());
    QVERIFY(m_daemon->calls.isEmpty());

    // Held off by a run cut off while something was checking, and one still is.
    Import::Journal journal{QStringLiteral("some export"), {}};
    journal.partialNamesOff = QDateTime::currentDateTimeUtc();
    QVERIFY(journal.save(path)); // the hold alone keeps the file
    QVERIFY(QFile::exists(path));
    Held checking;
    checking.name = QStringLiteral("checking");
    checking.checks = 1;
    m_held.insert(kLinkHash, checking);
    m_order.append(kLinkHash);
    std::optional<Import::Outcome> said = putBackLater(path);
    QVERIFY(said.has_value());
    QCOMPARE(said->partialNames, TorrentsImportPlan::PartialNames::StillOff);
    QVERIFY(!m_partial);
    QVERIFY(Import::holdsPartialNames(path));

    // Its check is over: on again, and the journal lets it go.
    said = putBackLater(path);
    QVERIFY(said.has_value());
    QCOMPARE(said->partialNames, TorrentsImportPlan::PartialNames::OffAndBack);
    QVERIFY(m_partial);
    QVERIFY(!m_checkingAtPutBack);
    QVERIFY(!QFile::exists(path));
}

QTEST_GUILESS_MAIN(TestTransmissionTorrentsImport)
#include "tst_transmissiontorrentsimport.moc"
