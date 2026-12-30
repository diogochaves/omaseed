// TorrentsBackup's file, TorrentsImport's plan, path rows, journal and rename guard
// (docs/24 §2, §5, §7; #33), without a server; the add against a qBittorrent of its own that
// refuses what libtorrent can't load (#71). The runs against real qBittorrents are in
// tst_torrentsbackup_live.cpp.

#include "core/Bencode.hpp"
#include "core/PathMap.hpp"
#include "core/RenameRun.hpp"
#include "core/TarArchive.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/qbt/QbtClient.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/TorrentsExport.hpp"
#include "core/engines/qbt/TorrentsImport.hpp"

#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace bencode = omaseed::core::bencode;
using omaseed::core::ApiError;
using omaseed::core::EngineKind;
using omaseed::core::PathMap;
using omaseed::core::QbtEngine;
using omaseed::core::RenameRun;
using omaseed::core::TarArchive;
using omaseed::core::TarReader;
using omaseed::core::TarWriter;
using omaseed::core::TorrentFile;
using omaseed::core::TorrentRecord;
using omaseed::core::TorrentsBackup;
using omaseed::core::TorrentsExport;
using omaseed::core::TorrentsImport;
using omaseed::core::TorrentsImportPlan;
using omaseed::core::TorrentsManifest;

namespace {

QByteArray fixture(const QString &name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString hashOf(char c)
{
    return QString(40, QLatin1Char(c));
}

TorrentRecord record(const QString &id,
                     const QString &savePath,
                     qint64 size = 100,
                     const QString &category = QString(),
                     const QStringList &tags = {})
{
    TorrentRecord r;
    r.id = id;
    r.infohashV1 = id;
    r.name = QStringLiteral("t-") + id.left(4);
    r.size = size;
    r.savePath = savePath;
    r.category = category;
    r.tags = tags;
    r.state = QStringLiteral("started");
    return r;
}

TorrentsManifest manifest()
{
    TorrentsManifest m;
    m.created = QDateTime(QDate(2026, 10, 3), QTime(21, 4), QTimeZone::UTC);
    m.appVersion = QStringLiteral("0.1.0");
    m.serverName = QStringLiteral("home");
    m.serverUrl = QStringLiteral("http://192.168.1.20:8080");
    m.version = QStringLiteral("v5.1.2");
    m.apiVersion = QStringLiteral("2.11.4");
    m.savePath = QStringLiteral("/data/torrents");
    m.categories = QJsonObject{
        {QStringLiteral("films"),
         QJsonObject{{QStringLiteral("name"), QStringLiteral("films")},
                     {QStringLiteral("savePath"), QStringLiteral("/data/torrents/films")}}}};
    m.tags = {QStringLiteral("keep"), QStringLiteral("hd")};
    return m;
}

/// An export file at `path` holding `records` (a .torrent `torrent` for each that has one).
bool writeExport(const QString &path,
                 const TorrentsManifest &m,
                 const QList<TorrentRecord> &records,
                 const QByteArray &torrent)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    TarWriter writer(&file);
    bool ok = writer.add(TorrentsBackup::kManifest, QJsonDocument(m.toJson()).toJson(), 0);
    for (const TorrentRecord &r : records) {
        ok = ok &&
             writer.add(TorrentsBackup::recordEntry(r.id), QJsonDocument(r.toJson()).toJson(), 0);
        if (!r.isMagnet())
            ok = ok && writer.add(TorrentsBackup::torrentEntry(r.id), torrent, 0);
    }
    return ok && writer.finish();
}

/// The same, each record with a .torrent of its own.
bool writeExport(const QString &path,
                 const TorrentsManifest &m,
                 const QList<QPair<TorrentRecord, QByteArray>> &torrents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    TarWriter writer(&file);
    bool ok = writer.add(TorrentsBackup::kManifest, QJsonDocument(m.toJson()).toJson(), 0);
    for (const auto &[r, bytes] : torrents) {
        ok = ok &&
             writer.add(TorrentsBackup::recordEntry(r.id), QJsonDocument(r.toJson()).toJson(), 0);
        if (!r.isMagnet())
            ok = ok && writer.add(TorrentsBackup::torrentEntry(r.id), bytes, 0);
    }
    return ok && writer.finish();
}

// ---- a qBittorrent of our own, for the add (#71) ----------------------------------------

/// A v2 .torrent named `name` whose two 48 KiB files have the same content (one "pieces root",
/// one layer of three hashes at 16 KiB pieces); `layer` is what "piece layers" holds for it.
QByteArray duplicateFilesTorrent(const QByteArray &name, const QByteArray &layer)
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
        {"name", bencode::Value(name)},
        {"piece length", bencode::Value(qint64(16384))}});
    return bencode::encode(bencode::Value(bencode::Dict{
        {"info", info},
        {"piece layers", bencode::Value(bencode::Dict{{root, bencode::Value(layer)}})}}));
}

QByteArray threeHashes()
{
    return QByteArray(32, '1') + QByteArray(32, '2') + QByteArray(32, '3');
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

/// What libtorrent checks before it loads a v2 .torrent, and qBittorrent's torrents/add with
/// it (415 otherwise): each piece layer is ceil(length / piece length) hashes of its files.
bool loadsLikeLibtorrent(const QByteArray &bytes)
{
    if (!TorrentFile::parse(bytes).isValid())
        return false;
    const bencode::Value root = bencode::decode(bytes);
    const qint64 pieceLength = root.value("info").value("piece length").toInteger();
    const bencode::Value layers = root.value("piece layers");
    std::function<bool(const bencode::Value &)> walk = [&](const bencode::Value &node) {
        for (const auto &[name, child] : node.toDict()) {
            const bencode::Value leaf = child.value(QByteArray());
            if (!leaf.isDict()) {
                if (!walk(child))
                    return false;
                continue;
            }
            const qint64 length = leaf.value("length").toInteger();
            if (length <= pieceLength)
                continue;
            const QByteArray layer = layers.value(leaf.value("pieces root").toString()).toString();
            if (layer.size() != (length + pieceLength - 1) / pieceLength * 32)
                return false;
        }
        return true;
    };
    return walk(root.value("info").value("file tree"));
}

QByteArray httpResponse(int code, const QByteArray &reason, const QByteArray &body)
{
    return "HTTP/1.1 " + QByteArray::number(code) + ' ' + reason +
           "\r\nContent-Type: text/plain; charset=UTF-8\r\nContent-Length: " +
           QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

/// The files of a multipart/form-data body, in order: (filename, bytes).
QList<QPair<QByteArray, QByteArray>> uploads(const QByteArray &contentType, const QByteArray &body)
{
    QList<QPair<QByteArray, QByteArray>> out;
    const qsizetype at = contentType.indexOf("boundary=");
    if (at < 0)
        return out;
    QByteArray boundary = contentType.mid(at + 9).trimmed();
    if (boundary.startsWith('"'))
        boundary = boundary.mid(1, boundary.size() - 2);
    const QByteArray mark = "--" + boundary;
    qsizetype from = body.indexOf(mark);
    while (from >= 0) {
        const qsizetype start = from + mark.size() + 2; // past "\r\n"
        const qsizetype end = body.indexOf("\r\n" + mark, start);
        if (end < 0)
            break;
        const QByteArray part = body.mid(start, end - start);
        const qsizetype split = part.indexOf("\r\n\r\n");
        const QByteArray headers = part.left(split);
        const qsizetype name = headers.indexOf("filename=\"");
        if (split > 0 && name >= 0) {
            const qsizetype close = headers.indexOf('"', name + 10);
            out.append({headers.mid(name + 10, close - name - 10), part.mid(split + 4)});
        }
        from = end + 2;
    }
    return out;
}

/// The plain fields of a multipart/form-data body (the parts without a file name).
QHash<QByteArray, QByteArray> fields(const QByteArray &contentType, const QByteArray &body)
{
    QHash<QByteArray, QByteArray> out;
    const qsizetype at = contentType.indexOf("boundary=");
    if (at < 0)
        return out;
    QByteArray boundary = contentType.mid(at + 9).trimmed();
    if (boundary.startsWith('"'))
        boundary = boundary.mid(1, boundary.size() - 2);
    const QByteArray mark = "--" + boundary;
    qsizetype from = body.indexOf(mark);
    while (from >= 0) {
        const qsizetype start = from + mark.size() + 2;
        const qsizetype end = body.indexOf("\r\n" + mark, start);
        if (end < 0)
            break;
        const QByteArray part = body.mid(start, end - start);
        const qsizetype split = part.indexOf("\r\n\r\n");
        const QByteArray headers = part.left(split);
        const qsizetype name = headers.indexOf(" name=\"");
        if (split > 0 && name >= 0 && !headers.contains("filename=\"")) {
            const qsizetype close = headers.indexOf('"', name + 7);
            out.insert(headers.mid(name + 7, close - name - 7), part.mid(split + 4));
        }
        from = end + 2;
    }
    return out;
}

/// Speaks just enough of qBittorrent's API for an import's add and check: torrents/add loads
/// each file as libtorrent would, adds the good ones until it comes to one it can't load, and
/// answers that with 415 (as 5.2.3 does); a torrent already there is 409. After a
/// torrents/recheck, torrents/info lists each torrent as `checked(id, poll)` says (poll counts
/// the info requests since the recheck, from 1); torrents/start is recorded in `started`.
/// Everything else is "".
class FakeQbt : public QTcpServer
{
public:
    FakeQbt()
    {
        [this] { QVERIFY(listen(QHostAddress::LocalHost)); }();
    }

    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }

    QHash<QString, QByteArray> added; ///< id -> the bytes it was added from
    /// Every POST but the add, in order: (the API path's last two parts, its form).
    QList<QPair<QString, QUrlQuery>> posts;
    /// The add's fields (not its files), one hash per request.
    QList<QHash<QByteArray, QByteArray>> addFields;
    int adds = 0;
    int addsTaken = 0;                  ///< adds that arrived, those answered 500 while down too
    QByteArray exported;                ///< what torrents/export answers
    QHash<QString, QByteArray> exports; ///< the same for one torrent, before `exported`
    std::function<QJsonObject(const QString &id, int poll)> checked;
    QStringList started;
    QStringList files; ///< what torrents/files answers
    /// Takes a rename of (from, to): "" is its OK, anything else the words of a 409. None: OK.
    std::function<QByteArray(const QString &, const QString &)> onRename;
    QByteArray preferences = R"({"save_path":"/d"})";
    QByteArray categories = "{}";
    std::function<void()> onAdd; ///< runs once, as an add arrives, before its answer
    bool down = false;           ///< every request answers 500
    int lateMs = 0; ///< a request that arrives while it is set is taken this much later
    QString loses;  ///< the end of a path whose next request is lost, `onLost` run
    std::function<void()> onLost;
    QByteArray duplicates; ///< what an add that adds nothing answers; "" 409
    qint64 clockOff = 0;   ///< its clock, in seconds from this machine's
    /// What torrents/info says of a torrent beside its hash: when it was added, where, its state.
    QHash<QString, QJsonObject> rows;

protected:
    void incomingConnection(qintptr descriptor) override
    {
        auto *socket = new QTcpSocket(this);
        socket->setSocketDescriptor(descriptor);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        auto buffer = std::make_shared<QByteArray>();
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
            buffer->append(socket->readAll());
            const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0)
                return;
            const QList<QByteArray> lines = buffer->left(headerEnd).split('\n');
            QByteArray contentType;
            qsizetype length = 0;
            for (const QByteArray &line : lines) {
                const QByteArray lower = line.trimmed().toLower();
                if (lower.startsWith("content-length:"))
                    length = line.mid(line.indexOf(':') + 1).trimmed().toLongLong();
                else if (lower.startsWith("content-type:"))
                    contentType = line.mid(line.indexOf(':') + 1).trimmed();
            }
            if (buffer->size() - (headerEnd + 4) < length)
                return;
            const QByteArray target = lines.constFirst().split(' ').value(1);
            const QByteArray body = buffer->mid(headerEnd + 4, length);
            buffer->clear();
            const auto take = [this, socket, target, contentType, body] {
                socket->write(answer(target, contentType, body));
                socket->flush();
                socket->disconnectFromHost();
            };
            if (lateMs > 0)
                QTimer::singleShot(lateMs, socket, take);
            else
                take();
        });
    }

private:
    QByteArray
    answer(const QByteArray &target, const QByteArray &contentType, const QByteArray &body)
    {
        const QUrl url(QString::fromLatin1(target));
        const QString path = url.path();
        if (!loses.isEmpty() && path.endsWith(loses)) {
            loses.clear();
            onLost();
            return httpResponse(500, "Internal Server Error", "lost");
        }
        if (path.endsWith(u"/torrents/add"))
            ++addsTaken;
        if (down)
            return httpResponse(500, "Internal Server Error", "down");
        if (path.endsWith(u"/app/webapiVersion"))
            return httpResponse(200, "OK", "2.15.1");
        if (path.endsWith(u"/app/preferences"))
            return httpResponse(200, "OK", preferences);
        if (path.endsWith(u"/torrents/categories"))
            return httpResponse(200, "OK", categories);
        if (path.endsWith(u"/torrents/files")) {
            QJsonArray list;
            for (const QString &name : std::as_const(files))
                list.append(QJsonObject{{QStringLiteral("name"), name}});
            return httpResponse(200, "OK", QJsonDocument(list).toJson(QJsonDocument::Compact));
        }
        if (path.endsWith(u"/torrents/tags") || path.endsWith(u"/torrents/trackers"))
            return httpResponse(200, "OK", "[]");
        if (path.endsWith(u"/torrents/info")) {
            const QStringList asked = QUrlQuery(url)
                                          .queryItemValue(QStringLiteral("hashes"))
                                          .split(QLatin1Char('|'), Qt::SkipEmptyParts);
            if (m_rechecked)
                ++m_polls;
            QJsonArray listed;
            // Asked for no torrent (an export): every one it has.
            for (const QString &id : asked.isEmpty() ? QStringList(added.keys()) : asked) {
                if (!added.contains(id))
                    continue;
                QJsonObject t = m_rechecked && checked ? checked(id, m_polls) : QJsonObject();
                t.insert(QStringLiteral("hash"), id);
                const QJsonObject row = rows.value(id);
                for (auto it = row.begin(); it != row.end(); ++it) {
                    if (!t.contains(it.key()))
                        t.insert(it.key(), it.value());
                }
                listed.append(t);
            }
            return httpResponse(200, "OK", QJsonDocument(listed).toJson(QJsonDocument::Compact));
        }
        if (path.endsWith(u"/torrents/export"))
            return httpResponse(
                200,
                "OK",
                exports.value(QUrlQuery(url).queryItemValue(QStringLiteral("hash")), exported));
        if (path.endsWith(u"/torrents/recheck")) {
            m_rechecked = true;
            posts.append({path.section(QLatin1Char('/'), -2), QUrlQuery(QString::fromUtf8(body))});
            return httpResponse(200, "OK", "");
        }
        if (path.endsWith(u"/torrents/start")) {
            posts.append({path.section(QLatin1Char('/'), -2), QUrlQuery(QString::fromUtf8(body))});
            started += QUrlQuery(QString::fromUtf8(body))
                           .queryItemValue(QStringLiteral("hashes"), QUrl::FullyDecoded)
                           .split(QLatin1Char('|'), Qt::SkipEmptyParts);
            return httpResponse(200, "OK", "");
        }
        if (path.endsWith(u"/torrents/add")) {
            ++adds;
            addFields.append(fields(contentType, body));
            if (!contentType.startsWith("multipart/")) { // an add of links alone
                const auto items =
                    QUrlQuery(QString::fromUtf8(body)).queryItems(QUrl::FullyDecoded);
                for (const auto &[name, value] : items)
                    addFields.last().insert(name.toUtf8(), value.toUtf8());
            }
            bool any = false;
            for (const auto &[name, bytes] : uploads(contentType, body)) {
                if (!loadsLikeLibtorrent(bytes))
                    return httpResponse(415,
                                        "Unsupported Media Type",
                                        "Error: '" + name + "' is not a valid torrent file.");
                const QString id = TorrentFile::parse(bytes).torrentId();
                if (added.contains(id))
                    continue;
                added.insert(id, bytes);
                rows.insert(
                    id,
                    {{QStringLiteral("added_on"), QDateTime::currentSecsSinceEpoch() + clockOff},
                     {QStringLiteral("save_path"),
                      QString::fromUtf8(addFields.constLast().value("savepath"))},
                     {QStringLiteral("state"), QStringLiteral("stoppedDL")}});
                any = true;
            }
            const QString urls = QString::fromUtf8(addFields.constLast().value("urls"));
            for (const QString &link : urls.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                const QString id = link.section(QStringLiteral("btih:"), 1).left(40);
                if (added.contains(id))
                    continue;
                added.insert(id, {});
                rows.insert(
                    id,
                    {{QStringLiteral("added_on"), QDateTime::currentSecsSinceEpoch() + clockOff},
                     {QStringLiteral("save_path"),
                      QString::fromUtf8(addFields.constLast().value("savepath"))},
                     {QStringLiteral("state"), QStringLiteral("metaDL")},
                     {QStringLiteral("total_size"), -1}});
                any = true;
            }
            if (const auto hook = std::exchange(onAdd, {}))
                hook();
            if (down)
                return httpResponse(500, "Internal Server Error", "down");
            if (!any && !duplicates.isEmpty())
                return httpResponse(200, "OK", duplicates);
            return any ? httpResponse(200, "OK", "Ok.") : httpResponse(409, "Conflict", "Conflict");
        }
        const QUrlQuery form(QString::fromUtf8(body));
        if (onRename && path.endsWith(u"/torrents/renameFile")) {
            const QByteArray no =
                onRename(form.queryItemValue(QStringLiteral("oldPath"), QUrl::FullyDecoded),
                         form.queryItemValue(QStringLiteral("newPath"), QUrl::FullyDecoded));
            if (!no.isEmpty())
                return httpResponse(409, "Conflict", no);
        }
        if (!body.isEmpty())
            posts.append({path.section(QLatin1Char('/'), -2), form});
        return httpResponse(200, "OK", "");
    }

    bool m_rechecked = false;
    int m_polls = 0;
};

} // namespace

class TstTorrentsBackup : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // ---- the tar stream ----------------------------------------------------------------

    // A few thousand entries written one by one and read back by header, each one's data
    // fetched only when asked: what a large library's export and import do.
    void tarStreamsManyEntries()
    {
        QTemporaryFile file;
        QVERIFY(file.open());
        TarWriter writer(&file);
        for (int i = 0; i < 3000; ++i) {
            const QByteArray data = QByteArray::number(i).repeated(i % 7 + 1);
            QVERIFY(writer.add(QStringLiteral("torrents/%1.json").arg(i), data, 1759500000));
        }
        QVERIFY(writer.finish());
        file.flush();

        QVERIFY(file.seek(0));
        TarReader reader(&file);
        QList<TarReader::Header> headers;
        while (const auto h = reader.next())
            headers.append(*h);
        QVERIFY2(reader.atEnd(), qPrintable(reader.error()));
        QCOMPARE(headers.size(), 3000);
        QCOMPARE(headers.at(1234).name, QStringLiteral("torrents/1234.json"));
        QCOMPARE(reader.read(headers.at(1234)), QByteArray("1234").repeated(1234 % 7 + 1));
        QCOMPARE(reader.read(headers.at(0)), QByteArray("0"));

        // The in-memory reader takes what the stream wrote, and the other way round.
        QVERIFY(file.seek(0));
        const auto all = TarArchive::read(file.readAll());
        QVERIFY(all.has_value());
        QCOMPARE(all->size(), 3000);
        const QByteArray memory = TarArchive::write({{QStringLiteral("a/b.json"), "{}", 1}});
        QBuffer buffer;
        buffer.setData(memory);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        TarReader again(&buffer);
        const auto one = again.next();
        QVERIFY(one.has_value());
        QCOMPARE(again.read(*one), QByteArray("{}"));
        QVERIFY(!again.next());
        QVERIFY(again.atEnd());
    }

    void tarReaderRefusesACutFile()
    {
        QByteArray bytes;
        QBuffer out(&bytes);
        QVERIFY(out.open(QIODevice::WriteOnly));
        TarWriter writer(&out);
        QVERIFY(writer.add(QStringLiteral("x.json"), QByteArray(700, 'x'), 0));
        out.close(); // no end marker
        QBuffer in;
        in.setData(bytes);
        QVERIFY(in.open(QIODevice::ReadOnly));
        TarReader reader(&in);
        QVERIFY(reader.next().has_value());
        QVERIFY(!reader.next().has_value());
        QVERIFY(!reader.atEnd());
        QVERIFY(reader.error().contains(QStringLiteral("ends before")));
        QVERIFY(!writer.add(QStringLiteral("../x"), "x", 0));
    }

    // ---- the manifest and the records --------------------------------------------------

    void manifestRoundTrip()
    {
        const TorrentsManifest m = manifest();
        const auto back = TorrentsManifest::fromJson(m.toJson());
        QVERIFY(back.has_value());
        QCOMPARE(back->created, m.created);
        QCOMPARE(back->serverUrl, m.serverUrl);
        QCOMPARE(back->savePath, m.savePath);
        QCOMPARE(back->categories, m.categories);
        QCOMPARE(back->tags, m.tags);
        QCOMPARE(back->engine, EngineKind::Qbittorrent);
        QCOMPARE(back->version, m.version);
        QCOMPARE(back->apiVersion, m.apiVersion);

        QString error;
        QJsonObject other = m.toJson();
        other.insert(QStringLiteral("format"), QStringLiteral("omaseed-backup"));
        QVERIFY(!TorrentsManifest::fromJson(other, &error));
        QVERIFY(error.contains(QStringLiteral("not an omaseed torrents export")));
        QJsonObject newer = m.toJson();
        newer.insert(QStringLiteral("version"), 9);
        QVERIFY(!TorrentsManifest::fromJson(newer, &error));
        QVERIFY(error.contains(QStringLiteral("newer")));
    }

    // DECISIONS C40 X1: the manifest names its engine. A qBittorrent's file keeps the keys an
    // older omaseed reads; another engine's version goes under "version"; a file without an
    // engine is a qBittorrent's; a name this build doesn't know is refused.
    void manifestNamesItsEngine()
    {
        const TorrentsManifest qbt = manifest();
        const QJsonObject qbtServer = qbt.toJson().value(QStringLiteral("server")).toObject();
        QCOMPARE(qbtServer.value(QStringLiteral("engine")).toString(),
                 QStringLiteral("qbittorrent"));
        QCOMPARE(qbtServer.value(QStringLiteral("qbittorrent")).toString(),
                 QStringLiteral("v5.1.2"));
        QCOMPARE(qbtServer.value(QStringLiteral("webApi")).toString(), QStringLiteral("2.11.4"));
        QVERIFY(!qbtServer.contains(QStringLiteral("version")));

        for (const EngineKind engine : {EngineKind::Transmission, EngineKind::Deluge}) {
            TorrentsManifest m = manifest();
            m.engine = engine;
            m.version = QStringLiteral("4.1.3");
            m.apiVersion.clear();
            const QJsonObject json = m.toJson();
            const QJsonObject server = json.value(QStringLiteral("server")).toObject();
            QCOMPARE(server.value(QStringLiteral("engine")).toString(),
                     omaseed::core::engineKindToString(engine));
            QCOMPARE(server.value(QStringLiteral("version")).toString(), QStringLiteral("4.1.3"));
            QVERIFY(!server.contains(QStringLiteral("qbittorrent")));
            QVERIFY(!server.contains(QStringLiteral("webApi")));
            QCOMPARE(json.value(QStringLiteral("version")).toInt(), TorrentsBackup::kVersion);
            const auto back = TorrentsManifest::fromJson(json);
            QVERIFY(back.has_value());
            QCOMPARE(back->engine, engine);
            QCOMPARE(back->version, QStringLiteral("4.1.3"));
            QVERIFY(back->apiVersion.isEmpty());
        }

        // A file from before C40: no engine, qBittorrent's.
        QJsonObject older = qbt.toJson();
        QJsonObject olderServer = qbtServer;
        olderServer.remove(QStringLiteral("engine"));
        older.insert(QStringLiteral("server"), olderServer);
        const auto fromOlder = TorrentsManifest::fromJson(older);
        QVERIFY(fromOlder.has_value());
        QCOMPARE(fromOlder->engine, EngineKind::Qbittorrent);
        QCOMPARE(fromOlder->version, QStringLiteral("v5.1.2"));

        QString error;
        QJsonObject unknown = qbt.toJson();
        QJsonObject unknownServer = qbtServer;
        unknownServer.insert(QStringLiteral("engine"), QStringLiteral("rtorrent"));
        unknown.insert(QStringLiteral("server"), unknownServer);
        QVERIFY(!TorrentsManifest::fromJson(unknown, &error));
        QVERIFY(error.contains(QStringLiteral("newer omaseed")));
        QVERIFY(error.contains(QStringLiteral("rtorrent")));
    }

    // docs/24 §2: everything the record holds comes back from its JSON.
    void recordRoundTrip()
    {
        TorrentRecord r = record(hashOf('a'),
                                 QStringLiteral("/data/torrents"),
                                 5000,
                                 QStringLiteral("films"),
                                 {QStringLiteral("hd")});
        r.infohashV2 = QString(64, QLatin1Char('b'));
        r.downloadPath = QStringLiteral("/data/incomplete");
        r.progress = 0.5;
        r.state = QStringLiteral("forced");
        r.queuePosition = 3;
        r.upLimit = 1024;
        r.dlLimit = 2048;
        r.ratioLimit = 1.5;
        r.seedingTimeLimit = 60;
        r.inactiveSeedingTimeLimit = 30;
        r.shareLimitAction = QStringLiteral("Stop");
        r.sequential = true;
        r.firstLastPiecePrio = true;
        r.layout = QStringLiteral("NoSubfolder");
        r.renamed = {{2, QStringLiteral("a/b.mkv"), QStringLiteral("a/B.mkv")}};
        r.priorities = {1, 0, 7};
        r.trackers = {QStringLiteral("udp://t.example:1337/announce")};
        const auto back = TorrentRecord::fromJson(r.toJson());
        QVERIFY(back.has_value());
        QCOMPARE(back->toJson(), r.toJson());
        QCOMPARE(back->ids(), (QStringList{hashOf('a'), QString(64, QLatin1Char('b'))}));
    }

    void recordRefusesDamage_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("id") << "id" << QJsonValue(QStringLiteral("../../etc"));
        QTest::newRow("magnet") << "magnet" << QJsonValue(QStringLiteral("http://x"));
        QTest::newRow("rename climbs out")
            << "renamed"
            << QJsonValue(QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                                                 {QStringLiteral("from"), QStringLiteral("a")},
                                                 {QStringLiteral("to"), QStringLiteral("../a")}}});
        QTest::newRow("rename absolute")
            << "renamed"
            << QJsonValue(
                   QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                                          {QStringLiteral("from"), QStringLiteral("a")},
                                          {QStringLiteral("to"), QStringLiteral("/etc/a")}}});
    }

    void recordRefusesDamage()
    {
        QFETCH(QString, key);
        QFETCH(QJsonValue, value);
        QJsonObject o = record(hashOf('a'), QStringLiteral("/d")).toJson();
        o.insert(key, value);
        QVERIFY(!TorrentRecord::fromJson(o).has_value());
    }

    // The record built from what the server says: state, limits, trackers without DHT/PeX/LSD,
    // priorities only when one differs, renames against the .torrent's names.
    void recordFromTheServer()
    {
        const QByteArray bytes = fixture(QStringLiteral("multi_file_v1_unicode.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        QVERIFY(parsed.isValid() && parsed.multiFile && parsed.files.size() >= 2);
        QJsonArray files;
        const QStringList names = TorrentsBackup::namesUnder(parsed, QStringLiteral("Original"));
        for (int i = 0; i < names.size(); ++i) {
            QString name = names.at(i);
            if (i == 1)
                name = parsed.name + QStringLiteral("/renamed.txt");
            files.append(QJsonObject{{QStringLiteral("name"), name},
                                     {QStringLiteral("priority"), i == 0 ? 0 : 1}});
        }
        const QJsonObject info{{QStringLiteral("hash"), parsed.infoHashV1},
                               {QStringLiteral("infohash_v1"), parsed.infoHashV1},
                               {QStringLiteral("name"), parsed.name},
                               {QStringLiteral("size"), 4000},
                               {QStringLiteral("progress"), 1.0},
                               {QStringLiteral("save_path"), QStringLiteral("/data/torrents")},
                               {QStringLiteral("download_path"), QString()},
                               {QStringLiteral("category"), QStringLiteral("films")},
                               {QStringLiteral("tags"), QStringLiteral("hd, keep")},
                               {QStringLiteral("auto_tmm"), true},
                               {QStringLiteral("state"), QStringLiteral("stoppedUP")},
                               {QStringLiteral("priority"), 0},
                               {QStringLiteral("up_limit"), 1000},
                               {QStringLiteral("dl_limit"), -1},
                               {QStringLiteral("ratio_limit"), 2.0},
                               {QStringLiteral("seeding_time_limit"), -2},
                               {QStringLiteral("inactive_seeding_time_limit"), -2},
                               {QStringLiteral("share_limit_action"), QStringLiteral("Default")},
                               {QStringLiteral("has_metadata"), true}};
        const QJsonArray trackers{
            QJsonObject{{QStringLiteral("url"), QStringLiteral("** [DHT] **")}},
            QJsonObject{{QStringLiteral("url"), QStringLiteral("http://t.example/announce")}}};
        const TorrentRecord r = TorrentsBackup::recordFrom(info, files, trackers, bytes);
        QCOMPARE(r.id, parsed.infoHashV1);
        QCOMPARE(r.state, QStringLiteral("stopped"));
        QCOMPARE(r.tags, (QStringList{QStringLiteral("hd"), QStringLiteral("keep")}));
        QCOMPARE(r.dlLimit, 0); // -1, no limit
        QCOMPARE(r.upLimit, 1000);
        QCOMPARE(r.ratioLimit, 2.0);
        QCOMPARE(r.trackers, QStringList{QStringLiteral("http://t.example/announce")});
        QCOMPARE(r.layout, QStringLiteral("Original"));
        QCOMPARE(r.renamed.size(), 1);
        QCOMPARE(r.renamed.constFirst().index, 1);
        QCOMPARE(r.renamed.constFirst().from, names.at(1));
        QCOMPARE(r.renamed.constFirst().to, parsed.name + QStringLiteral("/renamed.txt"));
        QCOMPARE(r.priorities.size(), names.size());
        QCOMPARE(r.priorities.constFirst(), 0);
        QVERIFY(!r.isMagnet());

        // Its incomplete folder: one not whole whose files aren't there (ticked again once it was
        // finished) has none to be added with. One that was whole keeps it in the record (#410).
        const auto incompleteOf = [&](double progress, const QString &content) {
            QJsonObject o = info;
            o.insert(QStringLiteral("progress"), progress);
            o.insert(QStringLiteral("download_path"), QStringLiteral("/data/incomplete"));
            o.insert(QStringLiteral("content_path"), content);
            const TorrentRecord x = TorrentsBackup::recordFrom(o, files, trackers, bytes);
            return x.downloadPath + (x.addedIncomplete() ? u" added" : u"");
        };
        const QString apart = QStringLiteral("/data/incomplete");
        QCOMPARE(incompleteOf(0.5, apart + u"/Pack"), apart + u" added");
        QCOMPARE(incompleteOf(0.5, apart), apart + u" added");
        QCOMPARE(incompleteOf(0.5, QStringLiteral("/data/torrents/Pack")), QString());
        QCOMPARE(incompleteOf(1, QStringLiteral("/data/torrents/Pack")), apart);

        // A torrent without metadata: its link, nothing else to rename.
        QJsonObject magnet = info;
        magnet.insert(QStringLiteral("magnet_uri"),
                      QStringLiteral("magnet:?xt=urn:btih:") + parsed.infoHashV1);
        magnet.insert(QStringLiteral("state"), QStringLiteral("metaDL"));
        magnet.insert(QStringLiteral("force_start"), true);
        const TorrentRecord link = TorrentsBackup::recordFrom(magnet, {}, {}, {});
        QVERIFY(link.isMagnet());
        QCOMPARE(link.state, QStringLiteral("forced"));
    }

    // A whole torrent moved out of its folder (NoSubfolder), or a single file put in one
    // (Subfolder), is one layout, not a rename per file.
    void layoutsLeaveFewestRenames()
    {
        const TorrentFile multi =
            TorrentFile::parse(fixture(QStringLiteral("multi_file_v1_unicode.torrent")));
        QStringList flat;
        for (const auto &f : multi.files)
            flat.append(f.path);
        auto [layout, renames] = TorrentsBackup::renamesOf(multi, flat);
        QCOMPARE(layout, QStringLiteral("NoSubfolder"));
        QVERIFY(renames.isEmpty());

        const TorrentFile single =
            TorrentFile::parse(fixture(QStringLiteral("single_file_v1.torrent")));
        std::tie(layout, renames) =
            TorrentsBackup::renamesOf(single, {QStringLiteral("Single/Single.bin")});
        QCOMPARE(layout, QStringLiteral("Subfolder"));
        QVERIFY(renames.isEmpty());
        std::tie(layout, renames) =
            TorrentsBackup::renamesOf(single, {QStringLiteral("other.bin")});
        QCOMPARE(layout, QStringLiteral("Original"));
        QCOMPARE(renames.size(), 1);

        // #383: lists of two lengths pair up with no file: no rename is guessed.
        std::tie(layout, renames) = TorrentsBackup::renamesOf(
            single, {QStringLiteral("other.bin"), QStringLiteral(".pad/12")});
        QCOMPARE(layout, QStringLiteral("Original"));
        QVERIFY(renames.isEmpty());
    }

    // The file read back for import: manifest, records, the .torrent fetched on demand; a
    // file that is not one, or is damaged, refused with the reason.
    void readsAnExport()
    {
        QTemporaryDir dir;
        const QByteArray torrent = fixture(QStringLiteral("single_file_v1.torrent"));
        TorrentRecord magnet = record(hashOf('c'), QStringLiteral("/data/torrents"));
        magnet.magnet = QStringLiteral("magnet:?xt=urn:btih:") + magnet.id;
        const QList<TorrentRecord> records{record(hashOf('a'), QStringLiteral("/data/torrents")),
                                           record(hashOf('b'), QStringLiteral("/data/other")),
                                           magnet};
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), records, torrent));
        QString error;
        const auto contents = TorrentsBackup::read(path, &error);
        QVERIFY2(contents.has_value(), qPrintable(error));
        QCOMPARE(contents->records.size(), 3);
        QCOMPARE(contents->manifest.serverName, QStringLiteral("home"));
        QCOMPARE(contents->torrents.size(), 2);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(TorrentsBackup::torrentBytes(&file, *contents, hashOf('b')), torrent);
        QVERIFY(TorrentsBackup::torrentBytes(&file, *contents, hashOf('c')).isEmpty());

        // Not ours: a settings backup's tar, plain text, a cut file.
        const QString other = dir.filePath(QStringLiteral("other.tar"));
        QFile o(other);
        QVERIFY(o.open(QIODevice::WriteOnly));
        o.write(TarArchive::write(
            {{QStringLiteral("manifest.json"), "{\"format\":\"omaseed-backup\"}", 0}}));
        o.close();
        QVERIFY(!TorrentsBackup::read(other, &error));
        QVERIFY2(error.contains(QStringLiteral("not an omaseed torrents export")),
                 qPrintable(error));
        QFile text(other);
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write(QByteArray(2000, 'x'));
        text.close();
        QVERIFY(!TorrentsBackup::read(other, &error));
        QVERIFY2(error.contains(QStringLiteral("not an omaseed torrents export")),
                 qPrintable(error));
        QFile whole(path);
        QVERIFY(whole.open(QIODevice::ReadOnly));
        const QByteArray bytes = whole.readAll();
        QFile cut(other);
        QVERIFY(cut.open(QIODevice::WriteOnly));
        cut.write(bytes.left(bytes.size() - 1500));
        cut.close();
        QVERIFY(!TorrentsBackup::read(other, &error));
        QVERIFY2(error.contains(QStringLiteral("damaged")), qPrintable(error));
    }

    // ---- path rows (D7 a) ------------------------------------------------------------------

    void mapsPaths_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("mapped");
        QTest::newRow("under") << "/data/torrents/films" << "/mnt/media/torrents/films";
        QTest::newRow("itself") << "/data/torrents" << "/mnt/media/torrents";
        QTest::newRow("trailing slash") << "/data/torrents/" << "/mnt/media/torrents";
        QTest::newRow("longest wins") << "/data/torrents/music/x" << "/srv/music/x";
        QTest::newRow("boundary") << "/data/torrentsX" << "/data/torrentsX";
        QTest::newRow("uncovered") << "/home/d/Torrents" << "/home/d/Torrents";
    }

    void mapsPaths()
    {
        QFETCH(QString, path);
        QFETCH(QString, mapped);
        const QList<TorrentsImport::PathRow> rows{
            {QStringLiteral("/data/torrents/"), QStringLiteral("/mnt/media/torrents"), {}},
            {QStringLiteral("/data/torrents/music"), QStringLiteral("/srv/music"), {}},
            {QStringLiteral("/home/d"), QString(), {}}, // half a row: off
        };
        QCOMPARE(TorrentsImport::mapPath(path, rows), mapped);
        QCOMPARE(TorrentsImport::covers(rows, path), mapped != path);
    }

    // Rows start from the path maps omaseed has: the exporting server's (remote → where the
    // target sees it) and the target's read backwards; only rows that change some path.
    void prefillsFromPathMaps()
    {
        TorrentsBackup::Contents contents;
        contents.records = {record(hashOf('a'), QStringLiteral("/data/torrents/films")),
                            record(hashOf('b'), QStringLiteral("/home/d/Torrents"))};
        PathMap source;
        source.addMapping(QStringLiteral("/data/torrents"), QStringLiteral("/mnt/media/torrents"));
        source.addMapping(QStringLiteral("/unused"), QStringLiteral("/mnt/unused"));
        // A target with no map is this machine: it sees /mnt/media/torrents as it is.
        auto rows = TorrentsImport::prefill(
            contents, source, QStringLiteral("home"), PathMap(), QStringLiteral("desk"));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.constFirst().from, QStringLiteral("/data/torrents"));
        QCOMPARE(rows.constFirst().to, QStringLiteral("/mnt/media/torrents"));
        QCOMPARE(rows.constFirst().source, QStringLiteral("home"));

        // A target in a container: this machine's /home/d is its /downloads.
        PathMap target;
        target.addMapping(QStringLiteral("/downloads"), QStringLiteral("/home/d"));
        rows = TorrentsImport::prefill(
            contents, std::nullopt, QString(), target, QStringLiteral("box"));
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.constFirst().from, QStringLiteral("/home/d"));
        QCOMPARE(rows.constFirst().to, QStringLiteral("/downloads"));

        // The same server again: nothing to change.
        rows = TorrentsImport::prefill(
            contents, target, QStringLiteral("box"), target, QStringLiteral("box"));
        QCOMPARE(rows.size(), 1); // only the backwards row for /home/d
        QCOMPARE(rows.constFirst().from, QStringLiteral("/home/d"));
    }

    // C62 XC5: with no path map, the one row starts from the default when some torrent is
    // under it, else from the save path most torrents have.
    void firstRowFromDefault()
    {
        TorrentsBackup::Contents contents;
        contents.manifest.savePath = QStringLiteral("/data/");
        contents.records = {record(hashOf('a'), QStringLiteral("/mnt/a")),
                            record(hashOf('b'), QStringLiteral("/mnt/a")),
                            record(hashOf('c'), QStringLiteral("/data/films"))};
        QCOMPARE(TorrentsImportPlan::firstRowFrom(contents), QStringLiteral("/data"));
    }

    void firstRowFromMostUsed()
    {
        TorrentsBackup::Contents contents;
        contents.manifest.savePath = QStringLiteral("/data");
        contents.records = {record(hashOf('a'), QStringLiteral("/mnt/a/films")),
                            record(hashOf('b'), QStringLiteral("/mnt/a/music")),
                            record(hashOf('c'), QStringLiteral("/mnt/a/music/")),
                            record(hashOf('d'), QStringLiteral("/mnt/a/films/x"))};
        // The exact path, not the parent all four share.
        QCOMPARE(TorrentsImportPlan::firstRowFrom(contents), QStringLiteral("/mnt/a/music"));

        contents.records.clear();
        QCOMPARE(TorrentsImportPlan::firstRowFrom(contents), QStringLiteral("/data"));
    }

    void firstRowTie()
    {
        TorrentsBackup::Contents contents;
        contents.manifest.savePath = QStringLiteral("/data");
        contents.records = {record(hashOf('a'), QStringLiteral("/mnt/b")),
                            record(hashOf('b'), QStringLiteral("/mnt/a")),
                            record(hashOf('c'), QStringLiteral("/mnt/a")),
                            record(hashOf('d'), QStringLiteral("/mnt/b"))};
        QCOMPARE(TorrentsImportPlan::firstRowFrom(contents), QStringLiteral("/mnt/b"));
    }

    void firstRowFolderBoundary()
    {
        TorrentsBackup::Contents contents;
        contents.manifest.savePath = QStringLiteral("/data");
        contents.records = {record(hashOf('a'), QStringLiteral("/data-old")),
                            record(hashOf('b'), QStringLiteral("/data-old")),
                            record(hashOf('c'), QStringLiteral("/database"))};
        QCOMPARE(TorrentsImportPlan::firstRowFrom(contents), QStringLiteral("/data-old"));
        contents.records.append(record(hashOf('d'), QStringLiteral("/data")));
        QCOMPARE(TorrentsImportPlan::firstRowFrom(contents), QStringLiteral("/data"));
    }

    // ---- the plan (D8 a, §7) -----------------------------------------------------------

    void plansNewPresentMagnets()
    {
        TorrentsBackup::Contents contents;
        contents.manifest = manifest();
        TorrentRecord byV2 = record(hashOf('d'), QStringLiteral("/data/torrents"), 7);
        byV2.infohashV2 = QString(64, QLatin1Char('e'));
        TorrentRecord link =
            record(hashOf('f'), QStringLiteral("/data/torrents"), 0, QStringLiteral("films"));
        link.magnet = QStringLiteral("magnet:?xt=urn:btih:") + link.id;
        contents.records = {
            record(hashOf('a'),
                   QStringLiteral("/data/torrents"),
                   100,
                   QStringLiteral("films"),
                   {QStringLiteral("hd"), QStringLiteral("new")}),
            record(
                hashOf('b'), QStringLiteral("/data/torrents/films"), 200, QStringLiteral("music")),
            record(hashOf('c'), QStringLiteral("/elsewhere"), 300), // already there
            byV2,                                                   // there, by its v2 hash
            link,
        };
        TorrentsImport::Here here;
        here.ids = {hashOf('c'), QString(64, QLatin1Char('e'))};
        here.categories = {QStringLiteral("films")};
        here.tags = {QStringLiteral("hd")};
        const TorrentsImport::Plan plan = TorrentsImport::plan(contents, here);
        QCOMPARE(plan.add, (QList<int>{0, 1}));
        QCOMPARE(plan.magnets, QList<int>{4});
        QCOMPARE(plan.skipped, (QList<int>{2, 3}));
        QVERIFY(plan.finish.isEmpty());
        QCOMPARE(plan.addBytes, 300);
        QCOMPARE(plan.skippedBytes, 307);
        QCOMPARE(plan.categories, QStringList{QStringLiteral("music")});
        QCOMPARE(plan.tags, QStringList{QStringLiteral("new")});
        QCOMPARE(plan.count(), 3);

        const QList<TorrentsImport::PathRow> rows{
            {QStringLiteral("/data/torrents"), QStringLiteral("/mnt/t"), {}}};
        QCOMPARE(TorrentsImport::uncovered(contents, plan, rows), 0);
        QCOMPARE(TorrentsImport::uncovered(contents, plan, {}), 3);
    }

    // §7: a run that stopped halfway left torrents in the journal; the same file again
    // finishes those instead of skipping them, and adds the rest. Another file's journal is
    // not this one's.
    void resumesFromTheJournal()
    {
        QTemporaryDir dir;
        TorrentsBackup::Contents contents;
        contents.manifest = manifest();
        contents.records = {record(hashOf('a'), QStringLiteral("/d")),
                            record(hashOf('b'), QStringLiteral("/d")),
                            record(hashOf('c'), QStringLiteral("/d"))};
        const QString path = dir.filePath(QStringLiteral("imports/server.json"));
        TorrentsImport::Journal journal{TorrentsImport::Journal::keyFor(contents.manifest),
                                        {{hashOf('a'), QStringLiteral("check")}}};
        QVERIFY(journal.save(path));
        QVERIFY(QFile::exists(path));
        QCOMPARE(QFile::permissions(path) & (QFileDevice::ReadOther | QFileDevice::ReadGroup),
                 QFileDevice::Permissions());
        const TorrentsImport::Journal loaded = TorrentsImport::Journal::load(path);
        QCOMPARE(loaded.key, journal.key);
        QCOMPARE(loaded.stages, journal.stages);

        TorrentsImport::Here here;
        here.ids = {hashOf('a'), hashOf('b')};
        TorrentsImport::Plan plan = TorrentsImport::plan(contents, here, loaded);
        QCOMPARE(plan.finish, QList<int>{0});
        QCOMPARE(plan.skipped, QList<int>{1});
        QCOMPARE(plan.add, QList<int>{2});

        TorrentsManifest other = contents.manifest;
        other.created = other.created.addSecs(60);
        TorrentsBackup::Contents second = contents;
        second.manifest = other;
        plan = TorrentsImport::plan(second, here, loaded);
        QVERIFY(plan.finish.isEmpty());
        QCOMPARE(plan.skipped, (QList<int>{0, 1}));

        // Emptied, the journal goes.
        const TorrentsImport::Journal empty{journal.key, {}};
        QVERIFY(empty.save(path));
        QVERIFY(!QFile::exists(path));
        QVERIFY(TorrentsImport::Journal::load(path).stages.isEmpty());
    }

    // ---- the add (#71) -----------------------------------------------------------------

    // A file exported from qBittorrent 5.2.3 holds a .torrent whose files share content: its
    // piece layer repeated per file, which qBittorrent refuses (415) and with it the whole
    // batch. The import puts the layer right before it sends it; a .torrent qBittorrent still
    // can't read is named, and the rest of its batch goes in on its own.
    void addsWhatTheServerCanRead()
    {
        QTemporaryDir dir;
        const QByteArray v1 = fixture(QStringLiteral("single_file_v1.torrent"));
        const QByteArray exported = duplicateFilesTorrent("dups", threeHashes().repeated(2));
        const QByteArray unreadable = duplicateFilesTorrent("short", threeHashes().left(64));
        QVERIFY(!loadsLikeLibtorrent(exported));
        QVERIFY(!loadsLikeLibtorrent(unreadable));

        const auto recordOf = [](const QByteArray &bytes, const QString &name) {
            const TorrentFile parsed = TorrentFile::parse(bytes);
            TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
            r.infohashV1 = parsed.infoHashV2.isEmpty() ? parsed.infoHashV1 : QString();
            r.infohashV2 = parsed.infoHashV2;
            r.name = name;
            return r;
        };
        const QList<QPair<TorrentRecord, QByteArray>> torrents{
            {recordOf(v1, QStringLiteral("plain v1")), v1},
            {recordOf(exported, QStringLiteral("dups")), exported},
            {recordOf(unreadable, QStringLiteral("short")), unreadable}};
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            TarWriter writer(&file);
            QVERIFY(writer.add(
                TorrentsBackup::kManifest, QJsonDocument(manifest().toJson()).toJson(), 0));
            for (const auto &[r, bytes] : torrents) {
                QVERIFY(writer.add(
                    TorrentsBackup::recordEntry(r.id), QJsonDocument(r.toJson()).toJson(), 0));
                QVERIFY(writer.add(TorrentsBackup::torrentEntry(r.id), bytes, 0));
            }
            QVERIFY(writer.finish());
        }
        QString error;
        const auto contents = TorrentsBackup::read(path, &error);
        QVERIFY2(contents.has_value(), qPrintable(error));
        const TorrentsImport::Plan plan = TorrentsImport::plan(*contents, {});
        QCOMPARE(plan.add, (QList<int>{0, 1, 2}));

        FakeQbt server;
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        TorrentsImport::Options options;
        options.check = false;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 50;
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, plan, options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();

        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.added, 2);
        QCOMPARE(outcome.errors,
                 QStringList{QStringLiteral("qBittorrent couldn't read the .torrent of short")});
        QCOMPARE(server.added.size(), 2);
        QVERIFY(server.added.contains(torrents.at(0).first.id));
        // The layer put right, the hashes untouched.
        const QByteArray sent = server.added.value(torrents.at(1).first.id);
        QVERIFY(loadsLikeLibtorrent(sent));
        QCOMPARE(sent, TorrentFile::repairPieceLayers(exported));
        // One batch, then each of its three on its own.
        QCOMPARE(server.adds, 4);
        // Nothing left for a next run: the refused one was never added.
        QVERIFY(!QFile::exists(options.journalPath));
    }

    // D6 a, #208: qBittorrent checks one torrent at a time, and the one waiting for its turn
    // shows stopped at 0 %, the way one checked with nothing on disk does. It is started once
    // its turn has come and its files are found complete, not left stopped while it waits.
    void startsATorrentWhoseCheckWaitsItsTurn()
    {
        QTemporaryDir dir;
        const QByteArray first = fixture(QStringLiteral("single_file_v1.torrent"));
        const QByteArray second = fixture(QStringLiteral("multi_file_v1_unicode.torrent"));
        QVERIFY(!first.isEmpty() && !second.isEmpty());
        const auto recordOf = [](const QByteArray &bytes) {
            const TorrentFile parsed = TorrentFile::parse(bytes);
            TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
            r.infohashV1 = parsed.infoHashV2.isEmpty() ? parsed.infoHashV1 : QString();
            r.infohashV2 = parsed.infoHashV2;
            return r;
        };
        const TorrentRecord checksFirst = recordOf(first);
        const TorrentRecord waits = recordOf(second);
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            TarWriter writer(&file);
            QVERIFY(writer.add(
                TorrentsBackup::kManifest, QJsonDocument(manifest().toJson()).toJson(), 0));
            for (const auto &[r, bytes] : {std::pair{checksFirst, first}, {waits, second}}) {
                QVERIFY(writer.add(
                    TorrentsBackup::recordEntry(r.id), QJsonDocument(r.toJson()).toJson(), 0));
                QVERIFY(writer.add(TorrentsBackup::torrentEntry(r.id), bytes, 0));
            }
            QVERIFY(writer.finish());
        }
        QString error;
        const auto contents = TorrentsBackup::read(path, &error);
        QVERIFY2(contents.has_value(), qPrintable(error));
        const TorrentsImport::Plan plan = TorrentsImport::plan(*contents, {});
        QCOMPARE(plan.add.size(), 2);

        FakeQbt server;
        // The first checks for five polls; the second waits (stopped, 0 %) one poll longer,
        // checks for one, then both are complete.
        server.checked = [&checksFirst](const QString &id, int poll) {
            const int checkedAfter = id == checksFirst.id ? 5 : 7;
            const int checkingFrom = id == checksFirst.id ? 1 : 7;
            if (poll > checkedAfter)
                return QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                                   {QStringLiteral("progress"), 1.0},
                                   {QStringLiteral("amount_left"), 0}};
            return QJsonObject{
                {QStringLiteral("state"),
                 poll >= checkingFrom ? QStringLiteral("checkingUP") : QStringLiteral("stoppedDL")},
                {QStringLiteral("progress"), 0.0},
                {QStringLiteral("amount_left"), 100}};
        };
        omaseed::core::QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, plan, options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();

        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.started, 2);
        QCOMPARE(outcome.leftStopped, 0);
        QCOMPARE(server.started.size(), 2);
        QVERIFY(server.started.contains(waits.id));
    }

    // #384: automatic management puts an unfinished torrent in the server's incomplete folder,
    // and one not checked yet counts as unfinished: qBittorrent 5.3 moves its complete files
    // there. Where the category has such a folder here, it is turned on only once the check has
    // found the torrent complete; without one, before the check, as ever.
    void managesAutomaticallyOnlyWhatIsComplete_data()
    {
        QTest::addColumn<QByteArray>("preferences");
        QTest::addColumn<QByteArray>("folder"); // the category's download_path
        QTest::addColumn<bool>("check");
        QTest::addColumn<bool>("movesUnfinished");
        const QByteArray off = R"({"save_path":"/d","temp_path_enabled":false})";
        const QByteArray on = R"({"save_path":"/d","temp_path_enabled":true})";
        QTest::newRow("the session's") << on << QByteArray("null") << true << true;
        QTest::newRow("the category's") << off << QByteArray("\"/temp\"") << true << true;
        QTest::newRow("left stopped") << on << QByteArray("null") << false << true;
        QTest::newRow("off for the category") << on << QByteArray("false") << true << false;
        QTest::newRow("none") << off << QByteArray("null") << true << false;
    }

    void managesAutomaticallyOnlyWhatIsComplete()
    {
        QFETCH(QByteArray, preferences);
        QFETCH(QByteArray, folder);
        QFETCH(bool, check);
        QFETCH(bool, movesUnfinished);
        QTemporaryDir dir;
        const QByteArray whole = fixture(QStringLiteral("single_file_v1.torrent"));
        const QByteArray half = fixture(QStringLiteral("multi_file_v1_unicode.torrent"));
        QList<QPair<TorrentRecord, QByteArray>> torrents;
        for (const QByteArray &bytes : {whole, half}) {
            const TorrentFile parsed = TorrentFile::parse(bytes);
            TorrentRecord r = record(
                parsed.torrentId(), QStringLiteral("/d/films"), 100, QStringLiteral("films"));
            r.infohashV1 = parsed.infoHashV1;
            r.autoTmm = true;
            torrents.append({r, bytes});
        }
        const QString complete = torrents.at(0).first.id;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), torrents));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        server.preferences = preferences;
        server.categories =
            R"({"films":{"name":"films","savePath":"/d/films","download_path":)" + folder + "}}";
        server.checked = [&complete](const QString &id, int poll) {
            return QJsonObject{
                {QStringLiteral("state"),
                 poll == 1 ? QStringLiteral("checkingUP") : QStringLiteral("stoppedDL")},
                {QStringLiteral("progress"), id == complete ? 1.0 : 0.5},
                {QStringLiteral("amount_left"), id == complete ? 0 : 50}};
        };
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        TorrentsImport::Options options;
        options.check = check;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, TorrentsImport::plan(*contents, {}), options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));

        QStringList before; // managed before the check was asked, and after it
        QStringList after;
        bool rechecked = false;
        bool started = false;
        for (const auto &[what, form] : std::as_const(server.posts)) {
            rechecked = rechecked || what == QLatin1String("torrents/recheck");
            started = started || what == QLatin1String("torrents/start");
            if (what != QLatin1String("torrents/setAutoManagement"))
                continue;
            QVERIFY(!started);
            (rechecked ? after : before) +=
                form.queryItemValue(QStringLiteral("hashes"), QUrl::FullyDecoded)
                    .split(QLatin1Char('|'));
        }
        if (!movesUnfinished) {
            QCOMPARE(before.size(), 2);
            QCOMPARE(after, QStringList());
            QCOMPARE(outcome.keptManual, 0);
            return;
        }
        QCOMPARE(before, QStringList());
        QCOMPARE(after, check ? QStringList{complete} : QStringList());
        QCOMPARE(outcome.keptManual, check ? 1 : 2);
    }

    // #387: a batch's adds go in parallel, one for each folder. One qBittorrent takes while the
    // import stops, or fails for another's sake, is in the journal before it is sent: the next run
    // finishes it, where it was counted as there already and left stopped under its old names.
    void stoppedBeforeItsAddsAreAnswered_data()
    {
        QTest::addColumn<QString>("how");
        QTest::newRow("stopped") << QStringLiteral("stopped");
        QTest::newRow("its answer lost") << QStringLiteral("lost");
        QTest::newRow("another add refused") << QStringLiteral("refused");
    }

    void stoppedBeforeItsAddsAreAnswered()
    {
        QFETCH(QString, how);
        QTemporaryDir dir;
        FakeQbt server;
        QList<QPair<TorrentRecord, QByteArray>> torrents;
        for (const char *name : {"single_file_v1.torrent", "multi_file_v1_unicode.torrent"}) {
            const QByteArray bytes = fixture(QString::fromLatin1(name));
            const TorrentFile parsed = TorrentFile::parse(bytes);
            TorrentRecord r = record(
                parsed.torrentId(), QStringLiteral("/d/%1").arg(torrents.size()), 100, QString());
            r.infohashV1 = parsed.infoHashV1;
            torrents.append({r, bytes});
        }
        TorrentRecord &renamed = torrents[1].first;
        renamed.renamed = {{0, QStringLiteral("old.bin"), QStringLiteral("new.bin")}};
        server.files = {QStringLiteral("old.bin")};
        const QString other = torrents.at(0).first.id;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), torrents));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());
        const TorrentsImport::Plan plan = TorrentsImport::plan(*contents, {});
        if (how == QLatin1String("refused")) {
            server.added.insert(other, "the person's"); // since the plan was made
            server.rows.insert(other, {{QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        }

        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        QByteArray onDisk; // the journal as the first add arrives
        {
            TorrentsImport import(&client);
            QSignalSpy finished(&import, &TorrentsImport::finished);
            server.onAdd = [&] {
                QFile journal(options.journalPath);
                if (journal.open(QIODevice::ReadOnly))
                    onDisk = journal.readAll();
                server.lateMs = 100; // the other gets there after the run is over
                if (how == QLatin1String("stopped"))
                    import.cancel();
                else if (how == QLatin1String("lost"))
                    server.down = true;
            };
            import.start(*contents, plan, options);
            QVERIFY(finished.count() == 1 || finished.wait(20000));
            QVERIFY(!finished.at(0).at(0).value<TorrentsImport::Outcome>().complete);
        }
        // The other request arrives all the same: before the server is back, or it would add its
        // torrent then.
        QTRY_COMPARE(server.addsTaken, 2);
        QCOMPARE(server.added.size(), how == QLatin1String("lost") ? 1 : 2);
        server.down = false;
        server.lateMs = 0;

        TorrentsImport::Here here;
        for (auto it = server.added.cbegin(); it != server.added.cend(); ++it)
            here.ids.insert(it.key());
        const int arrived = int(here.ids.size());
        const bool refused = how == QLatin1String("refused");
        server.posts.clear();
        server.checked = [](const QString &, int) {
            return QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                               {QStringLiteral("progress"), 1.0},
                               {QStringLiteral("amount_left"), 0}};
        };
        TorrentsImport import(&client);
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents,
                     TorrentsImport::plan(
                         *contents, here, TorrentsImport::Journal::load(options.journalPath)),
                     options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.finished, refused ? 1 : arrived);
        QCOMPARE(outcome.added, 2 - arrived);
        QVERIFY(server.started.contains(renamed.id));
        QCOMPARE(server.started.contains(other), !refused); // the person's is left alone
        const bool sentRename =
            std::any_of(server.posts.cbegin(), server.posts.cend(), [](const auto &post) {
                return post.first == QLatin1String("torrents/renameFile");
            });
        QVERIFY(sentRename);
        QVERIFY2(onDisk.contains(renamed.id.toLatin1()), "sent before the journal was written");
        QVERIFY(!QFile::exists(options.journalPath));
    }

    // #387: an add an earlier run never heard back from reached qBittorrent after this run's plan
    // was made: this run's own add is a duplicate, and the torrent is still the import's.
    void anEarlierRunsLateAddIsFinished_data()
    {
        QTest::addColumn<int>("added"); // when it was added, in seconds from now
        QTest::addColumn<bool>("ours");
        QTest::addColumn<QByteArray>("answer"); // the add's; none: 409
        const QByteArray none = R"({"added_torrent_ids":[],"failure_count":1,"success_count":0})";
        QTest::newRow("the earlier run's") << -600 << true << QByteArray();
        QTest::newRow("the earlier run's, by the ids") << -600 << true << none;
        QTest::newRow("the person's, by the ids") << -3600 << false << none;
    }

    void anEarlierRunsLateAddIsFinished()
    {
        QFETCH(int, added);
        QFETCH(bool, ours);
        QFETCH(QByteArray, answer);
        QTemporaryDir dir;
        const QByteArray bytes = fixture(QStringLiteral("single_file_v1.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"), 100, QString());
        r.infohashV1 = parsed.infoHashV1;
        r.renamed = {{0, QStringLiteral("old.bin"), QStringLiteral("new.bin")}};
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), {r}, bytes));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        TorrentsImport::Journal journal{TorrentsImport::Journal::keyFor(contents->manifest), {}};
        journal.sending.insert(r.id, QDateTime::currentDateTimeUtc().addSecs(-600));
        QVERIFY(journal.save(options.journalPath));

        FakeQbt server;
        server.files = {QStringLiteral("old.bin")};
        server.duplicates = answer;
        server.added.insert(r.id, bytes);
        server.rows.insert(
            r.id,
            {{QStringLiteral("added_on"), QDateTime::currentSecsSinceEpoch() + added},
             {QStringLiteral("save_path"), QStringLiteral("/d")},
             {QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        server.checked = [](const QString &, int) {
            return QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                               {QStringLiteral("progress"), 1.0},
                               {QStringLiteral("amount_left"), 0}};
        };
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, TorrentsImport::plan(*contents, {}, journal), options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.errors.size(), ours ? 0 : 1); // "… was not added"
        QCOMPARE(outcome.finished, ours ? 1 : 0);
        QCOMPARE(server.started, ours ? QStringList({r.id}) : QStringList());
        const bool sentRename =
            std::any_of(server.posts.cbegin(), server.posts.cend(), [](const auto &post) {
                return post.first == QLatin1String("torrents/renameFile");
            });
        QCOMPARE(sentRename, ours);
        QVERIFY(!QFile::exists(options.journalPath));
    }

    // What comes after the check, automatic management and the start, is asked for again by the
    // next run when the server never took it: the run stopped, or the server lost, as it was asked.
    void whatFollowsTheCheckIsAskedAgain_data()
    {
        QTest::addColumn<QString>("at"); // the request that never gets there
        QTest::addColumn<bool>("stopped");
        for (const char *at : {"setAutoManagement", "start"}) {
            QTest::addRow("%s, stopped", at) << QString::fromLatin1(at) << true;
            QTest::addRow("%s, the server lost", at) << QString::fromLatin1(at) << false;
        }
    }

    void whatFollowsTheCheckIsAskedAgain()
    {
        QFETCH(QString, at);
        QFETCH(bool, stopped);
        QTemporaryDir dir;
        const QByteArray bytes = fixture(QStringLiteral("single_file_v1.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"), 100, QString());
        r.infohashV1 = parsed.infoHashV1;
        r.autoTmm = true;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), {r}, bytes));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        server.preferences = R"({"save_path":"/d","temp_path_enabled":true})"; // managed after
        server.checked = [](const QString &, int) {
            return QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                               {QStringLiteral("progress"), 1.0},
                               {QStringLiteral("amount_left"), 0}};
        };
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        const auto run = [&](const TorrentsImport::Here &here) {
            TorrentsImport import(&client);
            QSignalSpy finished(&import, &TorrentsImport::finished);
            server.onLost = [&] {
                if (stopped)
                    import.cancel();
                else
                    server.down = true;
            };
            import.start(*contents,
                         TorrentsImport::plan(
                             *contents, here, TorrentsImport::Journal::load(options.journalPath)),
                         options);
            if (finished.isEmpty() && !finished.wait(20000))
                qFatal("the import never finished");
            return finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        };
        server.loses = QStringLiteral("/torrents/") + at;
        const TorrentsImport::Outcome first = run({});
        QVERIFY(!first.complete);
        QCOMPARE(first.started, 0);
        server.down = false;
        server.posts.clear();
        TorrentsImport::Here here;
        here.ids = {r.id};
        const TorrentsImport::Outcome again = run(here);
        QVERIFY2(again.complete && again.errors.isEmpty(), qPrintable(again.errors.join(u"; ")));
        QCOMPARE(again.started, 1);
        QCOMPARE(server.started, QStringList({r.id}));
        const bool managed =
            std::any_of(server.posts.cbegin(), server.posts.cend(), [](const auto &post) {
                return post.first == QLatin1String("torrents/setAutoManagement");
            });
        QVERIFY(managed);
        QVERIFY(!QFile::exists(options.journalPath));
    }

    // #387: the journal's word that an add was sent doesn't make the torrent the import's.
    // #387: a torrent the person added since the plan was made, sent in a batch with another. An
    // answer that names no torrent, or says one is there, doesn't make it the import's.
    void aTorrentAddedSinceThePlanIsNotTheImports_data()
    {
        QTest::addColumn<bool>("readable"); // the other one; not: 415, then each on its own
        QTest::addColumn<int>("clockOff");
        QTest::newRow("beside a good one") << true << 0;
        QTest::newRow("beside one that can't be read") << false << 0;
        QTest::newRow("the server's clock is off") << true << 7200;
    }

    void aTorrentAddedSinceThePlanIsNotTheImports()
    {
        QFETCH(bool, readable);
        QFETCH(int, clockOff);
        QTemporaryDir dir;
        QList<QPair<TorrentRecord, QByteArray>> torrents;
        for (const QByteArray &bytes :
             {fixture(QStringLiteral("single_file_v1.torrent")),
              readable ? fixture(QStringLiteral("multi_file_v1_unicode.torrent"))
                       : duplicateFilesTorrent("short", threeHashes().left(64))}) {
            const TorrentFile parsed = TorrentFile::parse(bytes);
            TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"), 100, QString());
            r.infohashV1 = parsed.infoHashV2.isEmpty() ? parsed.infoHashV1 : QString();
            r.infohashV2 = parsed.infoHashV2;
            torrents.append({r, bytes});
        }
        TorrentRecord &theirs = torrents[0].first;
        theirs.name = QStringLiteral("theirs");
        theirs.renamed = {{0, QStringLiteral("old.bin"), QStringLiteral("new.bin")}};
        const QString other = torrents.at(1).first.id;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), torrents));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        server.clockOff = clockOff;
        server.files = {QStringLiteral("old.bin")};
        server.added.insert(theirs.id, torrents.at(0).second);
        server.rows.insert(
            theirs.id,
            {{QStringLiteral("added_on"), QDateTime::currentSecsSinceEpoch() + clockOff - 3600},
             {QStringLiteral("save_path"), QStringLiteral("/d")},
             {QStringLiteral("state"), QStringLiteral("stoppedUP")}});
        server.checked = [](const QString &, int) {
            return QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                               {QStringLiteral("progress"), 1.0},
                               {QStringLiteral("amount_left"), 0}};
        };
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        TorrentsImport import(&client);
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, TorrentsImport::plan(*contents, {}), options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QVERIFY2(outcome.errors.contains(QStringLiteral("theirs was not added")),
                 qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.errors.size(), readable ? 1 : 2);
        QCOMPARE(outcome.added, readable ? 1 : 0);
        QCOMPARE(server.started, readable ? QStringList({other}) : QStringList());
        for (const auto &[what, form] : std::as_const(server.posts))
            QVERIFY2(!form.toString().contains(theirs.id), qPrintable(what));
        QVERIFY(!QFile::exists(options.journalPath));
    }

    void aTorrentAddedByHandIsNotTheImports_data()
    {
        QTest::addColumn<bool>("before"); // there before the add, which so changes nothing
        QTest::addColumn<int>("added");   // when it was added, in seconds from now
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("folder");
        const QString stopped = QStringLiteral("stoppedUP");
        QTest::newRow("there before the add") << true << -3600 << stopped << "/d";
        QTest::newRow("added later") << false << 3600 << stopped << "/d";
        QTest::newRow("running") << false << 0 << "stalledUP" << "/d";
        QTest::newRow("in another folder") << false << 0 << stopped << "/other";
    }

    void aTorrentAddedByHandIsNotTheImports()
    {
        QFETCH(bool, before);
        QFETCH(int, added);
        QFETCH(QString, state);
        QFETCH(QString, folder);
        QTemporaryDir dir;
        const QByteArray bytes = fixture(QStringLiteral("single_file_v1.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
        r.infohashV1 = parsed.infoHashV1;
        r.renamed = {{0, QStringLiteral("old.bin"), QStringLiteral("new.bin")}};
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), {r}, bytes));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        server.files = {QStringLiteral("old.bin")};
        const auto byHand = [&] {
            server.added.insert(r.id, bytes);
            server.rows.insert(
                r.id,
                {{QStringLiteral("added_on"), QDateTime::currentSecsSinceEpoch() + added},
                 {QStringLiteral("save_path"), folder},
                 {QStringLiteral("state"), state}});
        };
        if (before)
            byHand();
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 20;
        // An earlier run's word about it goes too: that torrent was removed since.
        TorrentsImport::Journal journal{TorrentsImport::Journal::keyFor(contents->manifest), {}};
        journal.stages.insert(r.id, QStringLiteral("check"));
        QVERIFY(journal.save(options.journalPath));
        {
            TorrentsImport import(&client);
            QSignalSpy finished(&import, &TorrentsImport::finished);
            server.onAdd = [&] {
                if (!before)
                    server.added.clear(); // it never got there
                import.cancel();
            };
            import.start(*contents, TorrentsImport::plan(*contents, {}), options);
            QVERIFY(finished.count() == 1 || finished.wait(20000));
        }
        if (!before)
            byHand();

        TorrentsImport::Here here;
        here.ids = {r.id};
        server.posts.clear();
        TorrentsImport import(&client);
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents,
                     TorrentsImport::plan(
                         *contents, here, TorrentsImport::Journal::load(options.journalPath)),
                     options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete && outcome.errors.isEmpty(),
                 qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.finished + outcome.added + outcome.started, 0);
        for (const auto &[what, form] : std::as_const(server.posts))
            QVERIFY2(!form.toString().contains(r.id), qPrintable(what));
        QVERIFY(!QFile::exists(options.journalPath));
    }

    // ---- another engine's file (docs/57 §5, C40 X4) ----------------------------------

    // A Transmission's record holds its labels as tags. On a qBittorrent the first is the
    // category and the rest are tags; a label with a comma is a tag with a space, since
    // qBittorrent splits tags at commas. A qBittorrent's own file is taken as it is.
    void crossesATransmissionsLabels()
    {
        TorrentsBackup::Contents contents;
        contents.manifest = manifest();
        contents.manifest.engine = EngineKind::Transmission;
        contents.manifest.categories = QJsonObject();
        contents.manifest.tags.clear();
        contents.records = {
            record(hashOf('a'),
                   QStringLiteral("/d"),
                   100,
                   QString(),
                   {QStringLiteral("music"), QStringLiteral("flac"), QStringLiteral("live, 1977")}),
            record(hashOf('b'), QStringLiteral("/d"), 100, QString(), {QStringLiteral("flac")}),
            record(hashOf('c'), QStringLiteral("/d"), 100),
        };
        const auto g = TorrentsImport::groupingHere(contents.manifest, contents.records.at(0));
        QCOMPARE(g.category, QStringLiteral("music"));
        QCOMPARE(g.tags, (QStringList{QStringLiteral("flac"), QStringLiteral("live 1977")}));
        QVERIFY(TorrentsImport::crosses(contents.manifest));

        TorrentsImport::Here here;
        here.tags = {QStringLiteral("flac")};
        const TorrentsImport::Plan plan = TorrentsImport::plan(contents, here);
        // "flac" is a tag of one torrent and the category of another.
        QCOMPARE(plan.categories, (QStringList{QStringLiteral("music"), QStringLiteral("flac")}));
        QCOMPARE(plan.tags, QStringList{QStringLiteral("live 1977")});

        // The same records in a qBittorrent's file: no category, the tags as written.
        contents.manifest.engine = EngineKind::Qbittorrent;
        QVERIFY(!TorrentsImport::crosses(contents.manifest));
        const auto own = TorrentsImport::groupingHere(contents.manifest, contents.records.at(0));
        QCOMPARE(own.category, QString());
        QCOMPARE(own.tags, contents.records.at(0).tags);
        const TorrentsImport::Plan same = TorrentsImport::plan(contents, here);
        QVERIFY(same.categories.isEmpty());
        QCOMPARE(same.tags, (QStringList{QStringLiteral("music"), QStringLiteral("live, 1977")}));
    }

    // The run sends the crossed grouping: the category made from a label is created without a
    // folder (even when the file's manifest has one under that name), the add carries it and
    // the tags, and automatic management is never turned on.
    void importsATransmissionsFile()
    {
        QTemporaryDir dir;
        const QByteArray bytes = fixture(QStringLiteral("single_file_v1.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
        r.infohashV1 = parsed.infoHashV1;
        r.tags = {QStringLiteral("films"), QStringLiteral("hd"), QStringLiteral("a,b")};
        r.autoTmm = true;                // no Transmission writes this; were it there, it stays off
        TorrentsManifest m = manifest(); // its "films" has a save path: not this label's
        m.engine = EngineKind::Transmission;
        m.version = QStringLiteral("4.1.3");
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, m, {r}, bytes));
        QString error;
        const auto contents = TorrentsBackup::read(path, &error);
        QVERIFY2(contents.has_value(), qPrintable(error));
        QCOMPARE(contents->manifest.engine, EngineKind::Transmission);
        const TorrentsImport::Plan plan = TorrentsImport::plan(*contents, {});
        QCOMPARE(plan.categories, QStringList{QStringLiteral("films")});
        QCOMPARE(plan.tags, (QStringList{QStringLiteral("hd"), QStringLiteral("a b")}));

        FakeQbt server;
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        TorrentsImport::Options options;
        options.check = false;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 50;
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, plan, options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QVERIFY2(outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.added, 1);
        QCOMPARE(outcome.categories, 1);
        QCOMPARE(outcome.tags, 2);
        QCOMPARE(outcome.keptManual, 0);

        QCOMPARE(server.addFields.size(), 1);
        const auto sent = server.addFields.constFirst();
        QCOMPARE(sent.value("category"), QByteArray("films"));
        QCOMPARE(sent.value("tags"), QByteArray("hd,a b"));
        QCOMPARE(sent.value("autoTMM"), QByteArray("false"));
        bool created = false;
        for (const auto &[what, form] : std::as_const(server.posts)) {
            QVERIFY2(what != QLatin1String("torrents/setAutoManagement"), "automatic management");
            if (what != QLatin1String("torrents/createCategory"))
                continue;
            created = true;
            QCOMPARE(form.queryItemValue(QStringLiteral("category")), QStringLiteral("films"));
            QCOMPARE(form.queryItemValue(QStringLiteral("savePath")), QString());
        }
        QVERIFY(created);
    }

    // A Transmission's record says 2 for a file of low priority (C40 X6). qBittorrent has no
    // low and refuses the value, so such a file stays normal: only the other choices are sent.
    void aLowFromAnotherEngineStaysNormal()
    {
        QTemporaryDir dir;
        const QByteArray bytes = fixture(QStringLiteral("multi_file_v1_unicode.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        QVERIFY(parsed.files.size() >= 3);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
        r.infohashV1 = parsed.infoHashV1;
        r.priorities = QList<int>(parsed.files.size(), 1);
        r.priorities[0] = 2;
        r.priorities[1] = 6;
        r.priorities[2] = 0;
        TorrentsManifest m = manifest();
        m.engine = EngineKind::Transmission;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, m, {r}, bytes));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        TorrentsImport::Options options;
        options.check = false;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, TorrentsImport::plan(*contents, {}), options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QVERIFY2(outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));

        QHash<QString, QString> sent; // priority -> the files it was set for
        for (const auto &[what, form] : std::as_const(server.posts)) {
            if (what == QLatin1String("torrents/filePrio"))
                sent.insert(form.queryItemValue(QStringLiteral("priority")),
                            form.queryItemValue(QStringLiteral("id"), QUrl::FullyDecoded));
        }
        QCOMPARE(sent.size(), 2);
        QCOMPARE(sent.value(QStringLiteral("6")), QStringLiteral("1"));
        QCOMPARE(sent.value(QStringLiteral("0")), QStringLiteral("2"));
    }

    // #393: a torrent whose .torrent the exporting machine couldn't read comes as a link with its
    // file choices and renames. Started bare it downloaded every file the person had skipped, and
    // the renamed one again beside the good copy. It waits for its details, and gets them then.
    void aLinksChoicesWaitForItsDetails()
    {
        QTemporaryDir dir;
        TorrentRecord chosen = record(hashOf('a'), QStringLiteral("/d"));
        chosen.magnet = QStringLiteral("magnet:?xt=urn:btih:") + chosen.id;
        chosen.priorities = {1, 0, 6};
        chosen.renamed = {{0, QStringLiteral("p/a.bin"), QStringLiteral("p/mine.bin")}};
        TorrentRecord stopped = chosen; // the person had it stopped: it asks no peer for anything
        stopped.id = stopped.infohashV1 = hashOf('b');
        stopped.magnet = QStringLiteral("magnet:?xt=urn:btih:") + stopped.id;
        stopped.state = QStringLiteral("stopped");
        TorrentRecord bare = record(hashOf('c'), QStringLiteral("/d")); // as before (C9)
        bare.magnet = QStringLiteral("magnet:?xt=urn:btih:") + bare.id;
        TorrentsManifest m = manifest();
        m.engine = EngineKind::Deluge;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, m, {chosen, stopped, bare}, QByteArray()));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport::Options options;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.pollMs = 10;
        {
            TorrentsImport import(&client);
            QSignalSpy finished(&import, &TorrentsImport::finished);
            import.start(*contents, TorrentsImport::plan(*contents, {}), options);
            QVERIFY(finished.wait(20000));
            const auto outcome =
                finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
            QVERIFY2(outcome.complete && outcome.errors.isEmpty(),
                     qPrintable(outcome.errors.join(u"; ")));
            QCOMPARE(outcome.magnets, 3);
            QCOMPARE(outcome.started, 1);
            QCOMPARE(outcome.linksWaiting, 2);
        }
        QCOMPARE(server.addFields.size(), 3);
        for (const auto &sent : std::as_const(server.addFields)) {
            const QByteArray link = sent.value("urls");
            const bool waits = !link.contains(bare.id.toLatin1());
            QCOMPARE(sent.value("stopCondition"),
                     link.contains(chosen.id.toLatin1()) ? QByteArray("MetadataReceived")
                                                         : QByteArray());
            QCOMPARE(sent.value("contentLayout"), waits ? QByteArray("Original") : QByteArray());
            QCOMPARE(sent.value("stopped"),
                     QByteArray(link.contains(stopped.id.toLatin1()) ? "true" : "false"));
        }
        QCOMPARE(server.started.size() + server.posts.size(), 0);

        // The first one's details are in, and qBittorrent has stopped it.
        const auto finishLinks = [&] {
            TorrentsImport import(&client);
            QSignalSpy finished(&import, &TorrentsImport::finished);
            import.finishLinks(options);
            if (!finished.wait(20000))
                return TorrentsImport::Outcome();
            return finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        };
        server.rows[chosen.id].insert(QStringLiteral("total_size"), 300);
        server.rows[chosen.id].insert(QStringLiteral("state"), QStringLiteral("stoppedDL"));
        server.files = {
            QStringLiteral("p/a.bin"), QStringLiteral("p/b.bin"), QStringLiteral("p/c.bin")};
        server.checked = [](const QString &, int poll) {
            return poll < 2 ? QJsonObject{{QStringLiteral("state"), QStringLiteral("checkingDL")}}
                            : QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                                          {QStringLiteral("amount_left"), 0},
                                          {QStringLiteral("progress"), 1}};
        };
        auto outcome = finishLinks();
        QVERIFY2(outcome.complete && outcome.errors.isEmpty(),
                 qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.finished, 1);
        QCOMPARE(outcome.started, 1);
        QCOMPARE(outcome.linksWaiting, 1);
        QCOMPARE(server.started, QStringList{chosen.id});
        QStringList asked;
        for (const auto &[what, form] : std::as_const(server.posts)) {
            QString said = what.section(QLatin1Char('/'), 1);
            for (const char *key : {"newPath", "id", "priority"}) {
                if (const QString value =
                        form.queryItemValue(QLatin1String(key), QUrl::FullyDecoded);
                    !value.isEmpty())
                    said += QLatin1Char(' ') + value;
            }
            asked.append(said);
        }
        asked.sort();
        QCOMPARE(
            asked,
            QStringList(
                {"filePrio 1 0", "filePrio 2 6", "recheck", "renameFile p/mine.bin", "start"}));

        // The other waits on; it is a hybrid, whose id changes with its details.
        const QString v2 = hashOf('e');
        server.added.insert(v2, server.added.take(stopped.id));
        server.rows.insert(v2, server.rows.take(stopped.id));
        server.rows[v2].insert(QStringLiteral("infohash_v1"), stopped.id);
        QCOMPARE(finishLinks().linksWaiting, 1);
        // The person started it, so it doesn't stop at its details (research/393-link-choices): it
        // downloads p/a.bin, and a rename would put that over a p/mine.bin nobody here can see.
        server.rows[v2].insert(QStringLiteral("total_size"), 300);
        server.rows[v2].insert(QStringLiteral("state"), QStringLiteral("downloading"));
        server.checked = {};
        server.posts.clear();
        outcome = finishLinks();
        QCOMPARE(outcome.finished, 1);
        QCOMPARE(outcome.leftStopped, 1);
        QCOMPARE(outcome.linksWaiting, 0);
        QStringList sent;
        for (const auto &post : std::as_const(server.posts))
            sent.append(post.first);
        QVERIFY(sent.contains(QStringLiteral("torrents/filePrio")));
        QVERIFY2(!sent.contains(QStringLiteral("torrents/renameFile")),
                 qPrintable(sent.join(u' ')));
        QCOMPARE(outcome.refused, QStringList{stopped.name});
        QVERIFY(!QFile::exists(options.journalPath));
    }

    // #383: before it was fixed, an export from a Deluge or a Transmission held renames of a file
    // to its neighbour's padding, and priorities that counted it. qBittorrent would have moved
    // the person's file to `.pad/12768`, checked it whole there and started.
    void anOlderExportsPaddingRenamesNothing()
    {
        QTemporaryDir dir;
        const QByteArray bytes = fixture(QStringLiteral("multi_file_padded_v1.torrent"));
        const TorrentFile parsed = TorrentFile::parse(bytes);
        QCOMPARE(parsed.files.size(), 2);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
        r.infohashV1 = parsed.infoHashV1;
        r.renamed = {
            {1, QStringLiteral("Padded Pack/notes.txt"), QStringLiteral("Padded Pack/.pad/12768")}};
        r.priorities = {1, 1, 0}; // one.bin, the padding, notes.txt
        TorrentsManifest m = manifest();
        m.engine = EngineKind::Deluge;
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, m, {r}, bytes));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        server.files = {QStringLiteral("Padded Pack/disc/one.bin"),
                        QStringLiteral("Padded Pack/notes.txt")};
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport import(&client);
        TorrentsImport::Options options;
        options.check = false;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, TorrentsImport::plan(*contents, {}), options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete, qPrintable(outcome.errors.join(u"; ")));
        QVERIFY2(outcome.errors.isEmpty(), qPrintable(outcome.errors.join(u"; ")));
        QStringList skipped;
        for (const auto &[what, form] : std::as_const(server.posts)) {
            QVERIFY2(what != QLatin1String("torrents/renameFile"), qPrintable(form.toString()));
            if (what == QLatin1String("torrents/filePrio"))
                skipped.append(form.queryItemValue(QStringLiteral("id"), QUrl::FullyDecoded));
        }
        QCOMPARE(skipped, QStringList({QStringLiteral("1")}));
    }

    // #410 (research/410-names-already-there): names that shift or trade places. qBittorrent does a
    // rename after its OK, and moves the file that has the old name: with the files already under
    // their new names, 02 to 03 would take 01's file there.
    void chainedNamesGoBack_data()
    {
        QTest::addColumn<QStringList>("to");     // the names 01, 02 and 03 had
        QTest::addColumn<QStringList>("onDisk"); // what is there: a file's bytes, then its name
        QTest::addColumn<bool>("seen");
        QTest::addColumn<bool>("sent"); // the names go back; if not, it stays stopped
        QTest::addColumn<int>("some");  // how many go when not all do, or before a cut
        const auto pack = [](const QStringList &names) {
            QStringList out;
            for (const QString &name : names)
                out.append(QStringLiteral("Pack/") + name);
            return out;
        };
        const QStringList chain = pack({"02", "03", "04"});
        const QStringList swap = pack({"02", "01", "03"});
        QTest::newRow("their first names on disk")
            << chain << QStringList{"1 Pack/01", "2 Pack/02", "3 Pack/03"} << true << true << 0;
        QTest::newRow("their new names on disk")
            << chain << QStringList{"1 Pack/02", "2 Pack/03", "3 Pack/04"} << true << true << 0;
        QTest::newRow("some of them on disk")
            << chain << QStringList{"1 Pack/02"} << true << true << 0;
        QTest::newRow("a swap") << swap << QStringList{"1 Pack/02", "2 Pack/01", "3 Pack/03"}
                                << true << true << 0;
        QTest::newRow("a swap, cut after one name")
            << swap << QStringList{"1 Pack/02", "2 Pack/01", "3 Pack/03"} << true << true << 1;
        // Another's file has a name they would start from without their folder.
        QTest::newRow("no way round")
            << chain << QStringList{"1 Pack/02", "2 Pack/03", "3 Pack/04", "x 02"} << true << false
            << 0;
        QTest::newRow("no way round, some on disk") << chain << QStringList{"1 Pack/02", "x 02"}
                                                    << true << false << 1; // 03's, not there yet
        QTest::newRow("a disk nobody sees")
            << chain << QStringList{"1 Pack/02", "2 Pack/03", "3 Pack/04"} << false << false << 0;
        // With an incomplete folder, which qBittorrent names for a finished one too (sent.py).
        QTest::newRow("a chain, an incomplete folder")
            << chain << QStringList{"1 Pack/02", "2 Pack/03", "3 Pack/04"} << true << true << 0;
        QTest::newRow("every file, an incomplete folder")
            << pack({"a", "b", "c"}) << QStringList{"1 Pack/a", "2 Pack/b", "3 Pack/c"} << true
            << true << 0;
    }

    void chainedNamesGoBack()
    {
        QFETCH(QStringList, to);
        QFETCH(QStringList, onDisk);
        QFETCH(bool, seen);
        QFETCH(bool, sent);
        QFETCH(int, some);
        QTemporaryDir dir;
        const QDir there(dir.filePath(QStringLiteral("d")));
        QVERIFY(there.mkpath(QStringLiteral("Pack")));
        QHash<QString, QString> before; // name -> bytes
        for (const QString &one : std::as_const(onDisk)) {
            const QString name = one.section(u' ', 1);
            QFile file(there.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(one.left(1).toLatin1()) == 1);
            before.insert(name, one.left(1));
        }
        const QByteArray bytes = packOfThree();
        const TorrentFile parsed = TorrentFile::parse(bytes);
        TorrentRecord r = record(parsed.torrentId(), QStringLiteral("/d"));
        r.progress = 1;
        if (QByteArray(QTest::currentDataTag()).endsWith("an incomplete folder"))
            r.downloadPath = QStringLiteral("/incomplete");
        const QStringList first = TorrentsBackup::namesUnder(parsed, QStringLiteral("Original"));
        for (int i = 0; i < first.size(); ++i) {
            if (first.at(i) != to.at(i))
                r.renamed.append({i, first.at(i), to.at(i)});
        }
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        QVERIFY(writeExport(path, manifest(), {r}, bytes));
        const auto contents = TorrentsBackup::read(path);
        QVERIFY(contents.has_value());

        FakeQbt server;
        // It looks for its files once, as it is added, under the names it has then: with none
        // there it is taken for one in its incomplete folder.
        bool found = true;
        server.onAdd = [&] {
            const auto fields = server.addFields.constLast();
            server.files = TorrentsBackup::namesUnder(
                parsed, QString::fromUtf8(fields.value("contentLayout")));
            found = fields.value("useDownloadPath") != "true" ||
                    std::any_of(server.files.cbegin(),
                                server.files.cend(),
                                [&](const QString &name) { return there.exists(name); });
        };
        int renames = 0;
        int cutAt = sent ? some : 0; // the run ends as this one is answered
        std::function<void()> cut;
        server.onRename = [&](const QString &from, const QString &name) -> QByteArray {
            if (++renames == cutAt)
                QTimer::singleShot(0, &server, cut);
            if (server.files.contains(name))
                return "The file already exists";
            QTimer::singleShot(60, &server, [&, from, name] {
                // libtorrent moves the file of the old name; over another, it fails (2.0.12 on).
                if (QFile::exists(there.filePath(from)) &&
                    !QFile::rename(there.filePath(from), there.filePath(name)))
                    return;
                server.files.replace(server.files.indexOf(from), name);
            });
            return {};
        };
        server.checked = [&](const QString &, int) {
            const auto read =
                std::count_if(server.files.cbegin(), server.files.cend(), [&](const QString &name) {
                    return found && there.exists(name);
                });
            return QJsonObject{{QStringLiteral("state"), QStringLiteral("stoppedUP")},
                               {QStringLiteral("progress"), double(read) / 3},
                               {QStringLiteral("amount_left"), 3 - read}};
        };
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsImport::Options options;
        options.pollMs = 20;
        options.journalPath = dir.filePath(QStringLiteral("imports/fake.json"));
        options.localPathFor = [&](const QString &folder) {
            return seen ? dir.filePath(folder.mid(1)) : QString();
        };
        TorrentsImport::Plan plan = TorrentsImport::plan(*contents, {});
        if (cutAt > 0) {
            TorrentsImport import(&client);
            QSignalSpy finished(&import, &TorrentsImport::finished);
            cut = [&import] { import.cancel(); };
            import.start(*contents, plan, options);
            QVERIFY(finished.wait(20000));
            cutAt = 0;
            QTest::qWait(100); // the one on its way lands
            QVERIFY(server.files != to);
            TorrentsImport::Here here;
            here.ids = {r.id};
            plan = TorrentsImport::plan(
                *contents, here, TorrentsImport::Journal::load(options.journalPath));
        }
        TorrentsImport import(&client);
        QSignalSpy finished(&import, &TorrentsImport::finished);
        import.start(*contents, plan, options);
        QVERIFY(finished.wait(20000));
        const auto outcome = finished.constFirst().constFirst().value<TorrentsImport::Outcome>();
        QVERIFY2(outcome.complete && outcome.errors.isEmpty(),
                 qPrintable(outcome.errors.join(u"; ")));
        QCOMPARE(outcome.refused, sent ? QStringList() : QStringList{r.name});
        QCOMPARE(server.started, sent && onDisk.size() == 3 ? QStringList{r.id} : QStringList());
        if (sent)
            QTRY_COMPARE(server.files, to);
        else
            QCOMPARE(renames, some);
        // The first names on disk are moved; new ones stay where they are, bytes and all.
        QHash<QString, QString> after = before;
        if (QTest::currentDataTag() == QByteArray("their first names on disk"))
            after = {{to.at(0), QStringLiteral("1")},
                     {to.at(1), QStringLiteral("2")},
                     {to.at(2), QStringLiteral("3")}};
        QHash<QString, QString> now;
        QDirIterator walk(there.path(), QDir::Files, QDirIterator::Subdirectories);
        while (walk.hasNext()) {
            QFile file(walk.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            now.insert(there.relativeFilePath(file.fileName()), QString::fromUtf8(file.readAll()));
        }
        QCOMPARE(now, after);
    }

    // A name never freed (its rename failed on disk) is waited for once: what waits on it in
    // turn is refused at once.
    void aNameNeverFreedIsWaitedForOnce()
    {
        const RenameRun::Moves moves{{"3", "4"}, {"2", "3"}, {"1", "2"}, {"a", "b"}};
        QStringList asked;
        QStringList refused;
        FakeQbt server;
        server.onRename = [&](const QString &from, const QString &to) -> QByteArray {
            asked.append(from);
            return to == QLatin1String("3") || to == QLatin1String("2") ? "The file already exists"
                                                                        : "";
        };
        QbtEngine engine;
        engine.setBaseUrl(server.url());
        bool over = false;
        RenameRun::send(
            this,
            [&](const QString &from, const QString &to) {
                return engine.client()->torrentsRenameFile(hashOf('a'), from, to);
            },
            moves,
            [] { return true; },
            [&](const RenameRun::Move &move, const ApiError &) { refused.append(move.first); },
            [&] { over = true; },
            400);
        QTRY_VERIFY_WITH_TIMEOUT(over, 5000);
        QCOMPARE(refused, QStringList({"2", "1"}));
        QVERIFY(asked.count(QStringLiteral("2")) > 1);
        QCOMPARE(asked.count(QStringLiteral("1")), 1);
        QCOMPARE(asked.count(QStringLiteral("a")), 1);
    }

    // ---- what an export must hold (#389) -----------------------------------------------

    // A .torrent that came short, or another torrent's, is no way back: with nothing else to
    // write the export says so and writes no file, rather than leave the import to find out.
    void aDamagedTorrentAloneFailsTheExport()
    {
        const QByteArray bytes = fixture(QStringLiteral("single_file_v1.torrent"));
        const QString id = TorrentFile::parse(bytes).torrentId();
        QTemporaryDir dir;
        FakeQbt server;
        server.added.insert(id, bytes);
        QbtEngine client;
        client.setBaseUrl(server.url());
        const auto run = [&](const QByteArray &exported, const QString &path) {
            server.exported = exported;
            TorrentsExport job(&client);
            QSignalSpy finished(&job, &TorrentsExport::finished);
            job.start(path, QStringLiteral("home"), server.url().toString(), QStringLiteral("0"));
            if (finished.isEmpty())
                finished.wait(10000);
            return finished.value(0).value(0).value<TorrentsExport::Outcome>();
        };
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        TorrentsExport::Outcome outcome = run(bytes.chopped(20), path);
        QVERIFY(!outcome.ok);
        QVERIFY2(outcome.error.contains(QStringLiteral("damaged")), qPrintable(outcome.error));
        QVERIFY(!QFile::exists(path));
        outcome = run(fixture(QStringLiteral("multi_file_v1_unicode.torrent")), path);
        QVERIFY(!outcome.ok);
        QVERIFY(!QFile::exists(path));
        // Two, and neither has one.
        const QString second = QStringLiteral("cd").repeated(20);
        server.added.insert(second, bytes);
        server.rows[id].insert(QStringLiteral("name"), QStringLiteral("Alpha"));
        server.rows[second].insert(QStringLiteral("name"), QStringLiteral("Beta"));
        outcome = run(bytes.chopped(20), path);
        QVERIFY(!outcome.ok);
        QVERIFY2(outcome.error.contains(QStringLiteral("Alpha")) &&
                     outcome.error.contains(QStringLiteral("Beta")),
                 qPrintable(outcome.error));
        QVERIFY(!QFile::exists(path));
        server.added.remove(second);
        outcome = run(bytes, path);
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        QCOMPARE(outcome.torrents, 1);
        QCOMPARE(outcome.damaged, QStringList());
        QCOMPARE(TorrentsBackup::read(path)->manifest.leftOut, 0);
    }

    // C85 RC6: with others to write, it is left out and named, and the file says it lacks one.
    void aDamagedTorrentIsLeftOutAndNamed()
    {
        const QByteArray good = fixture(QStringLiteral("single_file_v1.torrent"));
        const QByteArray bad = fixture(QStringLiteral("multi_file_v1_unicode.torrent"));
        const QString goodId = TorrentFile::parse(good).torrentId();
        const QString badId = TorrentFile::parse(bad).torrentId();
        QTemporaryDir dir;
        FakeQbt server;
        server.added = {{goodId, good}, {badId, bad}};
        server.rows[badId].insert(QStringLiteral("name"), QStringLiteral("Damaged pack"));
        server.exports = {{goodId, good}, {badId, bad.chopped(20)}};
        QbtEngine client;
        client.setBaseUrl(server.url());
        TorrentsExport job(&client);
        QSignalSpy finished(&job, &TorrentsExport::finished);
        const QString path = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        job.start(path, QStringLiteral("home"), server.url().toString(), QStringLiteral("0"));
        QVERIFY(finished.wait(10000));
        const auto outcome = finished.value(0).value(0).value<TorrentsExport::Outcome>();
        QVERIFY2(outcome.ok, qPrintable(outcome.error));
        QCOMPARE(outcome.torrents, 1);
        QCOMPARE(outcome.gone, 0);
        QCOMPARE(outcome.damaged, QStringList{QStringLiteral("Damaged pack")});
        QString error;
        const auto contents = TorrentsBackup::read(path, &error);
        QVERIFY2(contents.has_value(), qPrintable(error));
        QCOMPARE(contents->records.size(), 1);
        QCOMPARE(contents->records.constFirst().id, goodId);
        QCOMPARE(contents->manifest.count, 1);
        QCOMPARE(contents->manifest.leftOut, 1);
        QCOMPARE(contents->manifest.serverName, QStringLiteral("home"));
    }

    // ---- the rename guard (#64, #67) ---------------------------------------------------

    void renameNeverReplacesAFileOnDisk()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("Album")));
        const auto touch = [&dir](const QString &name) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write("x") == 1;
        };
        QVERIFY(touch(QStringLiteral("Album/real.flac")));
        // Only the new name is there: the rename only tells qBittorrent where its file is.
        QVERIFY(!TorrentsImport::renameWouldReplace(
            dir.path(), QStringLiteral("Album/old.flac"), QStringLiteral("Album/real.flac")));
        // Only the old one: a plain rename, nothing replaced.
        QVERIFY(!TorrentsImport::renameWouldReplace(
            dir.path(), QStringLiteral("Album/real.flac"), QStringLiteral("Album/new.flac")));
        // Both: libtorrent would move the stray file over the real one.
        QVERIFY(touch(QStringLiteral("Album/old.flac")));
        QVERIFY(TorrentsImport::renameWouldReplace(
            dir.path(), QStringLiteral("Album/old.flac"), QStringLiteral("Album/real.flac")));
        // A disk this machine can't see: nothing is known, nothing said (#64).
        QVERIFY(!TorrentsImport::renameWouldReplace(
            QString(), QStringLiteral("Album/old.flac"), QStringLiteral("Album/real.flac")));
    }
};

QTEST_GUILESS_MAIN(TstTorrentsBackup)
#include "tst_torrentsbackup.moc"
