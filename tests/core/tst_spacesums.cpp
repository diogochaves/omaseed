// core/SpaceSums (#314, DECISIONS C52, C58 SB10–SB11): the sums `omaseed space` and the
// window's Space share: a swarm's health, the tracker a torrent sits under, a group's split, and
// the content key that counts a cross-seed's files once.

#include "core/AgentAnswers.hpp"
#include "core/AgentSpace.hpp"
#include "core/SpaceSums.hpp"
#include "core/Torrent.hpp"
#include "core/TrackerModel.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace omaseed::core;

namespace {

SpaceTorrent spaceTorrent(const QString &hash, qint64 size, int seeders, double progress = 1.0)
{
    SpaceTorrent t;
    t.hash = hash;
    t.name = QStringLiteral("name-") + hash;
    t.folder = QStringLiteral("/srv/media");
    t.drive = QStringLiteral("/srv");
    t.size = size;
    t.completed = qint64(double(size) * progress);
    t.progress = progress;
    t.seeders = seeders;
    return t;
}

Torrent announcing(const QString &hash, const QString &tracker)
{
    Torrent t;
    t.hash = hash;
    t.tracker = tracker;
    return t;
}

} // namespace

class TestSpaceSums : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void healthBoundaries();
    void trackerFallsBackToFirstRealHost();
    void groupsAddUpToTheTotal();
    void contentCountedOncePerDrive();
    void notTorrentsNeverBelowZero();
    void crossSeedCountedOnce();
};

// C52 S4, S7: incomplete until whole, unknown below 0, notCounted at 0, alone at 1, thin
// under the threshold, wellSeeded from it.
void TestSpaceSums::healthBoundaries()
{
    using SpaceSums::healthOf;
    QCOMPARE(healthOf(0.999, 40, 10), QStringLiteral("incomplete"));
    QCOMPARE(healthOf(0.0, -1, 10), QStringLiteral("incomplete"));
    QCOMPARE(healthOf(1.0, -1, 10), QStringLiteral("unknown"));
    QCOMPARE(healthOf(1.0, 0, 10), QStringLiteral("notCounted"));
    QCOMPARE(healthOf(1.0, 1, 10), QStringLiteral("alone"));
    QCOMPARE(healthOf(1.0, 2, 10), QStringLiteral("thin"));
    QCOMPARE(healthOf(1.0, 9, 10), QStringLiteral("thin"));
    QCOMPARE(healthOf(1.0, 10, 10), QStringLiteral("wellSeeded"));
    QCOMPARE(healthOf(spaceTorrent(QStringLiteral("a"), 1, 10, 0.5), 10),
             QStringLiteral("incomplete"));
    // The hint goes only with notCounted, by the private flag.
    SpaceTorrent dropped = spaceTorrent(QStringLiteral("b"), 1, 0);
    dropped.isPrivate = true;
    QCOMPARE(SpaceSums::hintOf(dropped, QStringLiteral("notCounted")), QStringLiteral("replaced?"));
    dropped.isPrivate = false;
    QCOMPARE(SpaceSums::hintOf(dropped, QStringLiteral("notCounted")), QStringLiteral("no count"));
    QCOMPARE(SpaceSums::hintOf(dropped, QStringLiteral("alone")), QString());
}

// C52 S3, C58 SB10: the current tracker's host; else the first real host in the rail's order
// (DHT, PeX and LSD skipped); else trackerless.
void TestSpaceSums::trackerFallsBackToFirstRealHost()
{
    TrackerModel trackers;
    trackers.applyFullUpdate({
        {QStringLiteral("** [DHT] **"),
         {QStringLiteral("aaaa"), QStringLiteral("bbbb"), QStringLiteral("cccc")}},
        {QStringLiteral("** [PeX] **"), {QStringLiteral("bbbb")}},
        {QStringLiteral("https://zeta.example/announce"),
         {QStringLiteral("aaaa"), QStringLiteral("cccc")}},
        {QStringLiteral("https://alpha.example/announce"), {QStringLiteral("cccc")}},
    });
    // The rail's order: alpha, DHT, PeX, zeta.
    QCOMPARE(trackers.hosts().first(), QStringLiteral("alpha.example"));
    const QHash<QString, QString> fallback = SpaceSums::fallbackHosts(trackers);
    QCOMPARE(fallback.value(QStringLiteral("aaaa")), QStringLiteral("zeta.example"));
    QCOMPARE(fallback.value(QStringLiteral("cccc")), QStringLiteral("alpha.example"));
    QVERIFY(!fallback.contains(QStringLiteral("bbbb")));

    QCOMPARE(SpaceSums::trackerOf(announcing(QStringLiteral("aaaa"), QString()), fallback),
             QStringLiteral("zeta.example"));
    QCOMPARE(
        SpaceSums::trackerOf(announcing(QStringLiteral("bbbb"), QStringLiteral("  ")), fallback),
        trackerlessKey());
    // A current tracker wins over the fallback.
    QCOMPARE(SpaceSums::trackerOf(announcing(QStringLiteral("cccc"),
                                             QStringLiteral("udp://now.example:6969/announce")),
                                  fallback),
             QStringLiteral("now.example"));
}

// A group's sums: every health's counts and bytes add up to the group's.
void TestSpaceSums::groupsAddUpToTheTotal()
{
    const QList<SpaceTorrent> torrents{
        spaceTorrent(QStringLiteral("1"), 100, 40),
        spaceTorrent(QStringLiteral("2"), 200, 3),
        spaceTorrent(QStringLiteral("3"), 300, 1),
        spaceTorrent(QStringLiteral("4"), 400, 0),
        spaceTorrent(QStringLiteral("5"), 500, -1),
        spaceTorrent(QStringLiteral("6"), 600, 12, 0.5),
        spaceTorrent(QStringLiteral("7"), 700, 10),
    };
    SpaceSums::Sums sums;
    for (const SpaceTorrent &t : torrents)
        sums.add(t, SpaceSums::healthOf(t, 10));
    QCOMPARE(sums.count, 7);
    QCOMPARE(sums.bytes, 2800);
    QCOMPARE(sums.onDisk, 2500);
    int count = 0;
    qint64 bytes = 0;
    const QVariantMap health = sums.healthMap();
    QCOMPARE(QStringList(health.keys()).size(), SpaceSums::healths().size());
    for (const QString &word : SpaceSums::healths()) {
        const QVariantMap slot = health.value(word).toMap();
        count += slot.value(QStringLiteral("count")).toInt();
        bytes += slot.value(QStringLiteral("bytes")).toLongLong();
    }
    QCOMPARE(count, sums.count);
    QCOMPARE(bytes, sums.bytes);
    QCOMPARE(health.value(QStringLiteral("wellSeeded")).toMap().value(QStringLiteral("bytes")),
             QVariant(qint64(800)));
    // The map says what the JSON says.
    const QJsonObject json = sums.json().value(QStringLiteral("health")).toObject();
    for (const QString &word : SpaceSums::healths())
        QCOMPARE(json.value(word).toObject().value(QStringLiteral("bytes")).toInteger(),
                 health.value(word).toMap().value(QStringLiteral("bytes")).toLongLong());
}

// C52 S2: two torrents seeding the same files count once on their drive, and the key falls
// back to the folder and name when the server gives no content path.
void TestSpaceSums::contentCountedOncePerDrive()
{
    SpaceTorrent a = spaceTorrent(QStringLiteral("a"), 100, 20);
    SpaceTorrent b = spaceTorrent(QStringLiteral("b"), 100, 20);
    a.contentPath = QStringLiteral("/srv/media/show");
    b.contentPath = QStringLiteral("/srv/media/show");
    QCOMPARE(SpaceSums::contentKey(a), SpaceSums::contentKey(b));
    SpaceTorrent c = spaceTorrent(QStringLiteral("c"), 50, 20);
    QCOMPARE(SpaceSums::contentKey(c), QStringLiteral("/srv/media/name-c"));
    c.folder = QStringLiteral("/srv/media/");
    QCOMPARE(SpaceSums::contentKey(c), QStringLiteral("/srv/media/name-c"));

    AgentAnswers::SpaceInput input;
    input.options = AgentAnswers::parseOptions(QStringLiteral("space"), QString()).options;
    input.drives = {{QStringLiteral("/srv"), QStringLiteral("ext4"), 10000, 9000}};
    input.torrents = {a, b, c};
    const QJsonObject answer = QJsonDocument::fromJson(AgentAnswers::space(input)).object();
    const QJsonObject drive = answer.value(QStringLiteral("drives")).toArray().at(0).toObject();
    QCOMPARE(drive.value(QStringLiteral("torrents")).toInt(), 3);
    QCOMPARE(drive.value(QStringLiteral("torrentBytes")).toInteger(), 150);
    QCOMPARE(drive.value(QStringLiteral("notTorrents")).toInteger(), 850);
}

// C52 S2, C58 SB8: what no torrent owns is the drive's used bytes less its torrents', never
// below 0 (torrents larger than what the drive says is used: sparse files, a stale reading),
// and a drive that reads more free than its size has nothing used.
void TestSpaceSums::notTorrentsNeverBelowZero()
{
    QCOMPARE(SpaceSums::notTorrents(8000, 1400, 5600), 1000);
    QCOMPARE(SpaceSums::notTorrents(8000, 1400, 6600), 0);
    QCOMPARE(SpaceSums::notTorrents(8000, 1400, 9000), 0);
    QCOMPARE(SpaceSums::notTorrents(1000, 2000, 0), 0);
    QCOMPARE(SpaceSums::notTorrents(0, 0, 0), 0);
}

// C52 S2, C58 SB8: a cross-seed (two torrents, one content path) counts its bytes once on its
// drive, while the same content key on another drive counts there too; by drive, the line's
// torrents are these bytes.
void TestSpaceSums::crossSeedCountedOnce()
{
    SpaceTorrent a = spaceTorrent(QStringLiteral("a"), 400, 20);
    SpaceTorrent b = spaceTorrent(QStringLiteral("b"), 400, 3);
    a.contentPath = QStringLiteral("/srv/media/film");
    b.contentPath = a.contentPath; // the same files
    SpaceTorrent half = spaceTorrent(QStringLiteral("h"), 200, 5, 0.5);
    SpaceTorrent other = spaceTorrent(QStringLiteral("o"), 300, 20);
    other.drive = QStringLiteral("/mnt/b");
    other.contentPath = a.contentPath;
    const QHash<QString, qint64> bytes = SpaceSums::driveTorrentBytes({a, b, half, other});
    QCOMPARE(bytes.value(QStringLiteral("/srv")), 400 + 100);
    QCOMPARE(bytes.value(QStringLiteral("/mnt/b")), 300);
    QCOMPARE(SpaceSums::notTorrents(10000, 9000, bytes.value(QStringLiteral("/srv"))), 500);
}

QTEST_GUILESS_MAIN(TestSpaceSums)
#include "tst_spacesums.moc"
