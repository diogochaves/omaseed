// TorrentShapes: what each .torrent of a torrents file is, as Transmission cares (docs/73,
// DECISIONS C62 XC1, XC2, XC4; #257). The .torrents are built here with bencode; the one
// file read back is a few KiB in a temporary folder (C63 W1).

#include "core/Bencode.hpp"
#include "core/TarArchive.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentShapes.hpp"
#include "core/TorrentsBackup.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using omaseed::core::EngineKind;
using omaseed::core::TarWriter;
using omaseed::core::TorrentFile;
using omaseed::core::TorrentFileEntry;
using omaseed::core::TorrentRecord;
using omaseed::core::TorrentsBackup;
using omaseed::core::TorrentShapes;
using omaseed::core::TorrentsManifest;
namespace bencode = omaseed::core::bencode;

using Shape = TorrentShapes::Shape;

namespace {

constexpr qint64 kPiece = 16384;

bencode::Value path(const QList<QByteArray> &parts)
{
    bencode::List list;
    for (const QByteArray &part : parts)
        list.append(bencode::Value(part));
    return bencode::Value(list);
}

/// A hybrid (or, `v1Only`, a v1) .torrent named `name`, of 16 KiB pieces, with a BEP-47 pad
/// file `.pad/<size>` after each file that doesn't end on a piece boundary (libtorrent's
/// layout). Its v2 "file tree" is left out: the parser reads the v1 list.
QByteArray hybrid(const QByteArray &name, const QList<qint64> &sizes, bool v1Only = false)
{
    bencode::List files;
    qint64 total = 0;
    for (qsizetype i = 0; i < sizes.size(); ++i) {
        files.append(
            bencode::Value(bencode::Dict{{"length", bencode::Value(sizes.at(i))},
                                         {"path", path({QByteArray::number(i) + ".bin"})}}));
        total += sizes.at(i);
        if (const qint64 pad = (kPiece - sizes.at(i) % kPiece) % kPiece; pad > 0 && !v1Only) {
            files.append(
                bencode::Value(bencode::Dict{{"attr", bencode::Value(QByteArray("p"))},
                                             {"length", bencode::Value(pad)},
                                             {"path", path({".pad", QByteArray::number(pad)})}}));
            total += pad;
        }
    }
    bencode::Dict info{
        {"files", bencode::Value(files)},
        {"name", bencode::Value(name)},
        {"piece length", bencode::Value(kPiece)},
        {"pieces", bencode::Value(QByteArray(int((total + kPiece - 1) / kPiece) * 20, 'p'))}};
    if (!v1Only)
        info.append({"meta version", bencode::Value(qint64(2))});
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

TorrentRecord recordOf(const QByteArray &bytes)
{
    const TorrentFile parsed = TorrentFile::parse(bytes);
    TorrentRecord r;
    r.id = parsed.torrentId();
    r.name = parsed.name;
    r.savePath = QStringLiteral("/data");
    return r;
}

} // namespace

class TorrentShapesTest : public QObject
{
    Q_OBJECT

private slots:
    // A hybrid whose paddings are all of different sizes: added, its pads listed.
    void ofAHybrid()
    {
        const Shape shape =
            TorrentShapes::of(TorrentFile::parse(hybrid("hy", {20000, 50000, 70000})));
        QVERIFY(!shape.v2Only);
        QVERIFY(!shape.padsRepeat);
        QVERIFY(!shape.cantAdd());
        QVERIFY(shape.multiFile);
        const QList<TorrentFileEntry> pads{{QStringLiteral(".pad/12768"), 12768},
                                           {QStringLiteral(".pad/15536"), 15536},
                                           {QStringLiteral(".pad/11920"), 11920}};
        QCOMPARE(shape.pads, pads);
        QCOMPARE(shape.padBytes, qint64(12768 + 15536 + 11920));
    }

    // Two files leaving the same remainder in a piece get paddings of one name: Transmission
    // refuses the whole torrent ("duplicate path", board 73 §1).
    void ofAHybridWhosePaddingRepeats()
    {
        const Shape shape =
            TorrentShapes::of(TorrentFile::parse(hybrid("dup", {100000, 100000, 10})));
        QVERIFY(shape.padsRepeat);
        QVERIFY(shape.cantAdd());
        QCOMPARE(shape.pads.size(), 3);
    }

    void ofAV2OnlyAndAV1()
    {
        const Shape v2 = TorrentShapes::of(TorrentFile::parse(v2Only("v2")));
        QVERIFY(v2.v2Only);
        QVERIFY(v2.cantAdd());
        QVERIFY(v2.pads.isEmpty());
        const Shape v1 = TorrentShapes::of(TorrentFile::parse(hybrid("v1", {20000, 50000}, true)));
        Shape plain;
        plain.multiFile = true;
        QCOMPARE(v1, plain);
        QVERIFY(!v1.cantAdd());
    }

    // One pass over a file: every .torrent's shape by record id, a magnet none.
    void readsAFilesShapes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QList<QByteArray> torrents{hybrid("hy", {20000, 50000, 70000}),
                                         hybrid("dup", {100000, 100000, 10}),
                                         v2Only("v2"),
                                         hybrid("v1", {20000, 50000}, true)};
        QList<TorrentRecord> records;
        for (const QByteArray &bytes : torrents)
            records.append(recordOf(bytes));
        TorrentRecord magnet;
        magnet.id = QStringLiteral("ab").repeated(20);
        magnet.name = QStringLiteral("magnet");
        magnet.magnet = QStringLiteral("magnet:?xt=urn:btih:") + magnet.id;
        records.append(magnet);

        TorrentsManifest manifest;
        manifest.created = QDateTime(QDate(2026, 12, 4), QTime(10, 0), QTimeZone::UTC);
        manifest.appVersion = QStringLiteral("test");
        manifest.engine = EngineKind::Qbittorrent;
        manifest.count = int(records.size());
        const QString file = dir.filePath(QStringLiteral("t.omaseed-torrents"));
        {
            QFile out(file);
            QVERIFY(out.open(QIODevice::WriteOnly));
            TarWriter writer(&out);
            QVERIFY(writer.add(
                TorrentsBackup::kManifest, QJsonDocument(manifest.toJson()).toJson(), 0));
            for (qsizetype i = 0; i < records.size(); ++i) {
                const TorrentRecord &r = records.at(i);
                QVERIFY(writer.add(
                    TorrentsBackup::recordEntry(r.id), QJsonDocument(r.toJson()).toJson(), 0));
                if (!r.isMagnet())
                    QVERIFY(writer.add(TorrentsBackup::torrentEntry(r.id), torrents.at(i), 0));
            }
            QVERIFY(writer.finish());
        }
        QString error;
        const auto contents = TorrentsBackup::read(file, &error);
        QVERIFY2(contents, qPrintable(error));

        const QHash<QString, Shape> shapes = TorrentShapes::read(*contents, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(shapes.size(), 4);
        for (qsizetype i = 0; i < torrents.size(); ++i)
            QCOMPARE(shapes.value(records.at(i).id),
                     TorrentShapes::of(TorrentFile::parse(torrents.at(i))));
        QVERIFY(!shapes.contains(magnet.id));
        QVERIFY(shapes.value(records.at(1).id).padsRepeat);
        QVERIFY(shapes.value(records.at(2).id).v2Only);

        // A file gone since it was read: nothing, and why.
        QVERIFY(QFile::remove(file));
        QVERIFY(TorrentShapes::read(*contents, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TorrentShapesTest)
#include "tst_torrentshapes.moc"
