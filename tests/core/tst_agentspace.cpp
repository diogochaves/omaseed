// DECISIONS C52 (#315): `omaseed space`, where the library's bytes are: its options, the drives
// and what no torrent owns, the groups and their swarm health, one group's torrents, and the
// lines a terminal shows.

#include "core/AgentSpace.hpp"
#include "core/AgentText.hpp"
#include "core/AgentWords.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QTimeZone>

#include <limits>

namespace Answers = omaseed::core::AgentAnswers;
namespace Text = omaseed::core::AgentText;
namespace Words = omaseed::core::AgentWords;

namespace {

constexpr qint64 kGiB = 1024LL * 1024 * 1024;

Answers::SpaceTorrent torrent(const QString &hash,
                              const QString &tracker,
                              const QString &drive,
                              const QString &folder,
                              qint64 size,
                              int seeders,
                              double progress = 1.0)
{
    Answers::SpaceTorrent t;
    t.hash = hash;
    t.name = QStringLiteral("name-") + hash;
    t.tracker = tracker;
    t.drive = drive;
    t.folder = folder;
    t.size = size;
    t.completed = qint64(double(size) * progress);
    t.progress = progress;
    t.seeders = seeders;
    return t;
}

Answers::SpaceInput library()
{
    Answers::SpaceInput input;
    input.at = QDateTime(QDate(2026, 12, 1), QTime(15, 0), QTimeZone::UTC);
    input.omaseed = QStringLiteral("0.18.0");
    input.server.id = QStringLiteral("{0b9e}");
    input.server.name = QStringLiteral("home");
    input.server.engine = QStringLiteral("qbittorrent");
    input.server.reachable = true;
    input.server.connection = QStringLiteral("connected");
    input.options = Answers::parseOptions(QStringLiteral("space"), QString()).options;
    input.drives = {
        {QStringLiteral("/mnt/big"), QStringLiteral("ntfs3"), 1000 * kGiB, 100 * kGiB},
        {QStringLiteral("/mnt/ssd"), QStringLiteral("ext4"), 100 * kGiB, 60 * kGiB},
    };
    input.torrents = {
        torrent("aaaa1111", "tracker.one", "/mnt/big", "/mnt/big/films", 300 * kGiB, 40),
        torrent("bbbb2222", "tracker.one", "/mnt/big", "/mnt/big/films", 200 * kGiB, 3),
        torrent("cccc3333", "tracker.two", "/mnt/big", "/mnt/big/music", 100 * kGiB, 1),
        torrent("dddd4444", "tracker.two", "/mnt/ssd", "/mnt/ssd/games", 30 * kGiB, 12),
        torrent("eeee5555", "trackerless", "/mnt/ssd", "/mnt/ssd/games", 10 * kGiB, -1),
        torrent("ffff6666", "tracker.one", "elsewhere", "/downloads", 4 * kGiB, 50, 0.5),
    };
    return input;
}

QJsonObject answerOf(const Answers::SpaceInput &input)
{
    return QJsonDocument::fromJson(Answers::space(input)).object();
}

QJsonObject groupNamed(const QJsonArray &groups, const QString &key)
{
    for (const QJsonValue &value : groups) {
        if (value.toObject().value(QStringLiteral("key")).toString() == key)
            return value.toObject();
    }
    return {};
}

qint64 healthBytes(const QJsonObject &group, const char *health)
{
    return group.value(QStringLiteral("health"))
        .toObject()
        .value(QLatin1String(health))
        .toObject()
        .value(QStringLiteral("bytes"))
        .toInteger();
}

} // namespace

class TestAgentSpace : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void wordAndOptions();
    void optionsJson();
    void healthLadder();
    void envelopeAndDefaults();
    void drivesSayWhatNoTorrentOwns();
    void sharedFilesCountOnce();
    void groupsBiggestFirstWithTheirSplit();
    void byTrackerThenDrive();
    void thenNoneAndSameAsBy();
    void noNamesWithoutGroup();
    void groupListsItsTorrents();
    void zeroSeedersIsNotCountedWithAHint();
    void unknownGroupIsFoundFalse();
    void infiniteRatioIsNull();
    void textLines();
};

void TestAgentSpace::wordAndOptions()
{
    QVERIFY(Words::isWord(QStringLiteral("space")));
    QCOMPARE(Words::method(QStringLiteral("space")), QStringLiteral("Space"));

    const Words::Request request = Words::parse({QStringLiteral("space"),
                                                 QStringLiteral("--by"),
                                                 QStringLiteral("tracker"),
                                                 QStringLiteral("--seeders=20"),
                                                 QStringLiteral("--group"),
                                                 QStringLiteral("tracker.one"),
                                                 QStringLiteral("--top"),
                                                 QStringLiteral("5"),
                                                 QStringLiteral("--json")},
                                                {});
    QCOMPARE(request.kind, Words::Request::Kind::Call);
    QVERIFY(request.json);
    QCOMPARE(request.options.value(QStringLiteral("by")).toString(), QStringLiteral("tracker"));
    QCOMPARE(request.options.value(QStringLiteral("seeders")).toInt(), 20);
    QCOMPARE(request.options.value(QStringLiteral("group")).toString(),
             QStringLiteral("tracker.one"));
    QCOMPARE(request.options.value(QStringLiteral("top")).toInt(), 5);

    for (const QStringList &bad : {QStringList{QStringLiteral("--by"), QStringLiteral("size")},
                                   QStringList{QStringLiteral("--by"), QStringLiteral("none")},
                                   QStringList{QStringLiteral("--then"), QStringLiteral("x")},
                                   QStringList{QStringLiteral("--seeders"), QStringLiteral("0")},
                                   QStringList{QStringLiteral("--top"), QStringLiteral("5001")},
                                   QStringList{QStringLiteral("--landed"), QStringLiteral("3")}}) {
        const Words::Request refused = Words::parse(QStringList{QStringLiteral("space")} + bad, {});
        QVERIFY2(refused.kind == Words::Request::Kind::Usage, qPrintable(bad.join(' ')));
    }
    const Words::Request none = Words::parse(
        {QStringLiteral("space"), QStringLiteral("--then"), QStringLiteral("none")}, {});
    QCOMPARE(none.kind, Words::Request::Kind::Call);

    QVERIFY(Words::wordPage(QStringLiteral("space"))
                .startsWith(QStringLiteral("Usage: omaseed "
                                           "space")));
    QVERIFY(Words::helpPage(QString()).contains(QStringLiteral("  space  ")));
}

void TestAgentSpace::optionsJson()
{
    const Answers::Options defaults =
        Answers::parseOptions(QStringLiteral("space"), QStringLiteral("{}")).options;
    QCOMPARE(defaults.by, QStringLiteral("drive"));
    QCOMPARE(defaults.then, QStringLiteral("tracker"));
    QCOMPARE(defaults.seeders, Words::kDefaultSeeders);
    QCOMPARE(defaults.top, Words::kDefaultTop);
    QVERIFY(defaults.group.isEmpty());

    // --then follows --by when it isn't given.
    const Answers::Options byTracker =
        Answers::parseOptions(QStringLiteral("space"), QStringLiteral(R"({"by":"tracker"})"))
            .options;
    QCOMPARE(byTracker.then, QStringLiteral("drive"));

    const Answers::ParsedOptions given = Answers::parseOptions(
        QStringLiteral("space"),
        QStringLiteral(R"({"by":"folder","then":"none","seeders":3,"group":"/x","top":2})"));
    QVERIFY(given.usage.isEmpty());
    QCOMPARE(given.options.by, QStringLiteral("folder"));
    QCOMPARE(given.options.then, QStringLiteral("none"));
    QCOMPARE(given.options.seeders, 3);
    QCOMPARE(given.options.group, QStringLiteral("/x"));
    QCOMPARE(given.options.top, 2);

    for (const char *bad : {R"({"by":"none"})",
                            R"({"by":3})",
                            R"({"seeders":0})",
                            R"({"seeders":"10"})",
                            R"({"top":1.5})",
                            R"({"group":""})",
                            R"({"landed":3})"})
        QVERIFY2(!Answers::parseOptions(QStringLiteral("space"), QString::fromLatin1(bad))
                      .usage.isEmpty(),
                 bad);
}

void TestAgentSpace::healthLadder()
{
    Answers::SpaceTorrent t;
    t.progress = 0.99;
    t.seeders = 100;
    QCOMPARE(Answers::healthOf(t, 10), QStringLiteral("incomplete"));
    t.progress = 1.0;
    t.seeders = -1;
    QCOMPARE(Answers::healthOf(t, 10), QStringLiteral("unknown"));
    // #317: they have it all, so a tracker that counts 0 isn't counting them.
    t.seeders = 0;
    QCOMPARE(Answers::healthOf(t, 10), QStringLiteral("notCounted"));
    t.seeders = 1;
    QCOMPARE(Answers::healthOf(t, 10), QStringLiteral("alone"));
    t.seeders = 9;
    QCOMPARE(Answers::healthOf(t, 10), QStringLiteral("thin"));
    t.seeders = 10;
    QCOMPARE(Answers::healthOf(t, 10), QStringLiteral("wellSeeded"));
}

void TestAgentSpace::envelopeAndDefaults()
{
    const QByteArray raw = Answers::space(library());
    QVERIFY(raw.startsWith(R"({"v":1,"command":"space","at":"2026-12-01T15:00:00Z","omaseed":)"));
    const QJsonObject answer = QJsonDocument::fromJson(raw).object();
    QCOMPARE(answer.value(QStringLiteral("server")).toObject().value("name").toString(),
             QStringLiteral("home"));
    QCOMPARE(answer.value(QStringLiteral("by")).toString(), QStringLiteral("drive"));
    QCOMPARE(answer.value(QStringLiteral("then")).toString(), QStringLiteral("tracker"));
    QCOMPARE(answer.value(QStringLiteral("seeders")).toInt(), 10);
    const QJsonObject total = answer.value(QStringLiteral("total")).toObject();
    QCOMPARE(total.value(QStringLiteral("count")).toInt(), 6);
    QCOMPARE(total.value(QStringLiteral("bytes")).toInteger(), 644 * kGiB);
    QCOMPARE(total.value(QStringLiteral("onDisk")).toInteger(), 642 * kGiB);
    QVERIFY(answer.value(QStringLiteral("group")).isNull());
}

void TestAgentSpace::drivesSayWhatNoTorrentOwns()
{
    const QJsonArray drives = answerOf(library()).value(QStringLiteral("drives")).toArray();
    QCOMPARE(drives.size(), 2);
    const QJsonObject big = drives.at(0).toObject();
    QCOMPARE(big.value(QStringLiteral("root")).toString(), QStringLiteral("/mnt/big"));
    QCOMPARE(big.value(QStringLiteral("fileSystem")).toString(), QStringLiteral("ntfs3"));
    QCOMPARE(big.value(QStringLiteral("bytes")).toInteger(), 1000 * kGiB);
    QCOMPARE(big.value(QStringLiteral("free")).toInteger(), 100 * kGiB);
    QCOMPARE(big.value(QStringLiteral("used")).toInteger(), 900 * kGiB);
    QCOMPARE(big.value(QStringLiteral("torrents")).toInt(), 3);
    QCOMPARE(big.value(QStringLiteral("torrentBytes")).toInteger(), 600 * kGiB);
    QCOMPARE(big.value(QStringLiteral("notTorrents")).toInteger(), 300 * kGiB);
    // The SSD's 40 GiB used are all torrents': nothing else, and never below 0.
    const QJsonObject ssd = drives.at(1).toObject();
    QCOMPARE(ssd.value(QStringLiteral("torrentBytes")).toInteger(), 40 * kGiB);
    QCOMPARE(ssd.value(QStringLiteral("notTorrents")).toInteger(), 0);
}

void TestAgentSpace::sharedFilesCountOnce()
{
    // Two torrents seeding the same files (a cross-seed) take the drive's room once.
    Answers::SpaceInput input = library();
    Answers::SpaceTorrent twin = input.torrents.at(0);
    twin.hash = QStringLiteral("abab9999");
    twin.tracker = QStringLiteral("tracker.two");
    twin.contentPath = QStringLiteral("/mnt/big/films/same");
    input.torrents[0].contentPath = QStringLiteral("/mnt/big/films/same");
    input.torrents.append(twin);
    const QJsonObject big =
        answerOf(input).value(QStringLiteral("drives")).toArray().at(0).toObject();
    QCOMPARE(big.value(QStringLiteral("torrents")).toInt(), 4);
    QCOMPARE(big.value(QStringLiteral("torrentBytes")).toInteger(), 600 * kGiB);
}

void TestAgentSpace::groupsBiggestFirstWithTheirSplit()
{
    const QJsonArray groups = answerOf(library()).value(QStringLiteral("groups")).toArray();
    QCOMPARE(groups.size(), 3);
    QCOMPARE(groups.at(0).toObject().value("key").toString(), QStringLiteral("/mnt/big"));
    QCOMPARE(groups.at(1).toObject().value("key").toString(), QStringLiteral("/mnt/ssd"));
    QCOMPARE(groups.at(2).toObject().value("key").toString(), QStringLiteral("elsewhere"));

    const QJsonObject big = groups.at(0).toObject();
    QCOMPARE(big.value(QStringLiteral("count")).toInt(), 3);
    QCOMPARE(big.value(QStringLiteral("bytes")).toInteger(), 600 * kGiB);
    QCOMPARE(healthBytes(big, "wellSeeded"), 300 * kGiB);
    QCOMPARE(healthBytes(big, "thin"), 200 * kGiB);
    QCOMPARE(healthBytes(big, "alone"), 100 * kGiB);
    QCOMPARE(healthBytes(big, "unknown"), 0);
    QCOMPARE(healthBytes(big, "incomplete"), 0);
    QCOMPARE(healthBytes(big, "notCounted"), 0);
    // Every health is there, even at 0.
    QCOMPARE(big.value(QStringLiteral("health")).toObject().size(), 6);

    const QJsonArray then = big.value(QStringLiteral("then")).toArray();
    QCOMPARE(then.size(), 2);
    QCOMPARE(then.at(0).toObject().value("key").toString(), QStringLiteral("tracker.one"));
    QCOMPARE(then.at(0).toObject().value("bytes").toInteger(), 500 * kGiB);
    QCOMPARE(then.at(1).toObject().value("key").toString(), QStringLiteral("tracker.two"));

    const QJsonObject elsewhere = groups.at(2).toObject();
    QCOMPARE(healthBytes(elsewhere, "incomplete"), 4 * kGiB);
    QCOMPARE(elsewhere.value(QStringLiteral("onDisk")).toInteger(), 2 * kGiB);
}

void TestAgentSpace::byTrackerThenDrive()
{
    Answers::SpaceInput input = library();
    input.options = Answers::parseOptions(QStringLiteral("space"),
                                          QStringLiteral(R"({"by":"tracker","seeders":3})"))
                        .options;
    const QJsonObject answer = answerOf(input);
    QCOMPARE(answer.value(QStringLiteral("then")).toString(), QStringLiteral("drive"));
    const QJsonArray groups = answer.value(QStringLiteral("groups")).toArray();
    const QJsonObject one = groupNamed(groups, QStringLiteral("tracker.one"));
    QCOMPARE(one.value(QStringLiteral("count")).toInt(), 3);
    QCOMPARE(one.value(QStringLiteral("bytes")).toInteger(), 504 * kGiB);
    // With 3 seeders enough, the 3-seeder torrent is well seeded too.
    QCOMPARE(healthBytes(one, "wellSeeded"), 500 * kGiB);
    QCOMPARE(healthBytes(one, "incomplete"), 4 * kGiB);
    const QJsonArray drives = one.value(QStringLiteral("then")).toArray();
    QCOMPARE(drives.size(), 2);
    QCOMPARE(drives.at(0).toObject().value("key").toString(), QStringLiteral("/mnt/big"));
    QCOMPARE(drives.at(1).toObject().value("key").toString(), QStringLiteral("elsewhere"));
    QCOMPARE(groupNamed(groups, QStringLiteral("trackerless")).value("count").toInt(), 1);
}

void TestAgentSpace::thenNoneAndSameAsBy()
{
    for (const char *options : {R"({"then":"none"})", R"({"by":"drive","then":"drive"})"}) {
        Answers::SpaceInput input = library();
        input.options =
            Answers::parseOptions(QStringLiteral("space"), QString::fromLatin1(options)).options;
        const QJsonObject answer = answerOf(input);
        QCOMPARE(answer.value(QStringLiteral("then")).toString(), QStringLiteral("none"));
        for (const QJsonValue &group : answer.value(QStringLiteral("groups")).toArray())
            QVERIFY2(!group.toObject().contains(QStringLiteral("then")), options);
    }
}

void TestAgentSpace::noNamesWithoutGroup()
{
    const QByteArray raw = Answers::space(library());
    QVERIFY(!raw.contains("name-aaaa1111"));
    QVERIFY(!raw.contains("aaaa1111"));
}

void TestAgentSpace::groupListsItsTorrents()
{
    Answers::SpaceInput input = library();
    input.options = Answers::parseOptions(QStringLiteral("space"),
                                          QStringLiteral(R"({"group":"/mnt/big","top":2})"))
                        .options;
    const QJsonObject group = answerOf(input).value(QStringLiteral("group")).toObject();
    QCOMPARE(group.value(QStringLiteral("key")).toString(), QStringLiteral("/mnt/big"));
    QVERIFY(group.value(QStringLiteral("found")).toBool());
    QCOMPARE(group.value(QStringLiteral("more")).toInt(), 1);
    const QJsonArray torrents = group.value(QStringLiteral("torrents")).toArray();
    QCOMPARE(torrents.size(), 2);
    const QJsonObject first = torrents.at(0).toObject();
    QCOMPARE(first.value(QStringLiteral("hash")).toString(), QStringLiteral("aaaa1111"));
    QCOMPARE(first.value(QStringLiteral("name")).toString(), QStringLiteral("name-aaaa1111"));
    QCOMPARE(first.value(QStringLiteral("size")).toInteger(), 300 * kGiB);
    QCOMPARE(first.value(QStringLiteral("seeders")).toInt(), 40);
    QCOMPARE(first.value(QStringLiteral("health")).toString(), QStringLiteral("wellSeeded"));
    QCOMPARE(first.value(QStringLiteral("tracker")).toString(), QStringLiteral("tracker.one"));
    QCOMPARE(first.value(QStringLiteral("folder")).toString(), QStringLiteral("/mnt/big/films"));
    QCOMPARE(first.value(QStringLiteral("drive")).toString(), QStringLiteral("/mnt/big"));
    // C56 RF1: the server's content path; with none, folder/name.
    QCOMPARE(first.value(QStringLiteral("contentPath")).toString(),
             QStringLiteral("/mnt/big/films/name-aaaa1111"));
    QCOMPARE(torrents.at(1).toObject().value("hash").toString(), QStringLiteral("bbbb2222"));
}

void TestAgentSpace::zeroSeedersIsNotCountedWithAHint()
{
    // #317: two whole torrents their tracker counts 0 for, one private (most likely dropped by
    // it), one public (no count given); and one only they seed.
    Answers::SpaceInput input = library();
    input.torrents.append(
        torrent("gggg7777", "tracker.two", "/mnt/big", "/mnt/big/music", 50 * kGiB, 0));
    input.torrents.last().isPrivate = true;
    input.torrents.append(
        torrent("hhhh8888", "tracker.one", "/mnt/big", "/mnt/big/music", 20 * kGiB, 0));
    input.options.group = QStringLiteral("/mnt/big");
    const QJsonObject answer = answerOf(input);
    const QJsonObject big =
        groupNamed(answer.value(QStringLiteral("groups")).toArray(), QStringLiteral("/mnt/big"));
    QCOMPARE(healthBytes(big, "notCounted"), 70 * kGiB);
    QCOMPARE(healthBytes(big, "alone"), 100 * kGiB);

    QHash<QString, QJsonObject> rows;
    for (const QJsonValue &value :
         answer.value(QStringLiteral("group")).toObject().value("torrents").toArray())
        rows.insert(value.toObject().value("hash").toString(), value.toObject());
    QCOMPARE(rows.value("gggg7777").value("health").toString(), QStringLiteral("notCounted"));
    QCOMPARE(rows.value("gggg7777").value("hint").toString(), QStringLiteral("replaced?"));
    QCOMPARE(rows.value("hhhh8888").value("health").toString(), QStringLiteral("notCounted"));
    QCOMPARE(rows.value("hhhh8888").value("hint").toString(), QStringLiteral("no count"));
    QCOMPARE(rows.value("cccc3333").value("health").toString(), QStringLiteral("alone"));
    QVERIFY(rows.value("cccc3333").value("hint").isNull());
    QVERIFY(rows.value("aaaa1111").value("hint").isNull());

    Text::TextStyle style;
    style.width = 200;
    const QString text = Text::lines(answer, style);
    QVERIFY2(text.contains(QStringLiteral("not counted 70.0 GB")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("  name-gggg7777 50.0 GB · 0 seeders (replaced?) · ")),
             qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("  name-hhhh8888 20.0 GB · 0 seeders (no count) · ")),
             qPrintable(text));
}

void TestAgentSpace::unknownGroupIsFoundFalse()
{
    Answers::SpaceInput input = library();
    input.options.group = QStringLiteral("/mnt/none");
    const QJsonObject group = answerOf(input).value(QStringLiteral("group")).toObject();
    QVERIFY(!group.value(QStringLiteral("found")).toBool());
    QVERIFY(group.value(QStringLiteral("torrents")).toArray().isEmpty());
    QCOMPARE(group.value(QStringLiteral("more")).toInt(), 0);
}

void TestAgentSpace::infiniteRatioIsNull()
{
    Answers::SpaceInput input = library();
    input.torrents[0].ratio = std::numeric_limits<double>::infinity();
    input.torrents[1].ratio = 1.23456;
    input.options.group = QStringLiteral("/mnt/big");
    const QJsonArray torrents =
        answerOf(input).value(QStringLiteral("group")).toObject().value("torrents").toArray();
    QVERIFY(torrents.at(0).toObject().value(QStringLiteral("ratio")).isNull());
    QCOMPARE(torrents.at(1).toObject().value(QStringLiteral("ratio")).toDouble(), 1.235);
}

void TestAgentSpace::textLines()
{
    Answers::SpaceInput input = library();
    input.options.group = QStringLiteral("/mnt/ssd");
    Text::TextStyle style;
    style.width = 200;
    const QString text = Text::lines(answerOf(input), style);
    QVERIFY2(text.startsWith(QStringLiteral("home · ")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("well seeded: 10 or more seeders")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("/mnt/big (ntfs3) 900 GB used of 1000 GB, 100 GB free")),
             qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("by drive, then tracker:\n")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral(
                 "\n  tracker.one 500 GB in 2 torrents · well seeded 300 GB · thin 200 GB\n")),
             qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("/mnt/ssd, the biggest first:\n")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("  name-dddd4444 30.0 GB · 12 seeders · dddd4444\n")),
             qPrintable(text));
    QVERIFY2(
        text.contains(QStringLiteral("  name-eeee5555 10.0 GB · seeders unknown · eeee5555\n")),
        qPrintable(text));
    QVERIFY(text.endsWith(QLatin1Char('\n')));
    QVERIFY(!text.contains(QStringLiteral("\x1b[")));
}

QTEST_GUILESS_MAIN(TestAgentSpace)
#include "tst_agentspace.moc"
