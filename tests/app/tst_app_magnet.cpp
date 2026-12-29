// #44 (docs/29): App's half of a magnet's files before the add, against a small fake
// qBittorrent. The lookup goes through App's own client (its session cookie rides along), the
// 200 becomes the files a parsed .torrent would give, the add carries the choices in one call,
// "add stopped" before the list uses the stop condition, a private tracker's magnet asks for
// nothing, an old server is left alone, and a replaced session is asked again.

#include "core/AddFilesModel.hpp"
#include "core/MetadataLookup.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/App.hpp"
#include "ui/app/StatusService.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <memory>

using omaseed::app::App;
using omaseed::core::MetadataLookup;

namespace {

const char *kHash = "1f85b9e8a0d259478ee98344b2b0816f899e59b8";
const char *kV1 = "f43d3b0a927b9662dbb640d24793a1726aaa4c61";
const char *kNext = "0102030405060708090a0b0c0d0e0f1011121314";
const char *kPrivateHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

QString samplerMagnet(const QString &tracker = QStringLiteral("http://127.0.0.1:26996/announce"))
{
    return QStringLiteral("magnet:?xt=urn:btih:%1&dn=Public%20Domain%20Sampler&tr=%2")
        .arg(QString::fromLatin1(kV1), QString::fromLatin1(QUrl::toPercentEncoding(tracker)));
}

QString nextMagnet()
{
    return QStringLiteral("magnet:?xt=urn:btih:%1&dn=next").arg(QString::fromLatin1(kNext));
}

const char *kSampler = R"({"hash":"1f85b9e8a0d259478ee98344b2b0816f899e59b8",
 "infohash_v1":"f43d3b0a927b9662dbb640d24793a1726aaa4c61","infohash_v2":"",
 "info":{"files":[{"length":812,"path":"Public Domain Sampler/README.txt"},
                  {"length":25165824,"path":"Public Domain Sampler/sampler.mkv"},
                  {"length":43008,"path":"Public Domain Sampler/sampler.srt"}],
         "length":25209644,"name":"Public Domain Sampler","piece_length":65536,"private":false},
 "trackers":[{"tier":0,"url":"http://127.0.0.1:26996/announce"}],"webseeds":[]})";

struct Request
{
    QByteArray target;
    QUrlQuery form;
    QByteArray cookie;
};

/// qBittorrent as far as the add sheet's magnets go. Hands out a session cookie on the first
/// answer, and answers fetchMetadata 202 `lookingFor` times, then 200.
class MagnetServer : public QTcpServer
{
public:
    QString apiVersion = QStringLiteral("2.15.1");
    int lookingFor = 2;
    /// Hashes whose lookup answers 202 whatever `lookingFor` says.
    QByteArrayList stillLooking;
    /// The next add that carries filePriorities answers 400, as a replaced session does.
    bool refuseNextPriorities = false;
    bool leavesAddsUnanswered = false; ///< but for the refusal above: no answer
    bool withPrivateTorrent = false;
    /// Endpoints that answer 409, as a torrent not loaded yet does.
    QByteArrayList conflicts;
    /// The torrent's files, when not empty: a rename is listed 200 ms after its OK, and one onto a
    /// listed name, or of one not listed, is refused, as qBittorrent does (#396).
    QStringList listed;
    QList<Request> requests;

    int count(const QByteArray &endpoint) const
    {
        int n = 0;
        for (const Request &request : requests)
            n += request.target.startsWith("/api/v2/" + endpoint) ? 1 : 0;
        return n;
    }
    /// The polls of the lookup of the magnet with `hash`.
    int polls(const QByteArray &hash) const
    {
        int n = 0;
        for (const Request &request : requests)
            n += request.target.startsWith("/api/v2/torrents/fetchMetadata") &&
                         request.form.toString().toLatin1().contains(hash)
                     ? 1
                     : 0;
        return n;
    }
    Request last(const QByteArray &endpoint) const
    {
        for (qsizetype i = requests.size() - 1; i >= 0; --i)
            if (requests.at(i).target.startsWith("/api/v2/" + endpoint))
                return requests.at(i);
        return {};
    }

protected:
    void incomingConnection(qintptr descriptor) override
    {
        auto *socket = new QTcpSocket(this);
        socket->setSocketDescriptor(descriptor);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        auto buffer = std::make_shared<QByteArray>();
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer]() {
            buffer->append(socket->readAll());
            const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0)
                return;
            qsizetype length = 0;
            QByteArray cookie;
            for (const QByteArray &line : buffer->left(headerEnd).split('\n')) {
                if (line.toLower().startsWith("content-length:"))
                    length = line.mid(15).trimmed().toLongLong();
                if (line.toLower().startsWith("cookie:"))
                    cookie = line.mid(7).trimmed();
            }
            if (buffer->size() < headerEnd + 4 + length)
                return;
            Request request;
            request.target = buffer->left(buffer->indexOf('\n')).split(' ').value(1);
            request.form = QUrlQuery(QString::fromUtf8(buffer->mid(headerEnd + 4, length)));
            request.cookie = cookie;
            buffer->clear();
            requests.append(request);

            QByteArray status = "200 OK";
            QByteArray body = "Ok.";
            const QByteArray &target = request.target;
            if (target.startsWith("/api/v2/app/version")) {
                body = "v5.2.3";
            } else if (target.startsWith("/api/v2/app/webapiVersion")) {
                body = apiVersion.toUtf8();
            } else if (target.startsWith("/api/v2/sync/maindata")) {
                QJsonObject torrents;
                QJsonObject trackers;
                if (withPrivateTorrent) {
                    torrents.insert(
                        QString::fromLatin1(kPrivateHash),
                        QJsonObject{{QStringLiteral("name"), QStringLiteral("p")},
                                    {QStringLiteral("state"), QStringLiteral("stalledUP")},
                                    {QStringLiteral("private"), true},
                                    {QStringLiteral("tracker"), QString()}});
                    trackers.insert(QStringLiteral("http://127.0.0.1:26996/announce"),
                                    QJsonArray{QString::fromLatin1(kPrivateHash)});
                }
                body = QJsonDocument(QJsonObject{{QStringLiteral("rid"), 1},
                                                 {QStringLiteral("full_update"), true},
                                                 {QStringLiteral("torrents"), torrents},
                                                 {QStringLiteral("trackers"), trackers}})
                           .toJson(QJsonDocument::Compact);
            } else if (target.startsWith("/api/v2/torrents/fetchMetadata")) {
                const QByteArray asked = request.form.toString().toLatin1();
                const bool looking =
                    std::any_of(stillLooking.cbegin(),
                                stillLooking.cend(),
                                [&asked](const QByteArray &hash) { return asked.contains(hash); });
                if (looking || lookingFor > 0) {
                    lookingFor -= looking ? 0 : 1;
                    status = "202 Accepted";
                    body = R"({"hash":"1f85b9e8a0d259478ee98344b2b0816f899e59b8"})";
                } else {
                    body = kSampler;
                }
            } else if (target.startsWith("/api/v2/torrents/add")) {
                if (refuseNextPriorities &&
                    request.form.hasQueryItem(QStringLiteral("filePriorities"))) {
                    refuseNextPriorities = false;
                    status = "400 Bad Request";
                    body = "`filePriorities` may only be specified when metadata has already been "
                           "fetched";
                } else if (leavesAddsUnanswered) {
                    socket->disconnectFromHost();
                    return;
                } else {
                    body = R"({"added_torrent_ids":["1f85b9e8a0d259478ee98344b2b0816f899e59b8"],)"
                           R"("failure_count":0,"pending_count":0,"success_count":1})";
                }
            } else if (target.startsWith("/api/v2/torrents/files")) {
                body = R"([{"index":0,"name":"Public Domain Sampler/README.txt","size":812},)"
                       R"({"index":1,"name":"Public Domain Sampler/sampler.mkv","size":25165824},)"
                       R"({"index":2,"name":"Public Domain Sampler/sampler.srt","size":43008}])";
            }
            if (!listed.isEmpty() && target.startsWith("/api/v2/torrents/renameFile")) {
                const QString from =
                    request.form.queryItemValue(QStringLiteral("oldPath"), QUrl::FullyDecoded);
                const QString to =
                    request.form.queryItemValue(QStringLiteral("newPath"), QUrl::FullyDecoded);
                if (listed.contains(to) || !listed.contains(from)) {
                    status = "409 Conflict";
                    body = "The file already exists";
                } else {
                    QTimer::singleShot(200, this, [this, from, to]() {
                        listed.replace(listed.indexOf(from), to);
                    });
                }
            }
            for (const QByteArray &endpoint : std::as_const(conflicts)) {
                if (target.startsWith("/api/v2/" + endpoint)) {
                    status = "409 Conflict";
                    body = "Conflict";
                }
            }
            QByteArray response = "HTTP/1.1 " + status +
                                  "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
            if (requests.size() == 1)
                response += "Set-Cookie: QBT_SID_8081=session-one; path=/\r\n";
            response += "Connection: close\r\n\r\n" + body;
            socket->write(response);
            socket->disconnectFromHost();
        });
    }
};

} // namespace

class TestAppMagnet : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void aMagnetsFilesArriveAsATorrentsWould();
    void theChoicesTravelWithTheMagnet();
    void addStoppedBeforeTheListStopsOnceItIsIn();
    void anUntouchedListIsAPlainAdd();
    void renamesAreReplayedAfterTheAdd();
    void chainedRenamesWaitForEachName(); // #396
    void aPrivateTrackersMagnetIsNotLookedUp();
    void aMagnetHandedOverBeforeTheFirstSyncWaitsForTheLibrary();
    void anOldServerKeepsTodaysSheet();
    void aReplacedSessionIsAskedAgain();
    void anUnansweredSecondTryIsNotSentAgain();
    void theBarWidgetsAddIsNotSentDuringALookup_data(); // #193
    void theBarWidgetsAddIsNotSentDuringALookup();      // #193
    void anAddAskedAgainWaitsForItsMinute();            // #193, #421
    void aBareInfoHashIsReadAsItsMagnet();              // #147
    void anAddBeforeTheListWaitsForIt();                // #193
    void aClosedSheetsWaitingAddStillGoes();            // #193
    void twoAddsWaitingForOneListAreBothAnswered();     // #390
    void anAddWaitsForALookupLetGo_data();              // #193, #408
    void anAddWaitsForALookupLetGo();                   // #193, #408
    void bothSheetsGetTheirList_data();                 // #408
    void bothSheetsGetTheirList();                      // #408
    void anAddWaitsForTheLookupBothShare();             // #193, #408
    void aClosingSheetLeavesTheOthersLookup_data();     // #408
    void aClosingSheetLeavesTheOthersLookup();          // #408
    void aWaitingAddEndsWithItsServer_data();           // #385
    void aWaitingAddEndsWithItsServer();                // #385
    void anAddsRetriesEndWithTheirServer_data();        // #385
    void anAddsRetriesEndWithTheirServer();             // #385
    void aWaitingAddGoesAtTheMinute();                  // #193
    void aboutAfterTheLookupHasPieces();                // C47 I15

private:
    bool startOn(App &app, MagnetServer &server);
    /// Looks the Sampler's magnet up and waits for its 200; the addable map with its token.
    QVariantMap fetched(App &app);
    /// Saves `other` beside the server on show; its id.
    static QString addOther(App &app, MagnetServer &other);

    std::unique_ptr<QTemporaryDir> m_home;
};

void TestAppMagnet::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->path().toUtf8());
}

void TestAppMagnet::cleanup()
{
    qunsetenv("OMASEED_SERVER_URL");
    m_home.reset();
}

bool TestAppMagnet::startOn(App &app, MagnetServer &server)
{
    if (!server.listen(QHostAddress::LocalHost))
        return false;
    qputenv("OMASEED_SERVER_URL",
            QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    return QTest::qWaitFor([&app]() { return app.engine()->globalState()->connected(); }, 5000);
}

QVariantMap TestAppMagnet::fetched(App &app)
{
    QSignalSpy spy(&app, &App::metadataFetched);
    app.lookUpMetadata(app.parseAddable(samplerMagnet()));
    if (!spy.wait(5000) && spy.isEmpty())
        return {};
    return spy.first().first().toMap();
}

// F2: the 200's files, root stripped, as the add sheet's model takes a .torrent's; every poll
// in the session the first answer opened.
void TestAppMagnet::aMagnetsFilesArriveAsATorrentsWould()
{
    MagnetServer server;
    App app;
    QVERIFY(startOn(app, server));
    const QVariantMap map = fetched(app);
    QVERIFY(!map.isEmpty());
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Done);
    QCOMPARE(server.count("torrents/fetchMetadata"), 3); // 202, 202, 200
    for (const Request &request : server.requests) {
        if (request.target.startsWith("/api/v2/torrents/fetchMetadata")) {
            QCOMPARE(request.cookie, QByteArrayLiteral("QBT_SID_8081=session-one"));
            // This 5.2.3 decodes it once more after the form (C81 QB1, #391).
            const QString source =
                request.form.queryItemValue(QStringLiteral("source"), QUrl::FullyDecoded);
            QCOMPARE(QUrl::fromPercentEncoding(source.toUtf8()), samplerMagnet());
        }
    }
    QCOMPARE(map.value(QStringLiteral("kind")).toString(), QStringLiteral("magnet"));
    QCOMPARE(map.value(QStringLiteral("value")).toString(), samplerMagnet());
    QCOMPARE(map.value(QStringLiteral("fileCount")).toInt(), 3);
    QCOMPARE(map.value(QStringLiteral("totalSize")).toLongLong(), 25209644);
    QCOMPARE(map.value(QStringLiteral("sizeText")).toString(), QStringLiteral("24.0 MB"));
    QCOMPARE(map.value(QStringLiteral("name")).toString(), QStringLiteral("Public Domain Sampler"));
    const QString token = map.value(QStringLiteral("token")).toString();
    QVERIFY(token.startsWith(QStringLiteral("meta-")));

    app.loadAddFiles(token);
    QCOMPARE(app.addFiles()->fileCount(), 3);
    QCOMPARE(app.addFiles()->pathOf(app.addFiles()->rowOfPath(QStringLiteral("sampler.mkv"))),
             QStringLiteral("sampler.mkv"));

    // The same magnet again (the field read once more): the same token, nothing asked.
    QSignalSpy again(&app, &App::metadataFetched);
    app.lookUpMetadata(app.parseAddable(samplerMagnet()));
    QVERIFY(again.wait(2000));
    QCOMPARE(again.first().first().toMap().value(QStringLiteral("token")).toString(), token);
    QCOMPARE(server.count("torrents/fetchMetadata"), 3);
    app.engine()->stop();
}

// Board 64 (DECISIONS C47 I15): once the list is in, About says what the metadata does too:
// whether it is private and its pieces. Who made it and the comment sit outside the info
// dict, so they stay left out.
void TestAppMagnet::aboutAfterTheLookupHasPieces()
{
    MagnetServer server;
    App app;
    QVERIFY(startOn(app, server));
    const QVariantMap before = app.parseAddable(samplerMagnet());
    QVERIFY(!before.value(QStringLiteral("about")).toMap().contains(QStringLiteral("isPrivate")));
    const QVariantMap map = fetched(app);
    QVERIFY(!map.isEmpty());
    const QVariantMap about = map.value(QStringLiteral("about")).toMap();
    QCOMPARE(about.value(QStringLiteral("isPrivate")).toBool(), false);
    QVERIFY(about.contains(QStringLiteral("isPrivate")));
    QCOMPARE(about.value(QStringLiteral("pieceLength")).toLongLong(), 65536);
    QCOMPARE(about.value(QStringLiteral("pieceCount")).toLongLong(), 385); // 25209644 / 64 KiB
    QCOMPARE(about.value(QStringLiteral("piecesText")).toString(), QStringLiteral("385 × 64 KiB"));
    QCOMPARE(about.value(QStringLiteral("trackers")).toStringList(),
             QStringList{QStringLiteral("127.0.0.1")});
    QCOMPARE(about.value(QStringLiteral("trackerCount")).toInt(), 1);
    QCOMPARE(about.value(QStringLiteral("hashKind")).toString(), QStringLiteral("v1"));
    QCOMPARE(about.value(QStringLiteral("infoHash")).toString(), QString::fromLatin1(kV1));
    QVERIFY(!about.contains(QStringLiteral("createdBy")));
    QVERIFY(!about.contains(QStringLiteral("comment")));
    app.engine()->stop();
}

// docs/29 §2: one add with urls and filePriorities, no stop, filePrio, start.
void TestAppMagnet::theChoicesTravelWithTheMagnet()
{
    MagnetServer server;
    server.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = fetched(app);
    request[QStringLiteral("filePriorities")] = QVariantList{1, 0, 1};
    request[QStringLiteral("stopped")] = false;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(5000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(finished.first().at(2).toString(), QString::fromLatin1(kHash));
    QCOMPARE(server.count("torrents/add"), 1);
    const Request add = server.last("torrents/add");
    QCOMPARE(add.form.queryItemValue(QStringLiteral("urls"), QUrl::FullyDecoded), samplerMagnet());
    QCOMPARE(add.form.queryItemValue(QStringLiteral("filePriorities"), QUrl::FullyDecoded),
             QStringLiteral("1,0,1"));
    QVERIFY(!add.form.hasQueryItem(QStringLiteral("stopped")));
    QCOMPARE(add.cookie, QByteArrayLiteral("QBT_SID_8081=session-one"));
    QCOMPARE(server.count("torrents/filePrio"), 0);
    QCOMPARE(server.count("torrents/start"), 0);
    app.engine()->stop();
}

// D5 a: "add stopped" before the list: started, with the stop condition, so it stops as soon
// as its list arrives.
void TestAppMagnet::addStoppedBeforeTheListStopsOnceItIsIn()
{
    MagnetServer server;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = app.parseAddable(samplerMagnet());
    request[QStringLiteral("stopped")] = true;
    request[QStringLiteral("untilMetadata")] = true;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(5000));
    QVERIFY(finished.first().at(0).toBool());
    const Request add = server.last("torrents/add");
    QCOMPARE(add.form.queryItemValue(QStringLiteral("stopped")), QStringLiteral("false"));
    QCOMPARE(add.form.queryItemValue(QStringLiteral("stopCondition")),
             QStringLiteral("MetadataReceived"));
    QVERIFY(!add.form.hasQueryItem(QStringLiteral("filePriorities")));

    // Without the lookup (an old server, D11) it is today's plain stopped add.
    request[QStringLiteral("untilMetadata")] = false;
    app.addTorrent(request);
    QVERIFY(finished.wait(5000));
    const Request plain = server.last("torrents/add");
    QCOMPARE(plain.form.queryItemValue(QStringLiteral("stopped")), QStringLiteral("true"));
    QVERIFY(!plain.form.hasQueryItem(QStringLiteral("stopCondition")));
    app.engine()->stop();
}

// Nothing changed in the tree: a plain add, as today.
void TestAppMagnet::anUntouchedListIsAPlainAdd()
{
    MagnetServer server;
    server.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = fetched(app);
    request[QStringLiteral("filePriorities")] = QVariantList{};
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(5000));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(!server.last("torrents/add").form.hasQueryItem(QStringLiteral("filePriorities")));
    app.engine()->stop();
}

// D9 a (M18): a magnet's renames go on after the add, as a .torrent's do: added stopped with
// its choices, renamed under its root, then started. The sheet hears of the add first
// (DECISIONS C20, #124); the rest follows.
void TestAppMagnet::renamesAreReplayedAfterTheAdd()
{
    MagnetServer server;
    server.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = fetched(app);
    app.loadAddFiles(request.value(QStringLiteral("token")).toString());
    QVERIFY(app.addFiles()->rename(app.addFiles()->rowOfPath(QStringLiteral("README.txt")),
                                   QStringLiteral("READ ME.txt")));
    request[QStringLiteral("filePriorities")] = QVariantList{1, 0, 1};
    request[QStringLiteral("fileRenames")] = app.addFiles()->renameList();
    request[QStringLiteral("renameAnchor")] = app.addFiles()->renameAnchor();
    request[QStringLiteral("stopped")] = false;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(5000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    const Request add = server.last("torrents/add");
    QCOMPARE(add.form.queryItemValue(QStringLiteral("stopped")), QStringLiteral("true"));
    QCOMPARE(add.form.queryItemValue(QStringLiteral("filePriorities"), QUrl::FullyDecoded),
             QStringLiteral("1,0,1"));
    QTRY_COMPARE_WITH_TIMEOUT(server.count("torrents/start"), 1, 5000);
    const Request rename = server.last("torrents/renameFile");
    QCOMPARE(rename.form.queryItemValue(QStringLiteral("oldPath"), QUrl::FullyDecoded),
             QStringLiteral("Public Domain Sampler/README.txt"));
    QCOMPARE(rename.form.queryItemValue(QStringLiteral("newPath"), QUrl::FullyDecoded),
             QStringLiteral("Public Domain Sampler/READ ME.txt"));
    QCOMPARE(server.count("torrents/start"), 1);
    QCOMPARE(server.count("torrents/filePrio"), 0);
    app.engine()->stop();
}

// #396 (research/396-chained-renames): qBittorrent renames after its OK. A name an earlier rename
// of the sheet gives up, or gives, is waited for, as in the rename sheet's run.
void TestAppMagnet::chainedRenamesWaitForEachName()
{
    MagnetServer server;
    server.lookingFor = 0;
    const QString root = QStringLiteral("Public Domain Sampler/");
    server.listed = {root + QStringLiteral("README.txt"),
                     root + QStringLiteral("sampler.mkv"),
                     root + QStringLiteral("sampler.srt")};
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = fetched(app);
    app.loadAddFiles(request.value(QStringLiteral("token")).toString());
    auto *files = app.addFiles();
    const auto rename = [files](const char *from, const char *to) {
        return files->rename(files->rowOfPath(QString::fromLatin1(from)), QString::fromLatin1(to));
    };
    QVERIFY(rename("README.txt", "a.txt"));
    QVERIFY(rename("sampler.srt", "README.txt"));
    QVERIFY(rename("README.txt", "b.srt"));
    request[QStringLiteral("fileRenames")] = files->renameList();
    request[QStringLiteral("renameAnchor")] = files->renameAnchor();
    QSignalSpy failed(&app, &App::actionFailed);
    app.addTorrent(request);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/start") > 0 || failed.count() > 0, 8000);
    QCOMPARE(failed.count(), 0);
    QTRY_COMPARE(server.listed,
                 (QStringList{root + QStringLiteral("a.txt"),
                              root + QStringLiteral("sampler.mkv"),
                              root + QStringLiteral("b.srt")}));
    app.engine()->stop();
}

// D7 a: the magnet's tracker is one the library's private torrents announce to.
void TestAppMagnet::aPrivateTrackersMagnetIsNotLookedUp()
{
    MagnetServer server;
    server.withPrivateTorrent = true;
    App app;
    QVERIFY(startOn(app, server));
    QTRY_COMPARE_WITH_TIMEOUT(app.torrents()->count(), 1, 5000);
    app.lookUpMetadata(app.parseAddable(samplerMagnet()));
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Private);
    QCOMPARE(app.addLookup()->privateHost(), QStringLiteral("127.0.0.1"));
    QTest::qWait(300);
    QCOMPARE(server.count("torrents/fetchMetadata"), 0);

    // A magnet of another tracker is looked up as usual.
    app.lookUpMetadata(
        app.parseAddable(samplerMagnet(QStringLiteral("udp://open.example:1337/announce"))));
    QVERIFY(app.addLookup()->isActive());
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    app.stopMetadataLookup();
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Idle);
    app.engine()->stop();
}

// F7: handed over with the app closed, the sheet has the magnet before the server answered
// and before the library is known; the private trackers are checked once it is.
void TestAppMagnet::aMagnetHandedOverBeforeTheFirstSyncWaitsForTheLibrary()
{
    MagnetServer server;
    server.withPrivateTorrent = true;
    App app;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    qputenv("OMASEED_SERVER_URL",
            QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
    app.lookUpMetadata(app.parseAddable(samplerMagnet()));
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Waiting);
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QTRY_COMPARE_WITH_TIMEOUT(app.addLookup()->phase(), MetadataLookup::Phase::Private, 5000);
    QCOMPARE(server.count("torrents/fetchMetadata"), 0);
    app.engine()->stop();
}

// D11 a: below Web API 2.11.9 the sheet is today's; nothing is asked.
void TestAppMagnet::anOldServerKeepsTodaysSheet()
{
    MagnetServer server;
    server.apiVersion = QStringLiteral("2.11.4");
    App app;
    QVERIFY(startOn(app, server));
    QTRY_VERIFY_WITH_TIMEOUT(!app.engine()->globalState()->apiVersion().isEmpty(), 5000);
    app.lookUpMetadata(app.parseAddable(samplerMagnet()));
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Unsupported);
    QTest::qWait(300);
    QCOMPARE(server.count("torrents/fetchMetadata"), 0);
    app.engine()->stop();
}

// docs/29 §6, "Session swapped": the add's priorities refused with 400; the metadata is asked
// for once more and the add goes again with them.
void TestAppMagnet::aReplacedSessionIsAskedAgain()
{
    MagnetServer server;
    server.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = fetched(app);
    request[QStringLiteral("filePriorities")] = QVariantList{1, 0, 1};
    server.refuseNextPriorities = true;
    server.lookingFor = 1;
    const int asked = server.count("torrents/fetchMetadata");
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(8000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(server.count("torrents/add"), 2);
    QCOMPARE(server.count("torrents/fetchMetadata"), asked + 2); // a 202, then the 200
    QCOMPARE(server.last("torrents/add")
                 .form.queryItemValue(QStringLiteral("filePriorities"), QUrl::FullyDecoded),
             QStringLiteral("1,0,1"));
    app.engine()->stop();
}

// The second try may have gone in: a third, to add it all the same, would be told that it is there.
void TestAppMagnet::anUnansweredSecondTryIsNotSentAgain()
{
    MagnetServer server;
    server.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = fetched(app);
    request[QStringLiteral("filePriorities")] = QVariantList{1, 0, 1};
    server.refuseNextPriorities = server.leavesAddsUnanswered = true;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(finished.wait(8000));
    QVERIFY(!finished.first().at(0).toBool());
    QTest::qWait(300);
    QCOMPARE(server.count("torrents/add"), 2);
    app.engine()->stop();
}

void TestAppMagnet::theBarWidgetsAddIsNotSentDuringALookup_data()
{
    QTest::addColumn<bool>("closed");
    QTest::newRow("the sheet open") << false;
    QTest::newRow("just closed") << true;
}

// #193: qBittorrent falls once the metadata of a magnet it took during its lookup is in, whoever
// sent the add. The widget wants its answer at once, so it is told, and sends it again.
void TestAppMagnet::theBarWidgetsAddIsNotSentDuringALookup()
{
    QFETCH(bool, closed);
    MagnetServer server;
    server.lookingFor = 1000;
    App app;
    QVERIFY(startOn(app, server));
    app.lookUpMetadata(app.parseAddable(samplerMagnet()));
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    if (closed)
        app.stopMetadataLookup();
    omaseed::app::StatusService service(&app);
    QString answer;
    service.addSources({samplerMagnet(), nextMagnet()}, QString(), false, [&](const QString &json) {
        answer = json;
    });
    QTRY_VERIFY(!answer.isEmpty());
    const QJsonObject said = QJsonDocument::fromJson(answer.toUtf8()).object();
    const QJsonArray failed = said.value(QStringLiteral("failed")).toArray();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().toObject().value(QStringLiteral("source")).toString(), samplerMagnet());
    QCOMPARE(failed.first().toObject().value(QStringLiteral("error")).toString(),
             QStringLiteral("its file list is still being fetched · add it again in a minute"));
    QCOMPARE(said.value(QStringLiteral("added")).toArray().size(), 1); // another magnet
    QCOMPARE(server.count("torrents/add"), 1);
    app.engine()->stop();
}

// #147: a bare info hash is the magnet it stands for, and the map says it was a bare hash.
void TestAppMagnet::aBareInfoHashIsReadAsItsMagnet()
{
    App app;
    const QString v1 = QStringLiteral("9a4f6c1e2b3d4f50617283940a1b2c3d4e5f6071");
    QVariantMap map = app.parseAddable(v1.toUpper());
    QCOMPARE(map.value(QStringLiteral("kind")).toString(), QStringLiteral("magnet"));
    QVERIFY(map.value(QStringLiteral("valid")).toBool());
    QVERIFY(map.value(QStringLiteral("bareHash")).toBool());
    QCOMPARE(map.value(QStringLiteral("value")).toString(),
             QStringLiteral("magnet:?xt=urn:btih:") + v1);
    QCOMPARE(map.value(QStringLiteral("infoHashV1")).toString(), v1);
    QCOMPARE(map.value(QStringLiteral("name")).toString(), v1);
    QVERIFY(map.value(QStringLiteral("trackers")).toStringList().isEmpty());

    const QString v2 = v1 + v1.left(24);
    map = app.parseAddable(v2);
    QVERIFY(map.value(QStringLiteral("bareHash")).toBool());
    QCOMPARE(map.value(QStringLiteral("value")).toString(),
             QStringLiteral("magnet:?xt=urn:btmh:1220") + v2);
    QCOMPARE(map.value(QStringLiteral("infoHashV2")).toString(), v2);
    QVERIFY(map.value(QStringLiteral("infoHashV1")).toString().isEmpty());
    QCOMPARE(map.value(QStringLiteral("name")).toString(), v2);

    // A magnet is not a bare hash; neither is a hash one character short.
    map = app.parseAddable(QStringLiteral("magnet:?xt=urn:btih:") + v1);
    QVERIFY(!map.value(QStringLiteral("bareHash")).toBool());
    QCOMPARE(app.parseAddable(v1.left(39)).value(QStringLiteral("kind")).toString(),
             QStringLiteral("none"));

    // Pasted several at once, mixed with a magnet: each as it was given.
    const QString magnet =
        QStringLiteral("magnet:?xt=urn:btih:%1&dn=a").arg(QString(40, QLatin1Char('a')));
    QCOMPARE(app.splitAddables(v1 + QLatin1Char('\n') + magnet + QLatin1Char('\n') + v2),
             (QStringList{v1, magnet, v2}));
    QCOMPARE(app.splitAddables(v1 + magnet), (QStringList{v1, magnet}));
    QVERIFY(app.splitAddables(QStringLiteral("see %1 for the fix").arg(v1)).isEmpty());
}

namespace {

/// Where `endpoint`'s requests sit in the order the server took them.
QList<qsizetype> positions(const MagnetServer &server, const QByteArray &endpoint)
{
    QList<qsizetype> at;
    for (qsizetype i = 0; i < server.requests.size(); ++i)
        if (server.requests.at(i).target.startsWith("/api/v2/" + endpoint))
            at.append(i);
    return at;
}

} // namespace

// #193: qBittorrent 5.3.0 crashes once the metadata comes in for a magnet `torrents/add` took
// while its `torrents/fetchMetadata` lookup still ran. An add pressed before the list waits:
// nothing goes to torrents/add until the lookup's 200, and then every file (D4 a).
void TestAppMagnet::anAddBeforeTheListWaitsForIt()
{
    MagnetServer server;
    server.lookingFor = 4; // 202 at 0, 0.25, 0.5 and 1 s; the 200 at 2 s
    App app;
    QVERIFY(startOn(app, server));
    const QVariantMap addable = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(addable);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    QVERIFY(app.addLookup()->isActive());

    QSignalSpy waits(&app, &App::addWaitsForListChanged);
    QSignalSpy finished(&app, &App::addFinished);
    QVariantMap request = addable;
    request[QStringLiteral("stopped")] = false;
    app.addTorrent(request);
    QVERIFY(app.addWaitsForList());
    QCOMPARE(waits.count(), 1);
    QTest::qWait(400);
    QCOMPARE(server.count("torrents/add"), 0);

    QVERIFY(finished.wait(6000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QVERIFY(!app.addWaitsForList());
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Done);
    QCOMPARE(server.count("torrents/add"), 1);
    QCOMPARE(server.count("torrents/fetchMetadata"), 5);
    // The order: every lookup poll, the 200 last among them, before the add.
    const qsizetype add = positions(server, "torrents/add").first();
    for (const qsizetype poll : positions(server, "torrents/fetchMetadata"))
        QVERIFY(poll < add);
    const Request sent = server.last("torrents/add");
    QCOMPARE(sent.form.queryItemValue(QStringLiteral("urls"), QUrl::FullyDecoded), samplerMagnet());
    QVERIFY(!sent.form.hasQueryItem(QStringLiteral("filePriorities")));
    QCOMPARE(sent.cookie, QByteArrayLiteral("QBT_SID_8081=session-one"));

    // Once the list is in, an add goes at once.
    finished.clear();
    app.addTorrent(request);
    QVERIFY(!app.addWaitsForList());
    QVERIFY(finished.wait(5000));
    QCOMPARE(server.count("torrents/add"), 2);
    app.engine()->stop();
}

// #193 with D5 a and C20: "add stopped" pressed before the list, then the sheet closed. The
// lookup goes on polling for the add; the list is in when it goes, so it is a plain stopped
// add, not one with the stop condition.
void TestAppMagnet::aClosedSheetsWaitingAddStillGoes()
{
    MagnetServer server;
    server.lookingFor = 3;
    App app;
    QVERIFY(startOn(app, server));
    const QVariantMap addable = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(addable);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    QVariantMap request = addable;
    request[QStringLiteral("stopped")] = true;
    request[QStringLiteral("untilMetadata")] = true;
    request[QStringLiteral("ask")] = 7;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(app.addWaitsForList());
    app.stopMetadataLookup(); // the sheet closed
    QVERIFY(app.addWaitsForList());

    QVERIFY(finished.wait(6000));
    QVERIFY(finished.first().at(0).toBool());
    QCOMPARE(finished.first().at(3).toInt(), 7); // #390: whose answer it is
    QCOMPARE(server.count("torrents/fetchMetadata"), 4);
    QVERIFY(positions(server, "torrents/fetchMetadata").last() <
            positions(server, "torrents/add").first());
    const Request sent = server.last("torrents/add");
    QCOMPARE(sent.form.queryItemValue(QStringLiteral("stopped")), QStringLiteral("true"));
    QVERIFY(!sent.form.hasQueryItem(QStringLiteral("stopCondition")));
    // Nothing else wants the lookup now.
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Idle);
    app.engine()->stop();
}

// #390: the main window's sheet and the add window's both add one magnet before its list: the
// second took the first's place, and the first was never answered.
void TestAppMagnet::twoAddsWaitingForOneListAreBothAnswered()
{
    MagnetServer server;
    server.lookingFor = 2;
    App app;
    QVERIFY(startOn(app, server));
    QVariantMap request = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(request);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    QSignalSpy finished(&app, &App::addFinished);
    for (const int ask : {1, 2}) {
        request[QStringLiteral("ask")] = ask;
        app.addTorrent(request);
    }
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 6000);
    QSet<int> answered;
    for (const QList<QVariant> &answer : std::as_const(finished))
        answered.insert(answer.at(3).toInt());
    QCOMPARE(answered, (QSet<int>{1, 2}));
    QCOMPARE(server.count("torrents/add"), 2); // the server says what it makes of the second
    QVERIFY(!app.addWaitsForList());
    app.engine()->stop();
}

void TestAppMagnet::anAddWaitsForALookupLetGo_data()
{
    QTest::addColumn<bool>("other");  // its sheet shows another magnet since; or it closed
    QTest::addColumn<bool>("listed"); // and that one's list is in
    QTest::newRow("another magnet looked up since") << true << false;
    QTest::newRow("another magnet's list in since") << true << true;
    QTest::newRow("nothing looked up since") << false << false;
}

// #193, #408: qBittorrent can't end a lookup, so one omaseed let go of may still run when its
// magnet is added. That add waits as one of the lookup on show does, and the sheet's own goes on.
void TestAppMagnet::anAddWaitsForALookupLetGo()
{
    QFETCH(bool, other);
    QFETCH(bool, listed);
    MagnetServer server;
    server.stillLooking = {kV1, kNext};
    App app;
    QVERIFY(startOn(app, server));
    server.lookingFor = 0;
    const QVariantMap first = app.parseAddable(samplerMagnet());
    const QVariantMap second = app.parseAddable(nextMagnet());
    app.lookUpMetadata(first);
    QTRY_VERIFY_WITH_TIMEOUT(server.polls(kV1) > 0, 3000);
    QSignalSpy finished(&app, &App::addFinished);
    QSignalSpy lists(&app, &App::metadataFetched);
    if (listed)
        server.stillLooking.removeOne(kNext);
    if (other)
        app.lookUpMetadata(second);
    else
        app.stopMetadataLookup();
    if (listed)
        QVERIFY(lists.wait(3000));
    const int before = server.polls(kV1);
    app.addTorrent(first);
    QVERIFY(app.addWaitsForList());
    QTRY_VERIFY_WITH_TIMEOUT(server.polls(kV1) > before, 3000);
    QCOMPARE(app.addLookup()->source(), other ? nextMagnet() : QString());
    QTest::qWait(300);
    QCOMPARE(server.count("torrents/add"), 0);

    server.stillLooking.clear();
    QVERIFY(finished.wait(6000));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(!app.addWaitsForList());
    QTRY_COMPARE_WITH_TIMEOUT(lists.count(), other ? 1 : 0, 3000);
    if (other)
        QCOMPARE(lists.first().first().toMap().value(QStringLiteral("value")).toString(),
                 nextMagnet());
    // Answered: nothing of it runs there any more.
    finished.clear();
    app.addTorrent(first);
    QVERIFY(!app.addWaitsForList());
    QVERIFY(finished.wait(5000));
    app.engine()->stop();
}

void TestAppMagnet::bothSheetsGetTheirList_data()
{
    QTest::addColumn<bool>("same");  // both show one magnet
    QTest::addColumn<int>("closed"); // 0 neither, 1 the main window's, 2 the add window's
    QTest::newRow("two magnets") << false << 0;
    QTest::newRow("two magnets, the first closes") << false << 1;
    QTest::newRow("one magnet") << true << 0;
    QTest::newRow("one magnet, the first closes") << true << 1;
    QTest::newRow("one magnet, the second closes") << true << 2;
}

// #408: the main window's sheet waits for its magnet's list when the add window opens on another,
// or on the same one. Each gets its list, as its own; one that closes asks no more, and leaves
// nothing on the server.
void TestAppMagnet::bothSheetsGetTheirList()
{
    QFETCH(bool, same);
    QFETCH(int, closed);
    MagnetServer server;
    server.lookingFor = 0;
    server.stillLooking = {kV1, kNext};
    App app;
    QVERIFY(startOn(app, server));
    QSignalSpy lists(&app, &App::metadataFetched);
    app.lookUpMetadata(app.parseAddable(samplerMagnet()), app.addFiles());
    QTRY_VERIFY_WITH_TIMEOUT(server.polls(kV1) > 0, 3000);
    const QString windows = same ? samplerMagnet() : nextMagnet();
    app.lookUpMetadata(app.parseAddable(windows), app.windowAddFiles());
    if (!same)
        QTRY_VERIFY_WITH_TIMEOUT(server.polls(kNext) > 0, 3000);
    if (closed != 0)
        app.stopMetadataLookup(closed == 1 ? app.addFiles() : app.windowAddFiles());
    const int before = server.polls(kV1);
    QTest::qWait(1200); // past the next poll
    QCOMPARE(server.polls(kV1) > before, same || closed != 1);

    server.stillLooking.clear();
    QTRY_COMPARE_WITH_TIMEOUT(lists.count(), closed == 0 ? 2 : 1, 3000);
    QStringList tokens;
    for (const QList<QVariant> &list : std::as_const(lists)) {
        const auto *files = list.at(1).value<omaseed::core::AddFilesModel *>();
        const QVariantMap map = list.first().toMap();
        QVERIFY(files == (closed == 1 ? app.windowAddFiles() : app.addFiles()) || closed == 0);
        QCOMPARE(map.value(QStringLiteral("value")).toString(),
                 files == app.addFiles() ? samplerMagnet() : windows);
        tokens.append(map.value(QStringLiteral("token")).toString());
        app.loadAddFiles(tokens.last(), list.at(1).value<omaseed::core::AddFilesModel *>());
        QCOMPARE(files->fileCount(), 3);
    }
    QCOMPARE(tokens.removeDuplicates(), 0); // each its own list, with its own choices
    QCOMPARE(server.count("torrents/add"), 0);
    QCOMPARE(server.count("torrents/delete"), 0);
    app.engine()->stop();
}

// #193 across both sheets: the add of one waits for the lookup the other shares, and its sheet
// closing doesn't end it. The other then has its list too.
void TestAppMagnet::anAddWaitsForTheLookupBothShare()
{
    MagnetServer server;
    server.lookingFor = 0;
    server.stillLooking = {kV1};
    App app;
    QVERIFY(startOn(app, server));
    const QVariantMap magnet = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(magnet, app.addFiles());
    app.lookUpMetadata(magnet, app.windowAddFiles());
    QTRY_VERIFY_WITH_TIMEOUT(server.polls(kV1) > 0, 3000);
    QSignalSpy finished(&app, &App::addFinished);
    QSignalSpy lists(&app, &App::metadataFetched);
    app.addTorrent(magnet);
    QVERIFY(app.addWaitsForList());
    app.stopMetadataLookup(app.addFiles());
    QTest::qWait(1200);
    QCOMPARE(server.count("torrents/add"), 0);

    server.stillLooking.clear();
    QVERIFY(finished.wait(6000));
    QVERIFY(finished.first().at(0).toBool());
    QVERIFY(positions(server, "torrents/fetchMetadata").last() <
            positions(server, "torrents/add").first());
    QCOMPARE(lists.count(), 1);
    QCOMPARE(lists.first().at(1).value<omaseed::core::AddFilesModel *>(), app.windowAddFiles());
    QCOMPARE(app.windowAddLookup()->phase(), MetadataLookup::Phase::Done);
    app.engine()->stop();
}

void TestAppMagnet::aClosingSheetLeavesTheOthersLookup_data()
{
    QTest::addColumn<bool>("cancelled");
    QTest::newRow("closed by its add's answer") << false;
    QTest::newRow("cancelled while its add waits") << true;
}

// #408: one sheet's magnet is on show, the other's add waits for its list. The sheet of that add
// closes, and the magnet still on show is looked up all the same.
void TestAppMagnet::aClosingSheetLeavesTheOthersLookup()
{
    QFETCH(bool, cancelled);
    MagnetServer server;
    server.lookingFor = 0;
    server.stillLooking = {kV1, kNext};
    App app;
    QVERIFY(startOn(app, server));
    const QVariantMap first = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(first);
    QTRY_VERIFY_WITH_TIMEOUT(server.polls(kV1) > 0, 3000);
    app.addTorrent(first);
    QVERIFY(app.addWaitsForList());
    app.lookUpMetadata(app.parseAddable(nextMagnet()), app.windowAddFiles());
    QSignalSpy finished(&app, &App::addFinished);
    QSignalSpy lists(&app, &App::metadataFetched);
    if (cancelled)
        app.stopMetadataLookup();
    else
        connect(&app, &App::addFinished, &app, [&app]() { app.stopMetadataLookup(); });

    server.stillLooking = {kNext};
    QVERIFY(finished.wait(6000));
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Idle);
    QCOMPARE(app.windowAddLookup()->source(), nextMagnet());
    QVERIFY(app.windowAddLookup()->isActive());
    lists.clear();
    server.stillLooking.clear();
    QTRY_COMPARE_WITH_TIMEOUT(lists.count(), 1, 3000);
    QCOMPARE(lists.first().first().toMap().value(QStringLiteral("value")).toString(), nextMagnet());
    // Its own sheet closing ends it.
    app.stopMetadataLookup(app.windowAddFiles());
    QCOMPARE(app.windowAddLookup()->phase(), MetadataLookup::Phase::Idle);
    app.engine()->stop();
}

QString TestAppMagnet::addOther(App &app, MagnetServer &other)
{
    if (!other.listen(QHostAddress::LocalHost))
        return {};
    return app.addServer(
        {{QStringLiteral("name"), QStringLiteral("other")},
         {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:%1").arg(other.serverPort())},
         {QStringLiteral("authMode"), QStringLiteral("none")}});
}

void TestAppMagnet::aWaitingAddEndsWithItsServer_data()
{
    QTest::addColumn<bool>("sheetOpen");
    QTest::newRow("the sheet closed") << false;
    QTest::newRow("the sheet open") << true;
}

// #385 (DECISIONS C70): the add waits for its list when the server is switched. It ends there, and
// says so; the other server never gets it, with the first one's folder and category.
void TestAppMagnet::aWaitingAddEndsWithItsServer()
{
    QFETCH(bool, sheetOpen);
    MagnetServer server;
    server.lookingFor = 1000;
    MagnetServer other;
    other.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    const QString id = addOther(app, other);
    QVERIFY(!id.isEmpty());
    const QVariantMap addable = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(addable);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    QVariantMap request = addable;
    request[QStringLiteral("savePath")] = QStringLiteral("/first/films");
    request[QStringLiteral("category")] = QStringLiteral("films");
    request[QStringLiteral("ask")] = 7;
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QVERIFY(app.addWaitsForList());
    if (!sheetOpen)
        app.stopMetadataLookup();

    QVERIFY(app.setDefaultServer(id));
    QTRY_VERIFY_WITH_TIMEOUT(app.engine()->globalState()->connected(), 5000);
    QTest::qWait(1500); // past the lookup's next poll
    QCOMPARE(other.count("torrents/add"), 0);
    QCOMPARE(server.count("torrents/add"), 0);
    QVERIFY(!app.addWaitsForList());
    QCOMPARE(finished.count(), 1);
    QVERIFY(!finished.first().at(0).toBool());
    QCOMPARE(finished.first().at(1).toString(),
             QStringLiteral("Public Domain Sampler wasn't added: the server was switched"));
    QCOMPARE(finished.first().at(3).toInt(), 7);
    // The open sheet follows the switch (docs/33 D14); a closed one's lookup is over.
    QCOMPARE(app.addLookup()->phase(),
             sheetOpen ? MetadataLookup::Phase::Done : MetadataLookup::Phase::Idle);
    app.engine()->stop();
}

void TestAppMagnet::anAddsRetriesEndWithTheirServer_data()
{
    QTest::addColumn<bool>("replaced"); // the add's session was replaced (#44)
    QTest::addColumn<QByteArrayList>("conflicts");
    QTest::addColumn<QByteArray>("tried");
    QTest::addColumn<QString>("said");
    QTest::newRow("the list asked again")
        << true << QByteArrayList() << QByteArray("torrents/fetchMetadata")
        << QStringLiteral("Public Domain Sampler wasn't added: the server was switched");
    QTest::newRow("the names") << false << QByteArrayList{"torrents/files"}
                               << QByteArray("torrents/files")
                               << QStringLiteral("Public Domain Sampler was added stopped, but the "
                                                 "new names were not applied: the server was "
                                                 "switched");
    QTest::newRow("the file choices")
        << true << QByteArrayList{"torrents/fetchMetadata", "torrents/filePrio"}
        << QByteArray("torrents/filePrio")
        << QStringLiteral("Public Domain Sampler was added stopped, but the file choices were not "
                          "applied: the server was switched");
}

// #385 (DECISIONS C70): an add's steps that are tried again every 250 ms. The server is switched
// between two tries, with nothing in flight: the next one isn't the other server's.
void TestAppMagnet::anAddsRetriesEndWithTheirServer()
{
    QFETCH(bool, replaced);
    QFETCH(QByteArrayList, conflicts);
    QFETCH(QByteArray, tried);
    QFETCH(QString, said);
    MagnetServer server;
    server.lookingFor = 0;
    MagnetServer other;
    App app;
    QVERIFY(startOn(app, server));
    const QString id = addOther(app, other);
    QVERIFY(!id.isEmpty());
    QVariantMap request = fetched(app);
    app.loadAddFiles(request.value(QStringLiteral("token")).toString());
    if (!replaced) {
        QVERIFY(app.addFiles()->rename(app.addFiles()->rowOfPath(QStringLiteral("README.txt")),
                                       QStringLiteral("READ ME.txt")));
        request[QStringLiteral("fileRenames")] = app.addFiles()->renameList();
        request[QStringLiteral("renameAnchor")] = app.addFiles()->renameAnchor();
    }
    request[QStringLiteral("filePriorities")] = QVariantList{1, 0, 1};
    server.refuseNextPriorities = replaced;
    server.lookingFor = 1000;
    server.conflicts = conflicts;
    QSignalSpy finished(&app, &App::addFinished);
    QSignalSpy failed(&app, &App::actionFailed);
    const int before = server.count(tried);
    app.addTorrent(request);
    QTRY_VERIFY_WITH_TIMEOUT(server.count(tried) >= before + 2, 5000);
    QTest::qWait(80); // its answer is in, the next try waits
    app.stopMetadataLookup();

    QVERIFY(app.setDefaultServer(id));
    QTRY_VERIFY_WITH_TIMEOUT(app.engine()->globalState()->connected(), 5000);
    QTest::qWait(700);
    for (const char *endpoint : {"torrents/fetchMetadata",
                                 "torrents/add",
                                 "torrents/files",
                                 "torrents/filePrio",
                                 "torrents/rename",
                                 "torrents/start"})
        QVERIFY2(other.count(endpoint) == 0, endpoint);
    QCOMPARE(finished.count(), 1);
    const bool added = finished.first().at(0).toBool();
    QCOMPARE(added, tried != "torrents/fetchMetadata");
    QCOMPARE(failed.count(), added ? 1 : 0);
    QCOMPARE(added ? failed.first().at(1).toString() : finished.first().at(1).toString(), said);
    app.engine()->stop();
}

// #421: the metadata asked for again, still not in after 5 s: the magnet went to torrents/add then,
// while the server was looking it up (#193's crash). It waits for the list, or F4's minute, and so
// does another add of that magnet meanwhile.
void TestAppMagnet::anAddAskedAgainWaitsForItsMinute()
{
    MagnetServer server;
    server.lookingFor = 0;
    App app;
    QVERIFY(startOn(app, server));
    app.setLookupTestClock(0);
    QVariantMap request = fetched(app);
    request[QStringLiteral("filePriorities")] = QVariantList{1, 0, 1};
    server.refuseNextPriorities = true;
    server.lookingFor = 1000;
    const int asked = server.count("torrents/fetchMetadata");
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(request);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > asked, 3000);
    QVariantMap second = request; // the other sheet's, say, with every file
    second.remove(QStringLiteral("filePriorities"));
    app.addTorrent(second);
    app.setLookupTestClock(30000);
    QTest::qWait(300);
    QCOMPARE(server.count("torrents/add"), 1); // the one refused
    QCOMPARE(finished.count(), 0);

    app.setLookupTestClock(61000);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 3000);
    QCOMPARE(server.count("torrents/add"), 3);
    const Request sent = server.requests.at(positions(server, "torrents/add").at(1));
    QVERIFY(!sent.form.hasQueryItem(QStringLiteral("filePriorities")));
    QCOMPARE(sent.form.queryItemValue(QStringLiteral("stopCondition")),
             QStringLiteral("MetadataReceived"));
    QVERIFY(finished.first().at(0).toBool());
    app.setLookupTestClock(-1);
    app.engine()->stop();
}

// #193's way out is F4's: at a minute with no list the magnet likely has no seeds, and the
// waiting add goes as the line says enter does ("adds every file").
void TestAppMagnet::aWaitingAddGoesAtTheMinute()
{
    MagnetServer server;
    server.lookingFor = 1000;
    App app;
    QVERIFY(startOn(app, server));
    app.setLookupTestClock(0);
    const QVariantMap addable = app.parseAddable(samplerMagnet());
    app.lookUpMetadata(addable);
    QTRY_VERIFY_WITH_TIMEOUT(server.count("torrents/fetchMetadata") > 0, 3000);
    QSignalSpy finished(&app, &App::addFinished);
    app.addTorrent(addable);
    QVERIFY(app.addWaitsForList());
    app.setLookupTestClock(30000);
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Slow);
    QVERIFY(app.addWaitsForList());
    QCOMPARE(server.count("torrents/add"), 0);

    app.setLookupTestClock(61000);
    QCOMPARE(app.addLookup()->phase(), MetadataLookup::Phase::Never);
    QVERIFY(!app.addWaitsForList());
    QVERIFY(finished.wait(5000));
    QVERIFY(finished.first().at(0).toBool());
    QCOMPARE(server.count("torrents/add"), 1);
    // An add pressed in F4 goes at once.
    finished.clear();
    app.addTorrent(addable);
    QVERIFY(!app.addWaitsForList());
    QVERIFY(finished.wait(5000));
    app.setLookupTestClock(-1);
    app.engine()->stop();
}

QTEST_MAIN(TestAppMagnet)
#include "tst_app_magnet.moc"
