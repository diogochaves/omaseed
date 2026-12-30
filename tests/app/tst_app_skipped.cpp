// #180 (board 44 §7, DECISIONS C17 D1–D2): the Files tab's reading of what the skipped files
// hold on disk follows the server's file list. A skip or a tick made in the app is read once a
// torrents/files answer carries it, however many polls that takes: one in flight at the key
// still has the old priorities, and a tick waits 3 s before it is sent (C17 D5). A change made
// elsewhere (qBittorrent's own Web UI) is read the same way, and a poll that changes nothing
// reads nothing.
//
// Against a small fake server whose files live in a temporary folder on this machine, so the
// app sees its disk (FreeSpaceProbe's calibration: the same save path, the same free space).
// Its torrents/files answer comes a little after torrents/properties', as qBittorrent's
// bigger answer tends to.

#include "core/TorrentDetails.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentFilesModel.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/App.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <memory>

using omaseed::app::App;

namespace {

constexpr qint64 kBig = 1024 * 1024; ///< big.bin: most of the torrent, past D2's 5 %
constexpr qint64 kSmall = 64 * 1024; ///< small.bin
constexpr int kFilesDelayMs = 60;    ///< torrents/files answers this long after the ask

/// One finished, seeding torrent, "Pack" with big.bin and small.bin, saved in `dir`.
/// `priorities` is what the server has; torrents/filePrio sets it.
class SkippedServer : public QTcpServer
{
public:
    QString hash = QStringLiteral("5eed5eed5eed5eed5eed5eed5eed5eed5eed5eed");
    QString dir;
    QList<int> priorities{1, 1};
    /// The hashes the list gives (DECISIONS C29: v1-only, v2-only or hybrid).
    QString infohashV1 = QStringLiteral("5eed5eed5eed5eed5eed5eed5eed5eed5eed5eed");
    QString infohashV2;
    int polls = 0;
    int fileReads = 0;
    QStringList prioritySends;  ///< "id=priority" per torrents/filePrio
    QByteArray torrent;         ///< torrents/export's answer, its id `hash`
    QString alias;              ///< a second torrent saved here, its content Pack/big.bin; "" none
    bool stopped = false;       ///< torrents/info says it is stopped
    QByteArrayList startsStops; ///< torrents/start and torrents/stop, as sent
    QByteArrayList order;       ///< torrents/start, stop and recheck, as sent
    QString state = QStringLiteral("uploading"); ///< the torrent's in the list
    bool present = true; ///< torrents/info lists it; a delete and an add change it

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
            for (const QByteArray &line : buffer->left(headerEnd).split('\n'))
                if (line.toLower().startsWith("content-length:"))
                    length = line.mid(15).trimmed().toLongLong();
            if (buffer->size() < headerEnd + 4 + length)
                return;
            const QByteArray target = buffer->left(buffer->indexOf('\n')).split(' ').value(1);
            const QUrlQuery form(QString::fromUtf8(buffer->mid(headerEnd + 4, length)));
            buffer->clear();
            answer(socket, target, form);
        });
    }

private:
    static void reply(QTcpSocket *socket, const QByteArray &body)
    {
        socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                      "\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
    }

    static QByteArray json(const QJsonObject &object)
    {
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }

    QJsonArray files() const
    {
        const auto file = [this](int index, const QString &name, qint64 size) {
            return QJsonObject{{QStringLiteral("index"), index},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("size"), size},
                               {QStringLiteral("progress"), 1.0},
                               {QStringLiteral("priority"), priorities.at(index)},
                               {QStringLiteral("availability"), 1.0}};
        };
        return {file(0, QStringLiteral("Pack/big.bin"), kBig),
                file(1, QStringLiteral("Pack/small.bin"), kSmall)};
    }

    void answer(QTcpSocket *socket, const QByteArray &target, const QUrlQuery &form)
    {
        const qint64 free = QStorageInfo(dir).bytesAvailable();
        if (target.startsWith("/api/v2/app/version")) {
            reply(socket, "v5.2.4");
        } else if (target.startsWith("/api/v2/app/webapiVersion")) {
            reply(socket, "2.15.1");
        } else if (target.startsWith("/api/v2/app/preferences")) {
            reply(socket, json({{QStringLiteral("save_path"), dir}}));
        } else if (target.startsWith("/api/v2/sync/maindata")) {
            ++polls;
            const QJsonObject torrent{
                {QStringLiteral("name"), QStringLiteral("Pack")},
                {QStringLiteral("state"), state},
                {QStringLiteral("progress"), state == QLatin1String("error") ? 0.0 : 1.0},
                {QStringLiteral("completion_on"),
                 state == QLatin1String("error") ? 1761296400 : -1},
                {QStringLiteral("size"), kBig + kSmall},
                {QStringLiteral("total_size"), kBig + kSmall},
                {QStringLiteral("save_path"), dir},
                {QStringLiteral("content_path"), dir + QStringLiteral("/Pack")},
                {QStringLiteral("category"), QStringLiteral("films")},
                {QStringLiteral("added_on"), 1761292800},
                {QStringLiteral("infohash_v1"), infohashV1},
                {QStringLiteral("infohash_v2"), infohashV2}};
            QJsonObject torrents{{hash, torrent}};
            if (!alias.isEmpty()) {
                QJsonObject other = torrent;
                other.insert(QStringLiteral("name"), QStringLiteral("big.bin"));
                other.insert(QStringLiteral("save_path"), alias + QStringLiteral("/Pack"));
                other.insert(QStringLiteral("content_path"),
                             alias + QStringLiteral("/Pack/big.bin"));
                torrents.insert(QString(40, QLatin1Char('a')), other);
            }
            reply(socket,
                  json({{QStringLiteral("rid"), polls},
                        {QStringLiteral("full_update"), true},
                        {QStringLiteral("torrents"), torrents},
                        {QStringLiteral("server_state"),
                         QJsonObject{{QStringLiteral("free_space_on_disk"), free}}}}));
        } else if (target.startsWith("/api/v2/torrents/properties")) {
            reply(socket,
                  json({{QStringLiteral("save_path"), dir},
                        {QStringLiteral("total_size"), kBig + kSmall}}));
        } else if (target.startsWith("/api/v2/torrents/files")) {
            // Answered a little after the properties, with what the server has by then.
            ++fileReads;
            QPointer<QTcpSocket> later(socket);
            QTimer::singleShot(kFilesDelayMs, this, [this, later]() {
                if (!later.isNull())
                    reply(later, QJsonDocument(files()).toJson(QJsonDocument::Compact));
            });
        } else if (target.startsWith("/api/v2/torrents/filePrio")) {
            const int priority = form.queryItemValue(QStringLiteral("priority")).toInt();
            for (const QString &id :
                 form.queryItemValue(QStringLiteral("id")).split(QLatin1Char('|'))) {
                const int index = id.toInt();
                if (index >= 0 && index < priorities.size())
                    priorities[index] = priority;
                prioritySends << QStringLiteral("%1=%2").arg(index).arg(priority);
            }
            reply(socket, "Ok.");
        } else if (target.startsWith("/api/v2/torrents/info")) {
            const QJsonObject info{
                {QStringLiteral("hash"), hash},
                {QStringLiteral("name"), QStringLiteral("Pack")},
                {QStringLiteral("state"),
                 stopped ? QStringLiteral("stoppedUP") : QStringLiteral("uploading")},
                {QStringLiteral("save_path"), dir}};
            const bool listed = present && (stopped || !target.contains("filter=stopped"));
            reply(socket,
                  QJsonDocument(listed ? QJsonArray{info} : QJsonArray())
                      .toJson(QJsonDocument::Compact));
        } else if (target.startsWith("/api/v2/torrents/export")) {
            reply(socket, torrent);
        } else if (target.startsWith("/api/v2/torrents/delete") ||
                   target.startsWith("/api/v2/torrents/add")) {
            present = target.startsWith("/api/v2/torrents/add");
            reply(socket, "Ok.");
        } else if (target.startsWith("/api/v2/torrents/start") ||
                   target.startsWith("/api/v2/torrents/stop")) {
            startsStops << target.mid(17);
            order << target.mid(17);
            reply(socket, "Ok.");
        } else if (target.startsWith("/api/v2/torrents/recheck")) {
            order << "recheck";
            reply(socket, "Ok.");
        } else if (target.startsWith("/api/v2/sync/torrentPeers")) {
            reply(socket, "{}");
        } else if (target.startsWith("/api/v2/torrents/")) {
            reply(socket, "[]"); // trackers, web seeds, piece states
        } else {
            reply(socket, "Ok.");
        }
    }
};

bool band(const App &app)
{
    return app.skippedOnDiskMap().value(QStringLiteral("band")).toBool();
}

int holding(const App &app)
{
    return app.skippedOnDiskMap().value(QStringLiteral("holding")).toInt();
}

bool writeFile(const QString &path, qint64 size)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray chunk(64 * 1024, 'x');
    for (qint64 written = 0; written < size; written += chunk.size())
        file.write(chunk.left(int(qMin<qint64>(chunk.size(), size - written))));
    return file.flush();
}

} // namespace

class TestAppSkipped : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void aSkipInTheAppShowsTheBand();
    void aTickBackHidesTheBandOnceTheHoldIsSent();
    void aChangeFromElsewhereIsRead();
    void aPollThatChangesNothingReadsNothing();
    void aV1TorrentFreesWhatHasPieces();
    void aHybridOnlyFreesByAddingItAgain();
    void addingAgainFreesWhatIsSkippedNow();
    void aSharerThroughASymlinkKeepsItsFile();
    void whatAnotherServerUsesIsNotFreed_data(); // C85 RC1
    void whatAnotherServerUsesIsNotFreed();
    void aServerSwitchStopsTheFree();
    void inErrorItIsStoppedBeforeItsCheck_data();
    void inErrorItIsStoppedBeforeItsCheck();
    void aHeldTickEndsWithItsServer();
    void theRowSaysItsWordsAndItsStory();

private:
    /// Starts `app` on `server`, the torrent on show with its Files tab open, and waits for the
    /// first reading.
    bool openFilesTab(App &app, SkippedServer &server);

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<QTemporaryDir> m_data;
};

void TestAppSkipped::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->path().toUtf8());
    qputenv("XDG_DATA_HOME", m_home->path().toUtf8());
    m_data = std::make_unique<QTemporaryDir>();
    QVERIFY(m_data->isValid());
    QVERIFY(QDir(m_data->path()).mkpath(QStringLiteral("Pack")));
    QVERIFY(writeFile(m_data->filePath(QStringLiteral("Pack/big.bin")), kBig));
    QVERIFY(writeFile(m_data->filePath(QStringLiteral("Pack/small.bin")), kSmall));
}

void TestAppSkipped::cleanup()
{
    qunsetenv("OMASEED_SERVER_URL");
    m_data.reset();
    m_home.reset();
}

bool TestAppSkipped::openFilesTab(App &app, SkippedServer &server)
{
    server.dir = m_data->path();
    if (!server.isListening() && !server.listen(QHostAddress::LocalHost))
        return false;
    qputenv("OMASEED_SERVER_URL",
            QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.details()->setPollInterval(150);
    app.setSelectionHoldWindow(400);
    app.start();
    if (!QTest::qWaitFor([&]() { return app.torrents()->indexOfHash(server.hash) >= 0; }, 5000))
        return false;
    app.selectTorrent(server.hash);
    app.details()->setVisible(true);
    if (!QTest::qWaitFor([&]() { return app.details()->files()->fileCount() == 2; }, 5000))
        return false;
    app.setFilesTabActive(true);
    // The first reading: the app sees the disk (the band's `seen`), whatever it found.
    return QTest::qWaitFor(
        [&]() {
            const QVariantMap reading = app.skippedOnDiskMap();
            return reading.value(QStringLiteral("hash")).toString() == server.hash &&
                   reading.value(QStringLiteral("seen")).toBool();
        },
        5000);
}

void TestAppSkipped::aSkipInTheAppShowsTheBand()
{
    SkippedServer server;
    App app;
    QVERIFY(openFilesTab(app, server));
    QVERIFY(!band(app));

    // `x` on big.bin: the row reads skip at once, the server follows, and so does the reading.
    app.toggleFilesWanted(server.hash, {0});
    QCOMPARE(app.details()->files()->filePriority(0), 0);
    QTRY_COMPARE_WITH_TIMEOUT(server.priorities, (QList<int>{0, 1}), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(band(app), 3000);
    QCOMPARE(holding(app), 1);
    app.engine()->stop();
}

void TestAppSkipped::aTickBackHidesTheBandOnceTheHoldIsSent()
{
    SkippedServer server;
    server.priorities = {0, 1};
    App app;
    QVERIFY(openFilesTab(app, server));
    QTRY_VERIFY_WITH_TIMEOUT(band(app), 3000);

    // `x` again: the whole torrent wanted, so it waits (C17 D5); the server still has it
    // skipped, and the band still says so, until the hold sends.
    app.toggleFilesWanted(server.hash, {0});
    QCOMPARE(app.details()->files()->filePriority(0), 1);
    QVERIFY(server.prioritySends.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(server.priorities, (QList<int>{1, 1}), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!band(app), 3000);
    QCOMPARE(holding(app), 0);
    app.engine()->stop();
}

void TestAppSkipped::aChangeFromElsewhereIsRead()
{
    SkippedServer server;
    App app;
    QVERIFY(openFilesTab(app, server));
    QVERIFY(!band(app));

    // qBittorrent's own Web UI skips big.bin, then wants it again: omaseed sent nothing.
    server.priorities = {0, 1};
    QTRY_VERIFY_WITH_TIMEOUT(band(app), 3000);
    server.priorities = {1, 1};
    QTRY_VERIFY_WITH_TIMEOUT(!band(app), 3000);
    QVERIFY(server.prioritySends.isEmpty());
    app.engine()->stop();
}

void TestAppSkipped::aPollThatChangesNothingReadsNothing()
{
    SkippedServer server;
    server.priorities = {0, 1};
    App app;
    QVERIFY(openFilesTab(app, server));
    QTRY_VERIFY_WITH_TIMEOUT(band(app), 3000);
    // Let a reading still in flight land, then count.
    const int settled = server.fileReads;
    QTRY_VERIFY_WITH_TIMEOUT(server.fileReads >= settled + 2, 3000);

    QSignalSpy readings(&app, &App::skippedOnDiskChanged);
    const int before = server.fileReads;
    QTRY_VERIFY_WITH_TIMEOUT(server.fileReads >= before + 5, 5000);
    QCOMPARE(readings.count(), 0);
    QVERIFY(band(app));
    app.engine()->stop();
}

// DECISIONS C30 F16: the outlook comes from the reading alone. big.bin is skipped after it was
// downloaded (progress 1): on a v1-only torrent the free deletes it, with a recheck.
void TestAppSkipped::aV1TorrentFreesWhatHasPieces()
{
    SkippedServer server;
    server.priorities = {0, 1};
    App app;
    QVERIFY(openFilesTab(app, server));
    QTRY_VERIFY_WITH_TIMEOUT(band(app), 3000);
    const QVariantMap reading = app.skippedOnDiskMap();
    QCOMPARE(reading.value(QStringLiteral("outlook")).toString(), QStringLiteral("free"));
    QCOMPARE(reading.value(QStringLiteral("version")).toString(), QStringLiteral("v1"));
    // F17: the size line and the files head say what it still holds.
    QCOMPARE(reading.value(QStringLiteral("sizeTail")).toString(),
             QStringLiteral("1 skipped, 1.00 MB still on disk"));
    QCOMPARE(reading.value(QStringLiteral("stillText")).toString(),
             QStringLiteral("1.00 MB still on disk"));
    app.engine()->stop();
}

// F12: on a hybrid, a skipped file with downloaded pieces is freed only by adding it again.
void TestAppSkipped::aHybridOnlyFreesByAddingItAgain()
{
    SkippedServer server;
    server.priorities = {0, 1};
    server.infohashV2 = QStringLiteral("ab").repeated(32);
    App app;
    QVERIFY(openFilesTab(app, server));
    QTRY_VERIFY_WITH_TIMEOUT(band(app), 3000);
    QVariantMap reading = app.skippedOnDiskMap();
    QCOMPARE(reading.value(QStringLiteral("outlook")).toString(), QStringLiteral("readd"));
    QCOMPARE(reading.value(QStringLiteral("version")).toString(), QStringLiteral("hybrid"));
    QCOMPARE(reading.value(QStringLiteral("readdText")).toString(), QStringLiteral("1.00 MB"));
    QCOMPARE(reading.value(QStringLiteral("readdFiles")).toInt(), 1);
    QCOMPARE(app.torrentRow(server.hash).value(QStringLiteral("hashVersion")).toString(),
             QStringLiteral("hybrid"));

    // C29: v2-only reads the same, in its own version.
    server.infohashV1.clear();
    QTRY_COMPARE_WITH_TIMEOUT(
        app.torrentRow(server.hash).value(QStringLiteral("hashVersion")).toString(),
        QStringLiteral("v2"),
        3000);
    // `Y` copies the v1 hash, else the v2 one whole (Q14), as the Hash column shows (#404).
    QCOMPARE(app.torrentRow(server.hash).value(QStringLiteral("infohashV1")).toString(), QString());
    QCOMPARE(app.torrentRow(server.hash).value(QStringLiteral("infohashV2")).toString(),
             server.infohashV2);
    QTRY_COMPARE_WITH_TIMEOUT(app.skippedOnDiskMap().value(QStringLiteral("version")).toString(),
                              QStringLiteral("v2"),
                              3000);
    QCOMPARE(app.skippedOnDiskMap().value(QStringLiteral("outlook")).toString(),
             QStringLiteral("readd"));
    app.engine()->stop();
}

// #389, C30 F16: the sheet planned big.bin's delete and was closed. Since then big.bin is wanted
// again (and all there) and small.bin skipped: adding it again frees small.bin alone.
void TestAppSkipped::addingAgainFreesWhatIsSkippedNow()
{
    SkippedServer server;
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/single_file_v1.torrent"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    server.torrent = file.readAll();
    server.hash = omaseed::core::TorrentFile::parse(server.torrent).torrentId();
    server.infohashV2 = QStringLiteral("ab").repeated(32);
    server.priorities = {0, 1};
    App app;
    QVERIFY(openFilesTab(app, server));
    QSignalSpy planned(&app, &App::freeSkippedPlanned);
    app.planFreeSkipped(server.hash);
    QTRY_COMPARE_WITH_TIMEOUT(planned.count(), 1, 3000);
    QCOMPARE(planned.constFirst().constFirst().toMap().value(QStringLiteral("leftWithPieces")), 1);

    server.priorities = {1, 0};
    QSignalSpy again(&app, &App::torrentAddedAgain);
    app.addTorrentAgain(server.hash, true);
    QTRY_COMPARE_WITH_TIMEOUT(again.count(), 1, 8000);
    const QVariantMap outcome = again.constFirst().constFirst().toMap();
    QVERIFY2(outcome.value(QStringLiteral("ok")).toBool(),
             qPrintable(outcome.value(QStringLiteral("error")).toString()));
    QVERIFY(QFile::exists(m_data->filePath(QStringLiteral("Pack/big.bin"))));
    QVERIFY(!QFile::exists(m_data->filePath(QStringLiteral("Pack/small.bin"))));
    app.engine()->stop();
}

// #398: both files are skipped, and another torrent, saved through a symlink to the same folder,
// is big.bin. The sheet says it is shared, and the free takes small.bin alone.
void TestAppSkipped::aSharerThroughASymlinkKeepsItsFile()
{
    SkippedServer server;
    server.priorities = {0, 0};
    server.alias = m_home->filePath(QStringLiteral("alias"));
    QVERIFY(QFile::link(m_data->path(), server.alias));
    App app;
    QVERIFY(openFilesTab(app, server));
    QSignalSpy planned(&app, &App::freeSkippedPlanned);
    app.planFreeSkipped(server.hash);
    QTRY_COMPARE_WITH_TIMEOUT(planned.count(), 1, 3000);
    const QVariantMap plan = planned.constFirst().constFirst().toMap();
    QCOMPARE(plan.value(QStringLiteral("deletes")), 1);
    QCOMPARE(plan.value(QStringLiteral("items"))
                 .toList()
                 .constLast()
                 .toMap()
                 .value(QStringLiteral("verdict"))
                 .toString(),
             QStringLiteral("shared"));

    QSignalSpy freed(&app, &App::skippedSpaceFreed);
    server.stopped = true; // its stop is seen at once
    app.freeSkippedSpace(server.hash);
    QTRY_COMPARE_WITH_TIMEOUT(freed.count(), 1, 8000);
    QCOMPARE(freed.constFirst().constFirst().toMap().value(QStringLiteral("deleted")), 1);
    QVERIFY(QFile::exists(m_data->filePath(QStringLiteral("Pack/big.bin"))));
    QVERIFY(!QFile::exists(m_data->filePath(QStringLiteral("Pack/small.bin"))));
    app.engine()->stop();
}

// #385 (DECISIONS C70): the free waits for its torrent to stop when the server is switched. The
// other server has the same torrent, stopped, with small.bin skipped: nothing of it goes, and it is
// not started.
void TestAppSkipped::aServerSwitchStopsTheFree()
{
    SkippedServer server;
    server.priorities = {0, 1};
    SkippedServer other;
    other.dir = m_data->path();
    other.priorities = {1, 0};
    other.stopped = true;
    QVERIFY(other.listen(QHostAddress::LocalHost));
    App app;
    QVERIFY(openFilesTab(app, server));
    // Saved: what is kept for a server goes by its id.
    const QString home = app.addServer(
        {{QStringLiteral("name"), QStringLiteral("home")},
         {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())},
         {QStringLiteral("authMode"), QStringLiteral("none")}});
    QVERIFY(app.setDefaultServer(home));
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(server.hash) >= 0, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(app.freeSpaceProbe().seesServerDisks(), 5000);
    const QString id = app.addServer(
        {{QStringLiteral("name"), QStringLiteral("other")},
         {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:%1").arg(other.serverPort())},
         {QStringLiteral("authMode"), QStringLiteral("none")}});
    QSignalSpy freed(&app, &App::skippedSpaceFreed);
    app.freeSkippedSpace(server.hash);
    QTRY_COMPARE_WITH_TIMEOUT(server.startsStops, QByteArrayList{"stop"}, 3000);
    QVERIFY(app.setDefaultServer(id));
    QTRY_COMPARE_WITH_TIMEOUT(freed.count(), 1, 8000);
    QVERIFY(QFile::exists(m_data->filePath(QStringLiteral("Pack/small.bin"))));
    QVERIFY(QFile::exists(m_data->filePath(QStringLiteral("Pack/big.bin"))));
    QCOMPARE(other.startsStops, QByteArrayList());
    const QVariantMap outcome = freed.constFirst().constFirst().toMap();
    QVERIFY(!outcome.value(QStringLiteral("ok")).toBool());
    QCOMPARE(outcome.value(QStringLiteral("error")).toString(),
             QStringLiteral("the server was switched, so nothing was deleted; it starts again when "
                            "omaseed is back on that server"));

    // DECISIONS C96 PT5 (#403): back there, it is started. Only once.
    server.stopped = true;
    server.state = QStringLiteral("stoppedUP");
    QVERIFY(app.setDefaultServer(home));
    QTRY_COMPARE_WITH_TIMEOUT(server.startsStops, (QByteArrayList{"stop", "start"}), 8000);
    server.state = QStringLiteral("uploading");
    QTest::qWait(400);
    QCOMPARE(server.startsStops.size(), 2);
    QCOMPARE(other.startsStops, QByteArrayList());
    app.engine()->stop();
}

// #415: qBittorrent never ends the check of a torrent in error that nobody stopped. The free's own
// recheck goes as any other of one: stopped first (DECISIONS C88 PE3).
void TestAppSkipped::inErrorItIsStoppedBeforeItsCheck_data()
{
    QTest::addColumn<bool>("byPerson");
    QTest::addColumn<QByteArrayList>("order");
    QTest::newRow("nobody stopped it") << false << QByteArrayList{"stop", "recheck"};
    QTest::newRow("a person did") << true << QByteArrayList{"recheck"};
}

void TestAppSkipped::inErrorItIsStoppedBeforeItsCheck()
{
    QFETCH(const bool, byPerson);
    QFETCH(const QByteArrayList, order);
    SkippedServer server;
    server.priorities = {0, 1};
    App app;
    QVERIFY(openFilesTab(app, server));
    server.state = QStringLiteral("error");
    server.stopped = byPerson;
    QTRY_COMPARE_WITH_TIMEOUT(app.engine()->torrents()->torrent(server.hash).status.phase,
                              omaseed::core::TorrentPhase::Errored,
                              3000);
    QSignalSpy freed(&app, &App::skippedSpaceFreed);
    app.freeSkippedSpace(server.hash);
    QTRY_COMPARE_WITH_TIMEOUT(freed.count(), 1, 8000);
    const QVariantMap outcome = freed.constFirst().constFirst().toMap();
    QVERIFY2(outcome.value(QStringLiteral("ok")).toBool(),
             qPrintable(outcome.value(QStringLiteral("error")).toString()));
    QCOMPARE(outcome.value(QStringLiteral("deleted")).toInt(), 1);
    QVERIFY(outcome.value(QStringLiteral("rechecked")).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(server.order.size() >= order.size(), 5000);
    QCOMPARE(server.order.first(order.size()), order);
    app.engine()->stop();
}

void TestAppSkipped::whatAnotherServerUsesIsNotFreed_data()
{
    QTest::addColumn<QString>("folder");
    QTest::addColumn<int>("deletes");
    QTest::newRow("the same files") << QString() << 0;
    QTest::newRow("nothing shared") << QStringLiteral("elsewhere") << 1;
}

// DECISIONS C85 RC1 (#400): big.bin is skipped here, and the same torrent on another saved server,
// left a moment ago, seeds it from the same folder.
void TestAppSkipped::whatAnotherServerUsesIsNotFreed()
{
    QFETCH(const QString, folder);
    QFETCH(const int, deletes);
    SkippedServer server;
    server.dir = m_data->path();
    server.priorities = {0, 1};
    SkippedServer other;
    other.dir = folder.isEmpty() ? m_data->path() : m_data->filePath(folder);
    QVERIFY(QDir().mkpath(other.dir));
    App app;
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QStringList ids;
    for (SkippedServer *one : {&other, &server}) {
        QVERIFY(one->listen(QHostAddress::LocalHost));
        ids << app.addServer(
            {{QStringLiteral("name"), QStringLiteral("server %1").arg(ids.size())},
             {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:%1").arg(one->serverPort())},
             {QStringLiteral("authMode"), QStringLiteral("none")}});
    }
    QVERIFY(app.setDefaultServer(ids.at(0)));
    QTRY_VERIFY_WITH_TIMEOUT(
        QFile::exists(m_home->filePath(QStringLiteral("omaseed/libraries/%1.json").arg(ids.at(0)))),
        5000);
    QTRY_VERIFY_WITH_TIMEOUT(app.freeSpaceProbe().seesServerDisks(), 5000);
    QTest::qWait(250); // a poll with the disks seen
    QVERIFY(app.setDefaultServer(ids.at(1)));
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(server.hash) >= 0, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(app.freeSpaceProbe().seesServerDisks(), 5000);
    QCOMPARE(app.otherUsers().size(), 1);
    QSignalSpy planned(&app, &App::freeSkippedPlanned);
    app.planFreeSkipped(server.hash);
    QTRY_COMPARE_WITH_TIMEOUT(planned.count(), 1, 3000);
    const QVariantMap plan = planned.constFirst().constFirst().toMap();
    QCOMPARE(plan.value(QStringLiteral("deletes")).toInt(), deletes);
    QCOMPARE(plan.value(QStringLiteral("kept")).toInt(), 1 - deletes);
    app.engine()->stop();
}

// #385 (DECISIONS C70): a tick of the whole torrent waits a moment (C17 D5) and the server is
// switched meanwhile. The other server has the same torrent, big.bin skipped on purpose: it stays
// so.
void TestAppSkipped::aHeldTickEndsWithItsServer()
{
    SkippedServer server;
    server.priorities = {0, 1};
    SkippedServer other;
    other.dir = m_data->path();
    other.priorities = {0, 1};
    QVERIFY(other.listen(QHostAddress::LocalHost));
    App app;
    QVERIFY(openFilesTab(app, server));
    const QString id = app.addServer(
        {{QStringLiteral("name"), QStringLiteral("other")},
         {QStringLiteral("url"), QStringLiteral("http://127.0.0.1:%1").arg(other.serverPort())},
         {QStringLiteral("authMode"), QStringLiteral("none")}});
    QSignalSpy failed(&app, &App::actionFailed);
    app.toggleFilesWanted(server.hash, {0});
    QVERIFY(app.heldSelectionMap().value(QStringLiteral("waiting")).toBool());
    QVERIFY(app.setDefaultServer(id));
    QTRY_VERIFY_WITH_TIMEOUT(app.torrents()->indexOfHash(other.hash) >= 0, 5000);
    QTest::qWait(600); // past the hold's window
    QCOMPARE(other.prioritySends, QStringList());
    QCOMPARE(other.priorities, (QList<int>{0, 1}));
    QCOMPARE(server.prioritySends, QStringList());
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.constFirst().at(1).toString(),
             QStringLiteral("The file choices of Pack weren't sent: the server was switched"));
    app.engine()->stop();
}

// DECISIONS C24 H6: the details' head says the rows display's words; the story starts with
// the add.
void TestAppSkipped::theRowSaysItsWordsAndItsStory()
{
    SkippedServer server;
    App app;
    QVERIFY(openFilesTab(app, server));
    const QVariantMap row = app.torrentRow(server.hash);
    QCOMPARE(row.value(QStringLiteral("rowCaption")).toString(), QStringLiteral("given"));
    QVERIFY(!row.value(QStringLiteral("rowFact")).toString().isEmpty());
    QVERIFY(!row.value(QStringLiteral("rowSentence")).toString().isEmpty());
    const QVariantList story = app.torrentStory(server.hash);
    QCOMPARE(story.size(), 1);
    const QVariantMap added = story.first().toMap();
    QCOMPARE(added.value(QStringLiteral("title")).toString(), QStringLiteral("Added"));
    QCOMPARE(added.value(QStringLiteral("detail")).toString(), QStringLiteral("into films"));
    QCOMPARE(added.value(QStringLiteral("kind")).toString(), QStringLiteral("plain"));
    QVERIFY(app.torrentStory(QStringLiteral("nothere")).isEmpty());
    app.engine()->stop();
}

QTEST_MAIN(TestAppSkipped)
#include "tst_app_skipped.moc"
