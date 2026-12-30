// MoveController (board 42, DECISIONS C15, #97): the rail's folders, the sheet's words and the
// job's band, against a SyncEngine whose rows the test writes itself (no server: sends get no
// answer, and the test lands the torrents by moving their save paths, as a poll would).

#include "QbtFeed.hpp"
#include "core/ActionOutcome.hpp"
#include "core/CategoryModel.hpp"
#include "core/CheckedStart.hpp"
#include "core/FilePlaces.hpp"
#include "core/FreeSpace.hpp"
#include "core/MoveJob.hpp"
#include "core/PauseHold.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "ui/app/MoveController.hpp"
#include "ui/app/MoveWords.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <functional>
#include <memory>

using omaseed::app::MoveController;
using omaseed::core::MoveJob;
using omaseed::core::SyncEngine;

namespace {

/// The journal's move lines (qInfo "move: …"), while a test listens for them.
QStringList g_journal;
QtMessageHandler g_journalPrevious = nullptr;

void journalListener(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtInfoMsg && message.startsWith(QLatin1String("move: ")))
        g_journal << message;
    if (g_journalPrevious != nullptr)
        g_journalPrevious(type, context, message);
}

/// Listens to the journal until it goes out of scope.
struct JournalListener
{
    JournalListener()
    {
        g_journal.clear();
        g_journalPrevious = qInstallMessageHandler(journalListener);
    }
    ~JournalListener() { qInstallMessageHandler(g_journalPrevious); }
    JournalListener(const JournalListener &) = delete;
    JournalListener &operator=(const JournalListener &) = delete;
};

QJsonObject torrent(const QString &name, const QString &savePath, qint64 bytes)
{
    return QJsonObject{{QStringLiteral("name"), name},
                       {QStringLiteral("state"), QStringLiteral("stalledUP")},
                       {QStringLiteral("progress"), 1.0},
                       {QStringLiteral("save_path"), savePath},
                       {QStringLiteral("content_path"), savePath + QLatin1Char('/') + name},
                       {QStringLiteral("size"), bytes},
                       {QStringLiteral("total_size"), bytes},
                       {QStringLiteral("completed"), bytes}};
}

QJsonObject library()
{
    return QJsonObject{
        {QStringLiteral("a1"),
         torrent(QStringLiteral("Open Arena"), QStringLiteral("/mnt/archive/games"), 300)},
        {QStringLiteral("b2"),
         torrent(QStringLiteral("Demo Disc"), QStringLiteral("/mnt/archive/games"), 200)},
        {QStringLiteral("c3"),
         torrent(
             QStringLiteral("Homebrew Pack"), QStringLiteral("/mnt/archive/games/handheld"), 100)},
        {QStringLiteral("d4"),
         torrent(QStringLiteral("Big Film"), QStringLiteral("/srv/media/films"), 900)},
    };
}

/// A qBittorrent that answers app/getDirectoryContent, from `folders` (a folder's entries as full
/// paths), and anything else "Ok."; any other folder is "Directory does not exist". `unsupported`
/// answers as a qBittorrent without the endpoint.
class ListingServer : public QTcpServer
{
public:
    QHash<QString, QStringList> folders;
    bool unsupported = false;
    QStringList asked;

    ListingServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
                    const QByteArray request = socket->readAll();
                    const QByteArray target = request.split(' ').value(1);
                    const QUrl url(QString::fromUtf8(target));
                    const QString folder = QUrlQuery(url).queryItemValue(QStringLiteral("dirPath"),
                                                                         QUrl::FullyDecoded);
                    const bool lists = url.path().endsWith(QLatin1String("getDirectoryContent"));
                    if (lists)
                        asked << folder;
                    QByteArray status = "200 OK";
                    QByteArray body = "Ok.";
                    if (!lists) {
                    } else if (unsupported) {
                        status = "404 Not Found";
                        body = "Endpoint does not exist";
                    } else if (folders.contains(folder)) {
                        QJsonArray entries;
                        for (const QString &entry : folders.value(folder))
                            entries << entry;
                        body = QJsonDocument(entries).toJson(QJsonDocument::Compact);
                    } else {
                        status = "404 Not Found";
                        body = "Directory does not exist";
                    }
                    socket->write(
                        "HTTP/1.1 " + status + "\r\nContent-Type: text/plain\r\nContent-Length: " +
                        QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }
};

/// A qBittorrent that answers torrents/files from `files` (by hash: [{name, size}], each
/// complete), and anything else "Ok." (DECISIONS C61 FT1: the sheet reads a candidate's list).
class FilesServer : public QTcpServer
{
public:
    QHash<QString, QList<QPair<QString, qint64>>> files;
    QSet<QString> refused;         ///< the hashes whose list is an error (409: not asked again)
    QStringList asked;             ///< the hashes whose list was asked for
    std::function<void()> onAsked; ///< runs once a list was asked for, before it is answered

    FilesServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
                    const QByteArray request = socket->readAll();
                    const QUrl url(QString::fromUtf8(request.split(' ').value(1)));
                    QByteArray type = "text/plain";
                    QByteArray body = "Ok.";
                    if (url.path().endsWith(QLatin1String("torrents/files"))) {
                        const QString hash = QUrlQuery(url).queryItemValue(QStringLiteral("hash"));
                        asked << hash;
                        if (onAsked)
                            onAsked();
                        QJsonArray list;
                        int index = 0;
                        for (const auto &file : files.value(hash))
                            list << QJsonObject{{QStringLiteral("index"), index++},
                                                {QStringLiteral("name"), file.first},
                                                {QStringLiteral("size"), file.second},
                                                {QStringLiteral("progress"), 1.0},
                                                {QStringLiteral("priority"), 1}};
                        type = "application/json";
                        body = QJsonDocument(list).toJson(QJsonDocument::Compact);
                    }
                    const bool refuse =
                        refused.contains(QUrlQuery(url).queryItemValue(QStringLiteral("hash")));
                    socket->write((refuse ? QByteArray("HTTP/1.1 409 Conflict")
                                          : QByteArray("HTTP/1.1 200 OK")) +
                                  "\r\nContent-Type: " + type +
                                  "\r\nContent-Length: " + QByteArray::number(body.size()) +
                                  "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }
};

/// A qBittorrent that answers every POST "Ok." and notes it as "path hashes" in `calls`
/// (the recheck's `torrents/recheck` and `torrents/start`).
class ActionServer : public QTcpServer
{
public:
    QStringList calls;

    ActionServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer]() {
                    buffer->append(socket->readAll());
                    const qsizetype end = buffer->indexOf("\r\n\r\n");
                    if (end < 0)
                        return;
                    const QByteArray head = buffer->left(end);
                    qsizetype length = 0;
                    for (const QByteArray &line : head.split('\n')) {
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(15).trimmed().toLongLong();
                    }
                    if (buffer->size() < end + 4 + length)
                        return;
                    const QByteArray body = buffer->mid(end + 4, length);
                    const QString path = QUrl(QString::fromUtf8(head.split(' ').value(1))).path();
                    const QString hashes =
                        QUrlQuery(QString::fromUtf8(body)).queryItemValue(QStringLiteral("hashes"));
                    if (path.endsWith(QLatin1String("/torrents/info"))) {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                                      "Content-Length: 2\r\nConnection: close\r\n\r\n[]");
                        socket->disconnectFromHost();
                        return;
                    }
                    calls << path.section(QLatin1Char('/'), -1) + QLatin1Char(' ') + hashes;
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                                  "Content-Length: 3\r\nConnection: close\r\n\r\nOk.");
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }
};

/// While it lives, nothing new runs in the global thread pool: a machine too busy for a walk.
class BusyPool
{
public:
    BusyPool()
    {
        for (int i = 0; i < m_threads; ++i)
            QThreadPool::globalInstance()->start([free = m_free]() { free->acquire(); });
    }
    ~BusyPool() { m_free->release(m_threads); }
    BusyPool(const BusyPool &) = delete;
    BusyPool &operator=(const BusyPool &) = delete;

private:
    const int m_threads = QThreadPool::globalInstance()->maxThreadCount();
    std::shared_ptr<QSemaphore> m_free = std::make_shared<QSemaphore>();
};

QStringList checkTexts(const QVariantMap &plan)
{
    QStringList out;
    for (const QVariant &line : plan.value(QStringLiteral("checks")).toList())
        out << line.toMap().value(QStringLiteral("text")).toString();
    return out;
}

} // namespace

class TestMoveController : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_config;
    SyncEngine *m_engine = nullptr;
    MoveController *m_move = nullptr;
    QStringList m_notices;
    QHash<QString, QStringList> m_recents; ///< state.json's, by server
    QHash<QString, QJsonArray> m_history;  ///< state.json's finished moves, by server
    const omaseed::core::FreeSpaceProbe *m_probe = nullptr;

    void make()
    {
        delete m_move;
        m_move = new MoveController(this);
        MoveController::Hooks hooks;
        hooks.engine = m_engine;
        hooks.lowDiskBytes = []() { return qint64(0); };
        hooks.serverName = []() { return QStringLiteral("home"); };
        hooks.notify = [this](const QString &summary, const QString &body) {
            m_notices << summary + QStringLiteral(" | ") + body;
        };
        hooks.loadRecents = [this](const QString &server) { return m_recents.value(server); };
        hooks.saveRecents = [this](const QString &server, const QStringList &paths) {
            m_recents.insert(server, paths);
        };
        hooks.loadHistory = [this](const QString &server) { return m_history.value(server); };
        hooks.saveHistory = [this](const QString &server, const QJsonArray &moves) {
            m_history.insert(server, moves);
        };
        hooks.probe = m_probe;
        hooks.otherUsers = [this]() { return m_others; };
        hooks.unsureText = [this](const QStringList &paths) {
            m_unsureOf = paths;
            return m_unsure;
        };
        makeChecks();
        hooks.checks = m_checks;
        if (m_at.isValid())
            hooks.clock = [this]() { return m_at; };
        m_move->setHooks(std::move(hooks));
    }
    QList<omaseed::core::OwnershipTorrent> m_others; ///< the other saved servers' (C85 RC1)
    QString m_unsure;       ///< the line about those that can't be ruled out
    QStringList m_unsureOf; ///< the paths it was last asked for
    /// Another server's torrent, its content at `content` on this machine.
    static omaseed::core::OwnershipTorrent onOther(const QString &content)
    {
        omaseed::core::OwnershipTorrent one;
        one.hash = QStringLiteral("second/0");
        one.otherServer = QStringLiteral("second");
        one.savePath = QFileInfo(content).path();
        one.contentPath = content;
        return one;
    }
    QDateTime m_at; ///< the controller's clock when set (make() reads it), the real one if not

    /// Hooks::checks, tied to the engine's client as App ties it.
    omaseed::core::CheckedStart *m_checks = nullptr;
    void makeChecks()
    {
        using omaseed::core::ApiError;
        using omaseed::core::CheckedStart;
        using omaseed::core::Done;
        using omaseed::core::Result;
        delete m_checks;
        m_checks = new CheckedStart(this);
        m_checks->setTorrents(m_engine->torrents());
        if (m_at.isValid())
            m_checks->setClock([this]() { return m_at; });
        connect(m_engine, &SyncEngine::synced, m_checks, &CheckedStart::onSynced);
        connect(m_checks, &CheckedStart::stopRequested, this, [this](const QStringList &hashes) {
            m_engine->client()->stop(hashes);
        });
        connect(m_checks, &CheckedStart::startRequested, this, [this](const QStringList &hashes) {
            m_engine->client()->start(hashes)->then(
                m_checks, [this, hashes](const Result<Done> &result) {
                    m_checks->onStartResult(hashes, result.isError() ? result.error() : ApiError());
                });
        });
        connect(m_checks, &CheckedStart::recheckRequested, this, [this](const QStringList &hashes) {
            m_engine->client()->recheck(hashes)->then(
                m_checks, [this, hashes](const Result<Done> &result) {
                    m_checks->onRecheckResult(hashes,
                                              result.isError() ? result.error() : ApiError());
                });
        });
    }
    /// Polls that show nothing new, until `server` was asked `call`.
    void pollUntil(const ActionServer &server, const QString &call)
    {
        for (int i = 0; i < 40 && !server.calls.contains(call); ++i) {
            Q_EMIT m_engine->synced(false);
            QTest::qWait(5);
        }
        QVERIFY2(server.calls.contains(call), qPrintable(server.calls.join(QStringLiteral(", "))));
    }
    void pollUntilRechecked()
    {
        for (int i = 0; i < 40 && m_move->rechecksLeft() > 0; ++i) {
            QTest::qWait(5);
            Q_EMIT m_engine->synced(false);
        }
        QCOMPARE(m_move->rechecksLeft(), 0);
    }

    /// The `checks` line that names a later move to undo first, or {}.
    static QVariantMap backFirstLine(const QVariantMap &plan)
    {
        for (const QVariant &line : plan.value(QStringLiteral("checks")).toList()) {
            if (line.toMap().contains(QStringLiteral("backFirst")))
                return line.toMap();
        }
        return {};
    }

    /// One poll that moves every torrent sent so far to its target.
    void landSent()
    {
        QJsonObject partial;
        for (const MoveJob::Entry &entry : m_move->job()->entries()) {
            if (entry.step == MoveJob::Step::Queued || entry.step == MoveJob::Step::Moving)
                partial.insert(entry.hash, QJsonObject{{QStringLiteral("save_path"), entry.to}});
        }
        qbtfeed::partial(*m_engine->torrents(), partial, {});
        Q_EMIT m_engine->synced(false);
    }

    // #377: a torrent added without a folder of its own (its files straight in the save path) is
    // known by its file list alone. Its files are never loose: not when the lists were lost to a
    // restart, not when one couldn't be read, not under a name given since the list was read.
    struct FlatGames
    {
        QTemporaryDir disks;
        QString games = disks.filePath(QStringLiteral("archive/games"));
        QString fast = disks.filePath(QStringLiteral("fast/games"));
        QString other = disks.filePath(QStringLiteral("archive/other"));
        FilesServer server;
        omaseed::core::QbtEngine client;
        qint64 free = 500LL << 30; ///< on the one drive, as this machine reads it
        omaseed::core::FreeSpaceProbe probe{[this](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = free;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        }};

        static void put(const QString &path)
        {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("12345678");
            file.flush();
            file.setFileTime(QDateTime::currentDateTime().addDays(-2),
                             QFileDevice::FileModificationTime);
        }
    };
    /// games: Arcade (a1, its own folder), Flat (f1, flat.bin straight in it), manual.pdf (no
    /// torrent's); other: Other (o1).
    void lay(FlatGames &at)
    {
        FlatGames::put(at.games + u"/Arcade/rom.bin");
        FlatGames::put(at.games + u"/flat.bin");
        FlatGames::put(at.games + u"/manual.pdf");
        FlatGames::put(at.other + u"/Other/o.bin");
        QVERIFY(QDir().mkpath(at.fast));
        at.server.files.insert(QStringLiteral("f1"), {{QStringLiteral("flat.bin"), 8}});
        at.client.setBaseUrl(at.server.url());
        m_engine->setClient(&at.client);
        QJsonObject flat = torrent(QStringLiteral("Flat"), at.games, 80);
        flat.insert(QStringLiteral("content_path"), at.games);
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("a1"), torrent(QStringLiteral("Arcade"), at.games, 8)},
                        {QStringLiteral("f1"), flat},
                        {QStringLiteral("o1"), torrent(QStringLiteral("Other"), at.other, 8)}});
        at.probe.setServer(at.games, 500LL << 30, omaseed::core::PathMap(), false);
        m_probe = &at.probe;
        make();
        m_move->setServer(QStringLiteral("home"));
    }
    static QString carryList()
    {
        return MoveJob::defaultFilePath(QStringLiteral("home"))
            .replace(QStringLiteral(".json"), QStringLiteral(".carry.json"));
    }
    /// The server's default drive with room, and full: 0 is a figure too (#407).
    static void roomOrFull()
    {
        QTest::addColumn<qint64>("free");
        QTest::newRow("room") << (500LL << 30);
        QTest::newRow("a full default drive") << qint64(0);
    }
    /// other's move to fast/other as a queued job or a move back keeps it, loose files with it.
    static QJsonObject carryPlan(const FlatGames &at, const QString &kind)
    {
        const QString fast = at.disks.filePath(QStringLiteral("fast/other"));
        QJsonObject spec{{QStringLiteral("kind"), kind},
                         {QStringLiteral("title"), QStringLiteral("other")}};
        if (kind == u"back") {
            const QFileInfo big(at.other + u"/big.bin");
            omaseed::core::CarryFile file;
            file.relative = QStringLiteral("big.bin");
            file.size = big.size();
            file.modified = big.lastModified();
            spec.insert(QStringLiteral("carryFrom"), at.other);
            spec.insert(QStringLiteral("carryTo"), fast);
            spec.insert(QStringLiteral("carryFiles"), omaseed::core::LooseCarry::toJson({file}));
        }
        return {{QStringLiteral("root"), at.other},
                {QStringLiteral("newPath"), fast},
                {QStringLiteral("carryLoose"), true},
                {QStringLiteral("items"),
                 QJsonArray{QJsonObject{{QStringLiteral("hash"), QStringLiteral("o1")},
                                        {QStringLiteral("name"), QStringLiteral("Other")},
                                        {QStringLiteral("from"), at.other},
                                        {QStringLiteral("to"), fast},
                                        {QStringLiteral("bytes"), 8},
                                        {QStringLiteral("kind"), QStringLiteral("move")}}}},
                {QStringLiteral("spec"), spec}};
    }
    /// The running move of games: Arcade lands, Flat fails and stays where it is.
    void landAllButFlat()
    {
        landSent();
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("a1"))->step, MoveJob::Step::Moved);
        m_move->job()->onSendResult({QStringLiteral("f1")},
                                    omaseed::core::ApiError(omaseed::core::ApiError::Kind::Conflict,
                                                            QStringLiteral("refused")));
        QCOMPARE(m_move->job()->entry(QStringLiteral("f1"))->step, MoveJob::Step::Failed);
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("carrying"));
    }
    QVariantMap looseOf(const FlatGames &at)
    {
        return m_move->plan(at.games, at.fast, true).value(QStringLiteral("loose")).toMap();
    }

    // DECISIONS C61: copies already there. src and dst both hold Album (c1), Single (k1); Other
    // (o1) is in src alone, for a move queued behind them.
    struct Copies
    {
        QTemporaryDir disks;
        QString src = disks.filePath(QStringLiteral("src"));
        QString dst = disks.filePath(QStringLiteral("dst"));
        QString far = disks.filePath(QStringLiteral("far"));
        QString home = disks.filePath(QStringLiteral("home"));
        ActionServer server;
        omaseed::core::QbtEngine client;
        qint64 free = 500LL << 30; ///< on the one drive, as this machine reads it
        omaseed::core::FreeSpaceProbe probe{[this](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = free;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        }};

        QJsonObject item(const QString &hash, const QString &name) const
        {
            return {{QStringLiteral("hash"), hash},
                    {QStringLiteral("name"), name},
                    {QStringLiteral("from"), src},
                    {QStringLiteral("to"), dst},
                    {QStringLiteral("bytes"), 8},
                    {QStringLiteral("kind"), QStringLiteral("useCopy")},
                    {QStringLiteral("copyFiles"),
                     QJsonArray{QJsonObject{{QStringLiteral("path"), name + u"/f.bin"},
                                            {QStringLiteral("size"), 8}}}},
                    {QStringLiteral("copyBytes"), 8}};
        }
        QJsonObject plan() const
        {
            return {{QStringLiteral("root"), src},
                    {QStringLiteral("newPath"), dst},
                    {QStringLiteral("items"),
                     QJsonArray{item(QStringLiteral("c1"), QStringLiteral("Album")),
                                item(QStringLiteral("k1"), QStringLiteral("Single"))}},
                    {QStringLiteral("spec"),
                     QJsonObject{{QStringLiteral("kind"), QStringLiteral("selection")},
                                 {QStringLiteral("title"), QStringLiteral("copies")},
                                 {QStringLiteral("useCopies"), true}}}};
        }
    };
    void lay(Copies &at)
    {
        for (const QString &file : {at.src + u"/Album/f.bin",
                                    at.src + u"/Single/f.bin",
                                    at.src + u"/Other/f.bin",
                                    at.dst + u"/Album/f.bin",
                                    at.dst + u"/Single/f.bin"})
            FlatGames::put(file);
        QVERIFY(QDir().mkpath(at.home));
        at.client.setBaseUrl(at.server.url());
        m_engine->setClient(&at.client);
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("c1"), torrent(QStringLiteral("Album"), at.src, 8)},
                        {QStringLiteral("k1"), torrent(QStringLiteral("Single"), at.src, 8)},
                        {QStringLiteral("o1"), torrent(QStringLiteral("Other"), at.src, 8)}});
        at.probe.setServer(at.home, 500LL << 30, omaseed::core::PathMap(), false);
        m_probe = &at.probe;
        make();
        m_move->setServer(QStringLiteral("home"));
        Q_EMIT m_engine->synced(false);
        m_move->job()->setShowDelay(std::chrono::milliseconds(0));
        QVERIFY(m_move->job()->startJson(at.plan(), QStringLiteral("home")));
        QTRY_VERIFY(m_move->shown());
    }
    /// One poll that shows `hash` with `fields`; returns before the event loop runs.
    void poll(const QString &hash, const QJsonObject &fields)
    {
        qbtfeed::partial(*m_engine->torrents(), QJsonObject{{hash, fields}}, {});
        Q_EMIT m_engine->synced(false);
    }
    /// The copy being pointed passes its check at the destination.
    void passCopy(const Copies &at, const QString &hash, const QString &name)
    {
        QCOMPARE(m_move->job()->entry(hash)->step, MoveJob::Step::Pointing);
        poll(hash,
             {{QStringLiteral("save_path"), at.dst},
              {QStringLiteral("content_path"), at.dst + u'/' + name},
              {QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        QCOMPARE(m_move->job()->entry(hash)->step, MoveJob::Step::Checking);
        poll(hash, {{QStringLiteral("state"), QStringLiteral("checkingUP")}});
        poll(hash, {{QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        QCOMPARE(m_move->job()->entry(hash)->step, MoveJob::Step::Checked);
    }

    /// Demo Disc (b2) is hybrid, both hashes; Open Arena (a1) is v1 only.
    void markHybrid()
    {
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("b2"),
                         QJsonObject{{QStringLiteral("infohash_v1"), QStringLiteral("b2v1")},
                                     {QStringLiteral("infohash_v2"), QStringLiteral("b2v2")}}},
                        {QStringLiteral("a1"),
                         QJsonObject{{QStringLiteral("infohash_v1"), QStringLiteral("a1v1")},
                                     {QStringLiteral("infohash_v2"), QString()}}}},
            {});
    }

    /// DECISIONS C21 (#144): games moved, Homebrew Pack (c3) lands, Demo Disc (b2, hybrid) and
    /// Open Arena (a1, v1 only) fail.
    void failAHybridAndAV1()
    {
        markHybrid();
        QVERIFY(m_engine->torrents()->torrent(QStringLiteral("b2")).isHybrid());
        QVERIFY(!m_engine->torrents()->torrent(QStringLiteral("a1")).isHybrid());
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        landSent(); // the first (c3) lands; b2 and a1 go
        m_move->job()->onSendResult(
            {QStringLiteral("b2"), QStringLiteral("a1")},
            omaseed::core::ApiError(omaseed::core::ApiError::Kind::Conflict,
                                    QStringLiteral("Cannot make save path")));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(m_move->failedHashes(), QStringList({QStringLiteral("b2"), QStringLiteral("a1")}));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_config.isValid());
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    }

    void init()
    {
        m_notices.clear();
        m_recents.clear();
        m_history.clear();
        m_probe = nullptr;
        m_others.clear();
        m_unsure.clear();
        m_at = QDateTime();
        delete m_engine;
        m_engine = new SyncEngine(this);
        qbtfeed::full(*m_engine->torrents(), library());
        make();
        QFile::remove(MoveJob::defaultFilePath(QStringLiteral("home")));
        QFile::remove(MoveJob::defaultFilePath(QStringLiteral("other")));
        QFile::remove(carryList());
    }

    void cleanup()
    {
        delete m_move;
        m_move = nullptr;
    }

    void foldersFollowTheList()
    {
        // F1: the rows come with a server, and go without one.
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        const QVariantMap games = m_move->folders()->figures(QStringLiteral("/mnt/archive/games"));
        QCOMPARE(games.value(QStringLiteral("count")).toInt(), 3);
        QCOMPARE(m_move->folderLine(QStringLiteral("/mnt/archive/games")),
                 QStringLiteral("3 torrents · 600 B on disk · 2 save paths · /mnt/archive/games"));
        QCOMPARE(m_move->folderOf(QStringLiteral("c3")),
                 QStringLiteral("/mnt/archive/games/handheld"));
        // Without a server (a demo) the rows stay, and there is no job to start.
        m_move->setServer(QString());
        QVERIFY(m_move->job() == nullptr);
        QVERIFY(!m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        qbtfeed::full(*m_engine->torrents(), {});
        QTRY_COMPARE(m_move->folders()->total(), 0);
    }

    void theSheetSaysWhatBlocks()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        const QString games = QStringLiteral("/mnt/archive/games");
        QVariantMap plan = m_move->plan(games, games, false);
        QCOMPARE(plan.value(QStringLiteral("canMove")).toBool(), false);
        QCOMPARE(plan.value(QStringLiteral("blocker")).toString(),
                 QStringLiteral("games is already there."));
        plan = m_move->plan(games, games + QStringLiteral("/new"), false);
        QCOMPARE(plan.value(QStringLiteral("blocker")).toString(),
                 QStringLiteral("That is inside games."));
        plan = m_move->plan(games, QString(), false);
        QCOMPARE(plan.value(QStringLiteral("blocker")).toString(),
                 QStringLiteral("Type the folder's new path."));

        plan = m_move->plan(games, QStringLiteral("/mnt/fast/games"), true);
        QVERIFY(plan.value(QStringLiteral("canMove")).toBool());
        QCOMPARE(plan.value(QStringLiteral("title")).toString(), QStringLiteral("Move games"));
        QCOMPARE(plan.value(QStringLiteral("header")).toString(),
                 QStringLiteral("3 torrents · 600 B on disk · on home"));
        QCOMPARE(plan.value(QStringLiteral("explain")).toString(),
                 QStringLiteral(
                     "games goes inside /mnt/fast. Each torrent keeps its place below games."));
        const QVariantList rows = plan.value(QStringLiteral("pathRows")).toList();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("to")).toString(),
                 QStringLiteral("/mnt/fast/games/handheld"));
        QCOMPARE(plan.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 3 torrents"));
        // S3: this machine can't see the server's disks here.
        const QStringList texts = checkTexts(plan);
        QVERIFY(texts.contains(QStringLiteral(
            "Writable: can't tell here. The first torrent goes alone and answers it.")));
        QVERIFY(texts.contains(
            QStringLiteral("Order: smallest first. Homebrew Pack (100 B) goes alone; the rest "
                           "follow, 3 at a time in qBittorrent's queue.")));
        const QVariantMap loose = plan.value(QStringLiteral("loose")).toMap();
        QCOMPARE(loose.value(QStringLiteral("state")).toString(), QStringLiteral("cantSee"));
        QCOMPARE(plan.value(QStringLiteral("carryOffered")).toBool(), false);
    }

    // #102, C16 L13: a server whose disks this machine can't see answers for them.
    void aRemoteServerListsWhatIsThere()
    {
        ListingServer server;
        server.folders.insert(QStringLiteral("/volume2/games"),
                              {QStringLiteral("/volume2/games/Open Arena"),
                               QStringLiteral("/volume2/games/notes.txt")});
        server.folders.insert(QStringLiteral("/mnt/archive/games"),
                              {QStringLiteral("/mnt/archive/games/Open Arena"),
                               QStringLiteral("/mnt/archive/games/Demo Disc"),
                               QStringLiteral("/mnt/archive/games/handheld"),
                               QStringLiteral("/mnt/archive/games/manual.pdf"),
                               QStringLiteral("/mnt/archive/games/Thumbs.db")});
        server.folders.insert(QStringLiteral("/mnt/archive/games/handheld"),
                              {QStringLiteral("/mnt/archive/games/handheld/Homebrew Pack"),
                               QStringLiteral("/mnt/archive/games/handheld/config")});
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client); // a new client empties the library: fill it again
        qbtfeed::full(*m_engine->torrents(), library());
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);

        const QString games = QStringLiteral("/mnt/archive/games");
        const QString target = QStringLiteral("/volume2/games");
        QVariantMap plan = m_move->plan(games, target, false);
        // Asked, and nothing goes before the answer.
        QCOMPARE(plan.value(QStringLiteral("canMove")).toBool(), false);
        QVERIFY(checkTexts(plan).contains(
            QStringLiteral("Asking home whether files with these torrents' names are already "
                           "where they go…")));
        QVERIFY(!m_move->start(games, target, false));
        QCOMPARE(plan.value(QStringLiteral("loose")).toMap().value(QStringLiteral("state")),
                 QVariant(QStringLiteral("reading")));

        QTRY_VERIFY(m_move->plan(games, target, false).value(QStringLiteral("canMove")).toBool());
        plan = m_move->plan(games, target, false);
        const QStringList texts = checkTexts(plan);
        QVERIFY(texts.constFirst().startsWith(QStringLiteral("omaseed can't see home's disks.")));
        QVERIFY(texts.contains(QStringLiteral(
            "1 left out: /volume2/games already has a file with their file's name (no torrent "
            "owns it). qBittorrent would keep that file and report the move as done.")));
        QCOMPARE(plan.value(QStringLiteral("moveHashes")).toStringList(),
                 QStringList({QStringLiteral("c3"), QStringLiteral("b2")}));
        QVERIFY(server.asked.contains(QStringLiteral("/volume2/games/handheld")));

        const QVariantMap loose = plan.value(QStringLiteral("loose")).toMap();
        QCOMPARE(loose.value(QStringLiteral("state")).toString(), QStringLiteral("onServer"));
        QCOMPARE(loose.value(QStringLiteral("count")).toInt(), 2);
        QCOMPARE(plan.value(QStringLiteral("carryOffered")).toBool(), false);
        const QVariantList rows = m_move->looseRows(games);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("path")).toString(),
                 QStringLiteral("games/manual.pdf"));
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("path")).toString(),
                 QStringLiteral("games/handheld/config"));
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("what")).toString(),
                 QStringLiteral("stays: omaseed can't see home's disks"));

        // Without a clash the server's check says so, once.
        plan = m_move->plan(games, QStringLiteral("/volume2/new-games"), false);
        QTRY_VERIFY(m_move->plan(games, QStringLiteral("/volume2/new-games"), false)
                        .value(QStringLiteral("canMove"))
                        .toBool());
        QVERIFY(checkTexts(m_move->plan(games, QStringLiteral("/volume2/new-games"), false))
                    .contains(QStringLiteral(
                        "Nothing already there. home listed where the torrents go.")));
        m_engine->setClient(nullptr);
    }

    void aQueuedMoveAsksAgainAfterARestart()
    {
        // #388: a restart loses what the server listed. The move that waited is checked again when
        // its turn comes, once the server has listed its folder: it isn't dropped meanwhile.
        ListingServer server;
        server.folders.insert(QStringLiteral("/volume2/films"), {});
        server.folders.insert(QStringLiteral("/volume2/games"),
                              {QStringLiteral("/volume2/games/Open Arena")});
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        qbtfeed::full(*m_engine->torrents(), library());
        m_move->setServer(QStringLiteral("home"));
        const auto start = [this](const QStringList &hashes, const QString &to) {
            QVERIFY(m_move->startSelection(hashes, to, QStringLiteral("oneFolder")));
        };
        start({QStringLiteral("d4")}, QStringLiteral("/volume2/films"));
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("d4")) != nullptr);
        start({QStringLiteral("a1"), QStringLiteral("b2")}, QStringLiteral("/volume2/games"));
        QTRY_COMPARE(m_move->queued().size(), 1);

        make();
        m_move->setServer(QStringLiteral("home"));
        QSignalSpy notes(m_move, &MoveController::note);
        QSignalSpy outcomes(m_move, &MoveController::outcome);
        server.asked.clear();
        landSent();
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("b2")) != nullptr);
        QVERIFY(server.asked.contains(QStringLiteral("/volume2/games")));
        QCOMPARE(m_move->job()->entry(QStringLiteral("a1"))->step, MoveJob::Step::LeftOut);
        QCOMPARE(m_move->job()->withServer(), 1);
        for (const QList<QVariant> &note : std::as_const(notes))
            QVERIFY2(!note.at(2).toBool(), qPrintable(note.at(0).toString()));

        // Nothing in it can move any more: dropped, and said as a failure (#403).
        start({QStringLiteral("c3")}, QStringLiteral("/volume2/next"));
        QTRY_COMPARE(m_move->queued().size(), 1);
        qbtfeed::partial(*m_engine->torrents(), {}, {QStringLiteral("c3")});
        outcomes.clear();
        landSent();
        QTRY_VERIFY(!outcomes.isEmpty() &&
                    outcomes.last().at(0).toMap().value(QStringLiteral("cause")).toString() ==
                        QStringLiteral("nothing in it can move any more"));
        const QVariantMap words =
            omaseed::core::ActionOutcome::fromMap(outcomes.last().at(0).toMap()).words();
        QCOMPARE(words.value(QStringLiteral("kind")).toString(), QStringLiteral("failed"));
        QCOMPARE(words.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Homebrew Pack didn't move"));
        m_engine->setClient(nullptr);
    }

    void aQueuedMoveWaitsForTheDisksAfterARestart_data()
    {
        QTest::addColumn<bool>("replaces");
        QTest::addColumn<bool>("known");
        QTest::addColumn<qint64>("free");
        QTest::newRow("disks known late") << true << true << (500LL << 30);
        QTest::newRow("a full default drive") << true << true << qint64(0); // #407
        QTest::newRow("never known, replaces") << true << false << (500LL << 30);
        QTest::newRow("never known, keeps") << false << false << (500LL << 30);
    }

    // #388: whether omaseed sees the server's disks isn't known with its first answer. Planned
    // before that, a queued move is sent over the file at its target, which Transmission replaces.
    void aQueuedMoveWaitsForTheDisksAfterARestart()
    {
        QFETCH(const bool, replaces);
        QFETCH(const bool, known);
        QFETCH(const qint64, free);
        FlatGames at;
        lay(at);
        at.free = free;
        omaseed::core::EngineFeatures features;
        features.moveReplacesFile = replaces;
        m_move->setFeatures(features);
        const QString far = at.disks.filePath(QStringLiteral("far"));
        const QString there = far + u"/Other";
        QVERIFY(QDir().mkpath(far));
        QVERIFY(
            m_move->startSelection({QStringLiteral("a1")}, at.fast, QStringLiteral("oneFolder")));
        QVERIFY(m_move->startSelection({QStringLiteral("o1")}, far, QStringLiteral("oneFolder")));
        QTRY_COMPARE(m_move->queued().size(), 1);
        FlatGames::put(there); // since it was asked for

        at.probe.setServer(QString(), 0, omaseed::core::PathMap(), false);
        make();
        m_move->setFeatures(features);
        m_move->setServer(QStringLiteral("home"));
        QSignalSpy outcomes(m_move, &MoveController::outcome);
        landSent();
        QTest::qWait(100);
        QCOMPARE(m_move->queued().size(), 1);
        QVERIFY(m_move->job()->entry(QStringLiteral("o1")) == nullptr);
        if (known)
            at.probe.setServer(at.games, free, omaseed::core::PathMap(), false);
        for (int poll = 0; poll < (known ? 1 : 31); ++poll)
            Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(m_move->queued().isEmpty());
        QCOMPARE(m_move->job()->entry(QStringLiteral("o1")) != nullptr, !replaces);
        if (replaces) {
            QTRY_VERIFY(!outcomes.isEmpty());
            QCOMPARE(
                outcomes.last().at(0).toMap().value(QStringLiteral("cause")).toString(),
                known ? QStringLiteral("nothing in it can move any more")
                      : QStringLiteral("names at the destination can't be checked on qBittorrent"));
        }
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void aQueuedMoveWithTheDefaultFolderMissing_data()
    {
        QTest::addColumn<bool>("replaces");
        QTest::newRow("replaces") << true;
        QTest::newRow("keeps") << false;
    }

    // #412, DECISIONS C85 RC3: the server has said that its default folder isn't there. Where a
    // file would be replaced a queued move goes with its next answer, as a new one does; elsewhere
    // it waits its 30 answers, as before.
    void aQueuedMoveWithTheDefaultFolderMissing()
    {
        QFETCH(const bool, replaces);
        FlatGames at;
        lay(at);
        const QString far = at.disks.filePath(QStringLiteral("far"));
        QVERIFY(
            m_move->startSelection({QStringLiteral("a1")}, at.fast, QStringLiteral("oneFolder")));
        QVERIFY(m_move->startSelection({QStringLiteral("o1")}, far, QStringLiteral("oneFolder")));
        QTRY_COMPARE(m_move->queued().size(), 1);

        at.probe.setServer(at.games, -1, omaseed::core::PathMap(), false);
        qbtfeed::serverState(*m_engine->globalState(),
                             QJsonObject{{QStringLiteral("free_space_on_disk"), -1}});
        make();
        omaseed::core::EngineFeatures features;
        features.moveReplacesFile = replaces;
        m_move->setFeatures(features);
        m_move->setServer(QStringLiteral("home"));
        QSignalSpy outcomes(m_move, &MoveController::outcome);
        landSent();
        QTest::qWait(100);
        QCOMPARE(m_move->queued().size(), replaces ? 0 : 1);
        for (int poll = 0; poll < 31; ++poll)
            Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("o1")) != nullptr);
        for (const QList<QVariant> &outcome : std::as_const(outcomes))
            QVERIFY(!outcome.at(0).toMap().contains(QStringLiteral("failedHashes")) ||
                    outcome.at(0).toMap().value(QStringLiteral("failedHashes")).toList().isEmpty());
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // #388: an edit of the server empties the list until it answers again. Nothing that waits is
    // judged on that: not a queued move, not a source copy still to delete.
    void anEditJudgesNoQueuedMoveBeforeTheServerAnswers()
    {
        FlatGames at;
        lay(at);
        const QString far = at.disks.filePath(QStringLiteral("far"));
        QVERIFY(QDir().mkpath(far));
        QVERIFY(
            m_move->startSelection({QStringLiteral("a1")}, at.fast, QStringLiteral("oneFolder")));
        QVERIFY(m_move->startSelection({QStringLiteral("o1")}, far, QStringLiteral("oneFolder")));
        QTRY_COMPARE(m_move->queued().size(), 1);
        at.probe.setServer(QString(), 0, omaseed::core::PathMap(), false);
        landSent(); // it waits for the disks

        m_move->leaveServer();
        qbtfeed::full(*m_engine->torrents(), {});
        m_move->setServer(QStringLiteral("home"));
        QTest::qWait(50);
        at.probe.setServer(at.games, 500LL << 30, omaseed::core::PathMap(), false);
        m_move->setFeatures(omaseed::core::EngineFeatures());
        QTest::qWait(50);
        QCOMPARE(m_move->queued().size(), 1);
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("o1"), torrent(QStringLiteral("Other"), at.other, 8)}});
        Q_EMIT m_engine->synced(true);
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("o1")) != nullptr);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void anEditForgetsNoSourceCopyStillToDelete_data() { roomOrFull(); }
    void anEditForgetsNoSourceCopyStillToDelete()
    {
        QFETCH(const qint64, free);
        Copies at;
        lay(at);
        at.free = free;
        at.probe.setServer(QString(), 0, omaseed::core::PathMap(), false); // so the deletes wait
        const bool albumFirst =
            m_move->job()->entry(QStringLiteral("c1"))->step == MoveJob::Step::Pointing;
        const QStringList order = albumFirst
                                      ? QStringList{QStringLiteral("c1"), QStringLiteral("k1")}
                                      : QStringList{QStringLiteral("k1"), QStringLiteral("c1")};
        for (const QString &hash : order)
            passCopy(at, hash, hash == u"c1" ? QStringLiteral("Album") : QStringLiteral("Single"));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));

        m_move->leaveServer();
        qbtfeed::full(*m_engine->torrents(), {});
        m_move->setServer(QStringLiteral("home"));
        m_move->closeSummary();
        QTest::qWait(50);
        at.probe.setServer(at.home, free, omaseed::core::PathMap(), false);
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("c1"), torrent(QStringLiteral("Album"), at.dst, 8)},
                        {QStringLiteral("k1"), torrent(QStringLiteral("Single"), at.dst, 8)}});
        Q_EMIT m_engine->synced(true);
        QTRY_VERIFY(!QFile::exists(at.src + u"/Album/f.bin"));
        QTRY_VERIFY(!QFile::exists(at.src + u"/Single/f.bin"));
        m_engine->setClient(nullptr);
    }

    void aNewMoveWaitsForTheDisks_data() { aQueuedMoveWaitsForTheDisksAfterARestart_data(); }

    // #388: a move asked for right after omaseed starts, before it knows whether it sees the disks:
    // sent then, Transmission would replace the file at its target.
    void aNewMoveWaitsForTheDisks()
    {
        QFETCH(const bool, replaces);
        QFETCH(const bool, known);
        QFETCH(const qint64, free);
        FlatGames at;
        lay(at);
        at.free = free;
        const QString far = at.disks.filePath(QStringLiteral("far"));
        FlatGames::put(far + u"/Other");
        at.probe.setServer(QString(), 0, omaseed::core::PathMap(), false);
        omaseed::core::EngineFeatures features;
        features.moveReplacesFile = replaces;
        m_move->setFeatures(features);
        Q_EMIT m_engine->synced(false);
        QSignalSpy outcomes(m_move, &MoveController::outcome);
        const auto pending = [&]() {
            return m_move->planSelection({QStringLiteral("o1")}, far, QStringLiteral("oneFolder"))
                .value(QStringLiteral("pending"))
                .toBool();
        };
        QVERIFY(m_move->startSelection({QStringLiteral("o1")}, far, QStringLiteral("oneFolder")));
        QTest::qWait(100);
        QVERIFY(m_move->job()->entry(QStringLiteral("o1")) == nullptr);
        QVERIFY(pending()); // what an agent's move waits on
        QSignalSpy plans(m_move, &MoveController::planChanged);
        if (known)
            at.probe.setServer(at.games, free, omaseed::core::PathMap(), false);
        for (int poll = 0; poll < (known ? 1 : 31); ++poll)
            Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(!plans.isEmpty());
        QTRY_VERIFY(!pending());
        if (replaces) {
            QTRY_COMPARE(outcomes.size(), 1);
            const QString cause =
                outcomes.last().at(0).toMap().value(QStringLiteral("cause")).toString();
            if (known)
                QVERIFY2(cause.startsWith(QStringLiteral("Nothing to move")), qPrintable(cause));
            else
                QCOMPARE(cause,
                         QStringLiteral("names at the destination can't be checked on "
                                        "qBittorrent"));
        }
        QCOMPARE(m_move->job()->entry(QStringLiteral("o1")) != nullptr, !replaces);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void anAnswerWithoutAFigureIsNotWaitedFor_data()
    {
        QTest::addColumn<qint64>("free");
        QTest::newRow("a full drive") << qint64(0);
        QTest::newRow("its folder isn't there") << qint64(-1);
    }

    // #388: a full default drive is an answer too, and so is "can't tell" (-1, a default folder
    // that isn't there): nothing more would come to wait for.
    void anAnswerWithoutAFigureIsNotWaitedFor()
    {
        QFETCH(const qint64, free);
        FlatGames at;
        lay(at);
        at.free = std::max<qint64>(0, free);
        at.probe.setServer(at.games, free, omaseed::core::PathMap(), false);
        qbtfeed::serverState(*m_engine->globalState(),
                             QJsonObject{{QStringLiteral("free_space_on_disk"), free}});
        QVERIFY(
            m_move->startSelection({QStringLiteral("o1")}, at.fast, QStringLiteral("oneFolder")));
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("o1")) != nullptr);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // #407: qBittorrent before 5.2 says 0 until it first measured. One this machine's own reading
    // of that folder disputes is an answer only once the server has said it a few times.
    void aZeroThisMachineDisputesWaitsAMoment()
    {
        FlatGames at;
        lay(at);
        at.probe.setServer(at.games, 0, omaseed::core::PathMap(), false);
        qbtfeed::serverState(*m_engine->globalState(),
                             QJsonObject{{QStringLiteral("free_space_on_disk"), 0}});
        QVERIFY(
            m_move->startSelection({QStringLiteral("o1")}, at.fast, QStringLiteral("oneFolder")));
        Q_EMIT m_engine->synced(false);
        QTest::qWait(100);
        QVERIFY(m_move->job()->entry(QStringLiteral("o1")) == nullptr);
        for (int poll = 0; poll < 2; ++poll)
            Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("o1")) != nullptr);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // The same for a 0 that comes after a figure: a qBittorrent started again in the same session
    // hasn't measured either, whatever it answered before.
    void aZeroAfterAFigureWaitsAgain()
    {
        FlatGames at;
        lay(at);
        const auto says = [&](qint64 free, int polls) {
            at.probe.setServer(at.games, free, omaseed::core::PathMap(), false);
            qbtfeed::serverState(*m_engine->globalState(),
                                 QJsonObject{{QStringLiteral("free_space_on_disk"), free}});
            for (int poll = 0; poll < polls; ++poll)
                Q_EMIT m_engine->synced(false);
        };
        says(0, 3);
        says(at.free, 1);
        says(0, 1);
        QVERIFY(
            m_move->startSelection({QStringLiteral("o1")}, at.fast, QStringLiteral("oneFolder")));
        QTest::qWait(100);
        QVERIFY(m_move->job()->entry(QStringLiteral("o1")) == nullptr);
        says(0, 2);
        QTRY_VERIFY(m_move->job()->entry(QStringLiteral("o1")) != nullptr);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void aServerThatCantListSaysSo()
    {
        ListingServer server;
        server.unsupported = true;
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client); // a new client empties the library: fill it again
        qbtfeed::full(*m_engine->torrents(), library());
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);

        const QString games = QStringLiteral("/mnt/archive/games");
        const QString target = QStringLiteral("/volume2/games");
        m_move->plan(games, target, false);
        QTRY_VERIFY(m_move->plan(games, target, false).value(QStringLiteral("canMove")).toBool());
        const QVariantMap plan = m_move->plan(games, target, false);
        QVERIFY(checkTexts(plan).contains(
            QStringLiteral("Files already there: can't tell. home's qBittorrent can't list its "
                           "folders to omaseed.")));
        QCOMPARE(plan.value(QStringLiteral("loose")).toMap().value(QStringLiteral("state")),
                 QVariant(QStringLiteral("cantSee")));
        // Asked once; the server's answer stands for the rest of the session.
        const int asked = int(server.asked.size());
        m_move->plan(games, QStringLiteral("/volume2/other"), false);
        QTest::qWait(200);
        QCOMPARE(int(server.asked.size()), asked);
        m_engine->setClient(nullptr);
    }

    void aJobFromStartToSummary()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QSignalSpy changed(m_move, &MoveController::changed);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        QVERIFY(changed.count() > 0);
        QVERIFY(m_move->active());
        QCOMPARE(m_move->stateName(), QStringLiteral("running"));
        // M12: smallest first.
        QCOMPARE(m_move->jobHashes(),
                 QStringList({QStringLiteral("c3"), QStringLiteral("b2"), QStringLiteral("a1")}));
        QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("kind")).toString(), QStringLiteral("accent"));
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Moving games to /mnt/fast/games"));
        QVERIFY(band.value(QStringLiteral("line"))
                    .toString()
                    .startsWith(QStringLiteral("0 of 3 · 0 of 600 B · 0 %")));
        // M6: the first goes alone; it is "queued" until a poll reads it moving.
        QCOMPARE(m_move->stepFor(QStringLiteral("c3")).value(QStringLiteral("text")).toString(),
                 QStringLiteral("queued"));
        QCOMPARE(m_move->stepFor(QStringLiteral("a1")).value(QStringLiteral("text")).toString(),
                 QStringLiteral("waiting"));
        QVERIFY(m_move->stepFor(QStringLiteral("d4")).isEmpty());
        QCOMPARE(m_move->trayLine(), QStringLiteral("Moving games: 0 %"));
        QCOMPARE(
            m_move->quitLine(),
            QStringLiteral(
                "0 of 3 moved. Quitting pauses it: the 1 with qBittorrent finishes, and the rest "
                "wait until omaseed runs again."));
        // F3: the marks.
        QTRY_COMPARE(
            m_move->folders()->index(1).data(omaseed::core::FolderModel::MarkRole).toString(),
            QStringLiteral("0 %"));

        // The polls land them.
        for (int poll = 0; poll < 6 && m_move->stateName() != QStringLiteral("done"); ++poll)
            landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY(!m_move->active());
        band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("kind")).toString(), QStringLiteral("green"));
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("games moved to /mnt/fast/games"));
        QCOMPARE(m_move->trayLine(), QString());
        // E2: one notice.
        QCOMPARE(m_notices, QStringList({QStringLiteral("games moved | 3 moved")}));
        QVERIFY(m_move->detailsText().contains(
            QStringLiteral("moved · Homebrew Pack · /mnt/archive/games/handheld → "
                           "/mnt/fast/games/handheld")));

        // The summary stays across a restart until it is closed (M13).
        make();
        m_move->setServer(QStringLiteral("home"));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        m_move->closeSummary();
        QCOMPARE(m_move->stateName(), QStringLiteral("idle"));
        QVERIFY(m_move->band().isEmpty());
        make();
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(!m_move->shown());
    }

    // #98, M17: after the torrents, the files no torrent owns follow; the summary says so, and
    // keeps saying so after a restart.
    void looseFilesFollowTheTorrents()
    {
        QTemporaryDir disks;
        const QString games = disks.filePath(QStringLiteral("archive/games"));
        const QString fast = disks.filePath(QStringLiteral("fast/games"));
        const auto put = [](const QString &path, const QByteArray &bytes, bool old) {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
            file.flush();
            if (old)
                file.setFileTime(QDateTime::currentDateTime().addDays(-2),
                                 QFileDevice::FileModificationTime);
        };
        put(games + u"/Open Arena/arena.bin", "torrent's own", true);
        put(games + u"/handheld/Homebrew Pack/pack.bin", "torrent's own", true);
        put(games + u"/manual.pdf", "loose", true);
        put(games + u"/handheld/saves/slot1.sav", "loose too", true);
        put(games + u"/still-writing.part.mkv", "recent", false);
        put(games + u"/Thumbs.db", "never counts", true);

        QJsonObject list{
            {QStringLiteral("a1"), torrent(QStringLiteral("Open Arena"), games, 300)},
            {QStringLiteral("c3"),
             torrent(QStringLiteral("Homebrew Pack"), games + u"/handheld", 100)},
        };
        qbtfeed::full(*m_engine->torrents(), list);
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(games, 500LL << 30, omaseed::core::PathMap(), false);
        QVERIFY(probe.seesServerDisks());
        const auto withProbe = [&]() {
            delete m_move;
            m_move = new MoveController(this);
            MoveController::Hooks hooks;
            hooks.engine = m_engine;
            hooks.probe = &probe;
            hooks.lowDiskBytes = []() { return qint64(0); };
            hooks.serverName = []() { return QStringLiteral("home"); };
            hooks.notify = [this](const QString &summary, const QString &body) {
                m_notices << summary + QStringLiteral(" | ") + body;
            };
            m_move->setHooks(std::move(hooks));
            m_move->setServer(QStringLiteral("home"));
        };
        withProbe();

        // The sheet's dry run.
        m_move->plan(games, fast, true);
        QTRY_COMPARE(m_move->looseRows(games).size(), 4);
        QVERIFY(m_move->start(games, fast, true));
        for (int poll = 0; poll < 6 && m_move->stateName() == QStringLiteral("running"); ++poll)
            landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));

        QCOMPARE(QFile(fast + u"/manual.pdf").exists(), true);
        QCOMPARE(QFile(fast + u"/handheld/saves/slot1.sav").exists(), true);
        QVERIFY(!QFile::exists(games + u"/manual.pdf"));
        QVERIFY(!QFileInfo::exists(games + u"/handheld/saves")); // left empty, so removed
        QVERIFY(QFile::exists(games + u"/still-writing.part.mkv"));
        QVERIFY(QFile::exists(games + u"/Thumbs.db"));

        QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("games moved, loose files too"));
        const QString line = band.value(QStringLiteral("line")).toString();
        QVERIFY2(line.startsWith(QStringLiteral("2 torrents and 2 files at ") + fast),
                 qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("stayed at %1: 1 recent file").arg(games)),
                 qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("1 empty folder removed there")), qPrintable(line));
        QStringList keys;
        for (const QVariant &action : band.value(QStringLiteral("actions")).toList())
            keys << action.toMap().value(QStringLiteral("id")).toString();
        QVERIFY2(keys.contains(QStringLiteral("stayed")), qPrintable(keys.join(u',')));
        QCOMPARE(m_notices.size(), 1);
        QVERIFY2(m_notices.first().contains(QStringLiteral("2 loose files carried")),
                 qPrintable(m_notices.first()));
        const QVariantList rows = m_move->carryRows();
        QCOMPARE(rows.size(), 3);
        QVERIFY(rows.first()
                    .toMap()
                    .value(QStringLiteral("what"))
                    .toString()
                    .startsWith(QStringLiteral("stays: ")));

        // The record survives a restart, and goes with the summary.
        withProbe();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("games moved, loose files too"));
        m_move->closeSummary();
        QVERIFY(
            !QFile::exists(MoveJob::defaultFilePath(QStringLiteral("home"))
                               .replace(QStringLiteral(".json"), QStringLiteral(".carry.json"))));
        delete m_move;
        m_move = nullptr;
    }

    // #397: a file of a torrent that reaches the folder by another path (a symlink here) is not
    // loose, so the move never carries it off; #376: nor is anything while a list that could name
    // it can't be read.
    void anotherPathsFilesAreNotLoose()
    {
        QTemporaryDir disks;
        const QString games = disks.filePath(QStringLiteral("games"));
        const QString alias = disks.filePath(QStringLiteral("alias"));
        for (const char *name : {"manual.pdf", "Arcade/rom.bin", "flat.bin"}) {
            const QString path = games + QLatin1Char('/') + QLatin1String(name);
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("12345678");
            file.flush();
            file.setFileTime(QDateTime::currentDateTime().addDays(-2),
                             QFileDevice::FileModificationTime);
        }
        QVERIFY(QFile::link(games, alias));
        FilesServer server;
        QVERIFY(server.isListening());
        server.files.insert(QStringLiteral("f1"), {{QStringLiteral("flat.bin"), 8}});
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        QJsonObject flat = torrent(QStringLiteral("Flat"), alias, 8);
        flat.insert(QStringLiteral("content_path"), alias); // no folder of its own
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("a1"), torrent(QStringLiteral("Arcade"), alias, 8)},
                        {QStringLiteral("f1"), flat}});
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(games, 500LL << 30, omaseed::core::PathMap(), false);
        m_probe = &probe;
        const auto loose = [&]() {
            make();
            m_move->setServer(QStringLiteral("home"));
            const auto read = [&]() {
                return m_move->plan(games, disks.filePath(QStringLiteral("to")), true)
                    .value(QStringLiteral("loose"))
                    .toMap();
            };
            [&]() {
                QTRY_VERIFY(read().value(QStringLiteral("state")) != QStringLiteral("reading"));
            }();
            return read();
        };
        const QVariantMap known = loose();
        QCOMPARE(known.value(QStringLiteral("state")).toString(), QStringLiteral("done"));
        QCOMPARE(known.value(QStringLiteral("count")).toInt(), 1); // manual.pdf
        server.refused.insert(QStringLiteral("f1"));
        QCOMPARE(loose().value(QStringLiteral("state")).toString(), QStringLiteral("incomplete"));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // #355: a walk that began before a torrent's list was in, and ended after it: the folder was
    // called "couldn't be read whole" for the next minute. It is walked again with the list; a
    // list the server refused ends it.
    void aListThatComesInDuringTheWalkCounts_data()
    {
        QTest::addColumn<bool>("refused");
        QTest::addColumn<QString>("state");
        QTest::newRow("given") << false << QStringLiteral("done");
        QTest::newRow("refused") << true << QStringLiteral("incomplete");
    }
    void aListThatComesInDuringTheWalkCounts()
    {
        QFETCH(bool, refused);
        QFETCH(QString, state);
        FlatGames at;
        lay(at);
        // Both saved by another path: only the walk finds that Flat's files are in games, and asks.
        const QString alias = at.disks.filePath(QStringLiteral("alias"));
        QVERIFY(QFile::link(at.games, alias));
        qbtfeed::partial(*m_engine->torrents(),
                         QJsonObject{{QStringLiteral("f1"),
                                      QJsonObject{{QStringLiteral("save_path"), alias},
                                                  {QStringLiteral("content_path"), alias}}},
                                     {QStringLiteral("a1"),
                                      QJsonObject{{QStringLiteral("save_path"), alias},
                                                  {QStringLiteral("content_path"),
                                                   alias + QStringLiteral("/Arcade")}}}},
                         {});
        if (refused)
            at.server.refused.insert(QStringLiteral("f1"));
        // The sheet is read again while the list is on its way: another walk, without it.
        std::unique_ptr<BusyPool> busy;
        QSignalSpy listed(m_move, &MoveController::planChanged);
        at.server.onAsked = [&]() {
            if (busy)
                return;
            busy = std::make_unique<BusyPool>();
            looseOf(at);
            listed.clear();
        };
        looseOf(at);
        QTRY_VERIFY(busy != nullptr);
        QTRY_VERIFY(!listed.isEmpty());
        QCOMPARE(looseOf(at).value(QStringLiteral("state")).toString(), QStringLiteral("reading"));
        busy.reset();
        QVariantMap loose;
        QTRY_VERIFY((loose = looseOf(at)).value(QStringLiteral("state")) !=
                    QStringLiteral("reading"));
        QCOMPARE(loose.value(QStringLiteral("state")).toString(), state);
        if (!refused)
            QCOMPARE(loose.value(QStringLiteral("count")).toInt(), 1); // manual.pdf
        QCOMPARE(at.server.asked, QStringList{QStringLiteral("f1")});
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void anotherServersFilesAreNotLoose_data()
    {
        QTest::addColumn<QString>("uses");
        QTest::addColumn<bool>("listed");
        QTest::addColumn<bool>("stays");
        QTest::newRow("nothing there")
            << QStringLiteral("archive/games/other.pdf") << true << false;
        QTest::newRow("the file") << QStringLiteral("archive/games/manual.pdf") << true << true;
        QTest::newRow("one with no folder of its own")
            << QStringLiteral("archive/games") << true << true;
        QTest::newRow("the same, its list unknown")
            << QStringLiteral("archive/games") << false << true;
    }

    // C85 RC1: a file only another saved server's torrent uses isn't loose: it stays where it is.
    void anotherServersFilesAreNotLoose()
    {
        QFETCH(const QString, uses);
        QFETCH(const bool, listed);
        QFETCH(const bool, stays);
        FlatGames at;
        omaseed::core::OwnershipTorrent other = onOther(at.disks.filePath(uses));
        if (other.contentPath == at.games) {
            other.savePath = at.games;
            other.filesKnown = listed;
            if (listed)
                other.files.append({QStringLiteral("manual.pdf"), 8, 8});
        }
        m_others = {other};
        lay(at);
        QTRY_COMPARE(looseOf(at).value(QStringLiteral("state")).toString(), QStringLiteral("done"));
        QCOMPARE(looseOf(at).value(QStringLiteral("count")).toInt(), stays ? 0 : 1);
        QVERIFY(m_move->start(at.games, at.fast, true));
        landAllButFlat();
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(QFile::exists(at.games + u"/manual.pdf"), stays);
        QCOMPARE(QFile::exists(at.fast + u"/manual.pdf"), !stays);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // C85 RC1: a saved server nothing rules out starts the carry's tick off, with a line.
    void aServerNotRuledOutStartsTheCarryOff()
    {
        FlatGames at;
        lay(at);
        QTRY_COMPARE(looseOf(at).value(QStringLiteral("count")).toInt(), 1);
        QVERIFY(
            m_move->plan(at.games, at.fast, true).value(QStringLiteral("carryDefault")).toBool());
        m_unsure = QStringLiteral("second may use these files too.");
        const QVariantMap plan = m_move->plan(at.games, at.fast, false);
        QVERIFY(plan.value(QStringLiteral("carryOffered")).toBool());
        QVERIFY(!plan.value(QStringLiteral("carryDefault")).toBool());
        QVERIFY(m_unsureOf.contains(at.games));
        QVERIFY(m_unsureOf.contains(at.games + u"/manual.pdf"));
        QStringList said;
        for (const QVariant &row :
             plan.value(QStringLiteral("loose")).toMap().value(QStringLiteral("rows")).toList())
            said << row.toMap().value(QStringLiteral("text")).toString();
        QCOMPARE(said.value(1), m_unsure);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void anotherServersFilesKeepTheSource_data()
    {
        QTest::addColumn<QString>("uses");
        QTest::addColumn<bool>("stays");
        QTest::newRow("nothing there") << QStringLiteral("src/Unrelated") << false;
        QTest::newRow("the same folder") << QStringLiteral("src/Album") << true;
    }

    // C85 RC1: a source copy another saved server's torrent uses stays, as one of this server's
    // would keep it (C61 FT6).
    void anotherServersFilesKeepTheSource()
    {
        QFETCH(const QString, uses);
        QFETCH(const bool, stays);
        Copies at;
        m_others = {onOther(at.disks.filePath(uses))};
        lay(at);
        const bool albumFirst =
            m_move->job()->entry(QStringLiteral("c1"))->step == MoveJob::Step::Pointing;
        for (const bool album : {albumFirst, !albumFirst})
            passCopy(at,
                     album ? QStringLiteral("c1") : QStringLiteral("k1"),
                     album ? QStringLiteral("Album") : QStringLiteral("Single"));
        QTRY_VERIFY(!QFile::exists(at.src + u"/Single/f.bin"));
        const auto line = [this]() {
            return m_move->band().value(QStringLiteral("line")).toString();
        };
        if (stays) {
            QTRY_VERIFY(line().contains(QStringLiteral("1 copy stays: another torrent seeds it")));
            QVERIFY(QFile::exists(at.src + u"/Album/f.bin"));
        } else {
            QTRY_VERIFY(!QFile::exists(at.src + u"/Album/f.bin"));
        }
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void aQueuedMovesCarryReadsTheListsARestartLost()
    {
        FlatGames at;
        lay(at);
        QVERIFY(m_move->start(at.other, at.disks.filePath(QStringLiteral("fast/other")), false));
        m_move->start(at.games, at.fast, true);
        QCOMPARE(m_move->job()->queuedTitles().size(), 1);
        // omaseed starts again: the lists are gone, and the queued move has no dry run kept.
        make();
        m_move->setServer(QStringLiteral("home"));
        landSent();
        QTRY_COMPARE(m_move->job()->root(), at.games);
        at.server.asked.clear();
        landAllButFlat();
        landSent(); // a poll: the server answers
        QTRY_VERIFY(m_move->stateName() != QStringLiteral("carrying"));
        QCOMPARE(at.server.asked, QStringList({QStringLiteral("f1")}));
        QVERIFY(QFile::exists(at.games + u"/flat.bin")); // Flat's, still there
        QVERIFY(!QFile::exists(at.fast + u"/flat.bin"));
        QVERIFY(QFile::exists(at.fast + u"/manual.pdf")); // no torrent's: carried
        QVERIFY(!QFile::exists(at.games + u"/manual.pdf"));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void aCarryTakesNothingWhileAListCantBeRead()
    {
        FlatGames at;
        lay(at);
        QVERIFY(m_move->start(at.other, at.disks.filePath(QStringLiteral("fast/other")), false));
        m_move->start(at.games, at.fast, true);
        make();
        m_move->setServer(QStringLiteral("home"));
        landSent();
        QTRY_COMPARE(m_move->job()->root(), at.games);
        at.server.refused.insert(QStringLiteral("f1"));
        landAllButFlat();
        for (int poll = 0; poll < 20 && m_move->stateName() == QStringLiteral("carrying"); ++poll) {
            landSent();
            QTest::qWait(50);
        }
        QVERIFY(m_move->stateName() != QStringLiteral("carrying")); // it doesn't wait for good
        QVERIFY(QFile::exists(at.games + u"/flat.bin"));
        QVERIFY(QFile::exists(at.games + u"/manual.pdf"));
        const QVariantList rows = m_move->carryRows();
        QVERIFY(!rows.isEmpty());
        QCOMPARE(rows.constFirst().toMap().value(QStringLiteral("what")).toString(),
                 QStringLiteral("stays: a torrent's files there aren't known"));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void aCarryTakenUpAfterARestartWaitsForTheTorrents()
    {
        FlatGames at;
        lay(at);
        QVERIFY(m_move->start(at.games, at.fast, true));
        landAllButFlat();
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        // omaseed was killed while it carried, before the dry run was written.
        const QString path = MoveJob::defaultFilePath(QStringLiteral("home"));
        delete m_move;
        m_move = nullptr;
        QFile::remove(
            QString(path).replace(QStringLiteral(".json"), QStringLiteral(".carry.json")));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        json.insert(QStringLiteral("state"), QStringLiteral("Carrying"));
        file.resize(0);
        file.seek(0);
        file.write(QJsonDocument(json).toJson());
        file.close();
        FlatGames::put(at.games + u"/manual.pdf"); // still to carry
        QFile::remove(at.fast + u"/manual.pdf");
        qbtfeed::full(*m_engine->torrents(), QJsonObject());

        // Before the server's first answer no torrent is known: nothing is taken yet.
        make();
        m_move->setServer(QStringLiteral("home"));
        QTest::qWait(300);
        QVERIFY(QFile::exists(at.games + u"/flat.bin"));
        QCOMPARE(m_move->stateName(), QStringLiteral("carrying"));
        QJsonObject flat = torrent(QStringLiteral("Flat"), at.games, 80);
        flat.insert(QStringLiteral("content_path"), at.games);
        qbtfeed::full(*m_engine->torrents(), QJsonObject{{QStringLiteral("f1"), flat}});
        Q_EMIT m_engine->synced(true);
        QTRY_VERIFY(m_move->stateName() != QStringLiteral("carrying"));
        QVERIFY(QFile::exists(at.games + u"/flat.bin"));
        QVERIFY(QFile::exists(at.fast + u"/manual.pdf"));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // #388: after a kill the carry waits until omaseed knows whether it sees the server's disks
    // (its save path and free space come after the first answer), rather than end with nothing.
    void aCarryTakenUpAfterARestartWaitsForTheDisks_data() { roomOrFull(); }
    void aCarryTakenUpAfterARestartWaitsForTheDisks()
    {
        QFETCH(const qint64, free);
        FlatGames at;
        lay(at);
        at.free = free;
        FlatGames::put(at.other + u"/notes.txt");
        QVERIFY(m_move->job()->startJson(carryPlan(at, QStringLiteral("folder")),
                                         QStringLiteral("home")));
        QJsonObject json = m_move->job()->toJson();
        json.insert(QStringLiteral("state"), QStringLiteral("Carrying"));
        QJsonArray entries = json.value(QStringLiteral("entries")).toArray();
        QJsonObject entry = entries.at(0).toObject();
        entry.insert(QStringLiteral("step"), QStringLiteral("Moved"));
        entries.replace(0, entry);
        json.insert(QStringLiteral("entries"), entries);
        delete m_move;
        m_move = nullptr;
        QFile file(MoveJob::defaultFilePath(QStringLiteral("home")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(QJsonDocument(json).toJson());
        file.close();

        const QString fast = at.disks.filePath(QStringLiteral("fast/other"));
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("o1"),
                         QJsonObject{{QStringLiteral("save_path"), fast},
                                     {QStringLiteral("content_path"), fast + u"/Other"}}}},
            {});
        at.probe.setServer(QString(), 0, omaseed::core::PathMap(), false);
        make();
        m_move->setServer(QStringLiteral("home"));
        Q_EMIT m_engine->synced(true);
        QTest::qWait(200);
        QCOMPARE(m_move->stateName(), QStringLiteral("carrying"));
        QVERIFY(QFile::exists(at.other + u"/notes.txt"));
        at.probe.setServer(at.games, free, omaseed::core::PathMap(), false);
        Q_EMIT m_engine->synced(false);
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY(QFile::exists(fast + u"/notes.txt"));
        QVERIFY(!QFile::exists(at.other + u"/notes.txt"));

        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // #388: what a carry takes is written down before its first file, for a queued move and a
    // move back too: a kill halfway leaves the list to go on from.
    void aCarrysListIsKeptBeforeItsFirstFile_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("a move that waited behind another") << QStringLiteral("folder");
        QTest::newRow("a move back") << QStringLiteral("back");
    }
    void aCarrysListIsKeptBeforeItsFirstFile()
    {
        QFETCH(const QString, kind);
        FlatGames at;
        lay(at);
        // The same big file (sparse) at both ends: compared for a while before the first goes.
        const QString fast = at.disks.filePath(QStringLiteral("fast/other"));
        for (const QString &folder : {at.other, fast}) {
            FlatGames::put(folder + u"/big.bin");
            QFile big(folder + u"/big.bin");
            QVERIFY(big.open(QIODevice::ReadWrite));
            QVERIFY(big.resize(600LL << 20));
            big.setFileTime(QDateTime::currentDateTime().addDays(-2),
                            QFileDevice::FileModificationTime);
        }
        QVERIFY(m_move->job()->startJson(carryPlan(at, kind), QStringLiteral("home")));
        landSent();
        Q_EMIT m_engine->synced(false);
        const QString list = carryList();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(list), 20000);
        QVERIFY(QFile::exists(at.other + u"/big.bin")); // not taken yet
        QFile file(list);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(kept.value(QStringLiteral("files")).toArray().size(), 1);
        QCOMPARE(kept.value(QStringLiteral("from")).toString(), at.other);
        QTRY_COMPARE_WITH_TIMEOUT(m_move->stateName(), QStringLiteral("done"), 20000);
        QVERIFY(!QFile::exists(at.other + u"/big.bin"));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void theSheetReadsAFailedOrOldListAgain()
    {
        FlatGames at;
        m_at = QDateTime::currentDateTime();
        lay(at);
        at.server.refused.insert(QStringLiteral("f1"));
        QTRY_COMPARE(looseOf(at).value(QStringLiteral("state")).toString(),
                     QStringLiteral("incomplete"));
        // A minute on, the server gives it.
        at.server.refused.clear();
        m_at = m_at.addSecs(90);
        QTRY_COMPARE(looseOf(at).value(QStringLiteral("state")).toString(), QStringLiteral("done"));
        QCOMPARE(looseOf(at).value(QStringLiteral("count")).toInt(), 1); // manual.pdf
        // Its file is renamed: still its own, under the new name.
        QVERIFY(QFile::rename(at.games + u"/flat.bin", at.games + u"/renamed.bin"));
        at.server.files.insert(QStringLiteral("f1"), {{QStringLiteral("renamed.bin"), 8}});
        at.server.asked.clear();
        m_at = m_at.addSecs(90);
        looseOf(at);
        QTRY_VERIFY(!at.server.asked.isEmpty());
        QTRY_COMPARE(looseOf(at).value(QStringLiteral("state")).toString(), QStringLiteral("done"));
        QCOMPARE(looseOf(at).value(QStringLiteral("count")).toInt(), 1);
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void aFileRenamedSinceTheSheetIsNotCarried()
    {
        FlatGames at;
        lay(at);
        QTRY_COMPARE(looseOf(at).value(QStringLiteral("state")).toString(), QStringLiteral("done"));
        // Renamed after its list was read, and the sheet reads the folder again with the old
        // one: its new name counts as loose there, and is kept for the carry.
        QVERIFY(QFile::rename(at.games + u"/flat.bin", at.games + u"/renamed.bin"));
        at.server.files.insert(QStringLiteral("f1"), {{QStringLiteral("renamed.bin"), 8}});
        QVERIFY(m_move->start(at.games, at.fast, true));
        QFile record(MoveJob::defaultFilePath(QStringLiteral("home"))
                         .replace(QStringLiteral(".json"), QStringLiteral(".carry.json")));
        QVERIFY(record.open(QIODevice::ReadWrite));
        QJsonObject json = QJsonDocument::fromJson(record.readAll()).object();
        QJsonArray files = json.value(QStringLiteral("files")).toArray();
        QCOMPARE(files.size(), 1);
        QJsonObject renamed = files.at(0).toObject();
        for (auto it = renamed.begin(); it != renamed.end(); ++it) {
            if (it.value().toString() == QStringLiteral("manual.pdf"))
                it.value() = QStringLiteral("renamed.bin");
        }
        files.append(renamed);
        json.insert(QStringLiteral("files"), files);
        record.resize(0);
        record.seek(0);
        record.write(QJsonDocument(json).toJson());
        record.close();
        landAllButFlat();
        landSent();
        QTRY_VERIFY(m_move->stateName() != QStringLiteral("carrying"));
        QVERIFY(QFile::exists(at.games + u"/renamed.bin"));
        QVERIFY(!QFile::exists(at.fast + u"/renamed.bin"));
        QVERIFY(QFile::exists(at.fast + u"/manual.pdf"));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    // DECISIONS C32 D19 (board 51): move back carries back exactly the loose files the move
    // carried, from the list it kept, under the sheet's tick; one changed at the new place
    // since stays and is named; one put there since is never carried; "this one only" none.
    void moveBackCarriesBackWhatTheMoveCarried()
    {
        QTemporaryDir disks;
        const QString games = disks.filePath(QStringLiteral("archive/games"));
        const QString fast = disks.filePath(QStringLiteral("fast/games"));
        const QDateTime old = QDateTime::currentDateTime().addDays(-2);
        const auto put = [&old](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
            file.flush();
            file.setFileTime(old, QFileDevice::FileModificationTime);
        };
        put(games + u"/Open Arena/arena.bin", "torrent's own");
        put(games + u"/handheld/Homebrew Pack/pack.bin", "torrent's own");
        put(games + u"/manual.pdf", "the manual");
        put(games + u"/handheld/saves/slot1.sav", "a save");

        qbtfeed::full(*m_engine->torrents(),
                      QJsonObject{
                          {QStringLiteral("a1"), torrent(QStringLiteral("Open Arena"), games, 300)},
                          {QStringLiteral("c3"),
                           torrent(QStringLiteral("Homebrew Pack"), games + u"/handheld", 100)},
                      });
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(games, 500LL << 30, omaseed::core::PathMap(), false);
        m_probe = &probe;
        make();
        m_move->setServer(QStringLiteral("home"));
        const auto land = [this]() {
            for (int poll = 0; poll < 6 && m_move->stateName() == QStringLiteral("running"); ++poll)
                landSent();
            QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        };

        m_move->plan(games, fast, true);
        QTRY_COMPARE(m_move->looseRows(games).size(), 2);
        QVERIFY(m_move->start(games, fast, true));
        land();
        QVERIFY(QFile::exists(fast + u"/manual.pdf"));
        QVERIFY(QFile::exists(fast + u"/handheld/saves/slot1.sav"));

        // Since the move: one carried file edited there, one new file put there.
        put(fast + u"/handheld/saves/slot1.sav", "a save, played on");
        put(fast + u"/new-scan.png", "put there since");

        // The summary's move back: the record's list, checked at the new place.
        const auto rowsOf = [](const QVariantMap &sheet) {
            return sheet.value(QStringLiteral("carryBack"))
                .toMap()
                .value(QStringLiteral("rows"))
                .toList();
        };
        QVariantMap sheet = m_move->planBack();
        QTRY_COMPARE(rowsOf(sheet = m_move->planBack()).size(), 3); // the walk adds the third
        QVariantMap carryBack = sheet.value(QStringLiteral("carryBack")).toMap();
        QCOMPARE(carryBack.value(QStringLiteral("text")).toString(),
                 QStringLiteral("Carry back the 2 loose files the move carried"));
        QCOMPARE(carryBack.value(QStringLiteral("count")).toInt(), 1);
        QVariantList rows = rowsOf(sheet);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("manual.pdf"));
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("verdict")).toString(),
                 QStringLiteral("back"));
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("handheld/saves/slot1.sav"));
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("verdict")).toString(),
                 QStringLiteral("stays"));
        QVERIFY(rows.at(1)
                    .toMap()
                    .value(QStringLiteral("detail"))
                    .toString()
                    .endsWith(QStringLiteral(", after the move")));
        QCOMPARE(rows.at(2).toMap().value(QStringLiteral("detail")).toString(),
                 QStringLiteral("put there since; the move didn't carry it"));
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 2 back · 1 file"));
        QCOMPARE(sheet.value(QStringLiteral("footNote")).toString(),
                 QStringLiteral("the list is the one the move kept"));
        QVERIFY(!checkTexts(sheet).join(u'|').contains(QStringLiteral("stay at")));
        // The tick off: the torrents only.
        const QVariantMap untick = m_move->planBack(false);
        QCOMPARE(untick.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 2 back"));
        QCOMPARE(rowsOf(untick).at(0).toMap().value(QStringLiteral("verdict")).toString(),
                 QStringLiteral("stays"));

        // After the summary closes, details, the log and the palette give the same.
        m_move->closeSummary();
        const QString id = m_move->newestMove().value(QStringLiteral("id")).toString();
        QVERIFY(!id.isEmpty());
        QCOMPARE(m_move->planBackOf(id).value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 2 back · 1 file"));
        // "This one only" carries none.
        const QVariantMap one = m_move->planBackOf(id, QStringLiteral("c3"));
        QVERIFY(one.value(QStringLiteral("carryBack")).toMap().isEmpty());
        QCOMPARE(one.value(QStringLiteral("moveText")).toString(), QStringLiteral("move 1 back"));

        QVERIFY(m_move->startBackOf(id));
        land();
        QCOMPARE(QFileInfo(games + u"/manual.pdf").lastModified(), old);
        QVERIFY(!QFile::exists(fast + u"/manual.pdf"));
        QVERIFY(QFile::exists(fast + u"/handheld/saves/slot1.sav"));
        QVERIFY(!QFile::exists(games + u"/handheld/saves/slot1.sav"));
        QVERIFY(QFile::exists(fast + u"/new-scan.png"));
        QVERIFY(!QFile::exists(games + u"/new-scan.png"));
        const QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("2 torrents moved back, loose files too"));
        const QString line = band.value(QStringLiteral("line")).toString();
        QVERIFY2(line.startsWith(QStringLiteral("2 torrents and 1 file back at ") + games),
                 qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("stayed at %1: handheld/saves/slot1.sav (changed "
                                              "after the move)")
                                   .arg(fast)),
                 qPrintable(line));
        QVERIFY2(m_notices.last().contains(QStringLiteral("1 loose file carried back")),
                 qPrintable(m_notices.last()));
        // Every torrent went back: the record goes, the changed file is the user's now.
        QVERIFY(m_move->newestMove().isEmpty());
        m_move->closeSummary();
        delete m_move;
        m_move = nullptr;
    }

    // T3, board 42 §8: qBittorrent's "No space left on device" reads "… is full".
    void aFullDiskSaysFull()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        landSent(); // the probe lands; the next ones go
        QVERIFY(m_move->job()->moved() == 1);
        const QString next = m_move->jobHashes().at(1);
        m_move->job()->onFailed(next,
                                QDateTime::currentDateTime(),
                                QStringLiteral("No space left on device"),
                                QStringLiteral("diskFull"),
                                QStringLiteral("Failed to move torrent. …"));
        QTRY_COMPARE(m_move->job()->pauseReason(), MoveJob::PauseReason::NoSpace);
        landSent(); // what was already with qBittorrent finishes; then it is paused
        QCOMPARE(m_move->stateName(), QStringLiteral("paused"));
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("The move of games is paused: /mnt/fast/games is full"));
    }

    // ---- board 43, DECISIONS C16 (#103): every move is a job -------------------------------

    void aQuickSelectionIsANoteNotABand()
    {
        m_move->setServer(QStringLiteral("home"));
        QSignalSpy notes(m_move, &MoveController::note);
        // L1: set location's torrents go through the job, smallest first, the first alone.
        QVERIFY(m_move->startSelection({QStringLiteral("a1")},
                                       QStringLiteral("/mnt/fast/shooters"),
                                       QStringLiteral("oneFolder")));
        QCOMPARE(m_move->job()->kind(), QStringLiteral("selection"));
        QCOMPARE(m_move->title(), QStringLiteral("Open Arena"));
        QVERIFY(!m_move->shown());
        QVERIFY(!m_move->active()); // a quit asks nothing (board 43 §9)
        QVERIFY(m_move->band().isEmpty());
        landSent();
        // L7: it landed before the band was due: a note, no summary, no notice.
        QCOMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(0).toString(),
                 QStringLiteral("Open Arena moved to /mnt/fast/shooters"));
        QCOMPARE(notes.at(0).at(2).toBool(), false);
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QVERIFY(m_notices.isEmpty());
        // L4: the destination is remembered for this server.
        QCOMPARE(m_recents.value(QStringLiteral("home")),
                 QStringList({QStringLiteral("/mnt/fast/shooters")}));
    }

    // DECISIONS C56 RF6 (#343): a selection that takes the last torrents out of folders removes
    // the ones it leaves empty, up to the drive's mount point and never it; a folder holding a
    // file someone put there stays; the summary and the record count them. Its move back does
    // the same at the place it leaves.
    void aSelectionRemovesTheFoldersItEmpties()
    {
        QTemporaryDir disks;
        const QString sn = disks.filePath(QStringLiteral("sn"));     // a drive's mount point
        const QString kn = disks.filePath(QStringLiteral("kn"));     // another
        const QString home = disks.filePath(QStringLiteral("home")); // the home folder
        const QString shows = sn + u"/SERIES/Shows";
        const QString books = sn + u"/BOOKS";
        QVERIFY(QDir().mkpath(home + u"/Downloads"));
        const auto put = [](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
        };
        put(books + u"/notes.txt", "someone's");
        put(shows + u"/Show One/e01.mkv", "torrent's own");
        put(shows + u"/Film.mkv", "torrent's own");
        put(books + u"/Novel.epub", "torrent's own");
        QJsonObject list = library();
        list.insert(QStringLiteral("s1"), torrent(QStringLiteral("Show One"), shows, 100));
        list.insert(QStringLiteral("s2"), torrent(QStringLiteral("Film.mkv"), shows, 100));
        list.insert(QStringLiteral("b1"), torrent(QStringLiteral("Novel.epub"), books, 10));
        qbtfeed::full(*m_engine->torrents(), list);
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(home + u"/Downloads", 500LL << 30, omaseed::core::PathMap(), false);
        QVERIFY(probe.seesServerDisks());
        delete m_move;
        m_move = new MoveController(this);
        MoveController::Hooks hooks;
        hooks.engine = m_engine;
        hooks.probe = &probe;
        hooks.lowDiskBytes = []() { return qint64(0); };
        hooks.serverName = []() { return QStringLiteral("home"); };
        hooks.saveHistory = [this](const QString &server, const QJsonArray &moves) {
            m_history.insert(server, moves);
        };
        hooks.sweepBounds = [&]() { return QStringList{QStringLiteral("/"), sn, kn, home}; };
        m_move->setHooks(std::move(hooks));
        m_move->setServer(QStringLiteral("home"));
        // The engine moves each sent torrent, its content path with it.
        const auto land = [this]() {
            QJsonObject partial;
            for (const MoveJob::Entry &entry : m_move->job()->entries()) {
                if (entry.step != MoveJob::Step::Queued && entry.step != MoveJob::Step::Moving)
                    continue;
                const QString name = m_engine->torrents()->torrent(entry.hash).name;
                QDir().mkpath(entry.to);
                QDir().rename(entry.from + QLatin1Char('/') + name,
                              entry.to + QLatin1Char('/') + name);
                // Like Transmission, it leaves the torrent's own root folder behind.
                if (!name.contains(QLatin1Char('.')))
                    QDir().mkpath(entry.from + QLatin1Char('/') + name);
                partial.insert(entry.hash,
                               QJsonObject{{QStringLiteral("save_path"), entry.to},
                                           {QStringLiteral("content_path"),
                                            entry.to + QLatin1Char('/') + name}});
            }
            qbtfeed::partial(*m_engine->torrents(), partial, {});
            Q_EMIT m_engine->synced(false);
        };

        m_move->job()->setShowDelay(std::chrono::milliseconds(20));
        QVERIFY(m_move->startSelection(
            {QStringLiteral("s1"), QStringLiteral("s2"), QStringLiteral("b1")},
            kn + u"/all",
            QStringLiteral("oneFolder")));
        QTRY_VERIFY(m_move->shown());
        for (int poll = 0; poll < 6 && m_move->stateName() == QStringLiteral("running"); ++poll)
            land();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        // Show One, Shows, SERIES; BOOKS holds a file and stays; the mount point stays.
        QVERIFY(!QFileInfo::exists(sn + u"/SERIES"));
        QVERIFY(QFileInfo(books).isDir());
        QVERIFY(QFile::exists(books + u"/notes.txt"));
        QVERIFY(QFileInfo(sn).isDir());
        QVERIFY(QFileInfo(kn + u"/all").isDir()); // the destination
        const QString line = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(line.contains(QStringLiteral("3 empty folders removed")), qPrintable(line));
        const QJsonArray records = m_history.value(QStringLiteral("home"));
        QVERIFY(!records.isEmpty());
        QCOMPARE(records.first().toObject().value(QStringLiteral("foldersRemoved")).toInt(), 3);

        // The move back: the place it leaves (kn/all, and Show One's root folder there) goes,
        // kn itself stays; where they went back to is kept.
        QVERIFY(m_move->startBack());
        QCOMPARE(m_move->job()->kind(), QStringLiteral("back"));
        QTRY_VERIFY(m_move->job()->wasShown());
        for (int poll = 0; poll < 6 && m_move->stateName() == QStringLiteral("running"); ++poll)
            land();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY(!QFileInfo::exists(kn + u"/all"));
        QVERIFY(QFileInfo(kn).isDir());
        QVERIFY(QFileInfo(shows).isDir());
        const QString backLine = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(backLine.contains(QStringLiteral("2 empty folders removed")),
                 qPrintable(backLine));
    }

    // DECISIONS C61 FT3, FT4, FT6 (#330's B1): a copy that passes its recheck has its source
    // copy deleted, by the controller, so every move gets it; the tick off keeps it; a sharer
    // in the same move holds it back until it passes too, and then both go.
    void aCheckedCopyFreesItsSource()
    {
        QTemporaryDir disks;
        const QString src = disks.filePath(QStringLiteral("src"));
        const QString dst = disks.filePath(QStringLiteral("dst"));
        const QString home = disks.filePath(QStringLiteral("home"));
        QVERIFY(QDir().mkpath(home + u"/Downloads"));
        const auto put = [](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
        };
        // Album (c1, c2 share it: a twin from another tracker), Single (k1), both copies there.
        for (const QString &at : {src, dst}) {
            put(at + u"/Album/01.flac", "12345678");
            put(at + u"/Album/02.flac", "abcdefgh");
            put(at + u"/Single/s.flac", "single!!");
        }
        put(src + u"/Album/cover.jpg", "someone's"); // no torrent owns it: it stays (RF2)
        const JournalListener journal;               // C61 FT8: one line per copy used (#330)

        ActionServer server; // every pointAt, recheck, stop and start: "Ok."
        QVERIFY(server.isListening());
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        QJsonObject list;
        list.insert(QStringLiteral("c1"), torrent(QStringLiteral("Album"), src, 16));
        list.insert(QStringLiteral("c2"), torrent(QStringLiteral("Album"), src, 16));
        list.insert(QStringLiteral("k1"), torrent(QStringLiteral("Single"), src, 8));
        qbtfeed::full(*m_engine->torrents(), list);
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(home + u"/Downloads", 500LL << 30, omaseed::core::PathMap(), false);
        delete m_move;
        m_move = new MoveController(this);
        MoveController::Hooks hooks;
        hooks.engine = m_engine;
        hooks.probe = &probe;
        hooks.lowDiskBytes = []() { return qint64(0); };
        hooks.serverName = []() { return QStringLiteral("home"); };
        hooks.sweepBounds = [&]() { return QStringList{QStringLiteral("/"), disks.path(), home}; };
        m_move->setHooks(std::move(hooks));
        m_move->setServer(QStringLiteral("home"));

        // The plan as MoveJob::planJson writes it for a sheet that said the copies.
        const auto item = [&](const QString &hash, const QString &name, const QStringList &files) {
            QJsonArray noted;
            for (const QString &file : files)
                noted << QJsonObject{{QStringLiteral("path"), name + u'/' + file},
                                     {QStringLiteral("size"), 8}};
            return QJsonObject{{QStringLiteral("hash"), hash},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("from"), src},
                               {QStringLiteral("to"), dst},
                               {QStringLiteral("bytes"), 8 * files.size()},
                               {QStringLiteral("kind"), QStringLiteral("useCopy")},
                               {QStringLiteral("why"), QString()},
                               {QStringLiteral("copyFiles"), noted},
                               {QStringLiteral("copyBytes"), 8 * files.size()}};
        };
        const QStringList album{QStringLiteral("01.flac"), QStringLiteral("02.flac")};
        const auto startJob = [&](const QJsonArray &items, bool keepSource) {
            QJsonObject spec{{QStringLiteral("kind"), QStringLiteral("selection")},
                             {QStringLiteral("title"), QStringLiteral("copies")},
                             {QStringLiteral("useCopies"), true}};
            if (keepSource)
                spec.insert(QStringLiteral("keepSource"), true);
            m_move->job()->setShowDelay(std::chrono::milliseconds(20));
            const bool started = m_move->job()->startJson({{QStringLiteral("root"), src},
                                                           {QStringLiteral("newPath"), dst},
                                                           {QStringLiteral("items"), items},
                                                           {QStringLiteral("spec"), spec}},
                                                          QStringLiteral("home"));
            // L6: its band once it has shown, so its summary stays.
            QTest::qWait(60);
            return started && m_move->shown();
        };
        const auto row = [&](const QString &hash, const QJsonObject &fields) {
            qbtfeed::partial(*m_engine->torrents(), QJsonObject{{hash, fields}}, {});
            Q_EMIT m_engine->synced(false);
        };
        // Pointed there, its recheck seen and then 100 %: the gate.
        const auto pass = [&](const QString &hash, const QString &name) {
            QTRY_COMPARE(m_move->job()->entry(hash)->step, MoveJob::Step::Pointing);
            row(hash,
                {{QStringLiteral("save_path"), dst},
                 {QStringLiteral("content_path"), dst + u'/' + name},
                 {QStringLiteral("state"), QStringLiteral("stoppedUP")}});
            QTRY_COMPARE(m_move->job()->entry(hash)->step, MoveJob::Step::Checking);
            row(hash, {{QStringLiteral("state"), QStringLiteral("checkingUP")}});
            row(hash,
                {{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                 {QStringLiteral("progress"), 1.0}});
            QTRY_COMPARE(m_move->job()->entry(hash)->step, MoveJob::Step::Checked);
        };

        // FT5, #378: a short one is pointed back and checked at home; the job waits for that.
        const auto goHome = [&](const QString &hash, const QString &name) {
            QCOMPARE(m_move->job()->entry(hash)->backStage, 1);
            row(hash,
                {{QStringLiteral("save_path"), src},
                 {QStringLiteral("content_path"), src + u'/' + name}});
            row(hash, {{QStringLiteral("state"), QStringLiteral("checkingUP")}});
            row(hash,
                {{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                 {QStringLiteral("progress"), 1.0}});
            QCOMPARE(m_move->job()->entry(hash)->backStage, 0);
        };

        // FT4: the tick off: pointed and checked, the source copy stays.
        QVERIFY(startJob(
            {item(QStringLiteral("k1"), QStringLiteral("Single"), {QStringLiteral("s.flac")})},
            true));
        pass(QStringLiteral("k1"), QStringLiteral("Single"));
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QTest::qWait(50);
        QVERIFY(QFile::exists(src + u"/Single/s.flac"));
        QCOMPARE(m_move->job()->entry(QStringLiteral("k1"))->deletedBytes, qint64(-1));
        QString line = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(line.contains(QStringLiteral("1 used the copy already there, checked")),
                 qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("1 copy kept in ") + src + u", as asked"),
                 qPrintable(line));
        // Its journal line when it passed: kept, as asked.
        QCOMPARE(g_journal,
                 QStringList{QStringLiteral("move: Single used the copy in %1, checked 100 %; its "
                                            "copy in %2 kept, as asked")
                                 .arg(dst, src)});
        g_journal.clear();
        m_move->closeSummary();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));

        // FT6: c1 passes first, and waits for c2 sharing its files; then both go at once.
        QVERIFY(startJob({item(QStringLiteral("c1"), QStringLiteral("Album"), album),
                          item(QStringLiteral("c2"), QStringLiteral("Album"), album)},
                         false));
        const QStringList order{m_move->job()->entries().at(0).hash,
                                m_move->job()->entries().at(1).hash};
        // One at a time: whichever goes first passes while the other still waits.
        const QString first = m_move->job()->entry(order.at(0))->step == MoveJob::Step::Pointing
                                  ? order.at(0)
                                  : order.at(1);
        const QString second = first == order.at(0) ? order.at(1) : order.at(0);
        pass(first, QStringLiteral("Album"));
        QTest::qWait(100);
        QVERIFY(QFile::exists(src + u"/Album/01.flac"));
        QCOMPARE(m_move->job()->entry(first)->deletedBytes, qint64(-1));
        pass(second, QStringLiteral("Album"));
        // The delete runs off the main thread, file by file: wait until both have reported
        // before reading the disk, or 01 can be gone while 02 is still due.
        QTRY_VERIFY(m_move->job()->entry(first)->deletedBytes >= 0);
        QTRY_VERIFY(m_move->job()->entry(second)->deletedBytes >= 0);
        QVERIFY(!QFile::exists(src + u"/Album/01.flac"));
        QVERIFY(!QFile::exists(src + u"/Album/02.flac"));
        QVERIFY(QFile::exists(src + u"/Album/cover.jpg")); // RF2: no torrent's, kept
        QVERIFY(QFile::exists(dst + u"/Album/01.flac"));   // the copy used
        // One at a time: one deletes both files, the other finds them gone.
        QCOMPARE(m_move->job()->summary().bytesDeleted, qint64(16));
        QVERIFY(m_move->job()->entry(first)->deletedBytes == 16 ||
                m_move->job()->entry(second)->deletedBytes == 16);
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        line = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(line.contains(QStringLiteral("2 used the copies already there, checked")),
                 qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("16 B deleted from ") + src), qPrintable(line));
        // One journal line each, once its delete answered: one deleted both files, the other
        // found them gone; cover.jpg, no torrent's, kept.
        QCOMPARE(g_journal.size(), 2);
        const QString journalHead =
            QStringLiteral("move: Album used the copy in %1, checked 100 %; ").arg(dst);
        QVERIFY2(std::any_of(g_journal.cbegin(),
                             g_journal.cend(),
                             [&](const QString &one) {
                                 return one.startsWith(
                                     journalHead +
                                     QStringLiteral("deleted its 2 files (16 B) from %1").arg(src));
                             }),
                 qPrintable(g_journal.join(u'\n')));
        QVERIFY2(std::any_of(g_journal.cbegin(),
                             g_journal.cend(),
                             [&](const QString &one) {
                                 return one.startsWith(
                                     journalHead +
                                     QStringLiteral("nothing deleted from %1").arg(src));
                             }),
                 qPrintable(g_journal.join(u'\n')));
        QVERIFY2(std::all_of(g_journal.cbegin(),
                             g_journal.cend(),
                             [&](const QString &one) { return one.startsWith(journalHead); }),
                 qPrintable(g_journal.join(u'\n')));
        g_journal.clear();
        // #330: the details' block counts what landed, not the selection's title.
        QTRY_VERIFY(!m_move->lastMoveOf(first).isEmpty());
        QCOMPARE(m_move->lastMoveOf(first).value(QStringLiteral("others")).toInt(), 1);
        QCOMPARE(m_move->lastMoveOf(first).value(QStringLiteral("title")).toString(),
                 QStringLiteral("2 torrents"));
        m_move->closeSummary();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));

        // FT3: a source file whose size changed since the move was checked stays, said.
        put(src + u"/Single/s.flac", "single!!+");
        row(QStringLiteral("k1"),
            {{QStringLiteral("save_path"), src},
             {QStringLiteral("content_path"), src + u"/Single"}});
        QVERIFY(startJob(
            {item(QStringLiteral("k1"), QStringLiteral("Single"), {QStringLiteral("s.flac")})},
            false));
        pass(QStringLiteral("k1"), QStringLiteral("Single"));
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->deletedBytes, qint64(0));
        QVERIFY(QFile::exists(src + u"/Single/s.flac"));
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        line = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(line.contains(QStringLiteral("1 file stayed in ") + src +
                               u": its size changed since the move was checked"),
                 qPrintable(line));
        // Its line, then the file that stayed with its own cause.
        QCOMPARE(g_journal.size(), 2);
        QCOMPARE(g_journal.at(0),
                 QStringLiteral("move: Single used the copy in %1, checked 100 %; nothing "
                                "deleted from %2; 1 stayed, its size changed since the move was "
                                "checked")
                     .arg(dst, src));
        QVERIFY2(g_journal.at(1).startsWith(
                     QStringLiteral("move: Single: stayed %1/Single/s.flac: ").arg(src)),
                 qPrintable(g_journal.at(1)));
        g_journal.clear();

        // #330's B2 (FT8): each record keeps its copies used, and their deletes once they
        // answer: the tick off as asked, the album's deletes and the file kept, the size that
        // changed.
        const QList<omaseed::core::MoveRecord> &records = m_move->history().records();
        QCOMPARE(records.size(), 3);
        QTRY_COMPARE(records.at(0).usedCopy.value(QStringLiteral("k1")).filesDeleted, 0);
        QCOMPARE(records.at(0).usedCopy.value(QStringLiteral("k1")).stayed, 1);
        const omaseed::core::UsedCopy one = records.at(1).usedCopy.value(first);
        const omaseed::core::UsedCopy two = records.at(1).usedCopy.value(second);
        QVERIFY(one.filesDeleted >= 0 && two.filesDeleted >= 0);
        QCOMPARE(one.filesDeleted + two.filesDeleted, 2);
        QCOMPARE(one.bytesDeleted + two.bytesDeleted, qint64(16));
        QVERIFY(one.keptFiles + two.keptFiles >= 1); // cover.jpg, no torrent's
        QVERIFY(records.at(2).usedCopy.value(QStringLiteral("k1")).keptAsAsked);
        QCOMPARE(records.at(2).usedCopy.value(QStringLiteral("k1")).filesDeleted, -1);
        m_move->closeSummary();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));

        // FT5: one that checks short: no landing, so the headline says it didn't move; its
        // block and story wait after the summary closes, until dismissed.
        row(QStringLiteral("k1"),
            {{QStringLiteral("save_path"), src},
             {QStringLiteral("content_path"), src + u"/Single"}});
        QVERIFY(startJob(
            {item(QStringLiteral("k1"), QStringLiteral("Single"), {QStringLiteral("s.flac")})},
            false));
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->step, MoveJob::Step::Pointing);
        row(QStringLiteral("k1"),
            {{QStringLiteral("save_path"), dst},
             {QStringLiteral("content_path"), dst + u"/Single"},
             {QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->step, MoveJob::Step::Checking);
        row(QStringLiteral("k1"), {{QStringLiteral("state"), QStringLiteral("checkingUP")}});
        row(QStringLiteral("k1"),
            {{QStringLiteral("state"), QStringLiteral("stoppedDL")},
             {QStringLiteral("progress"), 0.5}});
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->step, MoveJob::Step::Short);
        QCOMPARE(m_move->stateName(), QStringLiteral("running"));
        const int said = m_move->historyRevision();
        goHome(QStringLiteral("k1"), QStringLiteral("Single"));
        QVERIFY(m_move->historyRevision() > said); // #399: the open block is read again
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("copies didn't move"));
        // FT5: its journal line, nothing deleted.
        QCOMPARE(g_journal,
                 QStringList{QStringLiteral("move: Single: the copy in %1 checked 50 %; pointed "
                                            "back at %2; both kept")
                                 .arg(dst, src)});
        QCOMPARE(m_move->band().value(QStringLiteral("kind")).toString(), QStringLiteral("red"));
        m_move->closeSummary();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        const QVariantMap block = m_move->copyShortBlock(QStringLiteral("k1"));
        QCOMPARE(block.value(QStringLiteral("kind")).toString(), QStringLiteral("copy"));
        QCOMPARE(block.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Its copy in %1 checked 50 %").arg(dst));
        // #399: it is home since before the close, and says so.
        QCOMPARE(block.value(QStringLiteral("detail")).toString(),
                 QStringLiteral("Pointed back at %1 and checked there; nothing deleted.").arg(src));
        QCOMPARE(block.value(QStringLiteral("actions")).toStringList(),
                 QStringList({QStringLiteral("copyRest"), QStringLiteral("bothFolders")}));
        QCOMPARE(m_move->copyShortOf(QStringLiteral("k1")).from, src);
        QCOMPARE(m_move->history().records().size(), 3); // nothing landed: no record
        m_move->dismissCopyShort(QStringLiteral("k1"));
        QVERIFY(m_move->copyShortBlock(QStringLiteral("k1")).isEmpty());

        // The headline names only what landed: one of two, by its name. Two more left out,
        // each said by what is there (#330): one partly, one at other sizes.
        for (const QString &hash : {QStringLiteral("c1"), QStringLiteral("k1")})
            row(hash,
                {{QStringLiteral("save_path"), src},
                 {QStringLiteral("content_path"), src + (hash == u"c1" ? u"/Album" : u"/Single")},
                 {QStringLiteral("progress"), 1.0}});
        const auto leftOut = [&](const QString &hash, const QString &name, const QString &found) {
            return QJsonObject{{QStringLiteral("hash"), hash},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("from"), src},
                               {QStringLiteral("to"), dst},
                               {QStringLiteral("bytes"), 16},
                               {QStringLiteral("kind"), QStringLiteral("leftOut")},
                               {QStringLiteral("why"), dst + u'/' + name},
                               {QStringLiteral("found"), found}};
        };
        QVERIFY(startJob(
            {item(QStringLiteral("c1"), QStringLiteral("Album"), album),
             item(QStringLiteral("k1"), QStringLiteral("Single"), {QStringLiteral("s.flac")}),
             leftOut(QStringLiteral("p1"),
                     QStringLiteral("Half"),
                     QStringLiteral("partly-at-destination")),
             leftOut(QStringLiteral("d1"),
                     QStringLiteral("Odd"),
                     QStringLiteral("differs-at-destination"))},
            false));
        // Smallest first: Single, then Album.
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->step, MoveJob::Step::Pointing);
        row(QStringLiteral("k1"),
            {{QStringLiteral("save_path"), dst},
             {QStringLiteral("content_path"), dst + u"/Single"},
             {QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->step, MoveJob::Step::Checking);
        row(QStringLiteral("k1"), {{QStringLiteral("state"), QStringLiteral("checkingUP")}});
        row(QStringLiteral("k1"),
            {{QStringLiteral("state"), QStringLiteral("stoppedDL")},
             {QStringLiteral("progress"), 0.5}});
        QTRY_COMPARE(m_move->job()->entry(QStringLiteral("k1"))->step, MoveJob::Step::Short);
        pass(QStringLiteral("c1"), QStringLiteral("Album"));
        // #399: dismissed on its way back, it stays so once it is home.
        m_move->dismissCopyShort(QStringLiteral("k1"));
        goHome(QStringLiteral("k1"), QStringLiteral("Single"));
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY(m_move->copyShortBlock(QStringLiteral("k1")).isEmpty());
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Album moved to %1").arg(dst));
        line = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(line.contains(
                     QStringLiteral("2 left out (1 partly there, 1 different at the destination)")),
                 qPrintable(line));
        QCOMPARE(m_move->job()->entry(QStringLiteral("d1"))->found,
                 QStringLiteral("differs-at-destination"));
        QCOMPARE(m_move->lastMoveOf(QStringLiteral("c1")).value(QStringLiteral("title")).toString(),
                 QStringLiteral("Album"));
        m_engine->setClient(nullptr);
    }

    // #388: a source copy still to be deleted isn't forgotten when the summary goes, for the
    // move queued behind it or because it was closed: the job is kept until each has its answer.
    void sourceCopiesGoAlthoughTheSummaryGoes_data()
    {
        QTest::addColumn<bool>("queued");
        QTest::addColumn<bool>("restarted");
        QTest::newRow("a move waits behind it") << true << false;
        QTest::newRow("the summary is closed") << false << false;
        QTest::newRow("omaseed starts again") << true << true;
        QTest::newRow("closed, omaseed starts again") << false << true;
    }
    void sourceCopiesGoAlthoughTheSummaryGoes()
    {
        QFETCH(const bool, queued);
        QFETCH(const bool, restarted);
        Copies at;
        lay(at);
        if (queued)
            QVERIFY(m_move->startSelection(
                {QStringLiteral("o1")}, at.far, QStringLiteral("oneFolder")));
        // Both pass before the first one's delete answers.
        const bool albumFirst =
            m_move->job()->entry(QStringLiteral("c1"))->step == MoveJob::Step::Pointing;
        const QStringList order = albumFirst
                                      ? QStringList{QStringLiteral("c1"), QStringLiteral("k1")}
                                      : QStringList{QStringLiteral("k1"), QStringLiteral("c1")};
        for (const QString &hash : order)
            passCopy(at, hash, hash == u"c1" ? QStringLiteral("Album") : QStringLiteral("Single"));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        if (!queued) {
            m_move->closeSummary();
            QVERIFY(!m_move->shown()); // gone at once for the person
        }
        if (restarted) {
            // Whether it sees the disks isn't known with the first answer: not "it can't".
            at.probe.setServer(QString(), 0, omaseed::core::PathMap(), false);
            qbtfeed::full(*m_engine->torrents(), {}); // nor is any torrent before it
            make();
            m_move->setServer(QStringLiteral("home"));
            QTest::qWait(50);
            qbtfeed::full(
                *m_engine->torrents(),
                QJsonObject{{QStringLiteral("c1"), torrent(QStringLiteral("Album"), at.dst, 8)},
                            {QStringLiteral("k1"), torrent(QStringLiteral("Single"), at.dst, 8)},
                            {QStringLiteral("o1"), torrent(QStringLiteral("Other"), at.src, 8)}});
            Q_EMIT m_engine->synced(true);
            QTest::qWait(100);
            QVERIFY(QFile::exists(at.src + u"/Album/f.bin"));
            QCOMPARE(m_move->queued().size(), queued ? 1 : 0);
            at.probe.setServer(at.home, 500LL << 30, omaseed::core::PathMap(), false);
            Q_EMIT m_engine->synced(false);
        }
        QTRY_VERIFY(!QFile::exists(at.src + u"/Album/f.bin"));
        QTRY_VERIFY(!QFile::exists(at.src + u"/Single/f.bin"));
        QVERIFY(QFile::exists(at.dst + u"/Album/f.bin"));
        if (queued) {
            // Then the one behind it goes, under a summary that says both deletes.
            QTRY_VERIFY(m_move->job()->entry(QStringLiteral("o1")) != nullptr);
            QVERIFY(m_move->queued().isEmpty());
            const QString line = m_move->band().value(QStringLiteral("line")).toString();
            QVERIFY2(m_move->kind() != u"selection" || !line.contains(u"deleting their copies"),
                     qPrintable(line));
        } else {
            QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        }
        const omaseed::core::MoveRecord &record = m_move->history().records().constLast();
        QTRY_COMPARE(record.usedCopy.value(QStringLiteral("c1")).filesDeleted, 1);
        QTRY_COMPARE(record.usedCopy.value(QStringLiteral("k1")).filesDeleted, 1);
        m_engine->setClient(nullptr);
    }

    // C95 DM1: another server's folder that doesn't answer, on a disk that wakes slowly: the source
    // copy it may share was kept for good. It is asked again, a few times.
    void aSourceCopyKeptForAFolderIsTriedAgain_data()
    {
        QTest::addColumn<bool>("wakes");
        QTest::newRow("it answers later") << true;
        QTest::newRow("it never does") << false;
    }
    void aSourceCopyKeptForAFolderIsTriedAgain()
    {
        QFETCH(const bool, wakes);
        using omaseed::core::FilePlaces;
        Copies at;
        const QString nas = at.disks.filePath(QStringLiteral("nas"));
        QVERIFY(QDir().mkpath(nas));
        m_others = {onOther(nas + u"/Single")};
        m_at = QDateTime::currentDateTime();
        auto back = std::make_shared<QSemaphore>();
        const auto answers = qScopeGuard([back] {
            back->release(100);
            FilePlaces::setBeforeFolder({});
        });
        FilePlaces::setBeforeFolder(
            [back, nas](const QString &folder) {
                if (folder == nas)
                    back->acquire();
            },
            std::chrono::milliseconds(100));
        lay(at);
        const bool albumFirst =
            m_move->job()->entry(QStringLiteral("c1"))->step == MoveJob::Step::Pointing;
        const QStringList order = albumFirst
                                      ? QStringList{QStringLiteral("c1"), QStringLiteral("k1")}
                                      : QStringList{QStringLiteral("k1"), QStringLiteral("c1")};
        for (const QString &hash : order)
            passCopy(at, hash, hash == u"c1" ? QStringLiteral("Album") : QStringLiteral("Single"));
        QTRY_VERIFY(!QFile::exists(at.src + u"/Album/f.bin"));
        QTest::qWait(300); // Single's own look at it
        QVERIFY(QFile::exists(at.src + u"/Single/f.bin"));
        const auto line = [&] { return m_move->band().value(QStringLiteral("line")).toString(); };
        QVERIFY2(!line().contains(QStringLiteral("doesn't answer")), qPrintable(line()));
        if (wakes)
            back->release(100);
        Q_EMIT m_engine->synced(false); // too soon
        QTest::qWait(200);
        QVERIFY(QFile::exists(at.src + u"/Single/f.bin"));
        for (int i = 0; i < 2; ++i) {
            m_at = m_at.addSecs(31);
            Q_EMIT m_engine->synced(false);
            QTest::qWait(300);
        }
        QCOMPARE(QFile::exists(at.src + u"/Single/f.bin"), !wakes);
        QCOMPARE(
            line().contains(
                QStringLiteral("1 copy stays in %1: a folder here doesn't answer").arg(at.src)),
            !wakes);
        m_engine->setClient(nullptr);
    }

    // DECISIONS C61 FT1, FT6, FT7 (board 72 §6): the sheet says the copies already there in
    // one accent line with FT4's tick, a sharer that stays in yellow, the differences in red;
    // the move button counts the copies; the start uses them only when told to.
    void theSheetSaysTheCopiesThere()
    {
        QTemporaryDir disks;
        const QString src = disks.filePath(QStringLiteral("src"));
        const QString dst = disks.filePath(QStringLiteral("dst"));
        const QString home = disks.filePath(QStringLiteral("home"));
        QVERIFY(QDir().mkpath(home + u"/Downloads"));
        QVERIFY(QDir().mkpath(dst));
        const auto put = [](const QString &path, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
        };
        FilesServer server;
        QVERIFY(server.isListening());
        const auto lay = [&](const QString &hash, const QString &name, bool there, int off) {
            // Two files of 8 bytes; `off`: 1 the second is 4 bytes there, 2 only the first is.
            server.files.insert(hash, {{name + u"/01.flac", 8}, {name + u"/02.flac", 8}});
            put(src + u'/' + name + u"/01.flac", "12345678");
            put(src + u'/' + name + u"/02.flac", "abcdefgh");
            if (!there)
                return;
            put(dst + u'/' + name + u"/01.flac", "12345678");
            if (off == 0)
                put(dst + u'/' + name + u"/02.flac", "abcdefgh");
            else if (off == 1)
                put(dst + u'/' + name + u"/02.flac", "abcd");
        };
        lay(QStringLiteral("u1"), QStringLiteral("Album"), true, 0);
        lay(QStringLiteral("u2"), QStringLiteral("Twin"), true, 0); // its twin t2 stays
        lay(QStringLiteral("t2"), QStringLiteral("Twin"), false, 0);
        lay(QStringLiteral("d1"), QStringLiteral("Odd"), true, 1);
        lay(QStringLiteral("p1"), QStringLiteral("Half"), true, 2);
        lay(QStringLiteral("m1"), QStringLiteral("Plain"), false, 0); // nothing there: moves
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        QJsonObject list;
        list.insert(QStringLiteral("u1"), torrent(QStringLiteral("Album"), src, 16));
        list.insert(QStringLiteral("u2"), torrent(QStringLiteral("Twin"), src, 16));
        list.insert(QStringLiteral("t2"), torrent(QStringLiteral("Twin"), src, 16));
        list.insert(QStringLiteral("d1"), torrent(QStringLiteral("Odd"), src, 16));
        list.insert(QStringLiteral("p1"), torrent(QStringLiteral("Half"), src, 16));
        list.insert(QStringLiteral("m1"), torrent(QStringLiteral("Plain"), src, 16));
        qbtfeed::full(*m_engine->torrents(), list);
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(home + u"/Downloads", 500LL << 30, omaseed::core::PathMap(), false);
        m_probe = &probe;
        make();
        m_move->setServer(QStringLiteral("home"));

        const QStringList picked{QStringLiteral("u1"),
                                 QStringLiteral("u2"),
                                 QStringLiteral("d1"),
                                 QStringLiteral("p1"),
                                 QStringLiteral("m1")};
        const auto words = [&]() {
            return m_move->planSelection(picked, dst, QStringLiteral("oneFolder"));
        };
        // The candidates' lists come from the server; the sheet reads the plan again.
        QTRY_VERIFY(words().value(QStringLiteral("copyHashes")).toStringList().size() == 2);
        const QVariantMap plan = words();
        QCOMPARE(plan.value(QStringLiteral("copyHashes")).toStringList(),
                 QStringList({QStringLiteral("u1"), QStringLiteral("u2")}));
        QCOMPARE(plan.value(QStringLiteral("moveHashes")).toStringList(),
                 QStringList({QStringLiteral("m1")}));
        QCOMPARE(plan.value(QStringLiteral("moveCount")).toInt(), 3);
        QCOMPARE(plan.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 3 torrents"));
        QVariantMap copies;
        QVariantMap sharer;
        QString differ;
        for (const QVariant &value : plan.value(QStringLiteral("checks")).toList()) {
            const QVariantMap line = value.toMap();
            const QString text = line.value(QStringLiteral("text")).toString();
            if (line.value(QStringLiteral("kind")) == QStringLiteral("copies"))
                copies = line;
            else if (text.startsWith(QStringLiteral("Twin shares")))
                sharer = line;
            else if (text.startsWith(QStringLiteral("2 left out: ")))
                differ = text;
        }
        QCOMPARE(copies.value(QStringLiteral("glyph")).toString(), QStringLiteral("◆"));
        QCOMPARE(copies.value(QStringLiteral("text")).toString(),
                 QStringLiteral("2 already in %1, the same names and sizes: each is pointed there "
                                "and rechecked. Nothing is copied for them.")
                     .arg(dst));
        // FT4: only Album's source copy can go (Twin's twin stays at the source, FT6).
        QCOMPARE(copies.value(QStringLiteral("tick")).toBool(), true);
        QCOMPARE(
            copies.value(QStringLiteral("tickOn")).toString(),
            QStringLiteral("then delete its copy in %1 (2 files, 16 B), once it checks").arg(src));
        QCOMPARE(copies.value(QStringLiteral("tickOff")).toString(),
                 QStringLiteral("then delete its copy in %1 · off: both copies stay, listed in "
                                "the summary")
                     .arg(src));
        QCOMPARE(sharer.value(QStringLiteral("text")).toString(),
                 QStringLiteral("Twin shares its files with a torrent that stays (Twin): it uses "
                                "the copy there; its copy in %1 stays for the other.")
                     .arg(src));
        QCOMPARE(differ,
                 QStringLiteral("2 left out: Half: 1 of its 2 files are there; Odd: its files "
                                "there differ (1 of 2 at their sizes; \"02.flac\" is 4 B there, "
                                "8 B here). Compare them and clear the copy there, then move "
                                "these again."));
        // The agents' words: each copy, and the differences by their codes.
        const QVariantList each = plan.value(QStringLiteral("copies")).toList();
        QCOMPARE(each.size(), 2);
        QCOMPARE(each.at(0).toMap().value(QStringLiteral("deletes")).toBool(), true);
        QCOMPARE(each.at(1).toMap().value(QStringLiteral("deletes")).toBool(), false);
        QCOMPARE(each.at(1).toMap().value(QStringLiteral("sharedWith")).toStringList(),
                 QStringList({QStringLiteral("Twin")}));
        QStringList codes;
        for (const QVariant &value : plan.value(QStringLiteral("leftOut")).toList())
            codes << value.toMap().value(QStringLiteral("why")).toString();
        codes.sort();
        QCOMPARE(codes,
                 QStringList({QStringLiteral("differs-at-destination"),
                              QStringLiteral("partly-at-destination")}));

        // C85 RC1: another saved server's torrents on the source copy keep it as a sharer here
        // does; on what is moved, a line says that server is left without the files.
        const auto textsOf = [](const QVariantMap &of) {
            QStringList out;
            for (const QVariant &value : of.value(QStringLiteral("checks")).toList())
                out << value.toMap().value(QStringLiteral("text")).toString();
            return out;
        };
        QVERIFY(plan.value(QStringLiteral("copiesDefault")).toBool());
        m_others = {onOther(src + u"/Album"), onOther(src + u"/Plain")};
        m_others.last().hash = QStringLiteral("second/1");
        const QVariantMap others = words();
        QVERIFY(!others.value(QStringLiteral("copies"))
                     .toList()
                     .first()
                     .toMap()
                     .value(QStringLiteral("deletes"))
                     .toBool());
        QVERIFY(textsOf(others).contains(
            QStringLiteral("Album shares its files with a torrent that stays (a torrent on "
                           "second): it uses the copy there; its copy in %1 stays for the other.")
                .arg(src)));
        QVERIFY(textsOf(others).contains(
            QStringLiteral("A torrent on second uses Plain's files too: once they move, it no "
                           "longer finds them.")));
        QCOMPARE(others.value(QStringLiteral("canMove")).toBool(), true);
        m_others.clear();
        // One nothing rules out starts FT4's tick off, with a line, for the copy that would go.
        m_unsure = QStringLiteral("second may use these files too.");
        const QVariantMap unsure = words();
        QVERIFY(!unsure.value(QStringLiteral("copiesDefault")).toBool());
        QCOMPARE(m_unsureOf, QStringList{src + u"/Album"});
        QVERIFY(textsOf(unsure).contains(m_unsure));
        m_unsure.clear();

        // Not told to use them (an agent's move before it says them, #330's C1): a plan of
        // copies only moves nothing.
        const QStringList onlyCopies{QStringLiteral("u1")};
        QVERIFY(!m_move->startSelection(onlyCopies, dst, QStringLiteral("oneFolder")));
        QCOMPARE(m_move->stateName(), QStringLiteral("idle"));
        // The sheet said them, its tick off (FT4): used, each source copy kept.
        m_move->useCopiesNext(true);
        QVERIFY(m_move->startSelection(onlyCopies, dst, QStringLiteral("oneFolder")));
        QCOMPARE(m_move->job()->spec().value(QStringLiteral("useCopies")).toBool(), true);
        QCOMPARE(m_move->job()->spec().value(QStringLiteral("keepSource")).toBool(), true);
        const MoveJob::Entry *used = m_move->job()->entry(QStringLiteral("u1"));
        QVERIFY(used->useCopy);
        QVERIFY(used->keepSource);
        QCOMPARE(m_move->stepFor(QStringLiteral("u1")).value(QStringLiteral("text")).toString(),
                 QStringLiteral("checking"));
        m_engine->setClient(nullptr);
        m_probe = nullptr;
    }

    // #330's gate: an empty file no torrent owns at the target, its torrent's list read, stays
    // C28's leftover with "replace it" (#161), never a copy that differs.
    void anEmptyLeftoverIsNoCopyOnTheSheet()
    {
        QTemporaryDir disks;
        const QString src = disks.filePath(QStringLiteral("src"));
        const QString dst = disks.filePath(QStringLiteral("dst"));
        const QString home = disks.filePath(QStringLiteral("home"));
        QVERIFY(QDir().mkpath(home + u"/Downloads"));
        QVERIFY(QDir().mkpath(src));
        QVERIFY(QDir().mkpath(dst));
        {
            QFile here(src + u"/Lone.bin");
            QVERIFY(here.open(QIODevice::WriteOnly));
            here.write("12345678");
            QFile there(dst + u"/Lone.bin");
            QVERIFY(there.open(QIODevice::WriteOnly));
        }
        FilesServer server;
        QVERIFY(server.isListening());
        server.files.insert(QStringLiteral("e1"), {{QStringLiteral("Lone.bin"), 8}});
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("e1"), torrent(QStringLiteral("Lone.bin"), src, 8)}});
        omaseed::core::FreeSpaceProbe probe([](const QString &) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.bytesFree = 500LL << 30;
            reading.bytesTotal = 1000LL << 30;
            reading.rootPath = QStringLiteral("/");
            return reading;
        });
        probe.setServer(home + u"/Downloads", 500LL << 30, omaseed::core::PathMap(), false);
        m_probe = &probe;
        make();
        m_move->setServer(QStringLiteral("home"));

        const auto words = [&]() {
            return m_move->planSelection({QStringLiteral("e1")}, dst, QStringLiteral("oneFolder"));
        };
        const auto leftOut = [&]() {
            for (const QVariant &line : words().value(QStringLiteral("checks")).toList()) {
                if (line.toMap().value(QStringLiteral("text")).toString().contains(u"left out"))
                    return line.toMap();
            }
            return QVariantMap();
        };
        // Its list asked for and read: still the leftover's line, replace it offered.
        words();
        QTRY_VERIFY(server.asked.contains(QStringLiteral("e1")));
        QTest::qWait(300); // the answer read and the plan made again
        const QVariantMap line = leftOut();
        QCOMPARE(line.value(QStringLiteral("link")).toString(), QStringLiteral("replace it"));
        QVERIFY(line.value(QStringLiteral("text"))
                    .toString()
                    .contains(QStringLiteral("(an empty file no torrent owns)")));
        QCOMPARE(line.value(QStringLiteral("replace")).toStringList(),
                 QStringList{dst + u"/Lone.bin"});
        QVERIFY(words().value(QStringLiteral("copyHashes")).toStringList().isEmpty());
        m_engine->setClient(nullptr);
        m_probe = nullptr;
    }

    // DECISIONS C45 V18 (#293): who started a move rides in its job's spec into its record and
    // the strip's outcome; the next start forgets it.
    void anAgentsMoveSaysSoInItsRecord()
    {
        m_move->setServer(QStringLiteral("home"));
        QSignalSpy outcomes(m_move, &MoveController::outcome);
        m_move->startNextBy(QStringLiteral("agent"));
        QVERIFY(m_move->startSelection({QStringLiteral("a1")},
                                       QStringLiteral("/mnt/fast/shooters"),
                                       QStringLiteral("oneFolder")));
        QCOMPARE(m_move->job()->spec().value(QStringLiteral("by")).toString(),
                 QStringLiteral("agent"));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QVERIFY(!m_move->history().isEmpty());
        QCOMPARE(m_move->history().newest()->by, QStringLiteral("agent"));
        QVERIFY(!outcomes.isEmpty());
        QCOMPARE(outcomes.last().at(0).toMap().value(QStringLiteral("byAgent")).toBool(), true);

        // The window's own next move is its own.
        QVERIFY(m_move->startSelection({QStringLiteral("a1")},
                                       QStringLiteral("/mnt/fast/other"),
                                       QStringLiteral("oneFolder")));
        QVERIFY(!m_move->job()->spec().contains(QStringLiteral("by")));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
    }

    // Two moves of the same torrent (one title) that start at the same instant are two
    // records: the history knows a job's record by the id it gave it, not by its start and
    // title (the second was taken for the first's and never recorded), and keeps knowing it
    // after the job is read back from its file.
    void twoMovesInOneInstantAreTwoRecords()
    {
        m_at = QDateTime::currentDateTime();
        make();
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(m_move->startSelection({QStringLiteral("a1")},
                                       QStringLiteral("/mnt/fast/shooters"),
                                       QStringLiteral("oneFolder")));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QCOMPARE(m_move->history().records().size(), 1);
        QVERIFY(m_move->startSelection({QStringLiteral("a1")},
                                       QStringLiteral("/mnt/fast/other"),
                                       QStringLiteral("oneFolder")));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        const QList<omaseed::core::MoveRecord> records = m_move->history().records();
        QCOMPARE(records.size(), 2);
        QCOMPARE(records.at(0).newPath, QStringLiteral("/mnt/fast/other"));
        QCOMPARE(records.at(1).newPath, QStringLiteral("/mnt/fast/shooters"));
        QVERIFY(records.at(0).id != records.at(1).id);
    }

    void ownsAMoveWhileRunningAndAMinuteAfter()
    {
        // DECISIONS C43 Y6: the save path a move changes is the move's story, not an outside
        // move, while it runs and for a minute after it ends.
        m_at = QDateTime::currentDateTime();
        make();
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(!m_move->ownsMoveOf(QStringLiteral("a1")));
        QVERIFY(m_move->startSelection({QStringLiteral("a1")},
                                       QStringLiteral("/mnt/fast/shooters"),
                                       QStringLiteral("oneFolder")));
        QVERIFY(m_move->ownsMoveOf(QStringLiteral("a1")));
        QVERIFY(!m_move->ownsMoveOf(QStringLiteral("b2")));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QVERIFY(m_move->ownsMoveOf(QStringLiteral("a1")));
        m_at = m_at.addSecs(MoveController::kOwnMoveSeconds);
        QVERIFY(m_move->ownsMoveOf(QStringLiteral("a1")));
        m_at = m_at.addSecs(1);
        QVERIFY(!m_move->ownsMoveOf(QStringLiteral("a1")));
    }

    void aQuickFailureIsAFailedNote()
    {
        m_move->setServer(QStringLiteral("home"));
        QSignalSpy notes(m_move, &MoveController::note);
        QVERIFY(m_move->startSelection(
            {QStringLiteral("a1")}, QStringLiteral("/nope/x"), QStringLiteral("oneFolder")));
        m_move->job()->onSendResult(
            {QStringLiteral("a1")},
            omaseed::core::ApiError(omaseed::core::ApiError::Kind::Conflict,
                                    QStringLiteral("Cannot make save path")));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY(!m_move->shown());
        QCOMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(0).toString(),
                 QStringLiteral("Open Arena didn't move: qBittorrent can't create /nope/x"));
        QCOMPARE(notes.at(0).at(1).toStringList(), QStringList({QStringLiteral("a1")}));
        QCOMPARE(notes.at(0).at(2).toBool(), true);
    }

    // #242: a one-torrent move that fails once its band shows ends on its summary: nothing
    // moved, so the band says it didn't, in red (board 45), never a green "moved to".
    void aSlowFailureIsARedSummary()
    {
        m_move->setServer(QStringLiteral("home"));
        m_move->job()->setShowDelay(std::chrono::milliseconds(0));
        QVERIFY(m_move->startSelection(
            {QStringLiteral("d4")}, QStringLiteral("/mnt/usb/films"), QStringLiteral("oneFolder")));
        qbtfeed::partial(*m_engine->torrents(),
                         {{QStringLiteral("d4"),
                           QJsonObject{{QStringLiteral("state"), QStringLiteral("moving")}}}},
                         {});
        Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(m_move->shown());
        m_move->job()->onFailed(QStringLiteral("d4"),
                                QDateTime::currentDateTime(),
                                QStringLiteral("Permission denied"),
                                QStringLiteral("noAccess"),
                                QStringLiteral("Failed to move torrent. …"));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        const QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("kind")).toString(), QStringLiteral("red"));
        QCOMPARE(band.value(QStringLiteral("glyph")).toString(), QStringLiteral("✕"));
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Big Film didn't move"));
        const QString line = band.value(QStringLiteral("line")).toString();
        QVERIFY2(line.startsWith(QStringLiteral("0 of 1")), qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("1 failed")), qPrintable(line));
        QStringList ids;
        for (const QVariant &item : band.value(QStringLiteral("actions")).toList())
            ids << item.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(ids.contains(QStringLiteral("retry")));
        QVERIFY(!ids.contains(QStringLiteral("moveBack")));
    }

    // #244 (Diogo, 2026-11-06): the failed move's band closes when its only torrent is
    // deleted. One that names several keeps the others (assumed): the deleted one is counted
    // as removed, no longer as failed.
    void aSummaryClosesWhenItsTorrentsAreDeleted()
    {
        failAHybridAndAV1();
        QVERIFY(m_move->shown());
        qbtfeed::partial(*m_engine->torrents(), {}, {QStringLiteral("a1")});
        Q_EMIT m_engine->synced(false);
        QCoreApplication::processEvents();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(m_move->failedHashes(), QStringList({QStringLiteral("b2")}));
        const QString line = m_move->band().value(QStringLiteral("line")).toString();
        QVERIFY2(line.contains(QStringLiteral("1 removed")), qPrintable(line));
        m_move->closeSummary();
        QCOMPARE(m_move->stateName(), QStringLiteral("idle"));

        m_move->job()->setShowDelay(std::chrono::milliseconds(0));
        QVERIFY(m_move->startSelection(
            {QStringLiteral("d4")}, QStringLiteral("/mnt/usb/films"), QStringLiteral("oneFolder")));
        QTRY_VERIFY(m_move->shown());
        m_move->job()->onFailed(QStringLiteral("d4"),
                                QDateTime::currentDateTime(),
                                QStringLiteral("Permission denied"),
                                QStringLiteral("noAccess"),
                                QStringLiteral("Failed to move torrent. …"));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY(!m_move->band().isEmpty());
        qbtfeed::partial(*m_engine->torrents(), {}, {QStringLiteral("d4")});
        Q_EMIT m_engine->synced(false);
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QVERIFY(m_move->band().isEmpty());

        // Held, with a quiet move run under it (#105): the same.
        QVERIFY(m_move->startSelection(
            {QStringLiteral("b2")}, QStringLiteral("/mnt/usb/x"), QStringLiteral("oneFolder")));
        QTRY_VERIFY(m_move->shown());
        m_move->job()->onFailed(QStringLiteral("b2"),
                                QDateTime::currentDateTime(),
                                QStringLiteral("Permission denied"),
                                QStringLiteral("noAccess"),
                                QStringLiteral("Failed to move torrent. …"));
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        m_move->job()->setShowDelay(std::chrono::hours(1));
        QVERIFY(m_move->startSelection(
            {QStringLiteral("c3")}, QStringLiteral("/mnt/fast/c"), QStringLiteral("oneFolder")));
        landSent();
        // The quiet one is over; the band is still the held summary's.
        QTRY_COMPARE(m_move->job()->state(), MoveJob::State::Idle);
        QVERIFY(m_move->shown());
        const QString held = m_move->band().value(QStringLiteral("headline")).toString();
        QVERIFY2(held.endsWith(QStringLiteral("didn't move")), qPrintable(held));
        qbtfeed::partial(*m_engine->torrents(), {}, {QStringLiteral("b2")});
        Q_EMIT m_engine->synced(false);
        QVERIFY(!m_move->shown());
        QVERIFY(m_move->band().isEmpty());
    }

    void aSlowSelectionShowsItsBandThenMovesBack()
    {
        m_move->setServer(QStringLiteral("home"));
        m_move->job()->setShowDelay(std::chrono::milliseconds(20));
        QVERIFY(m_move->startSelection({QStringLiteral("b2"), QStringLiteral("c3")},
                                       QStringLiteral("/mnt/fast/all"),
                                       QStringLiteral("oneFolder")));
        QCOMPARE(m_move->title(), QStringLiteral("2 torrents"));
        QVERIFY(!m_move->shown());
        QTRY_VERIFY(m_move->shown()); // L6: it ran past the delay
        QVERIFY(m_move->active());
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Moving 2 torrents to /mnt/fast/all"));
        landSent();
        landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("2 torrents moved to /mnt/fast/all"));
        QStringList ids;
        for (const QVariant &item : band.value(QStringLiteral("actions")).toList())
            ids << item.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(ids.contains(QStringLiteral("moveBack")));
        // L8: watched land, in under a minute: no notice.
        QVERIFY(m_notices.isEmpty());

        // L11: each back to where it was.
        const QVariantMap back = m_move->planBack();
        QCOMPARE(back.value(QStringLiteral("title")).toString(),
                 QStringLiteral("Move 2 torrents back"));
        QCOMPARE(back.value(QStringLiteral("moveText")).toString(), QStringLiteral("move 2 back"));
        QCOMPARE(back.value(QStringLiteral("pathRows")).toList().size(), 2);
        QVERIFY(m_move->startBack());
        QCOMPARE(m_move->job()->kind(), QStringLiteral("back"));
        const MoveJob::Entry *c3 = m_move->job()->entry(QStringLiteral("c3"));
        QCOMPARE(c3->to, QStringLiteral("/mnt/archive/games/handheld"));
        landSent();
        landSent();
        QCOMPARE(m_engine->torrents()->torrent(QStringLiteral("b2")).savePath,
                 QStringLiteral("/mnt/archive/games"));
    }

    void moveBackOutlivesTheSummaryAndUndoesInOrder()
    {
        // Board 45 D7–D8 (C18, #133): Diogo's case. Two torrents moved, one of them moved
        // again; the first move's way back names the second, which goes back first.
        const QString b2 = QStringLiteral("b2");
        const QString c3 = QStringLiteral("c3");
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(m_move->startSelection(
            {b2, c3}, QStringLiteral("/mnt/fast/all"), QStringLiteral("oneFolder")));
        landSent();
        landSent();
        // A quick move: no summary to close, and it is in the history all the same.
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        const QVariantMap first = m_move->newestMove();
        const QString firstId = first.value(QStringLiteral("id")).toString();
        QVERIFY(!firstId.isEmpty());
        QCOMPARE(first.value(QStringLiteral("count")).toInt(), 2);
        QCOMPARE(first.value(QStringLiteral("where")).toString(), QStringLiteral("/mnt/fast/all"));
        QCOMPARE(m_history.value(QStringLiteral("home")).size(), 1);

        QVERIFY(m_move->startSelection(
            {b2}, QStringLiteral("/mnt/elsewhere"), QStringLiteral("oneFolder")));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        const QString secondId = m_move->newestMove().value(QStringLiteral("id")).toString();
        QVERIFY(secondId != firstId);
        // The details: each torrent's last move.
        QCOMPARE(m_move->lastMoveOf(b2).value(QStringLiteral("id")).toString(), secondId);
        const QVariantMap c3Move = m_move->lastMoveOf(c3);
        QCOMPARE(c3Move.value(QStringLiteral("id")).toString(), firstId);
        QCOMPARE(c3Move.value(QStringLiteral("from")).toString(),
                 QStringLiteral("/mnt/archive/games/handheld"));
        QCOMPARE(c3Move.value(QStringLiteral("others")).toInt(), 1);
        QVERIFY(c3Move.value(QStringLiteral("canBackThis")).toBool());
        // The log: one line per move, oldest first.
        const QVariantList lines = m_move->moveLines();
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines.at(0).toMap().value(QStringLiteral("message")).toString(),
                 QStringLiteral("omaseed moved 2 torrents to /mnt/fast/all"));
        QCOMPARE(lines.at(1).toMap().value(QStringLiteral("message")).toString(),
                 QStringLiteral("omaseed moved \"Demo Disc\" to /mnt/elsewhere"));

        // The first move back: c3 goes, b2 stays, named with the move that took it.
        QVariantMap sheet = m_move->planBackOf(firstId);
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 1 back · 1 stay"));
        const QVariantMap inTheWay = backFirstLine(sheet);
        QCOMPARE(inTheWay.value(QStringLiteral("backFirst")).toString(), secondId);
        QCOMPARE(inTheWay.value(QStringLiteral("link")).toString(),
                 QStringLiteral("move that one back first"));
        QVERIFY(inTheWay.value(QStringLiteral("text"))
                    .toString()
                    .startsWith(QStringLiteral(
                        "1 was moved again since, by the move to /mnt/elsewhere (")));
        QCOMPARE(inTheWay.value(QStringLiteral("hashes")).toStringList(), QStringList{b2});

        // Taken up again after a restart.
        make();
        m_move->setServer(QStringLiteral("home"));
        QCOMPARE(m_move->newestMove().value(QStringLiteral("id")).toString(), secondId);

        // "Move that one back first": b2 lands where the first move left it, and the second
        // move leaves the history.
        QVERIFY(m_move->startBackOf(secondId));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QCOMPARE(m_engine->torrents()->torrent(b2).savePath, QStringLiteral("/mnt/fast/all"));
        QCOMPARE(m_move->newestMove().value(QStringLiteral("id")).toString(), firstId);
        // The first is whole again.
        sheet = m_move->planBackOf(firstId);
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(), QStringLiteral("move 2 back"));
        QVERIFY(backFirstLine(sheet).isEmpty());
        QVERIFY(m_move->startBackOf(firstId));
        landSent();
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        QCOMPARE(m_engine->torrents()->torrent(c3).savePath,
                 QStringLiteral("/mnt/archive/games/handheld"));
        QVERIFY(m_move->newestMove().isEmpty());
        QCOMPARE(m_history.value(QStringLiteral("home")).size(), 0);
    }

    void aTorrentMovedOutsideOmaseedStays()
    {
        // C18 D7: not where the move put it, and no later move here did it.
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(m_move->startSelection({QStringLiteral("b2"), QStringLiteral("c3")},
                                       QStringLiteral("/mnt/fast/all"),
                                       QStringLiteral("oneFolder")));
        landSent();
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        const QString id = m_move->newestMove().value(QStringLiteral("id")).toString();
        qbtfeed::partial(
            *m_engine->torrents(),
            {{QStringLiteral("c3"),
              QJsonObject{{QStringLiteral("save_path"), QStringLiteral("/mnt/by/hand")}}}},
            {});
        Q_EMIT m_engine->synced(false);
        const QVariantMap sheet = m_move->planBackOf(id);
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 1 back · 1 stay"));
        QVERIFY(checkTexts(sheet).contains(
            QStringLiteral("1 was moved since outside omaseed: it stays where it is now.")));
        // "this one only", on the one that moved away: nothing to move.
        QCOMPARE(
            m_move->planBackOf(id, QStringLiteral("c3")).value(QStringLiteral("canMove")).toBool(),
            false);
        QVERIFY(!m_move->lastMoveOf(QStringLiteral("c3"))
                     .value(QStringLiteral("canBackThis"))
                     .toBool());
    }

    void oneBigTorrentSaysWhatItCanTell()
    {
        // L10 (B2): without a view of the disks, no progress and no time left, rather than a
        // guess.
        m_move->setServer(QStringLiteral("home"));
        m_move->job()->setShowDelay(std::chrono::milliseconds(0));
        QVERIFY(m_move->startSelection(
            {QStringLiteral("d4")}, QStringLiteral("/mnt/usb/films"), QStringLiteral("oneFolder")));
        qbtfeed::partial(*m_engine->torrents(),
                         {{QStringLiteral("d4"),
                           QJsonObject{{QStringLiteral("state"), QStringLiteral("moving")}}}},
                         {});
        Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(m_move->shown());
        const QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Moving Big Film to /mnt/usb/films"));
        QVERIFY(band.value(QStringLiteral("line"))
                    .toString()
                    .contains(QStringLiteral("qBittorrent doesn't report a single move's "
                                             "progress, and omaseed can't see home's disks")));
        QCOMPARE(band.value(QStringLiteral("progress")).toDouble(), -1.0);
        QStringList ids;
        for (const QVariant &item : band.value(QStringLiteral("actions")).toList())
            ids << item.toMap().value(QStringLiteral("id")).toString();
        QVERIFY(!ids.contains(QStringLiteral("pause"))); // it is with qBittorrent already
        QCOMPARE(m_move->stepFor(QStringLiteral("d4")).value(QStringLiteral("progress")).toInt(),
                 -1);
    }

    void aSelectionWaitsBehindAFolder()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        // Q4: checked now, sent when the folder's move ends.
        const QVariantMap sheet = m_move->planSelection(
            {QStringLiteral("d4")}, QStringLiteral("/mnt/fast/films"), QStringLiteral("oneFolder"));
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move after games"));
        QVERIFY(m_move->startSelection({QStringLiteral("d4")},
                                       QStringLiteral("/mnt/fast/films"),
                                       QStringLiteral("oneFolder")));
        QCOMPARE(m_move->queued(), QStringList({QStringLiteral("Big Film")}));
        QVERIFY(m_move->band()
                    .value(QStringLiteral("line"))
                    .toString()
                    .endsWith(QStringLiteral("next: Big Film to /mnt/fast/films")));
        for (int i = 0; i < 3; ++i)
            landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        m_move->closeSummary();
        QCOMPARE(m_move->job()->kind(), QStringLiteral("selection"));
        QCOMPARE(m_move->title(), QStringLiteral("Big Film"));
        QCOMPARE(m_move->job()->entry(QStringLiteral("d4"))->to, QStringLiteral("/mnt/fast/films"));
    }

    void aSummaryStaysWhileTheMoveQueuedBehindItRuns()
    {
        // L12 (Q4): the queued move goes when the folder's ends, under its summary, which stays
        // until it is closed (#105).
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        QVERIFY(m_move->startSelection({QStringLiteral("d4")},
                                       QStringLiteral("/mnt/fast/films"),
                                       QStringLiteral("oneFolder")));
        QSignalSpy notes(m_move, &MoveController::note);
        for (int i = 0; i < 3; ++i)
            landSent();
        QTRY_COMPARE(m_move->job()->kind(), QStringLiteral("selection"));
        QVERIFY(m_move->shown());
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(m_move->kind(), QStringLiteral("folder"));
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("games moved to /mnt/fast/games"));
        QVERIFY(m_move->queued().isEmpty());
        // The quick one lands unseen: its note, and the summary still there.
        landSent();
        QTRY_COMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(0).toString(), QStringLiteral("Big Film moved to /mnt/fast/films"));
        QCOMPARE(m_engine->torrents()->torrent(QStringLiteral("d4")).savePath,
                 QStringLiteral("/mnt/fast/films"));
        QVERIFY(m_move->shown());
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("games moved to /mnt/fast/games"));
        QCOMPARE(m_move->jobHashes().size(), 3);
        QCOMPARE(m_move->stepFor(QStringLiteral("a1")).value(QStringLiteral("text")).toString(),
                 m_move->stepFor(QStringLiteral("b2")).value(QStringLiteral("text")).toString());
        m_move->closeSummary();
        QVERIFY(!m_move->shown());
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
    }

    void aNewMoveRunsUnderTheSummaryAndMoveBackIsTheSummarys()
    {
        m_move->setServer(QStringLiteral("home"));
        m_move->job()->setShowDelay(std::chrono::milliseconds(0));
        QVERIFY(m_move->startSelection({QStringLiteral("b2"), QStringLiteral("c3")},
                                       QStringLiteral("/mnt/fast/all"),
                                       QStringLiteral("oneFolder")));
        QTRY_VERIFY(m_move->shown());
        landSent();
        landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        // #105: the record names where they came from.
        QVERIFY(m_move->detailsText().contains(QStringLiteral("from 2 places to /mnt/fast/all")));

        m_move->job()->setShowDelay(std::chrono::hours(1));
        QSignalSpy notes(m_move, &MoveController::note);
        QVERIFY(m_move->startSelection({QStringLiteral("d4")},
                                       QStringLiteral("/mnt/fast/films"),
                                       QStringLiteral("oneFolder")));
        QVERIFY(m_move->shown());
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("2 torrents moved to /mnt/fast/all"));
        QVERIFY(m_move->detailsText().contains(QStringLiteral("from 2 places to /mnt/fast/all")));
        landSent();
        QTRY_COMPARE(notes.count(), 1);
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("2 torrents moved to /mnt/fast/all"));
        // Move back is the summary's: the two, not the film.
        const QVariantMap back = m_move->planBack();
        QCOMPARE(back.value(QStringLiteral("title")).toString(),
                 QStringLiteral("Move 2 torrents back"));
        QVERIFY(m_move->startBack());
        QCOMPARE(m_move->job()->kind(), QStringLiteral("back"));
        QVERIFY(m_move->job()->entry(QStringLiteral("d4")) == nullptr);
        QCOMPARE(m_move->job()->entry(QStringLiteral("c3"))->to,
                 QStringLiteral("/mnt/archive/games/handheld"));
    }

    void timeLeftSaysWhatItCanTell()
    {
        using omaseed::app::movewords::timeLeft;
        QCOMPARE(timeLeft(-1), QString());
        QCOMPARE(timeLeft(12), QStringLiteral("less than a minute left"));
        QCOMPARE(timeLeft(59), QStringLiteral("less than a minute left"));
        QCOMPARE(timeLeft(80), QStringLiteral("about 1 min left"));
        QCOMPARE(timeLeft(100), QStringLiteral("about 2 min left"));
        QCOMPARE(timeLeft(3000), QStringLiteral("about 50 min left"));
        QCOMPARE(timeLeft(7800), QStringLiteral("about 2 h 10 min left"));
    }

    void placesAreRecentsFoldersAndCategories()
    {
        m_recents.insert(QStringLiteral("home"),
                         {QStringLiteral("/mnt/fast/films"), QStringLiteral("/srv/old")});
        qbtfeed::full(
            *m_engine->categories(),
            QJsonObject{
                {QStringLiteral("incoming"),
                 QJsonObject{{QStringLiteral("name"), QStringLiteral("incoming")},
                             {QStringLiteral("savePath"), QStringLiteral("/mnt/fast/incoming")}}},
                {QStringLiteral("films"),
                 QJsonObject{{QStringLiteral("name"), QStringLiteral("films")},
                             {QStringLiteral("savePath"), QStringLiteral("/srv/media/films")}}}});
        make();
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QStringList paths;
        QStringList kinds;
        for (const QVariant &place : m_move->places(QStringLiteral("fast"))) {
            paths << place.toMap().value(QStringLiteral("path")).toString();
            kinds << place.toMap().value(QStringLiteral("kind")).toString();
        }
        QCOMPARE(
            paths,
            QStringList({QStringLiteral("/mnt/fast/films"), QStringLiteral("/mnt/fast/incoming")}));
        QCOMPARE(kinds, QStringList({QStringLiteral("recent"), QStringLiteral("category")}));
        // Unfiltered: the library's save paths with their counts; a category already among
        // them once.
        const QVariantList all = m_move->places(QString());
        QStringList allPaths;
        for (const QVariant &place : all)
            allPaths << place.toMap().value(QStringLiteral("path")).toString();
        QCOMPARE(allPaths.count(QStringLiteral("/srv/media/films")), 1);
        QVERIFY(allPaths.contains(QStringLiteral("/mnt/archive/games/handheld")));
    }

    void theQuietSheetSaysOneLine()
    {
        // L3, with a view of the disks: every check passed, so one green line.
        QTemporaryDir disks;
        const QString archive = disks.filePath(QStringLiteral("archive"));
        const QString fast = disks.filePath(QStringLiteral("fast"));
        QDir().mkpath(archive + QStringLiteral("/games/handheld"));
        QDir().mkpath(fast);
        // Their files where they are (C55 SF2: a torrent with none left isn't sent).
        for (const QString &file : {archive + QStringLiteral("/games/Open Arena"),
                                    archive + QStringLiteral("/games/handheld/Demo")}) {
            QFile content(file);
            QVERIFY(content.open(QIODevice::WriteOnly));
        }
        omaseed::core::FreeSpaceProbe probe([&](const QString &path) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = QFileInfo::exists(path);
            reading.rootPath = path.startsWith(fast) ? fast : archive;
            reading.bytesFree = 400LL * 1024 * 1024 * 1024;
            reading.bytesTotal = 1000LL * 1024 * 1024 * 1024;
            return reading;
        });
        probe.setServer(archive, 400LL * 1024 * 1024 * 1024, omaseed::core::PathMap(), false);
        QVERIFY(probe.seesServerDisks());
        m_probe = &probe;
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{
                {QStringLiteral("b2"),
                 torrent(QStringLiteral("Open Arena"), archive + QStringLiteral("/games"), 1000)},
                {QStringLiteral("f6"),
                 torrent(
                     QStringLiteral("Demo"), archive + QStringLiteral("/games/handheld"), 10)}});
        make();
        m_move->setServer(QStringLiteral("home"));

        QVariantMap sheet = m_move->planSelection(
            {QStringLiteral("b2")}, archive + QStringLiteral("/old"), QStringLiteral("oneFolder"));
        QCOMPARE(sheet.value(QStringLiteral("title")).toString(),
                 QStringLiteral("Move Open Arena"));
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(), QStringLiteral("move"));
        QCOMPARE(checkTexts(sheet),
                 QStringList({QStringLiteral(
                     "Same drive: a rename, it lands at once. Room and access are fine.")}));

        sheet = m_move->planSelection({QStringLiteral("b2"), QStringLiteral("f6")},
                                      fast + QStringLiteral("/library"),
                                      QStringLiteral("keepPlaces"));
        QVERIFY(sheet.value(QStringLiteral("ruleOffered")).toBool());
        QCOMPARE(sheet.value(QStringLiteral("commonRoot")).toString(),
                 archive + QStringLiteral("/games"));
        QCOMPARE(sheet.value(QStringLiteral("pathRows")).toList().size(), 2);
        const QStringList texts = checkTexts(sheet);
        QCOMPARE(texts.size(), 1);
        QVERIFY(texts.constFirst().startsWith(QStringLiteral("Room and access are fine on ")));

        // Something to say: the whole of S1's lines, word for word.
        QFile clash(fast + QStringLiteral("/library/Open Arena"));
        QDir().mkpath(fast + QStringLiteral("/library"));
        QVERIFY(clash.open(QIODevice::WriteOnly));
        clash.close();
        sheet = m_move->planSelection({QStringLiteral("b2"), QStringLiteral("f6")},
                                      fast + QStringLiteral("/library"),
                                      QStringLiteral("oneFolder"));
        QVERIFY(checkTexts(sheet).size() > 2);
        QCOMPARE(sheet.value(QStringLiteral("moveText")).toString(),
                 QStringLiteral("move 1 torrent"));
        // The note names the one that moved, not the selection ("2 torrents", #105).
        QSignalSpy notes(m_move, &MoveController::note);
        QVERIFY(m_move->startSelection({QStringLiteral("b2"), QStringLiteral("f6")},
                                       fast + QStringLiteral("/library"),
                                       QStringLiteral("oneFolder")));
        landSent();
        QTRY_COMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(0).toString(),
                 QStringLiteral("Demo moved to %1/library").arg(fast));
        m_probe = nullptr;
    }

    void anEmptyFileInTheWayIsReplaced()
    {
        // DECISIONS C28 (#176): the left-out line offers "replace it" for an empty file no
        // torrent owns; the next start deletes it, then moves, and the log's line says so.
        QTemporaryDir disks;
        const QString archive = disks.filePath(QStringLiteral("archive"));
        const QString fast = disks.filePath(QStringLiteral("fast"));
        QDir().mkpath(archive + QStringLiteral("/games"));
        QDir().mkpath(fast + QStringLiteral("/library"));
        // Open Arena's file where it is (C55 SF2: a torrent with none left isn't sent).
        {
            QFile content(archive + QStringLiteral("/games/Open Arena"));
            QVERIFY(content.open(QIODevice::WriteOnly));
        }
        omaseed::core::FreeSpaceProbe probe([&](const QString &path) {
            omaseed::core::StorageReading reading;
            reading.valid = true;
            reading.exists = QFileInfo::exists(path);
            reading.rootPath = path.startsWith(fast) ? fast : archive;
            reading.bytesFree = 400LL * 1024 * 1024 * 1024;
            reading.bytesTotal = 1000LL * 1024 * 1024 * 1024;
            return reading;
        });
        probe.setServer(archive, 400LL * 1024 * 1024 * 1024, omaseed::core::PathMap(), false);
        QVERIFY(probe.seesServerDisks());
        m_probe = &probe;
        qbtfeed::full(
            *m_engine->torrents(),
            QJsonObject{
                {QStringLiteral("b2"),
                 torrent(QStringLiteral("Open Arena"), archive + QStringLiteral("/games"), 1000)},
                {QStringLiteral("f6"),
                 torrent(QStringLiteral("Demo"), archive + QStringLiteral("/games"), 10)}});
        make();
        m_move->setServer(QStringLiteral("home"));
        const QString to = fast + QStringLiteral("/library");
        const QString empty = to + QStringLiteral("/Open Arena");
        const QString full = to + QStringLiteral("/Demo");
        {
            QFile file(empty);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QFile other(full);
            QVERIFY(other.open(QIODevice::WriteOnly));
            other.write("x");
        }
        const auto leftOutLine = [](const QVariantMap &plan) {
            for (const QVariant &line : plan.value(QStringLiteral("checks")).toList()) {
                if (line.toMap()
                        .value(QStringLiteral("text"))
                        .toString()
                        .contains(QStringLiteral("left out")))
                    return line.toMap();
            }
            return QVariantMap();
        };

        // A file of a byte is someone's: no offer.
        QVariantMap sheet =
            m_move->planSelection({QStringLiteral("f6")}, to, QStringLiteral("oneFolder"));
        QVERIFY(!leftOutLine(sheet).isEmpty());
        QVERIFY(!leftOutLine(sheet).contains(QStringLiteral("replace")));

        sheet = m_move->planSelection({QStringLiteral("b2")}, to, QStringLiteral("oneFolder"));
        QVERIFY(!sheet.value(QStringLiteral("canMove")).toBool());
        const QVariantMap line = leftOutLine(sheet);
        QVERIFY(line.value(QStringLiteral("text"))
                    .toString()
                    .contains(QStringLiteral("(an empty file no torrent owns)")));
        QCOMPARE(line.value(QStringLiteral("link")).toString(), QStringLiteral("replace it"));
        QCOMPARE(line.value(QStringLiteral("replace")).toStringList(), QStringList{empty});
        QCOMPARE(line.value(QStringLiteral("note")).toString(),
                 QStringLiteral("replace it: the empty file is deleted, then the move goes"));

        // Asked for a path the plan doesn't offer (the byte-long file): kept, and no move.
        m_move->replaceNext({full});
        QVERIFY(!m_move->startSelection({QStringLiteral("f6")}, to, QStringLiteral("oneFolder")));
        QVERIFY(QFileInfo::exists(full));

        // The file filled in since the sheet showed it: not deleted, nothing moves.
        {
            QFile file(empty);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("late");
        }
        m_move->replaceNext({empty});
        QVERIFY(!m_move->startSelection({QStringLiteral("b2")}, to, QStringLiteral("oneFolder")));
        QCOMPARE(QFileInfo(empty).size(), qint64(4));
        QVERIFY(QFile::resize(empty, 0));

        // Replace it: deleted, then moved; the record and the log's line say so.
        m_move->replaceNext({empty});
        QVERIFY(m_move->startSelection({QStringLiteral("b2")}, to, QStringLiteral("oneFolder")));
        QVERIFY(!QFileInfo::exists(empty));
        QVERIFY(QFileInfo::exists(full));
        QCOMPARE(m_move->job()->spec().value(QStringLiteral("replaced")).toVariant().toStringList(),
                 QStringList{empty});
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        const QVariantList lines = m_move->moveLines();
        QCOMPARE(lines.size(), 1);
        QCOMPARE(lines.constFirst().toMap().value(QStringLiteral("message")).toString(),
                 QStringLiteral("omaseed moved \"Open Arena\" to %1 after deleting the empty file "
                                "no torrent owned at %2")
                     .arg(to, empty));
        m_probe = nullptr;
    }

    void pauseEndAndTheRest()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        landSent(); // the first one lands, the other two go
        m_move->pause();
        QCOMPARE(m_move->stateName(), QStringLiteral("pausing"));
        QCOMPARE(m_move->band().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Pausing the move of games"));
        m_move->end();
        QCOMPARE(m_move->stateName(), QStringLiteral("ending"));
        landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("ended"));
        const QVariantMap band = m_move->band();
        QCOMPARE(band.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("The move of games ended early"));
        QStringList ids;
        for (const QVariant &item : band.value(QStringLiteral("actions")).toList())
            ids << item.toMap().value(QStringLiteral("id")).toString();
        QCOMPARE(ids,
                 QStringList({QStringLiteral("moveRest"),
                              QStringLiteral("moveBack"),
                              QStringLiteral("show"),
                              QStringLiteral("close")}));
    }

    // #174: the record "details" unfolds starts where the band's own words end, and says
    // what became of a torrent later in the table's words, with what fixes it.
    void theRecordSaysLaterInTheTablesWords()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        for (int poll = 0; poll < 6 && m_move->stateName() != QStringLiteral("done"); ++poll)
            landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("a1"),
                         QJsonObject{{QStringLiteral("state"), QStringLiteral("missingFiles")}}}},
            {});
        Q_EMIT m_engine->synced(false);
        const QString record = m_move->detailsText();
        QVERIFY2(record.startsWith(QStringLiteral("started ")), qPrintable(record));
        QVERIFY(!record.contains(m_move->band().value(QStringLiteral("headline")).toString()));
        QVERIFY2(record.contains(
                     QStringLiteral("    later: missing files · set location… or recheck it")),
                 qPrintable(record));
        QVERIFY(!record.contains(QStringLiteral("missingFiles")));
    }

    // DECISIONS C20 (#138): the job notes which torrents were running when it sent them,
    // keeps it through a pause and quit, and its recheck starts only those once complete.
    void aRecheckStartsOnlyWhatWasRunning()
    {
        // Demo Disc (b2) was stopped before the move; Open Arena (a1) was seeding.
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("b2"),
                         QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")}}}},
            {});
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        landSent(); // the first (c3) lands; b2 and a1 go
        const auto wasRunning = [this](const char *hash) {
            const MoveJob::Entry *entry = m_move->job()->entry(QString::fromLatin1(hash));
            return entry != nullptr && entry->wasRunning;
        };
        QVERIFY(wasRunning("a1"));
        QVERIFY(!wasRunning("b2"));
        QVERIFY(wasRunning("c3"));

        // Pause and quit: saved with the job, read back at the next start.
        m_move->pauseForQuit();
        make();
        m_move->setServer(QStringLiteral("home"));
        QCOMPARE(m_move->stateName(), QStringLiteral("running"));
        QVERIFY(wasRunning("a1"));
        QVERIFY(!wasRunning("b2"));
        for (int poll = 0; poll < 6 && m_move->stateName() != QStringLiteral("done"); ++poll)
            landSent();
        QCOMPARE(m_move->stateName(), QStringLiteral("done"));

        // A qBittorrent for the recheck's calls (a client clears the rows: the library again,
        // where the job put it, both stopped by now).
        ActionServer server;
        QVERIFY(server.isListening());
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        QJsonObject moved = library();
        for (const char *hash : {"a1", "b2"}) {
            QJsonObject row = moved.value(QLatin1String(hash)).toObject();
            row.insert(QStringLiteral("save_path"), QStringLiteral("/mnt/fast/games"));
            row.insert(QStringLiteral("state"), QStringLiteral("stoppedUP"));
            moved.insert(QLatin1String(hash), row);
        }
        qbtfeed::full(*m_engine->torrents(), moved);

        // The sheet says which start: smallest first, b2 (200) then a1 (300).
        const QStringList both{QStringLiteral("a1"), QStringLiteral("b2")};
        const QVariantList rows = m_move->recheckRows(both);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("hash")).toString(), QStringLiteral("b2"));
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("starts")).toBool(), false);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("then")).toString(),
                 QStringLiteral("stays stopped"));
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("starts")).toBool(), true);
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("then")).toString(),
                 QStringLiteral("starts if complete"));

        // Both come out complete; only a1 starts.
        m_move->recheckSmallestFirst(both);
        const auto checkOne = [this](const char *hash, const char *after) {
            const QString id = QString::fromLatin1(hash);
            qbtfeed::partial(
                *m_engine->torrents(),
                QJsonObject{
                    {id, QJsonObject{{QStringLiteral("state"), QStringLiteral("checkingUP")}}}},
                {});
            Q_EMIT m_engine->synced(false);
            qbtfeed::partial(
                *m_engine->torrents(),
                QJsonObject{{id,
                             QJsonObject{{QStringLiteral("state"), QString::fromLatin1(after)},
                                         {QStringLiteral("progress"), 1.0}}}},
                {});
            Q_EMIT m_engine->synced(false);
        };
        QTRY_VERIFY(server.calls.contains(QStringLiteral("recheck b2")));
        checkOne("b2", "stoppedUP");
        pollUntil(server, QStringLiteral("recheck a1"));
        checkOne("a1", "stoppedUP");
        QTRY_VERIFY(server.calls.contains(QStringLiteral("start a1")));
        pollUntilRechecked();
        QVERIFY2(!server.calls.contains(QStringLiteral("start b2")),
                 qPrintable(server.calls.join(QStringLiteral(", "))));
        m_engine->setClient(nullptr);
    }

    // #418: qBittorrent never ends the check of one in error that isn't stopped, and one that hangs
    // all the same is let go: the queue goes on.
    void aRecheckThatNeverEndsDoesntHoldTheOthers()
    {
        m_at = QDateTime(QDate(2026, 12, 29), QTime(12, 0), QTimeZone::UTC);
        make();
        ActionServer server;
        QVERIFY(server.isListening());
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        qbtfeed::full(*m_engine->torrents(), library());
        const auto reads = [this](const char *hash, const char *state, double progress) {
            qbtfeed::partial(
                *m_engine->torrents(),
                QJsonObject{{QLatin1String(hash),
                             QJsonObject{{QStringLiteral("state"), QLatin1String(state)},
                                         {QStringLiteral("progress"), progress}}}},
                {});
            Q_EMIT m_engine->synced(false);
        };
        reads("a1", "error", 0);
        m_move->recheckListed({QVariantMap{{QStringLiteral("hash"), QStringLiteral("a1")},
                                           {QStringLiteral("starts"), true}},
                               QVariantMap{{QStringLiteral("hash"), QStringLiteral("c3")},
                                           {QStringLiteral("starts"), true}}});
        pollUntil(server, QStringLiteral("recheck a1"));
        QCOMPARE(server.calls,
                 (QStringList{QStringLiteral("stop a1"), QStringLiteral("recheck a1")}));

        // Behind another check that reads on, it isn't stuck.
        const QDateTime begun = m_at;
        for (int i = 1; i <= 4; ++i) {
            m_at = begun.addSecs(i * 20 * 60);
            reads("b2", "checkingUP", 0.2 * i);
            reads("a1", "checkingUP", 0);
        }
        QTest::qWait(50);
        QCOMPARE(m_move->rechecksLeft(), 2);
        reads("b2", "stoppedUP", 1);
        reads("a1", "checkingUP", 0);
        m_at = m_at.addSecs(MoveJob::kCheckStuckSeconds);
        reads("a1", "checkingUP", 0);
        QTRY_VERIFY(server.calls.contains(QStringLiteral("recheck c3")));
        QCOMPARE(m_move->rechecksLeft(), 1);
        QVERIFY(!server.calls.contains(QStringLiteral("start a1")));
        QVERIFY(!server.calls.contains(QStringLiteral("stop c3"))); // it seeds: the engine's
        m_engine->setClient(nullptr);
    }

    // Read whole, one waits only for a pause to end: the next one doesn't.
    void aRecheckHeldByAPauseDoesntHoldTheOthers()
    {
        make();
        omaseed::core::PauseHold hold;
        hold.setServer(QStringLiteral("home"));
        hold.setStore(
            {{QStringLiteral("home"),
              QJsonObject{{QStringLiteral("hashes"), QJsonArray{QStringLiteral("a1")}}}}});
        m_checks->setPauseHold(&hold);
        ActionServer server;
        QVERIFY(server.isListening());
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        qbtfeed::full(*m_engine->torrents(), library());
        const auto reads = [this](const char *state, double progress) {
            qbtfeed::partial(
                *m_engine->torrents(),
                QJsonObject{{QStringLiteral("a1"),
                             QJsonObject{{QStringLiteral("state"), QLatin1String(state)},
                                         {QStringLiteral("progress"), progress}}}},
                {});
            Q_EMIT m_engine->synced(false);
        };
        reads("error", 0);
        m_move->recheckListed({QVariantMap{{QStringLiteral("hash"), QStringLiteral("a1")},
                                           {QStringLiteral("starts"), true}},
                               QVariantMap{{QStringLiteral("hash"), QStringLiteral("c3")},
                                           {QStringLiteral("starts"), true}}});
        pollUntil(server, QStringLiteral("recheck a1"));
        QTest::qWait(50);
        reads("checkingUP", 0.9);
        QVERIFY(!server.calls.contains(QStringLiteral("recheck c3")));
        reads("stoppedUP", 1);
        pollUntil(server, QStringLiteral("recheck c3"));
        QVERIFY(m_checks->waits(QStringLiteral("a1")));
        QVERIFY(!server.calls.contains(QStringLiteral("start a1")));
        m_engine->setClient(nullptr);
    }

    // #385 (DECISIONS C70): the rechecks one by one end with their server. After an edit of its
    // address the library may be another machine's, with the same torrents.
    void rechecksOneByOneEndWithTheirServer()
    {
        failAHybridAndAV1();
        if (QTest::currentTestFailed())
            return;
        ActionServer server;
        QVERIFY(server.isListening());
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        qbtfeed::full(*m_engine->torrents(), library());
        const auto row = [](const char *hash) {
            return QVariantMap{{QStringLiteral("hash"), QString::fromLatin1(hash)},
                               {QStringLiteral("starts"), true}};
        };
        m_move->recheckListed({row("a1"), row("b2")});
        QTRY_VERIFY(server.calls.contains(QStringLiteral("recheck a1")));
        QCOMPARE(m_move->rechecksLeft(), 2);

        QSignalSpy changed(m_move, &MoveController::rechecksChanged);
        QSignalSpy left(m_move, &MoveController::movesLeft);
        QSignalSpy notes(m_move, &MoveController::note);
        m_move->leaveServer();
        m_move->setServer(QStringLiteral("home")); // edited: the same server
        // There a1 is complete and not checking, as one just rechecked is.
        for (int poll = 0; poll < 10; ++poll)
            Q_EMIT m_engine->synced(false);
        QTest::qWait(100);
        QCOMPARE(server.calls, QStringList{QStringLiteral("recheck a1")});
        QCOMPARE(m_move->rechecksLeft(), 0);
        QCOMPARE(changed.count(), 1);
        // C70 SS1: it says so, a1's start with it.
        QCOMPARE(left.count(), 1);
        const QVariantMap words = left.first().at(0).toMap();
        QCOMPARE(words.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Rechecking after the move ended with 2 left"));
        QCOMPARE(words.value(QStringLiteral("line")).toString(),
                 QStringLiteral("the server was switched"));
        QCOMPARE(notes.count(), 1);
        QCOMPARE(
            notes.first().at(0).toString(),
            QStringLiteral("Rechecking after the move ended with 2 left: the server was switched"));
        m_engine->setClient(nullptr);
    }

    void aHybridIsNotRecheckedButMovedAgain()
    {
        failAHybridAndAV1();
        if (QTest::currentTestFailed())
            return;
        const QStringList failed = m_move->failedHashes();

        // The sheet's rows: the hybrid listed as not rechecked, with why.
        const QVariantList rows = m_move->recheckRows(failed);
        QCOMPARE(rows.size(), 2);
        const QVariantMap hybrid = rows.at(0).toMap();
        QCOMPARE(hybrid.value(QStringLiteral("hash")).toString(), QStringLiteral("b2"));
        QCOMPARE(hybrid.value(QStringLiteral("hybrid")).toBool(), true);
        QCOMPARE(hybrid.value(QStringLiteral("starts")).toBool(), false);
        QCOMPARE(hybrid.value(QStringLiteral("then")).toString(), QStringLiteral("not rechecked"));
        QCOMPARE(hybrid.value(QStringLiteral("why")).toString(),
                 QStringLiteral("Its files may be split between the two places, and on a hybrid "
                                "torrent (v1 and v2) a recheck would put it in an error that only "
                                "adding it again clears."));
        const QVariantMap v1 = rows.at(1).toMap();
        QCOMPARE(v1.value(QStringLiteral("hash")).toString(), QStringLiteral("a1"));
        QCOMPARE(v1.value(QStringLiteral("hybrid")).toBool(), false);
        QCOMPARE(v1.value(QStringLiteral("then")).toString(), QStringLiteral("starts if complete"));
        QVERIFY(v1.value(QStringLiteral("why")).toString().isEmpty());

        // The recheck sends only the v1 one, and starts it once complete.
        ActionServer server;
        QVERIFY(server.isListening());
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        m_engine->setClient(&client);
        // A client clears the rows: the library again, the two that failed where they were.
        qbtfeed::full(*m_engine->torrents(), library());
        markHybrid();
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("a1"),
                         QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")}}}},
            {});
        m_move->recheckSmallestFirst(failed);
        pollUntil(server, QStringLiteral("recheck a1"));
        QCOMPARE(m_move->rechecksLeft(), 1); // a1 only, being rechecked
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("a1"),
                         QJsonObject{{QStringLiteral("state"), QStringLiteral("checkingUP")}}}},
            {});
        Q_EMIT m_engine->synced(false);
        qbtfeed::partial(
            *m_engine->torrents(),
            QJsonObject{{QStringLiteral("a1"),
                         QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")}}}},
            {});
        Q_EMIT m_engine->synced(false);
        QTRY_VERIFY(server.calls.contains(QStringLiteral("start a1")));
        pollUntilRechecked();
        QTest::qWait(100);
        for (const QString &call : std::as_const(server.calls))
            QVERIFY2(!call.endsWith(QStringLiteral(" b2")), qPrintable(call));

        // The sheet's rows as listed, a hybrid among them: still never rechecked.
        server.calls.clear();
        m_move->recheckListed(rows);
        pollUntil(server, QStringLiteral("recheck a1"));
        QVERIFY(!server.calls.contains(QStringLiteral("recheck b2")));
        m_engine->setClient(nullptr);
        qbtfeed::full(*m_engine->torrents(), library());
        markHybrid();

        // Only hybrids: nothing to recheck.
        m_move->recheckSmallestFirst({QStringLiteral("b2")});
        QCOMPARE(m_move->rechecksLeft(), 0);

        // Move again: the hybrid alone, to the job's target, as a retry.
        QVERIFY(m_move->moveAgain(QStringLiteral("b2")));
        QCOMPARE(m_move->job()->kind(), QStringLiteral("retry"));
        QCOMPARE(m_move->jobHashes(), QStringList({QStringLiteral("b2")}));
        QCOMPARE(m_move->title(), QStringLiteral("Demo Disc"));
        QCOMPARE(m_move->job()->entry(QStringLiteral("b2"))->to, QStringLiteral("/mnt/fast/games"));
        landSent();
        QCOMPARE(m_engine->torrents()->torrent(QStringLiteral("b2")).savePath,
                 QStringLiteral("/mnt/fast/games"));
        QVERIFY(!m_move->moveAgain(QStringLiteral("c3"))); // never failed
    }

    void aFailedHybridMovesBack()
    {
        failAHybridAndAV1();
        if (QTest::currentTestFailed())
            return;
        // qBittorrent still has it where it was: nothing to send, and the note says so.
        QSignalSpy notes(m_move, &MoveController::note);
        QVERIFY(!m_move->moveFailedBack(QStringLiteral("b2")));
        QCOMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(0).toString(),
                 QStringLiteral("Demo Disc wasn't moved: It is already at /mnt/archive/games."));
        QCOMPARE(m_move->stateName(), QStringLiteral("done")); // the summary stays

        // qBittorrent has it at the target (a move it took for done): back to where it was.
        qbtfeed::partial(*m_engine->torrents(),
                         QJsonObject{{QStringLiteral("b2"),
                                      QJsonObject{{QStringLiteral("save_path"),
                                                   QStringLiteral("/mnt/fast/games")}}}},
                         {});
        QVERIFY(m_move->moveFailedBack(QStringLiteral("b2")));
        QCOMPARE(m_move->job()->kind(), QStringLiteral("back"));
        QCOMPARE(m_move->jobHashes(), QStringList({QStringLiteral("b2")}));
        QCOMPARE(m_move->job()->entry(QStringLiteral("b2"))->to,
                 QStringLiteral("/mnt/archive/games"));
        landSent();
        QCOMPARE(m_engine->torrents()->torrent(QStringLiteral("b2")).savePath,
                 QStringLiteral("/mnt/archive/games"));
    }

    // #385: each move accepted while its lists are read starts once they are in; the second one
    // took the first one's place, which was never sent nor said.
    void twoMovesAcceptedWhileTheirListsAreReadBothStart()
    {
        FlatGames at;
        lay(at);
        at.server.files.insert(QStringLiteral("a1"), {{QStringLiteral("Arcade/rom.bin"), 8}});
        at.server.files.insert(QStringLiteral("o1"), {{QStringLiteral("Other/o.bin"), 8}});
        QVERIFY(
            m_move->startSelection({QStringLiteral("a1")}, at.fast, QStringLiteral("oneFolder")));
        QVERIFY(
            m_move->startSelection({QStringLiteral("o1")}, at.fast, QStringLiteral("oneFolder")));
        QVERIFY(!m_move->active()); // both wait for a list
        QTRY_VERIFY(m_move->active());
        QTRY_COMPARE(m_move->queued().size(), 1);
        QCOMPARE(QStringList({m_move->title(), m_move->queued().constFirst()}),
                 QStringList({QStringLiteral("Arcade"), QStringLiteral("Other")}));
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void quitPausesAndTheNextStartRunsAgain()
    {
        // J5: "pause and quit" is taken up again, running, at the next start.
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        m_move->pauseForQuit();
        make();
        m_move->setServer(QStringLiteral("home"));
        QCOMPARE(m_move->stateName(), QStringLiteral("running"));
        QVERIFY(m_move->active());
    }

    void anotherServerHasItsOwnJob()
    {
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        m_move->setServer(QStringLiteral("other"));
        QVERIFY(!m_move->shown());
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(m_move->active());
        QCOMPARE(m_move->root(), QStringLiteral("/mnt/archive/games"));
    }

    // #385: the loose files one server's move carried are not told of another's, whose own move
    // ends after a switch.
    void aCarryIsNotToldOfAnotherServersMove()
    {
        FlatGames at;
        lay(at);
        m_move->setServer(QStringLiteral("other"));
        QVERIFY(m_move->start(at.other, at.disks.filePath(QStringLiteral("fast/other")), false));
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(m_move->start(at.games, at.fast, true));
        landAllButFlat();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QVERIFY2(m_notices.constLast().contains(QStringLiteral("1 loose file carried")),
                 qPrintable(m_notices.constLast()));

        m_move->setServer(QStringLiteral("other"));
        QVERIFY(m_move->active());
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("done"));
        QCOMPARE(m_notices.constLast(), QStringLiteral("other moved | 1 moved"));
        const QJsonArray history = m_history.value(QStringLiteral("other"));
        QCOMPARE(history.size(), 1);
        const QByteArray record = QJsonDocument(history).toJson();
        QVERIFY2(!record.contains("manual.pdf"), record.constData());
        QCOMPARE(m_move->carryRows(), QVariantList());
        m_probe = nullptr;
        m_engine->setClient(nullptr);
    }

    void historyOfAnotherServer()
    {
        // DECISIONS C45 V11: `omaseed moves --server` reads another server's history as
        // state.json keeps it; this one's is the one held.
        m_move->setServer(QStringLiteral("home"));
        QVERIFY(m_move->startSelection(
            {QStringLiteral("b2")}, QStringLiteral("/mnt/fast/all"), QStringLiteral("oneFolder")));
        landSent();
        QTRY_COMPARE(m_move->stateName(), QStringLiteral("idle"));
        m_move->setServer(QStringLiteral("other"));
        QVERIFY(m_move->history().isEmpty());
        const omaseed::core::MoveHistory home = m_move->historyOf(QStringLiteral("home"));
        QCOMPARE(home.records().size(), 1);
        QCOMPARE(home.records().constFirst().newPath, QStringLiteral("/mnt/fast/all"));
        QVERIFY(m_move->historyOf(QStringLiteral("nowhere")).isEmpty());
        QVERIFY(m_move->historyOf(QStringLiteral("other")).isEmpty());
        // Read only: nothing saved for the server read.
        QCOMPARE(m_history.value(QStringLiteral("home")).size(), 1);
        QVERIFY(!m_history.contains(QStringLiteral("nowhere")));
    }

    void savedJobOfReadsTheJournal()
    {
        // C45 V11: another server's job, read from its journal (M13), never written back.
        m_move->setServer(QStringLiteral("home"));
        QTRY_COMPARE(m_move->folders()->total(), 5);
        QVERIFY(m_move->start(
            QStringLiteral("/mnt/archive/games"), QStringLiteral("/mnt/fast/games"), false));
        m_move->setServer(QStringLiteral("other")); // the home job is saved and let go
        const QString path = MoveJob::defaultFilePath(QStringLiteral("home"));
        QFile before(path);
        QVERIFY(before.open(QIODevice::ReadOnly));
        const QByteArray bytes = before.readAll();
        before.close();

        const std::unique_ptr<MoveJob> job = m_move->savedJobOf(QStringLiteral("home"));
        QVERIFY(job != nullptr);
        QVERIFY(job->isActive());
        QCOMPARE(job->title(), QStringLiteral("games"));
        QCOMPARE(job->newPath(), QStringLiteral("/mnt/fast/games"));
        QVERIFY(job->total() > 0);
        QVERIFY(job->filePath().isEmpty());
        QVERIFY(m_move->savedJobOf(QStringLiteral("other")) == nullptr);
        QVERIFY(m_move->savedJobOf(QString()) == nullptr);

        QFile after(path);
        QVERIFY(after.open(QIODevice::ReadOnly));
        QCOMPARE(after.readAll(), bytes);
    }
};

QTEST_GUILESS_MAIN(TestMoveController)
#include "tst_movecontroller.moc"
