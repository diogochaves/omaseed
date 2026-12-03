// DECISIONS C56 RF7 (#325): what a plan's moves bring to each destination drive, against its
// room, with incomplete torrents at full size only where the engine pre-allocates.

#include "core/IncomingRoom.hpp"

#include <QTest>

namespace IR = omaseed::core::IncomingRoom;
using omaseed::core::EngineKind;

namespace {

constexpr qint64 kGB = 1000LL * 1000 * 1000;

IR::Incoming incoming(const char *drive, int line, qint64 onDisk, qint64 fullSize, qint64 free)
{
    IR::Incoming out;
    out.drive = QString::fromUtf8(drive);
    out.line = line;
    out.onDisk = onDisk;
    out.fullSize = fullSize;
    out.growing = fullSize > onDisk ? 1 : 0;
    out.free = free;
    out.keep = 20 * kGB;
    out.hashes = {QStringLiteral("h%1").arg(line)};
    return out;
}

} // namespace

class TestIncomingRoom : public QObject
{
    Q_OBJECT

private slots:
    void sumsPerDriveAcrossLines();
    void anIncompleteTorrentCountsItsFullSizeWhenPreallocated();
    void promisedRoomIsTakenOnce();
    void anUnseenDriveIsNeverOver();
    void preallocationPerEngine();
};

// Two lines on one drive, one on another: each drive sums its own, lines in order, once each.
void TestIncomingRoom::sumsPerDriveAcrossLines()
{
    const QList<IR::Drive> drives = IR::sum({incoming("/mnt/a", 0, 60 * kGB, 60 * kGB, 200 * kGB),
                                             incoming("/mnt/b", 1, 10 * kGB, 10 * kGB, 50 * kGB),
                                             incoming("/mnt/a", 2, 70 * kGB, 70 * kGB, 210 * kGB)},
                                            true);
    QCOMPARE(drives.size(), 2);
    const IR::Drive &a = drives.at(0);
    QCOMPARE(a.drive, QStringLiteral("/mnt/a"));
    QCOMPARE(a.needs, 130 * kGB);
    QCOMPARE(a.free, 200 * kGB); // the tightest reading
    QCOMPARE(a.room, 180 * kGB);
    QCOMPARE(a.lines, (QList<int>{0, 2}));
    QCOMPARE(a.hashes, (QStringList{QStringLiteral("h0"), QStringLiteral("h2")}));
    QVERIFY(a.seen);
    QVERIFY(!a.over);
    QCOMPARE(a.left(), 50 * kGB);
    QCOMPARE(drives.at(1).needs, 10 * kGB);
    QCOMPARE(drives.at(1).lines, QList<int>{1});

    // A third line on /mnt/a overfills it: the drive is over, the other isn't.
    const QList<IR::Drive> more = IR::sum({incoming("/mnt/a", 0, 60 * kGB, 60 * kGB, 200 * kGB),
                                           incoming("/mnt/a", 1, 70 * kGB, 70 * kGB, 200 * kGB),
                                           incoming("/mnt/a", 2, 60 * kGB, 60 * kGB, 200 * kGB)},
                                          true);
    QVERIFY(more.at(0).over);
    QCOMPARE(more.at(0).left(), -10 * kGB);
}

// #325's drive: what is on disk fits; at full size it doesn't. Pre-allocation decides.
void TestIncomingRoom::anIncompleteTorrentCountsItsFullSizeWhenPreallocated()
{
    const QList<IR::Incoming> lines{incoming("/mnt/a", 0, 100 * kGB, 100 * kGB, 300 * kGB),
                                    incoming("/mnt/a", 1, 150 * kGB, 200 * kGB, 300 * kGB)};
    const IR::Drive on = IR::sum(lines, true).constFirst();
    QVERIFY(on.preallocated);
    QCOMPARE(on.needs, 300 * kGB);
    QCOMPARE(on.onDisk, 250 * kGB);
    QCOMPARE(on.fullSize, 300 * kGB);
    QCOMPARE(on.growing, 1);
    QVERIFY(on.over);

    const IR::Drive off = IR::sum(lines, false).constFirst();
    QVERIFY(!off.preallocated);
    QCOMPARE(off.needs, 250 * kGB);
    QVERIFY(!off.over);
}

// What running or queued moves will still write there is taken from the room once, not per
// line (every line reads the same figure).
void TestIncomingRoom::promisedRoomIsTakenOnce()
{
    IR::Incoming one = incoming("/mnt/a", 0, 10 * kGB, 10 * kGB, 100 * kGB);
    IR::Incoming two = incoming("/mnt/a", 1, 10 * kGB, 10 * kGB, 100 * kGB);
    one.promised = two.promised = 50 * kGB;
    const IR::Drive drive = IR::sum({one, two}, true).constFirst();
    QCOMPARE(drive.promised, 50 * kGB);
    QCOMPARE(drive.room, 30 * kGB);
    QVERIFY(!drive.over);
    two.onDisk = two.fullSize = 25 * kGB;
    QVERIFY(IR::sum({one, two}, true).constFirst().over);
}

// A drive this machine can't see is summed and said, never refused.
void TestIncomingRoom::anUnseenDriveIsNeverOver()
{
    const IR::Drive drive =
        IR::sum({incoming("/far/away", 0, 900 * kGB, 900 * kGB, -1)}, true).constFirst();
    QVERIFY(!drive.seen);
    QVERIFY(!drive.over);
    QCOMPARE(drive.room, -1);
    QCOMPARE(drive.needs, 900 * kGB);
}

void TestIncomingRoom::preallocationPerEngine()
{
    bool known = false;
    QVERIFY(IR::preallocates(
        {{QStringLiteral("preallocate_all"), true}}, EngineKind::Qbittorrent, &known));
    QVERIFY(known);
    QVERIFY(!IR::preallocates(
        {{QStringLiteral("preallocate_all"), false}}, EngineKind::Qbittorrent, &known));
    QVERIFY(IR::preallocates(
        {{QStringLiteral("pre_allocate_storage"), true}}, EngineKind::Deluge, &known));
    QVERIFY(!IR::preallocates(
        {{QStringLiteral("pre_allocate_storage"), false}}, EngineKind::Deluge, &known));
    QVERIFY(IR::preallocates({{QStringLiteral("preallocation"), 1}}, EngineKind::Transmission));
    QVERIFY(!IR::preallocates({{QStringLiteral("preallocation"), 0}}, EngineKind::Transmission));
    // Not said (Transmission 4.1's RPC, preferences not read yet): the safe count, and says so.
    QVERIFY(IR::preallocates({}, EngineKind::Transmission, &known));
    QVERIFY(!known);
    QVERIFY(IR::preallocates({}, EngineKind::Qbittorrent, &known));
    QVERIFY(!known);
}

QTEST_GUILESS_MAIN(TestIncomingRoom)
#include "tst_incomingroom.moc"
