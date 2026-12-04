// T4.2 — the add flow of App (spec v2 §3 Fig. 5 and Fig. 10).
//
// Four things are checked here: that `parseAddable` reads a magnet, a `.torrent` fixture and
// an http URL into the map the add sheet draws; that `findDuplicate` recognises an infohash
// the library already holds (the demo library stands in for one); that a real add of a
// `.torrent` reaches the :8081 playground with its category, tags and save path; and that a
// magnet added stopped turns up stopped. The two live cases are skipped when the playground
// is not answering, and both clean up after themselves — nothing here ever touches :8080.

#include "QbtFeed.hpp"
#include "QbtWire.hpp"
#include "core/AddFilesModel.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentFilesModel.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/App.hpp"

#include "LiveServer.hpp"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <functional>

#ifndef OMASEED_FIXTURES_DIR
#error "OMASEED_FIXTURES_DIR must be defined by CMake"
#endif

using namespace omaseed::core;
using omaseed::app::App;

namespace {

/// The `.torrent` both live cases add. Its infohash is the manifest's.
const char *kFixtureFile = "single_file_v1.torrent";
const char *kFixtureHash = "857ddb9df19f876e5a5e3f5b9c4f3991cbce1b04";
const char *kFixtureName = "Single.bin";

/// A magnet nobody seeds, for the "add stopped" case. Its own hash, so the two live cases
/// never collide with each other or with tst_syncengine_live's fixture.
const char *kMagnetHash = "0102030405060708090a0b0c0d0e0f1011121315";

/// docs/11 D1: the eight-file tree the file picker is tested with. Sintel/ (ids 3 and 4) is
/// skipped and README.txt (id 7) raised to maximal before the add.
const char *kTreeFile = "open_movies_v1.torrent";
const char *kTreeHash = "429d28a2cdae51f937735430e0a88cec3ee76cbc";
const char *kTreeRename = "omaseed-d1 renamed";

/// The category, tag and save path the live add names. Created and removed by the test.
#define kCategory "omaseed-t42"
#define kTag "omaseed-add"
#define kSavePath "/tmp/omaseed-t42"

QUrl playgroundUrl()
{
    return LiveServer::playground();
}

bool answers(const QUrl &url)
{
    QTcpSocket socket;
    socket.connectToHost(url.host(), quint16(url.port(80)));
    return socket.waitForConnected(2000);
}

bool waitFor(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return predicate();
}

template<class T>
Result<T> await(QObject *context, Reply<T> *reply, int timeoutMs = 20000)
{
    Result<T> result{ApiError(ApiError::Kind::Unknown, QStringLiteral("never finished"))};
    QEventLoop loop;
    reply->then(context, [&](const Result<T> &finished) {
        result = finished;
        loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, [&loop]() { loop.quit(); });
    loop.exec();
    return result;
}

/// Whether `torrents/info` says this one is stopped. 5.x says "stoppedDL"/"stoppedUP", 4.x
/// "pausedDL"/"pausedUP"; a just-added torrent is "checkingResumeData" for a moment first.
bool isStopped(const QJsonObject &info)
{
    const QString state = info.value(QStringLiteral("state")).toString();
    return state.startsWith(QStringLiteral("stopped"), Qt::CaseInsensitive) ||
           state.startsWith(QStringLiteral("paused"), Qt::CaseInsensitive);
}

/// Whether `torrents/info` says this one was started. Not merely "not stopped": a torrent
/// added stopped is "checkingResumeData" first, which is neither, and a check that took that
/// for started read the file priorities while the app was still sending them (#151).
bool isStarted(const QJsonObject &info)
{
    const QString state = info.value(QStringLiteral("state")).toString();
    return !state.isEmpty() && !isStopped(info) && state != QLatin1String("checkingResumeData");
}

/// Every OMASEED_* key App reads, cleared so a developer's own shell cannot change a test.
void clearServerEnvironment()
{
    for (const char *name : {"OMASEED_SERVER_URL",
                             "OMASEED_SERVER_NAME",
                             "OMASEED_API_KEY",
                             "OMASEED_USERNAME",
                             "OMASEED_PASSWORD",
                             "OMASEED_DEMO_ADD"})
        qunsetenv(name);
}

} // namespace

class TestAppAdd : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void parsesAMagnet();
    void parsesAnHttpUrl();
    void refusesNonsense();
    void handsOverAFileUriAsAPath();
    void parsesATorrentFileOffTheMainThread();
    void findsADuplicateInTheLibrary();
    void findsNoDuplicateForAnUnknownHash();
    void loadsATorrentsFilesForThePicker();
    void marksAProgramInsideAFilm();
    void guessesACategoryFromTheTrackers();
    void demoTorrentOpensThePicker();

    void addsATorrentFileWithItsOptions();
    void addsAMagnetStopped();
    void addsWithFileChoicesRenameAndLimits();
    void splitsSeveralSources();
    void addsABatchInOneRequest();

private:
    /// The one `torrents/info` entry for `hash`, or an empty object.
    QJsonObject infoFor(QbtClient &client, const QString &hash);
    void deleteFixtures();

    QUrl m_url;
    bool m_live = false;
    /// The server store must never be the developer's own: every case runs against an empty
    /// config directory, so App can only ever find the server this test puts in the
    /// environment. Nothing here can reach :8080.
    QTemporaryDir m_config;
    QByteArray m_savedConfigHome;
};

void TestAppAdd::initTestCase()
{
    m_url = playgroundUrl();
    m_live = m_url.isValid() && answers(m_url);
}

void TestAppAdd::init()
{
    QVERIFY(m_config.isValid());
    m_savedConfigHome = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    clearServerEnvironment();
}

void TestAppAdd::cleanup()
{
    // OMASEED_TEST_KEEP=1 leaves what a case added on the playground, to look at it with curl
    // afterwards; the next run's deleteFixtures() clears it.
    if (m_live && qEnvironmentVariableIsEmpty("OMASEED_TEST_KEEP"))
        deleteFixtures();
    clearServerEnvironment();
    if (m_savedConfigHome.isEmpty())
        qunsetenv("XDG_CONFIG_HOME");
    else
        qputenv("XDG_CONFIG_HOME", m_savedConfigHome);
}

// #40: the add sheet's paste of several. One per line, side by side, and glued together the
// way a single-line field leaves them.
void TestAppAdd::splitsSeveralSources()
{
    App app;
    const QString a =
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=a").arg(QString(40, QLatin1Char('a')));
    const QString b =
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=b").arg(QString(40, QLatin1Char('b')));
    const QString url = QStringLiteral("https://example.org/c.torrent");
    QCOMPARE(app.splitAddables(a + QLatin1Char('\n') + b + QLatin1Char('\n') + url),
             (QStringList{a, b, url}));
    QCOMPARE(app.splitAddables(a + QLatin1Char(' ') + url), (QStringList{a, url}));
    QCOMPARE(app.splitAddables(a + b), (QStringList{a, b}));
    QCOMPARE(app.splitAddables(a), (QStringList{a}));
    QVERIFY(app.splitAddables(QStringLiteral("not a link")).isEmpty());
}

// #40: two sources, a `.torrent` and a magnet, in one torrents/add with one set of options.
void TestAppAdd::addsABatchInOneRequest()
{
    if (!m_live)
        QSKIP("the :8081 playground is not answering: scripts/dev/test-server.sh start");

    deleteFixtures();
    qputenv("OMASEED_SERVER_URL", m_url.toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("playground"));

    App app;
    app.start();
    QVERIFY(app.hasServer());

    QSignalSpy parsed(&app, &App::addableParsed);
    app.parseAddable(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(kFixtureFile));
    QVERIFY(parsed.wait(10000));
    const QVariantMap file = parsed.first().first().toMap();
    const QVariantMap magnet =
        app.parseAddable(QStringLiteral("magnet:?xt=urn:btih:%1&dn=omaseed-t42-magnet")
                             .arg(QString::fromLatin1(kMagnetHash)));
    QVERIFY(file.value(QStringLiteral("valid")).toBool());
    QVERIFY(magnet.value(QStringLiteral("valid")).toBool());

    const QVariantMap request{
        {QStringLiteral("items"), QVariantList{file, magnet}},
        {QStringLiteral("tags"), QStringList{QStringLiteral(kTag)}},
        {QStringLiteral("stopped"), true},
    };
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(20000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(finished.first().at(2).toString(), QString::fromLatin1(kFixtureHash));

    QbtClient probe;
    probe.setBaseUrl(m_url);
    for (const char *hash : {kFixtureHash, kMagnetHash}) {
        QJsonObject info;
        QVERIFY2(waitFor(
                     [&]() {
                         info = infoFor(probe, QString::fromLatin1(hash));
                         return isStopped(info);
                     },
                     15000),
                 hash);
        QCOMPARE(info.value(QStringLiteral("tags")).toString(), QStringLiteral(kTag));
    }

    app.engine()->stop();
    deleteFixtures();
    await(this, probe.torrentsDeleteTags(QStringList{QStringLiteral(kTag)}));
}

void TestAppAdd::deleteFixtures()
{
    QbtClient client;
    client.setBaseUrl(m_url);
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("hashes"),
                      QStringLiteral("%1|%2|%3")
                          .arg(QString::fromLatin1(kFixtureHash),
                               QString::fromLatin1(kMagnetHash),
                               QString::fromLatin1(kTreeHash)));
    form.addQueryItem(QStringLiteral("deleteFiles"), QStringLiteral("true"));
    await(this, client.post(QStringLiteral("torrents/delete"), form));
}

QJsonObject TestAppAdd::infoFor(QbtClient &client, const QString &hash)
{
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("hashes"), hash);
    const Result<QByteArray> result =
        await(this, client.get(QStringLiteral("torrents/info"), query));
    if (result.isError())
        return QJsonObject();
    const QJsonArray rows = QJsonDocument::fromJson(result.value()).array();
    return rows.isEmpty() ? QJsonObject() : rows.first().toObject();
}

// ---- local parsing ----------------------------------------------------------------------

void TestAppAdd::parsesAMagnet()
{
    App app;
    const QVariantMap map = app.parseAddable(
        QStringLiteral("magnet:?xt=urn:btih:9a4f6c1e2b3d4f50617283940a1b2c3d4e5f6071"
                       "&dn=Fedora-Workstation-Live-44-1.6.x86_64.iso"
                       "&xl=2512345678"));

    QCOMPARE(map.value(QStringLiteral("kind")).toString(), QStringLiteral("magnet"));
    QVERIFY(map.value(QStringLiteral("valid")).toBool());
    QVERIFY(!map.value(QStringLiteral("pending")).toBool());
    QCOMPARE(map.value(QStringLiteral("name")).toString(),
             QStringLiteral("Fedora-Workstation-Live-44-1.6.x86_64.iso"));
    QCOMPARE(map.value(QStringLiteral("infoHashV1")).toString(),
             QStringLiteral("9a4f6c1e2b3d4f50617283940a1b2c3d4e5f6071"));
    // Fig. 5's subtitle: "… · 2.34 GB · from clipboard".
    QCOMPARE(map.value(QStringLiteral("sizeText")).toString(), QStringLiteral("2.34 GB"));
}

void TestAppAdd::parsesAnHttpUrl()
{
    App app;
    const QVariantMap map = app.parseAddable(
        QStringLiteral("https://example.org/iso/archlinux-2026.09.01-x86_64.iso.torrent"));

    QCOMPARE(map.value(QStringLiteral("kind")).toString(), QStringLiteral("url"));
    QVERIFY(map.value(QStringLiteral("valid")).toBool());
    // Nothing is parsed for a URL — the name is the last path segment, and there is no hash,
    // so the duplicate test cannot run for one.
    QCOMPARE(map.value(QStringLiteral("name")).toString(),
             QStringLiteral("archlinux-2026.09.01-x86_64.iso.torrent"));
    QVERIFY(map.value(QStringLiteral("infoHashV1")).toString().isEmpty());
}

void TestAppAdd::refusesNonsense()
{
    App app;
    const QVariantMap map = app.parseAddable(QStringLiteral("not a link at all"));
    QCOMPARE(map.value(QStringLiteral("kind")).toString(), QStringLiteral("none"));
    QVERIFY(!map.value(QStringLiteral("valid")).toBool());
    QVERIFY(!map.value(QStringLiteral("error")).toString().isEmpty());
}

// A file manager opens a .torrent with a percent-encoded file:// URI; the sheet's field gets
// the path a person reads, and a magnet passes through untouched.
void TestAppAdd::handsOverAFileUriAsAPath()
{
    App app;
    QSignalSpy handed(&app, &App::addUrisRequested);
    const QString magnet =
        QStringLiteral("magnet:?xt=urn:btih:9a4f6c1e2b3d4f50617283940a1b2c3d4e5f6071");
    app.openUris(
        {QStringLiteral(
             "file:///home/sbx/Downloads/Field%20Recordings%20Vol.%203%20%5BFLAC%5D.torrent"),
         magnet});
    QCOMPARE(handed.count(), 1);
    QCOMPARE(
        handed.at(0).at(0).toStringList(),
        QStringList({QStringLiteral("/home/sbx/Downloads/Field Recordings Vol. 3 [FLAC].torrent"),
                     magnet}));
}

void TestAppAdd::parsesATorrentFileOffTheMainThread()
{
    App app;
    QSignalSpy parsed(&app, &App::addableParsed);

    const QString path =
        QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(kFixtureFile);
    const QVariantMap first = app.parseAddable(path);

    QCOMPARE(first.value(QStringLiteral("kind")).toString(), QStringLiteral("file"));
    QVERIFY2(first.value(QStringLiteral("pending")).toBool(),
             "the SHA-1 is computed on a worker thread, so the first answer is only a promise");
    QVERIFY(!first.value(QStringLiteral("valid")).toBool());

    QVERIFY(parsed.wait(10000));
    const QVariantMap map = parsed.first().first().toMap();
    QCOMPARE(map.value(QStringLiteral("token")).toString(),
             first.value(QStringLiteral("token")).toString());
    QVERIFY(map.value(QStringLiteral("valid")).toBool());
    QVERIFY(!map.value(QStringLiteral("pending")).toBool());
    QCOMPARE(map.value(QStringLiteral("name")).toString(), QString::fromLatin1(kFixtureName));
    QCOMPARE(map.value(QStringLiteral("infoHashV1")).toString(), QString::fromLatin1(kFixtureHash));
    QCOMPARE(map.value(QStringLiteral("sizeText")).toString(), QStringLiteral("49 KB"));
}

void TestAppAdd::loadsATorrentsFilesForThePicker()
{
    App app;
    QSignalSpy parsed(&app, &App::addableParsed);
    app.parseAddable(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(kTreeFile));
    QVERIFY(parsed.wait(10000));
    const QVariantMap map = parsed.first().first().toMap();
    QVERIFY(map.value(QStringLiteral("valid")).toBool());
    QCOMPARE(map.value(QStringLiteral("fileCount")).toInt(), 8);

    app.loadAddFiles(map.value(QStringLiteral("token")).toString());
    QCOMPARE(app.addFiles()->fileCount(), 8);
    QVERIFY(!app.addFiles()->isCustomised());

    // A token that names nothing (a magnet has none) empties the picker.
    app.loadAddFiles(QString());
    QCOMPARE(app.addFiles()->fileCount(), 0);
}

namespace {

/// Bencodes a multi-file `.torrent` named `name` of `files` (path segments, size), with
/// invented pieces: nothing to download, only its file list to read.
QByteArray programTorrentBytes(const QByteArray &name,
                               const QList<std::pair<QList<QByteArray>, qint64>> &files)
{
    const auto str = [](const QByteArray &text) {
        return QByteArray::number(text.size()) + ':' + text;
    };
    QByteArray list = "l";
    qint64 total = 0;
    for (const auto &[path, size] : files) {
        list += "d6:lengthi" + QByteArray::number(size) + "e4:pathl";
        for (const QByteArray &segment : path)
            list += str(segment);
        list += "ee";
        total += size;
    }
    list += 'e';
    const qint64 pieces = (total + 262143) / 262144;
    return "d4:infod5:files" + list + str("name") + str(name) + "12:piece lengthi262144e" +
           str("pieces") + str(QByteArray(int(20 * pieces), 'p')) + "ee";
}

} // namespace

// DECISIONS C57 AX6–AX8: on qBittorrent the add window's category is guessed from the library's
// torrents on the source's tracker hosts, fed here as a sync would feed them.
void TestAppAdd::guessesACategoryFromTheTrackers()
{
    App app; // qBittorrent's features until a server says otherwise
    QVERIFY(app.featuresMap().value(QStringLiteral("categories")).toBool());
    const QString films = QStringLiteral("udp://tracker.films.example:1337/announce");
    const QString filmsHttp = QStringLiteral("http://tracker.films.example/announce");
    const QString open = QStringLiteral("udp://tracker.open.example:6969/announce");
    const auto hash = [](char c) { return QString(40, QLatin1Char(c)); };
    const auto torrent = [](const char *category) {
        return QJsonObject{{QStringLiteral("name"), QStringLiteral("t")},
                           {QStringLiteral("category"), QString::fromLatin1(category)}};
    };
    qbtfeed::full(
        *app.categories(),
        QJsonObject{{QStringLiteral("films"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("films")},
                                 {QStringLiteral("savePath"), QStringLiteral("/srv/films")}}},
                    {QStringLiteral("series"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("series")},
                                 {QStringLiteral("savePath"), QString()}}}});
    qbtfeed::full(*app.torrents(),
                  QJsonObject{{hash('a'), torrent("films")},
                              {hash('b'), torrent("films")},
                              {hash('c'), torrent("films")},
                              {hash('d'), torrent("")},
                              {hash('e'), torrent("series")}});
    // `a` announces over http and udp: one torrent. `e` is on another tracker.
    qbtfeed::full(*app.engine()->trackers(),
                  QJsonObject{{films, QJsonArray{hash('a'), hash('b'), hash('d')}},
                              {filmsHttp, QJsonArray{hash('a'), hash('c')}},
                              {open, QJsonArray{hash('e')}},
                              {QStringLiteral("** [DHT] **"),
                               QJsonArray{hash('a'), hash('b'), hash('c'), hash('d'), hash('e')}}});

    const QVariantMap guess = app.guessCategory({films}, hash('z'));
    QCOMPARE(guess.value(QStringLiteral("category")).toString(), QStringLiteral("films"));
    QCOMPARE(guess.value(QStringLiteral("matching")).toInt(), 3);
    QCOMPARE(guess.value(QStringLiteral("total")).toInt(), 4);
    QCOMPARE(guess.value(QStringLiteral("host")).toString(),
             QStringLiteral("tracker.films.example"));
    QCOMPARE(guess.value(QStringLiteral("labelled")).toBool(), false);
    QCOMPARE(
        guess.value(QStringLiteral("text")).toString(),
        QStringLiteral("guessed: 3 of your 4 torrents from tracker.films.example are in films"));

    // The source itself is not counted; a bare hash and the pseudo-trackers guess nothing.
    QVERIFY(app.guessCategory({films}, hash('a')).isEmpty());
    QVERIFY(app.guessCategory({}, hash('z')).isEmpty());
    QVERIFY(app.guessCategory({QStringLiteral("** [DHT] **")}, hash('z')).isEmpty());
    QVERIFY(app.guessCategory({open}, hash('z')).isEmpty()); // one series: under 3

    // A category the server no longer has is no guess.
    qbtfeed::full(*app.categories(),
                  QJsonObject{{QStringLiteral("series"),
                               QJsonObject{{QStringLiteral("name"), QStringLiteral("series")},
                                           {QStringLiteral("savePath"), QString()}}}});
    QVERIFY(app.guessCategory({films}, hash('z')).isEmpty());
}

// DECISIONS C57 AX4, AX11: a .torrent's map says whether the program check would speak, and
// the program stays at normal priority until the person skips it.
void TestAppAdd::marksAProgramInsideAFilm()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto write = [&dir](const QString &fileName, const QByteArray &bytes) {
        QFile file(dir.filePath(fileName));
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()
                   ? file.fileName()
                   : QString();
    };
    const QString film = write(QStringLiteral("film.torrent"),
                               programTorrentBytes("Night Train (1959)",
                                                   {{{"Night Train (1959).mkv"}, 2000000},
                                                    {{"Codec", "codec_pack.exe"}, 1400000}}));
    // A program in a program's torrent (an app) is what the torrent is: no mark.
    const QString tool =
        write(QStringLiteral("tool.torrent"),
              programTorrentBytes("Tool", {{{"setup.exe"}, 3000000}, {{"readme.txt"}, 1000}}));
    QVERIFY(!film.isEmpty() && !tool.isEmpty());

    App app;
    QSignalSpy parsed(&app, &App::addableParsed);
    app.parseAddable(tool);
    QVERIFY(parsed.wait(10000));
    QVERIFY(parsed.first().first().toMap().value(QStringLiteral("valid")).toBool());
    QCOMPARE(parsed.first().first().toMap().value(QStringLiteral("programInside")).toBool(), false);

    parsed.clear();
    app.parseAddable(film);
    QVERIFY(parsed.wait(10000));
    const QVariantMap map = parsed.first().first().toMap();
    QVERIFY(map.value(QStringLiteral("valid")).toBool());
    QCOMPARE(map.value(QStringLiteral("programInside")).toBool(), true);

    // AX4: loaded, nothing is unticked; the add sends no choices, so all download at normal.
    app.loadAddFiles(map.value(QStringLiteral("token")).toString());
    AddFilesModel *files = app.addFiles();
    QCOMPARE(files->fileCount(), 2);
    QCOMPARE(files->wantedCount(), 2);
    QVERIFY(!files->isCustomised());
    QVERIFY(files->tree()->programCheck().value(QStringLiteral("speaks")).toBool());
    // Skipped, the program goes at priority 0 and the film stays at normal.
    files->toggleKindWanted(QStringLiteral("programs"));
    QVERIFY(files->isCustomised());
    QCOMPARE(files->priorityList(), (QVariantList{1, 0}));
    QVERIFY(files->tree()->programCheck().value(QStringLiteral("skipped")).toBool());
}

void TestAppAdd::demoTorrentOpensThePicker()
{
    App app;
    QVERIFY(app.demoAddText().isEmpty());
    app.startDemo(16);
    qputenv("OMASEED_DEMO_ADD", QByteArrayLiteral("torrent"));
    const QString path = app.demoAddText();
    QVERIFY(path.endsWith(QStringLiteral(".torrent")));

    QSignalSpy parsed(&app, &App::addableParsed);
    const QVariantMap first = app.parseAddable(path);
    QCOMPARE(first.value(QStringLiteral("kind")).toString(), QStringLiteral("file"));
    QVERIFY(parsed.wait(10000));
    const QVariantMap map = parsed.first().first().toMap();
    QVERIFY2(map.value(QStringLiteral("valid")).toBool(),
             qPrintable(map.value(QStringLiteral("error")).toString()));
    QCOMPARE(map.value(QStringLiteral("name")).toString(), QStringLiteral("Blender Open Movies"));
    QCOMPARE(map.value(QStringLiteral("fileCount")).toInt(), 8);
}

// ---- Fig. 10 ------------------------------------------------------------------------------

void TestAppAdd::findsADuplicateInTheLibrary()
{
    App app;
    app.startDemo(16);
    QCOMPARE(app.torrents()->count(), 16);

    const QString known =
        app.torrents()->data(app.torrents()->index(0), TorrentModel::HashRole).toString();
    QVERIFY(!known.isEmpty());

    const QVariantMap row = app.findDuplicate(known, QString());
    QCOMPARE(row.value(QStringLiteral("hash")).toString(), known);
    QVERIFY(!row.value(QStringLiteral("name")).toString().isEmpty());
    // Fig. 10's body reads "<state> since <added>".
    QVERIFY(!row.value(QStringLiteral("stateText")).toString().isEmpty());
    QVERIFY(!row.value(QStringLiteral("addedOnText")).toString().isEmpty());

    // The same hash in capitals is the same torrent.
    QCOMPARE(app.findDuplicate(known.toUpper(), QString()).value(QStringLiteral("hash")).toString(),
             known);
}

void TestAppAdd::findsNoDuplicateForAnUnknownHash()
{
    App app;
    app.startDemo(16);
    QVERIFY(app.findDuplicate(QString::fromLatin1(kFixtureHash), QString()).isEmpty());
    QVERIFY(app.findDuplicate(QString(), QString()).isEmpty());
}

// ---- live, against the :8081 playground ---------------------------------------------------

void TestAppAdd::addsATorrentFileWithItsOptions()
{
    if (!m_live)
        QSKIP("the :8081 playground is not answering: scripts/dev/test-server.sh start");

    deleteFixtures(); // a leftover from an interrupted run must not confuse us

    QbtClient probe;
    probe.setBaseUrl(m_url);
    // The server keeps a category's save path, so it has to exist before the add names it.
    await(this, probe.torrentsCreateCategory(QStringLiteral(kCategory), QStringLiteral(kSavePath)));

    qputenv("OMASEED_SERVER_URL", m_url.toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("playground"));

    App app;
    app.start();
    QVERIFY(app.hasServer());

    // The sheet's payload: the parse map plus the rows of Fig. 5.
    QSignalSpy parsed(&app, &App::addableParsed);
    const QString path =
        QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(kFixtureFile);
    QVariantMap request = app.parseAddable(path);
    QVERIFY(parsed.wait(10000));
    request = parsed.first().first().toMap();
    QVERIFY(request.value(QStringLiteral("valid")).toBool());

    request.insert(QStringLiteral("category"), QStringLiteral(kCategory));
    request.insert(QStringLiteral("tags"), QStringList{QStringLiteral(kTag)});
    request.insert(QStringLiteral("savePath"), QStringLiteral(kSavePath));
    request.insert(QStringLiteral("autoTMM"), false);
    request.insert(QStringLiteral("stopped"), true);
    request.insert(QStringLiteral("upLimitKb"), 500);
    request.insert(QStringLiteral("sequentialDownload"), true);
    request.insert(QStringLiteral("contentLayout"), QStringLiteral("Original"));

    QSignalSpy finished(&app, &App::addFinished);
    // A successful add also moves the table's cursor once the new hash turns up in a sync,
    // without raising the main window: an add from the add window leaves it where it is (C35
    // W1, #220), so the landing is not a "show".
    QSignalSpy shown(&app, &App::addLanded);
    QSignalSpy raised(&app, &App::showTorrentRequested);
    app.addTorrent(request);
    QVERIFY(finished.wait(20000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(finished.first().at(2).toString(), QString::fromLatin1(kFixtureHash));

    QJsonObject info;
    QVERIFY2(waitFor(
                 [&]() {
                     info = infoFor(probe, QString::fromLatin1(kFixtureHash));
                     return !info.isEmpty();
                 },
                 15000),
             "the added torrent never turned up in torrents/info");

    QCOMPARE(info.value(QStringLiteral("name")).toString(), QString::fromLatin1(kFixtureName));
    QCOMPARE(info.value(QStringLiteral("category")).toString(), QStringLiteral(kCategory));
    QCOMPARE(info.value(QStringLiteral("tags")).toString(), QStringLiteral(kTag));
    QVERIFY2(
        info.value(QStringLiteral("save_path")).toString().contains(QStringLiteral("omaseed-t42")),
        qPrintable(info.value(QStringLiteral("save_path")).toString()));
    QCOMPARE(info.value(QStringLiteral("up_limit")).toInt(), 500 * 1024);
    QVERIFY(info.value(QStringLiteral("seq_dl")).toBool());
    // A just-added torrent spends a moment in "checkingResumeData" before it settles.
    QVERIFY2(waitFor(
                 [&]() {
                     info = infoFor(probe, QString::fromLatin1(kFixtureHash));
                     return isStopped(info);
                 },
                 15000),
             qPrintable(info.value(QStringLiteral("state")).toString()));

    QVERIFY2(waitFor([&shown]() { return shown.count() > 0; }, 15000),
             "the add never asked the table to show the new torrent");
    QCOMPARE(shown.first().first().toString(), QString::fromLatin1(kFixtureHash));
    QCOMPARE(raised.count(), 0);

    app.engine()->stop();
    await(this, probe.torrentsRemoveCategories(QStringList{QStringLiteral(kCategory)}));
    await(this, probe.torrentsDeleteTags(QStringList{QStringLiteral(kTag)}));
}

void TestAppAdd::addsAMagnetStopped()
{
    if (!m_live)
        QSKIP("the :8081 playground is not answering: scripts/dev/test-server.sh start");

    deleteFixtures();

    qputenv("OMASEED_SERVER_URL", m_url.toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("playground"));

    App app;
    app.start();
    QVERIFY(app.hasServer());

    QVariantMap request =
        app.parseAddable(QStringLiteral("magnet:?xt=urn:btih:%1&dn=omaseed-t42-magnet")
                             .arg(QString::fromLatin1(kMagnetHash)));
    QVERIFY(request.value(QStringLiteral("valid")).toBool());
    request.insert(QStringLiteral("stopped"), true);

    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(20000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));

    QbtClient probe;
    probe.setBaseUrl(m_url);
    QJsonObject info;
    QVERIFY2(waitFor(
                 [&]() {
                     info = infoFor(probe, QString::fromLatin1(kMagnetHash));
                     return !info.isEmpty();
                 },
                 15000),
             "the added magnet never turned up in torrents/info");
    QVERIFY2(waitFor(
                 [&]() {
                     info = infoFor(probe, QString::fromLatin1(kMagnetHash));
                     return isStopped(info);
                 },
                 15000),
             qPrintable(info.value(QStringLiteral("state")).toString()));

    app.engine()->stop();
}

void TestAppAdd::addsWithFileChoicesRenameAndLimits()
{
    if (!m_live)
        QSKIP("the :8081 playground is not answering: scripts/dev/test-server.sh start");

    deleteFixtures();

    qputenv("OMASEED_SERVER_URL", m_url.toString().toUtf8());
    qputenv("OMASEED_SERVER_NAME", QByteArrayLiteral("playground"));

    App app;
    app.start();
    QVERIFY(app.hasServer());

    QSignalSpy parsed(&app, &App::addableParsed);
    app.parseAddable(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(kTreeFile));
    QVERIFY(parsed.wait(10000));
    QVariantMap request = parsed.first().first().toMap();
    QVERIFY(request.value(QStringLiteral("valid")).toBool());

    // The sheet's picker: Sintel/ skipped, README.txt to maximal.
    app.loadAddFiles(request.value(QStringLiteral("token")).toString());
    AddFilesModel *files = app.addFiles();
    for (int row = 0; row < files->count(); ++row) {
        const QString name =
            files->data(files->index(row, 0), TorrentFilesModel::NameRole).toString();
        if (name == QLatin1String("Sintel/"))
            files->toggleWanted(row);
        else if (name == QLatin1String("README.txt"))
            files->setPriority(row, 7);
    }
    QVERIFY(files->isCustomised());
    // M18: a folder and a file renamed before the add.
    const auto rowOf = [files](const QString &name) {
        for (int row = 0; row < files->count(); ++row) {
            if (files->data(files->index(row, 0), TorrentFilesModel::NameRole).toString() == name)
                return row;
        }
        return -1;
    };
    QVERIFY(
        files->rename(rowOf(QStringLiteral("Tears of Steel/")), QStringLiteral("Tears (2012)")));
    QVERIFY(files->rename(rowOf(QStringLiteral("README.txt")), QStringLiteral("read me.txt")));

    request.insert(QStringLiteral("filePriorities"), files->priorityList());
    request.insert(QStringLiteral("fileRenames"), files->renameList());
    request.insert(QStringLiteral("renameAnchor"), files->renameAnchor());
    request.insert(QStringLiteral("rename"), QString::fromLatin1(kTreeRename));
    request.insert(QStringLiteral("dlLimitKb"), 300);
    request.insert(QStringLiteral("firstLastPiecePrio"), true);
    request.insert(QStringLiteral("stopped"), false);

    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(20000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(finished.first().at(2).toString(), QString::fromLatin1(kTreeHash));

    QbtClient probe;
    probe.setBaseUrl(m_url);
    QJsonObject info;
    QVERIFY2(waitFor(
                 [&]() {
                     info = infoFor(probe, QString::fromLatin1(kTreeHash));
                     return !info.isEmpty();
                 },
                 15000),
             "the added torrent never turned up in torrents/info");
    QCOMPARE(info.value(QStringLiteral("name")).toString(), QString::fromLatin1(kTreeRename));
    QCOMPARE(info.value(QStringLiteral("dl_limit")).toInt(), 300 * 1024);
    QVERIFY(info.value(QStringLiteral("f_l_piece_prio")).toBool());
    // Added stopped for the priorities, then started, because `stopped` was false. The app
    // starts it only once every torrents/filePrio has been answered, so a started torrent is
    // the server's word that the choices are in: the list below is read once, exactly (#151).
    QVERIFY2(waitFor(
                 [&]() {
                     info = infoFor(probe, QString::fromLatin1(kTreeHash));
                     return isStarted(info);
                 },
                 15000),
             qPrintable(info.value(QStringLiteral("state")).toString()));

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("hash"), QString::fromLatin1(kTreeHash));
    const Result<QByteArray> listed =
        await(this, probe.get(QStringLiteral("torrents/files"), query));
    QVERIFY(!listed.isError());
    const QJsonArray rows = QJsonDocument::fromJson(listed.value()).array();
    QCOMPARE(rows.size(), 8);
    QList<int> priorities;
    for (const QJsonValue &row : rows)
        priorities.append(row.toObject().value(QStringLiteral("priority")).toInt());
    QCOMPARE(priorities, (QList<int>{1, 1, 1, 0, 0, 1, 1, 7}));
    // The renames reached the server, under the torrent's root folder.
    const auto nameOf = [&rows](int index) {
        for (const QJsonValue &row : rows) {
            if (row.toObject().value(QStringLiteral("index")).toInt() == index)
                return row.toObject().value(QStringLiteral("name")).toString();
        }
        return QString();
    };
    QVERIFY2(nameOf(5).endsWith(QStringLiteral("Tears (2012)/tears_of_steel_4k.mov")),
             qPrintable(nameOf(5)));
    QVERIFY2(nameOf(7).endsWith(QStringLiteral("read me.txt")), qPrintable(nameOf(7)));

    app.engine()->stop();
}

QTEST_MAIN(TestAppAdd)
#include "tst_app_add.moc"
