// DECISIONS C50 GT3, GT8 (C45 V14 as amended): the gate's lines, their defaults, the decision
// per action and level, the section's round trip and `do --list` as data.

#include "core/AgentGate.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>
#include <QTimeZone>

using namespace omaseed::core;
using Decision = AgentGate::Decision;
using Kind = AgentGate::Kind;

class TestAgentGate : public QObject
{
    Q_OBJECT

private slots:
    void defaultsReadOnly();
    void kindsOfActions();
    void decidePerLevel_data();
    void decidePerLevel();
    void movesAndRemoveNeverAllow();
    void readsOffTurnsEveryActionOff();
    void unknownLevelIsTheDefault();
    void roundTrip();
    void listLinesAsTheyStand();
    void journalAndLastWords();
};

void TestAgentGate::defaultsReadOnly()
{
    const AgentGate gate;
    QVERIFY(gate.reads());
    QCOMPARE(gate.readsLevel(), QStringLiteral("on"));
    for (const Kind kind : {Kind::Fixes, Kind::Moves, Kind::Remove})
        QCOMPARE(gate.level(kind), QStringLiteral("off"));
    QCOMPARE(gate.decide(QStringLiteral("recheck")), Decision::Off);
    QCOMPARE(gate.decide(QStringLiteral("move")), Decision::Off);
    QCOMPARE(gate.decide(QStringLiteral("remove")), Decision::Off);
    // An empty section is the default too.
    QCOMPARE(AgentGate::fromJson({}), gate);
}

void TestAgentGate::kindsOfActions()
{
    for (const char *fix : {"retry",
                            "start-here",
                            "recheck",
                            "reannounce",
                            "pause",
                            "resume",
                            "dismiss",
                            "locate",
                            // C54 QD1, QD2
                            "stop",
                            "start",
                            "top",
                            "bottom",
                            "up",
                            "down"})
        QCOMPARE(AgentGate::kindOf(QString::fromLatin1(fix)), Kind::Fixes);
    QCOMPARE(AgentGate::kindOf(QStringLiteral("move")), Kind::Moves);
    QCOMPARE(AgentGate::kindOf(QStringLiteral("move-back")), Kind::Moves);
    QCOMPARE(AgentGate::kindOf(QStringLiteral("move-resume")), Kind::Moves); // C56 RF7
    QCOMPARE(AgentGate::kindOf(QStringLiteral("move-end")), Kind::Moves);
    QCOMPARE(AgentGate::kindOf(QStringLiteral("remove")), Kind::Remove);
    QCOMPARE(AgentGate::kindOf(QStringLiteral("delete")), Kind::Delete);     // C53 DF1
    QCOMPARE(AgentGate::kindOf(QStringLiteral("queueing")), Kind::Queueing); // C54 QD3
    for (const char *never : {"rename", "category", "tags", "add", "quit", "", "Recheck"})
        QCOMPARE(AgentGate::kindOf(QString::fromLatin1(never)), Kind::None);
    QCOMPARE(AgentGate::levelsOf(Kind::Fixes),
             (QStringList{QStringLiteral("off"), QStringLiteral("ask"), QStringLiteral("allow")}));
    QCOMPARE(AgentGate::levelsOf(Kind::Moves),
             (QStringList{QStringLiteral("off"), QStringLiteral("ask")}));
    QCOMPARE(AgentGate::levelsOf(Kind::Remove), AgentGate::levelsOf(Kind::Moves));
    QCOMPARE(AgentGate::levelsOf(Kind::Delete), AgentGate::levelsOf(Kind::Moves));   // C53 DF2
    QCOMPARE(AgentGate::levelsOf(Kind::Queueing), AgentGate::levelsOf(Kind::Moves)); // C54 QD3
    QCOMPARE(AgentGate::keyOf(Kind::Queueing), QStringLiteral("queueing"));
}

void TestAgentGate::decidePerLevel_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("level");
    QTest::addColumn<QString>("action");
    QTest::addColumn<int>("decision");
    QTest::newRow("fixes off") << "fixes" << "off" << "recheck" << int(Decision::Off);
    QTest::newRow("fixes ask") << "fixes" << "ask" << "locate" << int(Decision::Ask);
    QTest::newRow("fixes allow") << "fixes" << "allow" << "retry" << int(Decision::Allow);
    QTest::newRow("moves off") << "moves" << "off" << "move" << int(Decision::Off);
    QTest::newRow("moves ask") << "moves" << "ask" << "move-back" << int(Decision::Ask);
    QTest::newRow("remove off") << "remove" << "off" << "remove" << int(Decision::Off);
    QTest::newRow("remove ask") << "remove" << "ask" << "remove" << int(Decision::Ask);
    QTest::newRow("delete, fixes allow") << "fixes" << "allow" << "delete" << int(Decision::Off);
    QTest::newRow("delete ask") << "delete" << "ask" << "delete" << int(Decision::Ask);
    QTest::newRow("delete allow is ask") << "delete" << "allow" << "delete" << int(Decision::Ask);
    QTest::newRow("queueing off") << "queueing" << "off" << "queueing" << int(Decision::Off);
    QTest::newRow("queueing, fixes allow")
        << "fixes" << "allow" << "queueing" << int(Decision::Off);
    QTest::newRow("queueing allow is ask")
        << "queueing" << "allow" << "queueing" << int(Decision::Ask);
    QTest::newRow("rename, moves ask") << "moves" << "ask" << "rename" << int(Decision::Never);
}

void TestAgentGate::decidePerLevel()
{
    QFETCH(QString, kind);
    QFETCH(QString, level);
    QFETCH(QString, action);
    QFETCH(int, decision);
    const AgentGate gate = AgentGate::fromJson(QJsonObject{{kind, level}});
    QCOMPARE(int(gate.decide(action)), decision);
}

void TestAgentGate::movesAndRemoveNeverAllow()
{
    // C50 GT3: a hand-edited "allow" reads as ask; a setter asked for allow sets ask.
    const AgentGate edited = AgentGate::fromJson(
        QJsonObject{{QStringLiteral("moves"), "allow"}, {QStringLiteral("remove"), "allow"}});
    QCOMPARE(edited.level(Kind::Moves), QStringLiteral("ask"));
    QCOMPARE(edited.level(Kind::Remove), QStringLiteral("ask"));
    QCOMPARE(edited.decide(QStringLiteral("move")), Decision::Ask);
    QCOMPARE(edited.decide(QStringLiteral("remove")), Decision::Ask);
    AgentGate gate;
    QVERIFY(gate.setLevel(Kind::Moves, QStringLiteral("allow")));
    QCOMPARE(gate.level(Kind::Moves), QStringLiteral("ask"));
    QCOMPARE(gate.toJson().value(QStringLiteral("moves")).toString(), QStringLiteral("ask"));
    QVERIFY(!gate.setLevel(Kind::Moves, QStringLiteral("ask")));
    QVERIFY(!gate.setLevel(Kind::None, QStringLiteral("allow")));
}

void TestAgentGate::readsOffTurnsEveryActionOff()
{
    AgentGate gate = AgentGate::fromJson(QJsonObject{{QStringLiteral("fixes"), "allow"},
                                                     {QStringLiteral("moves"), "ask"},
                                                     {QStringLiteral("remove"), "ask"}});
    QVERIFY(gate.setReads(false));
    QVERIFY(!gate.setReads(false));
    QCOMPARE(gate.readsLevel(), QStringLiteral("off"));
    for (const char *action : {"recheck", "move", "remove"})
        QCOMPARE(gate.decide(QString::fromLatin1(action)), Decision::Off);
    // C50 GT8: the acting lines keep their level, greyed, for when reads are back on.
    QCOMPARE(gate.level(Kind::Fixes), QStringLiteral("allow"));
    QCOMPARE(gate.decide(QStringLiteral("rename")), Decision::Never);
    QVERIFY(gate.setReads(true));
    QCOMPARE(gate.decide(QStringLiteral("recheck")), Decision::Allow);
}

void TestAgentGate::unknownLevelIsTheDefault()
{
    const AgentGate gate = AgentGate::fromJson(QJsonObject{{QStringLiteral("reads"), "maybe"},
                                                           {QStringLiteral("fixes"), "always"},
                                                           {QStringLiteral("moves"), 3},
                                                           {QStringLiteral("remove"), "ASK"}});
    QVERIFY(gate.reads());
    QCOMPARE(gate.level(Kind::Fixes), QStringLiteral("off"));
    QCOMPARE(gate.level(Kind::Moves), QStringLiteral("off"));
    QCOMPARE(gate.level(Kind::Remove), QStringLiteral("off"));
    AgentGate set;
    QVERIFY(set.setLevel(Kind::Fixes, QStringLiteral("ask")));
    QVERIFY(set.setLevel(Kind::Fixes, QStringLiteral("whatever")));
    QCOMPARE(set.level(Kind::Fixes), QStringLiteral("off"));
}

void TestAgentGate::roundTrip()
{
    AgentGate gate;
    gate.setReads(false);
    gate.setLevel(Kind::Fixes, QStringLiteral("allow"));
    gate.setLevel(Kind::Remove, QStringLiteral("ask"));
    const QDateTime at(QDate(2026, 11, 21), QTime(15, 20), QTimeZone::UTC);
    gate.setLast(QStringLiteral("plan · 34 of 35 done"), at);
    const QJsonObject section = gate.toJson();
    QCOMPARE(section.value(QStringLiteral("reads")).toString(), QStringLiteral("off"));
    QCOMPARE(section.value(QStringLiteral("fixes")).toString(), QStringLiteral("allow"));
    QCOMPARE(section.value(QStringLiteral("moves")).toString(), QStringLiteral("off"));
    QCOMPARE(section.value(QStringLiteral("remove")).toString(), QStringLiteral("ask"));
    const QJsonObject last = section.value(QStringLiteral("last")).toObject();
    QCOMPARE(last.value(QStringLiteral("text")).toString(), QStringLiteral("plan · 34 of 35 done"));
    QCOMPARE(last.value(QStringLiteral("at")).toString(), QStringLiteral("2026-11-21T15:20:00Z"));
    const AgentGate back = AgentGate::fromJson(section);
    QCOMPARE(back.lastAt(), at);
    QCOMPARE(back, gate);
    QVERIFY(!AgentGate().toJson().contains(QStringLiteral("last")));
}

void TestAgentGate::listLinesAsTheyStand()
{
    AgentGate gate;
    gate.setLevel(Kind::Fixes, QStringLiteral("allow"));
    gate.setLevel(Kind::Moves, QStringLiteral("ask"));
    const QJsonArray lines = gate.listLines();
    QCOMPARE(lines.size(), 6);
    const QStringList kinds{QStringLiteral("reads"),
                            QStringLiteral("fixes"),
                            QStringLiteral("moves"),
                            QStringLiteral("remove"),
                            QStringLiteral("delete"),
                            QStringLiteral("queueing")};
    const QStringList levels{QStringLiteral("on"),
                             QStringLiteral("allow"),
                             QStringLiteral("ask"),
                             QStringLiteral("off"),
                             QStringLiteral("off"),
                             QStringLiteral("off")};
    for (int i = 0; i < 6; ++i) {
        const QJsonObject line = lines.at(i).toObject();
        QCOMPARE(line.value(QStringLiteral("kind")).toString(), kinds.at(i));
        QCOMPARE(line.value(QStringLiteral("level")).toString(), levels.at(i));
    }
    QCOMPARE(lines.at(1).toObject().value(QStringLiteral("actions")).toArray().size(),
             14); // C54: stop, start, top, bottom, up, down
    QCOMPARE(lines.at(2).toObject().value(QStringLiteral("levels")).toArray().size(), 2);
    QVERIFY(!AgentGate::neverActions().contains(QStringLiteral("delete"))); // C53
    QVERIFY(AgentGate::neverActions().contains(QStringLiteral("rename")));
}

// C45 V18 (board 62 §5): the journal's line and the row's last line.
void TestAgentGate::journalAndLastWords()
{
    AgentOrigin origin;
    origin.pid = 48213;
    QCOMPARE(AgentGate::journalLine(QStringLiteral("recheck"),
                                    QStringLiteral("Arcade Set 01"),
                                    QStringLiteral("allowed in Settings"),
                                    origin),
             QStringLiteral("agent: recheck on Arcade Set 01, allowed in Settings (pid 48213)"));
    origin.caller = QStringLiteral("claude");
    QCOMPARE(AgentGate::journalLine(QStringLiteral("recheck"),
                                    QStringLiteral("1 torrent"),
                                    QStringLiteral("allowed in the window"),
                                    origin),
             QStringLiteral("agent: recheck on 1 torrent, allowed in the window (claude, pid "
                            "48213)"));
    QCOMPARE(AgentGate::journalLine(
                 QStringLiteral("delete"), QString(), QStringLiteral("never"), AgentOrigin()),
             QStringLiteral("agent: delete, never"));

    QCOMPARE(AgentGate::lastLine(QStringLiteral("recheck"), QStringLiteral("Arcade Set 01"), {}),
             QStringLiteral("recheck · Arcade Set 01"));
    QCOMPARE(AgentGate::lastLine(QStringLiteral("recheck"),
                                 QStringLiteral("3 torrents"),
                                 QStringLiteral("1 didn't")),
             QStringLiteral("recheck · 3 torrents · 1 didn't"));
    const QDateTime now = QDateTime::currentDateTime();
    QCOMPARE(AgentGate::lastShown(QStringLiteral("recheck · 3 torrents"), now),
             QStringLiteral("last: recheck · 3 torrents · today %1")
                 .arg(now.toString(QStringLiteral("HH:mm"))));
    QCOMPARE(AgentGate::lastShown(QString(), now), QString());
}

QTEST_GUILESS_MAIN(TestAgentGate)
#include "tst_agentgate.moc"
