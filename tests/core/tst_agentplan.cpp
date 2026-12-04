// #296 (DECISIONS C50 GT4): an agent's plan read and checked for its shape before the app
// checks each line: what is usage, a word do never runs kept for the app to refuse, a line's
// options, the ask's groups by action and folder, and the plan's last line.

#include "core/AgentPlan.hpp"
#include "core/Format.hpp"

#include <QJsonDocument>
#include <QTest>

namespace AgentPlan = omaseed::core::AgentPlan;

class TestAgentPlan : public QObject
{
    Q_OBJECT

private slots:
    void reads();
    void usage_data();
    void usage();
    void neverWordIsALine();
    void options();
    void keepSource();
    void copiesLine();
    void groupsByActionAndFolder();
    void outcomeWords();
};

void TestAgentPlan::reads()
{
    const AgentPlan::Plan plan = AgentPlan::parse(QStringLiteral(R"({
        "v": 1, "server": "attic", "lines": [
        {"action": "recheck", "torrents": ["3F9A1C0E", "a20c55d1", "3f9a1c0e"]},
        {"action": "locate", "torrents": ["71ad02bc"], "to": "/data/shelf-b"},
        {"action": "move-back", "move": "0a1b2c3d"},
        {"action": "pause"}]})"));
    QVERIFY2(plan.usage.isEmpty(), qPrintable(plan.usage));
    QCOMPARE(plan.server, QStringLiteral("attic"));
    QCOMPARE(plan.lines.size(), 4);
    // Lower-cased, a repeat dropped.
    QCOMPARE(plan.lines.at(0).torrents, (QStringList{"3f9a1c0e", "a20c55d1"}));
    QCOMPARE(plan.lines.at(1).to, QStringLiteral("/data/shelf-b"));
    QCOMPARE(plan.lines.at(2).move, QStringLiteral("0a1b2c3d"));
    QVERIFY(plan.lines.at(3).torrents.isEmpty());
    // No v and no server: still a plan.
    QVERIFY(AgentPlan::parse(
                QStringLiteral(R"({"lines":[{"action":"retry","torrents":["3f9a1c0e"]}]})"))
                .usage.isEmpty());
}

void TestAgentPlan::usage_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QString>("words");

    QTest::newRow("not JSON") << "recheck 3f9a1c0e" << "takes a JSON plan";
    QTest::newRow("a list") << R"([{"action":"recheck"}])" << "takes a JSON plan";
    QTest::newRow("no lines") << R"({"v":1})" << "takes a JSON plan";
    QTest::newRow("empty lines") << R"({"lines":[]})" << "takes a JSON plan";
    QTest::newRow("v 2") << R"({"v":2,"lines":[{"action":"pause"}]})" << "version 1";
    QTest::newRow("other key") << R"({"lines":[{"action":"pause"}],"force":true})"
                               << "a plan doesn't take \"force\"";
    QTest::newRow("line not object") << R"({"lines":["recheck"]})" << "line 1: a line is an object";
    QTest::newRow("no action") << R"({"lines":[{"torrents":["3f9a1c0e"]}]})"
                               << "line 1: a line names its action";
    QTest::newRow("unknown action")
        << R"({"lines":[{"action":"pause"},{"action":"rechek","torrents":["3f9a1c0e"]}]})"
        << "line 2: do doesn't take \"rechek\"";
    QTest::newRow("short prefix") << R"({"lines":[{"action":"recheck","torrents":["3f9a1c"]}]})"
                                  << "line 1: “3f9a1c” isn't a torrent's hash";
    QTest::newRow("a name") << R"({"lines":[{"action":"recheck","torrents":["Big Buck Bunny"]}]})"
                            << "isn't a torrent's hash";
    QTest::newRow("no torrents") << R"({"lines":[{"action":"recheck"}]})"
                                 << "line 1: recheck takes its torrents' hashes";
    QTest::newRow("locate without to")
        << R"({"lines":[{"action":"locate","torrents":["3f9a1c0e"]}]})" << "locate takes \"to\"";
    QTest::newRow("to on recheck")
        << R"({"lines":[{"action":"recheck","torrents":["3f9a1c0e"],"to":"/x"}]})"
        << "recheck takes no \"to\"";
    QTest::newRow("pause with torrents")
        << R"({"lines":[{"action":"pause","torrents":["3f9a1c0e"]}]})" << "pause takes no torrents";
    QTest::newRow("move-back without move") << R"({"lines":[{"action":"move-back"}]})"
                                            << "move-back takes \"move\"";
    // C56 RF7: the running move's choices answer alone.
    QTest::newRow("move-end in a plan") << R"({"lines":[{"action":"move-end","move":"j-t5abcd"}]})"
                                        << "move-end is not a plan's line";
    QTest::newRow("delete-files key")
        << R"({"lines":[{"action":"remove","torrents":["3f9a1c0e"],"deleteFiles":true}]})"
        << "a line doesn't take \"deleteFiles\"";
}

void TestAgentPlan::usage()
{
    QFETCH(QString, text);
    QFETCH(QString, words);
    const AgentPlan::Plan plan = AgentPlan::parse(text);
    QVERIFY2(plan.usage.contains(words), qPrintable(plan.usage));
    QVERIFY(plan.usage.startsWith(QStringLiteral("omaseed: do --plan")));
}

// C45 V14: a word do never runs is the app's to refuse (never, exit 5), not malformed.
void TestAgentPlan::neverWordIsALine()
{
    const AgentPlan::Plan plan = AgentPlan::parse(
        QStringLiteral(R"({"lines":[{"action":"delete","torrents":["3f9a1c0e"]}]})"));
    QVERIFY2(plan.usage.isEmpty(), qPrintable(plan.usage));
    QCOMPARE(plan.lines.constFirst().action, QStringLiteral("delete"));
}

void TestAgentPlan::options()
{
    AgentPlan::Line line;
    line.action = QStringLiteral("locate");
    line.torrents = {QStringLiteral("3f9a1c0e")};
    line.to = QStringLiteral("/data/b");
    QCOMPARE(
        AgentPlan::options(line, QStringLiteral("attic"), true),
        QJsonDocument::fromJson(
            R"({"action":"locate","torrents":["3f9a1c0e"],"to":"/data/b","server":"attic","dryRun":true})")
            .object());
    AgentPlan::Line back;
    back.action = QStringLiteral("move-back");
    back.move = QStringLiteral("0a1b2c3d");
    QCOMPARE(AgentPlan::options(back, QString(), false),
             QJsonDocument::fromJson(R"({"action":"move-back","move":"0a1b2c3d"})").object());
}

// DECISIONS C61 FT4: a move line's "keepSource" keeps the source copy of each copy already
// there it uses; only a move takes it, and only true or false.
void TestAgentPlan::keepSource()
{
    const AgentPlan::Plan plan = AgentPlan::parse(QStringLiteral(R"({"lines": [
        {"action": "move", "torrents": ["71ad02bc"], "to": "/mnt/b", "keepSource": true},
        {"action": "move", "torrents": ["5b17d3f0"], "to": "/mnt/b", "keepSource": false},
        {"action": "move", "torrents": ["e50f9a13"], "to": "/mnt/b"}]})"));
    QVERIFY2(plan.usage.isEmpty(), qPrintable(plan.usage));
    QVERIFY(plan.lines.at(0).keepSource);
    QVERIFY(!plan.lines.at(1).keepSource);
    QVERIFY(!plan.lines.at(2).keepSource);
    QCOMPARE(AgentPlan::options(plan.lines.at(0), QString(), false),
             QJsonDocument::fromJson(
                 R"({"action":"move","torrents":["71ad02bc"],"to":"/mnt/b","keepSource":true})")
                 .object());
    // false is the default and goes unsaid.
    QVERIFY(!AgentPlan::options(plan.lines.at(1), QString(), false)
                 .contains(QLatin1String("keepSource")));

    const QString onLocate = AgentPlan::parse(QStringLiteral(R"({"lines": [
        {"action": "locate", "torrents": ["71ad02bc"], "to": "/mnt/b", "keepSource": true}]})"))
                                 .usage;
    QVERIFY2(onLocate.contains(QStringLiteral("line 1: locate takes no \"keepSource\"")),
             qPrintable(onLocate));
    const QString notBool = AgentPlan::parse(QStringLiteral(R"({"lines": [
        {"action": "move", "torrents": ["71ad02bc"], "to": "/mnt/b", "keepSource": "yes"}]})"))
                                .usage;
    QVERIFY2(notBool.contains(QStringLiteral("keepSource is true or false")), qPrintable(notBool));
}

// DECISIONS C61 FT7 (board 72 §6): the plan window's copies group, summed once.
void TestAgentPlan::copiesLine()
{
    const auto copy = [](const QString &from,
                         int files,
                         qint64 bytes,
                         bool deletes,
                         int keeps,
                         const QStringList &sharedWith) {
        QJsonArray kept;
        for (int i = 0; i < keeps; ++i)
            kept.append(QJsonObject{{QStringLiteral("path"), QStringLiteral("k%1").arg(i)},
                                    {QStringLiteral("size"), 1}});
        return QJsonObject{{QStringLiteral("from"), from},
                           {QStringLiteral("files"), files},
                           {QStringLiteral("bytes"), bytes},
                           {QStringLiteral("deletes"),
                            QJsonObject{{QStringLiteral("files"), deletes ? files : 0},
                                        {QStringLiteral("bytes"), deletes ? bytes : 0}}},
                           {QStringLiteral("keeps"), kept},
                           {QStringLiteral("sharedWith"), QJsonArray::fromStringList(sharedWith)}};
    };
    const QString from = QStringLiteral("/mnt/media/Archive");
    constexpr qint64 kGB = 1024LL * 1024 * 1024;
    QCOMPARE(AgentPlan::copiesLine({}), QString());
    QCOMPARE(AgentPlan::copiesLine({copy(from, 12, 3 * kGB, true, 2, {})}),
             QStringLiteral("Points it at the copy there and rechecks it, then deletes its 12 "
                            "files (3.00 GB) from /mnt/media/Archive once it checks. Files no "
                            "torrent owns stay (2)."));
    // The board's group: some keep their source for a sharer outside the move.
    QJsonArray many;
    for (int i = 0; i < 1100; ++i)
        many.append(copy(from, 1, kGB, true, i < 31 ? 1 : 0, {}));
    many.append(copy(from, 4, 0, false, 0, {QStringLiteral("Night Market")}));
    many.append(copy(from, 4, 0, false, 0, {QStringLiteral("Night Market")}));
    QCOMPARE(AgentPlan::copiesLine(many),
             QStringLiteral("Points 1 102 torrents at the copies there, rechecks each, then "
                            "deletes 1 100 files (%1) from /mnt/media/Archive, each once it "
                            "checks. Files no torrent owns stay (31). 2 share their files with "
                            "torrents that stay: their copies stay.")
                 .arg(omaseed::core::Format::size(1100 * kGB)));
    // keepSource: nothing deleted, said; two source folders.
    QCOMPARE(AgentPlan::copiesLine({copy(from, 1, kGB, false, 0, {}),
                                    copy(QStringLiteral("/b"), 2, kGB, false, 0, {})}),
             QStringLiteral("Points 2 torrents at the copies there, rechecks each. Their copies "
                            "where they were stay (keepSource)."));
    QCOMPARE(AgentPlan::copiesLine({copy(from, 1, kGB, true, 0, {}),
                                    copy(QStringLiteral("/b"), 2, kGB, true, 0, {})}),
             QStringLiteral("Points 2 torrents at the copies there, rechecks each, then deletes "
                            "their 3 files (%1) from where they were, each once it checks.")
                 .arg(omaseed::core::Format::size(2 * kGB)));
}

// GT4: asking lines by action and folder; allowed ones by action alone.
void TestAgentPlan::groupsByActionAndFolder()
{
    const AgentPlan::Plan plan = AgentPlan::parse(QStringLiteral(R"({"lines":[
        {"action":"recheck","torrents":["00000001"]},
        {"action":"locate","torrents":["00000002"],"to":"/a"},
        {"action":"locate","torrents":["00000003"],"to":"/b"},
        {"action":"move","torrents":["00000004"],"to":"/m"},
        {"action":"recheck","torrents":["00000005"]},
        {"action":"move","torrents":["00000006"],"to":"/n"},
        {"action":"move","torrents":["00000007"],"to":"/m"},
        {"action":"remove","torrents":["00000008"]}]})"));
    QVERIFY(plan.usage.isEmpty());
    const QList<bool> asks{false, false, false, true, false, true, true, true};
    const QList<AgentPlan::Group> groups = AgentPlan::groups(plan.lines, asks);
    QCOMPARE(groups.size(), 5);
    QCOMPARE(groups.at(0).action, QStringLiteral("recheck"));
    QCOMPARE(groups.at(0).lines, (QList<int>{0, 4}));
    QVERIFY(!groups.at(0).asks);
    QCOMPARE(groups.at(1).action, QStringLiteral("locate"));
    QCOMPARE(groups.at(1).lines, (QList<int>{1, 2})); // two folders, one allowed group
    QCOMPARE(groups.at(2).to, QStringLiteral("/m"));
    QCOMPARE(groups.at(2).lines, (QList<int>{3, 6}));
    QVERIFY(groups.at(2).asks);
    QCOMPARE(groups.at(3).to, QStringLiteral("/n"));
    QCOMPARE(groups.at(4).action, QStringLiteral("remove"));
}

void TestAgentPlan::outcomeWords()
{
    QCOMPARE(AgentPlan::outcome(34, 35), QStringLiteral("Done: 34 of 35 · by an agent"));
    // #304: the rechecks a plan's locates started are said as such.
    QCOMPARE(AgentPlan::outcome(27, 27, 18),
             QStringLiteral("Done: 27 of 27 · 18 rechecking · by an agent"));
    QCOMPARE(AgentPlan::doneLine(27, 27, 18), QStringLiteral("Done: 27 of 27 · 18 rechecking"));
    // C56 RF5 (#341): a torrent a move left out at its turn is said, and isn't done.
    QCOMPARE(AgentPlan::outcome(821, 822, 0, 1),
             QStringLiteral("Done: 821 of 822 · 1 left out · by an agent"));
    QCOMPARE(AgentPlan::doneLine(821, 822, 3, 1),
             QStringLiteral("Done: 821 of 822 · 1 left out · 3 rechecking"));
    QCOMPARE(AgentPlan::actionTitle(QStringLiteral("move-back")), QStringLiteral("Move back"));
    QCOMPARE(AgentPlan::actionTitle(QStringLiteral("recheck")), QStringLiteral("Recheck"));
}

QTEST_GUILESS_MAIN(TestAgentPlan)
#include "tst_agentplan.moc"
