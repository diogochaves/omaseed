// DECISIONS C45 V8, V9, V12 (#163): status's and errors' JSON as a person reads it, docs/62 §4's
// mock line for line; the parts that are 0 left out, the unreachable server's retry, colour only
// when asked, and the free text wrapped at the width.

#include "core/AgentAnswers.hpp"
#include "core/AgentGate.hpp"
#include "core/AgentText.hpp"

#include <QJsonArray>

#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

namespace Answers = omaseed::core::AgentAnswers;
namespace Text = omaseed::core::AgentText;

namespace {

/// "today" for every case: 12 Nov 2026, 14:05:40 here.
const QDateTime kNow(QDate(2026, 11, 12), QTime(14, 5, 40));

Answers::StatusInput attic()
{
    Answers::StatusInput input;
    input.at = kNow;
    input.omaseed = QStringLiteral("0.14.0");
    input.server.id = QStringLiteral("{0b9e}");
    input.server.name = QStringLiteral("attic");
    input.server.engine = QStringLiteral("qbittorrent");
    input.server.version = QStringLiteral("5.3.0");
    input.server.address = QStringLiteral("192.168.1.20:8080");
    input.server.reachable = true;
    input.server.connection = QStringLiteral("connected");
    input.down = 4415221;
    input.up = 831488;
    input.all = 142;
    input.needsYou = 2;
    input.arriving = 6;
    input.landedToday = 3;
    input.givingBack = 118;
    input.resting = 13;
    input.movesRunning = 1;
    input.moveNow =
        Answers::MoveNow{QStringLiteral("games"), QStringLiteral("/mnt/fast/games"), 5, 12};
    Answers::ListedServer current;
    current.id = input.server.id;
    current.name = QStringLiteral("attic");
    current.engine = QStringLiteral("qbittorrent");
    current.current = true;
    current.state = QStringLiteral("ok");
    current.count = 142;
    current.seen = QDateTime(QDate(2026, 11, 12), QTime(14, 1));
    Answers::ListedServer seedbox;
    seedbox.id = QStringLiteral("{77c1}");
    seedbox.name = QStringLiteral("seedbox");
    seedbox.engine = QStringLiteral("transmission");
    seedbox.state = QStringLiteral("ok");
    seedbox.count = 38;
    seedbox.seen = QDateTime(QDate(2026, 11, 11), QTime(21, 10, 2));
    input.servers = {current, seedbox};
    return input;
}

/// The lines, made from the JSON as the CLI makes them.
QString lines(const Answers::StatusInput &input, bool colour = false, int width = 80)
{
    const QJsonObject answer = QJsonDocument::fromJson(Answers::status(input)).object();
    return Text::lines(answer, Text::TextStyle{colour, width, kNow});
}

/// docs/62 V9's mock: the error and the failure, one dismissed.
Answers::ErrorsInput board()
{
    Answers::ErrorsInput input;
    input.at = kNow;
    input.omaseed = QStringLiteral("0.14.0");
    input.server = attic().server;
    Answers::ErrorTorrent lantern;
    lantern.hash = QStringLiteral("3f9a1c0e00000000000000000000000000000000");
    lantern.name = QStringLiteral("Lantern Festival Field Recordings");
    lantern.problem = true;
    lantern.problemCause = QStringLiteral("noAccess");
    lantern.fact = QStringLiteral("no access");
    lantern.sentence =
        QStringLiteral("qBittorrent can't write to /data/music/Lantern Festival Field Recordings.");
    lantern.fixWords = QStringLiteral("move…");
    lantern.fixAction = QStringLiteral("problem:location");
    lantern.since = QDateTime(QDate(2026, 11, 12), QTime(14, 3, 11));
    lantern.phase = omaseed::core::TorrentPhase::Stopped;
    lantern.log = {{4120,
                    lantern.since,
                    8,
                    QStringLiteral("File error alert. Torrent: \"Lantern Festival Field "
                                   "Recordings\". … Reason: \"Permission denied\"")}};
    Answers::ErrorTorrent arcade;
    arcade.hash = QStringLiteral("8be2d41700000000000000000000000000000000");
    arcade.name = QStringLiteral("Arcade Set 01");
    arcade.failureLine = QStringLiteral("Failed to move torrent.");
    arcade.fact = QStringLiteral("didn't move");
    arcade.sentence =
        QStringLiteral("The move to /mnt/fast/games stopped: no space left on the drive.");
    arcade.fixWords = QStringLiteral("retry");
    arcade.fixAction = QStringLiteral("failure:start");
    arcade.since = QDateTime(QDate(2026, 11, 11), QTime(21, 10, 40));
    arcade.phase = omaseed::core::TorrentPhase::Seeding;
    input.torrents = {lantern, arcade};
    input.dismissed = 1;
    return input;
}

QString lines(const Answers::ErrorsInput &input, bool colour = false, int width = 80)
{
    const QJsonObject answer = QJsonDocument::fromJson(Answers::errors(input)).object();
    return Text::lines(answer, Text::TextStyle{colour, width, kNow});
}

/// docs/62 V10's mock: the last 3 of 61 warnings and worse, the log from its start.
Answers::LogInput logBoard()
{
    Answers::LogInput input;
    input.at = kNow;
    input.omaseed = QStringLiteral("0.14.0");
    input.server = attic().server;
    input.options = Answers::parseOptions(QStringLiteral("log"), QString()).options;
    input.options.lines = 3;
    const QDateTime start(QDate(2026, 11, 11), QTime(9, 2, 13));
    for (int id = 0; id < 58; ++id)
        input.log.append({id, start.addSecs(60 * id), 4, QStringLiteral("Line %1").arg(id)});
    input.log.append({4097,
                      QDateTime(QDate(2026, 11, 12), QTime(13, 58, 40)),
                      4,
                      QStringLiteral("Failed to move torrent. Torrent: \"Arcade Set 01\". "
                                     "Destination: \"/mnt/fast/games\". Reason: \"No space left "
                                     "on device\"")});
    input.log.append({4110,
                      QDateTime(QDate(2026, 11, 12), QTime(14, 1, 2)),
                      4,
                      QStringLiteral("UPnP/NAT-PMP: Port mapping failure. Message: …")});
    input.log.append({4120,
                      QDateTime(QDate(2026, 11, 12), QTime(14, 3, 11)),
                      8,
                      QStringLiteral("File error alert. Torrent: \"Lantern Festival Field "
                                     "Recordings\". … Reason: \"Permission denied\"")});
    return input;
}

QString lines(const Answers::LogInput &input, bool colour = false, int width = 80)
{
    const QJsonObject answer = QJsonDocument::fromJson(Answers::log(input)).object();
    return Text::lines(answer, Text::TextStyle{colour, width, kNow});
}

/// docs/62 V11's mock: games running, two landed of five kept.
Answers::MovesInput movesBoard()
{
    Answers::MovesInput input;
    input.at = kNow;
    input.omaseed = QStringLiteral("0.14.0");
    input.server = attic().server;
    Answers::RunningMove games;
    games.id = QStringLiteral("j-t5c1d9");
    games.kind = QStringLiteral("folder");
    games.title = QStringLiteral("games");
    games.to = QStringLiteral("/mnt/fast/games");
    games.started = QDateTime(QDate(2026, 11, 12), QTime(13, 40, 5));
    games.state = QStringLiteral("running");
    games.of = 12;
    games.there = 5;
    games.bytesOf = qint64(48) << 30;
    games.bytesThere = qint64(20) << 30;
    games.nowHash = QStringLiteral("c41e09aa");
    games.nowName = QStringLiteral("Arcade Set 02");
    input.running = {games};
    Answers::LandedMove music;
    music.id = QStringLiteral("09ae4c1b-77d2-4e0a-9b1e-5f3c2a8d6e10");
    music.kind = QStringLiteral("selection");
    music.title = QStringLiteral("3 torrents");
    music.to = QStringLiteral("/data/music");
    music.finished = QDateTime(QDate(2026, 11, 12), QTime(12, 10, 19));
    music.back = Answers::MoveBack{3, 0, 0, 0, {}};
    Answers::LandedMove night;
    night.id = QStringLiteral("07f1d2e3-1a4b-4c5d-8e6f-90a1b2c3d4e5");
    night.kind = QStringLiteral("selection");
    night.title = QStringLiteral("Night Market Field Recordings");
    night.to = QStringLiteral("/data/archive");
    night.finished = QDateTime(QDate(2026, 11, 11), QTime(21, 10, 2));
    night.back = Answers::MoveBack{0, 1, 0, 0, {{QStringLiteral("m-09ae"), music.finished}}};
    input.landed = {music, night};
    input.kept = 5;
    return input;
}

QString lines(const Answers::MovesInput &input, bool colour = false, int width = 80)
{
    const QJsonObject answer = QJsonDocument::fromJson(Answers::moves(input)).object();
    return Text::lines(answer, Text::TextStyle{colour, width, kNow});
}

} // namespace

class TestAgentText : public QObject
{
    Q_OBJECT

private slots:
    void statusLinesAsTheBoard();
    void zeroPartsLeftOut();
    void slowSaysTheDriveAndTheWayOut();
    void unreachableSaysRetry();
    void noColourWhenOff();
    void wrapsAtWidth();
    void errorsAsTheBoard();
    void nothingNeedsYou();
    void dismissedLine();
    void logAsTheBoard();
    void movesAsTheBoard();
    void movesSayACopyUsed();
    void pausedSaysTheBand();
    void doAnswerSaysTheOutcome();
    void doAnswerSaysWhatFailed();
    void doAnswerSaysLocatesFind();
    void doListSaysTheLines();
    void doDryRunSaysWhatWould();
    void doPlanSaysEachLine();
};

void TestAgentText::statusLinesAsTheBoard()
{
    QCOMPARE(lines(attic()),
             QStringLiteral("attic · qBittorrent 5.3.0 · connected · window hidden\n"
                            "  ↓ 4.21 MB/s   ↑ 812 KB/s   alternative limits off\n"
                            "  142 torrents: 2 need you · 6 arriving · 3 landed today\n"
                            "                118 giving back · 13 resting\n"
                            "  1 move running: games → /mnt/fast/games, 5 of 12 there\n"
                            "  also seedbox · Transmission · 38 torrents, seen yesterday 21:10\n"
                            "omaseed errors says what needs you.\n"));

    // The limits' pick, a held pause, a window shown, a server down when last tried.
    Answers::StatusInput input = attic();
    input.windowShown = true;
    input.altPick = QStringLiteral("turtle");
    input.paused = 12;
    input.servers[1].state = QStringLiteral("down");
    const QString text = lines(input);
    QVERIFY2(text.startsWith(QStringLiteral("attic · qBittorrent 5.3.0 · connected\n")),
             qPrintable(text));
    QVERIFY(text.contains(QStringLiteral("   alternative limits on (turtle)\n")));
    QVERIFY(text.contains(
        QStringLiteral("  12 paused by Pause Torrents: Resume Torrents starts them again\n")));
    QVERIFY2(text.contains(QStringLiteral(
                 "  also seedbox · Transmission · unreachable when last tried, yesterday 21:10\n")),
             qPrintable(text));
}

// C60 BZ8 (board 71 §6): one yellow "Slow: …" line, wrapped, and a "Way out: …" naming
// do queueing and do stop; nothing when no drive is saturated.
void TestAgentText::slowSaysTheDriveAndTheWayOut()
{
    Answers::StatusInput input = attic();
    input.servers.removeLast();
    input.movesRunning = 0;
    input.moveNow.reset();
    QVERIFY(!lines(input).contains(QStringLiteral("Slow")));

    input.queueing = Answers::QueueingNow{false, 3, 3, 5, false};
    Answers::WhySlowNow why;
    why.folder = QStringLiteral("/data/archive");
    why.busy = 98;
    why.sentence = QStringLiteral("/data/archive is 98 % busy: 312 downloading at once, 1 "
                                  "rechecking (412 GB); queueing is off.");
    why.torrents = {312, 1, 0, 41};
    // BZ8 b.: the hashes are --json's; plain status names the do, never them.
    why.ways = {{QStringLiteral("queueing"), 15, {}},
                {QStringLiteral("stop-downloads"),
                 312,
                 {QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")}}};
    input.whySlow = why;
    QString text = lines(input);
    QVERIFY(!text.contains(QStringLiteral("aaaaaaaa")));
    QVERIFY2(text.endsWith(
                 QStringLiteral("  Slow: /data/archive is 98 % busy: 312 downloading at once, 1 "
                                "rechecking (412\n"
                                "    GB); queueing is off.\n"
                                "  Way out: queueing on with a few active (do queueing on "
                                "--downloads 15), or\n"
                                "    stop the downloads there until the recheck ends (do stop).\n"
                                "omaseed errors says what needs you.\n")),
             qPrintable(text));
    // Yellow: the Slow line, all of it.
    QVERIFY(lines(input, true).contains(QStringLiteral("  \x1b[33mSlow: /data/archive")));

    // Queueing on with too many at once; no check: stop some.
    input.queueing->on = true;
    input.whySlow->torrents.checking = 0;
    text = lines(input);
    QVERIFY2(
        text.contains(QStringLiteral(
            "  Way out: fewer active at once (do queueing on --downloads 15), or stop some of\n"
            "    the downloads there (do stop).\n")),
        qPrintable(text));

    // Transmission verifies; only the stop way (few downloads there).
    input.server.engine = QStringLiteral("transmission");
    input.whySlow->torrents.checking = 1;
    input.whySlow->ways = {{QStringLiteral("stop-downloads"), 4, {}}};
    QVERIFY2(lines(input).contains(QStringLiteral(
                 "  Way out: stop the downloads there until the verify ends (do stop).\n")),
             qPrintable(lines(input)));
    // Only a check there: it eases.
    input.whySlow->ways.clear();
    QVERIFY(lines(input).contains(QStringLiteral("  Way out: it eases when the verify ends.\n")));
    // Something else on this machine (C60 BZ8 b., ruled): the card's words, wait or find what
    // writes there; no do to name, even with a stop way and its hashes in --json.
    input.whySlow->somethingElse = true;
    input.whySlow->ways = {{QStringLiteral("stop-downloads"),
                            4,
                            {QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")}}};
    text = lines(input);
    QVERIFY2(text.contains(QStringLiteral(
                 "  Way out: omaseed's torrents use little of it; something else on this machine\n"
                 "    is busy there.\n")),
             qPrintable(text));
    QVERIFY(!text.contains(QStringLiteral("(do ")));
    QVERIFY(!text.contains(QStringLiteral("aaaaaaaa")));
}

void TestAgentText::zeroPartsLeftOut()
{
    Answers::StatusInput input = attic();
    input.all = 1;
    input.needsYou = 0;
    input.arriving = 1;
    input.landedToday = 0;
    input.givingBack = 0;
    input.resting = 0;
    input.movesRunning = 0;
    input.moveNow.reset();
    input.servers.removeLast();
    QCOMPARE(lines(input),
             QStringLiteral("attic · qBittorrent 5.3.0 · connected · window hidden\n"
                            "  ↓ 4.21 MB/s   ↑ 812 KB/s   alternative limits off\n"
                            "  1 torrent: 1 arriving\n"));
    // Only the calm ones: on the first line, no pointer at errors.
    input.arriving = 0;
    input.givingBack = 1;
    QVERIFY(lines(input).endsWith(QStringLiteral("  1 torrent: 1 giving back\n")));
    input.givingBack = 0;
    input.all = 0;
    QVERIFY(lines(input).endsWith(QStringLiteral("  0 torrents\n")));
    input.needsYou = 1;
    input.all = 1;
    QVERIFY(lines(input).contains(QStringLiteral("  1 torrent: 1 needs you\n")));
}

void TestAgentText::unreachableSaysRetry()
{
    Answers::StatusInput input = attic();
    input.server.reachable = false;
    input.server.connection = QStringLiteral("disconnected");
    input.server.version.clear();
    input.server.problem = Answers::Problem{
        QStringLiteral("attic is unreachable"),
        QStringLiteral("Connection refused at 192.168.1.20:8080. Is qBittorrent running?"),
        12};
    input.servers[0].state = QStringLiteral("down");
    input.servers[0].count = 142;
    input.windowShown = true;
    input.movesRunning = 0;
    input.moveNow.reset();
    input.servers.removeLast();
    QCOMPARE(lines(input),
             QStringLiteral("attic · qBittorrent · unreachable\n"
                            "  Connection refused at 192.168.1.20:8080. Is qBittorrent running?\n"
                            "  omaseed tries again in 12 s.\n"
                            "  142 torrents when last seen, 14:01\n"));
}

void TestAgentText::noColourWhenOff()
{
    QVERIFY(!lines(attic(), false).contains(QLatin1Char('\x1b')));
    const QString coloured = lines(attic(), true);
    QVERIFY(coloured.contains(QStringLiteral("\x1b[32mconnected\x1b[0m")));
    QVERIFY(coloured.contains(QStringLiteral("\x1b[34m1 move running\x1b[0m")));
    QVERIFY(coloured.contains(QStringLiteral("\x1b[1mattic\x1b[0m")));
}

void TestAgentText::wrapsAtWidth()
{
    QCOMPARE(
        Text::wrap(
            QStringLiteral("one two three four"), 10, QStringLiteral("  "), QStringLiteral("    ")),
        QStringLiteral("  one two\n    three\n    four\n"));
    // A word longer than the width stays whole on its own line.
    QCOMPARE(Text::wrap(QStringLiteral("a /a/very/long/path b"), 8, QString(), QString()),
             QStringLiteral("a\n/a/very/long/path\nb\n"));
    // A line break in the text starts a line under the indent (a refusal's second line).
    QCOMPARE(Text::wrap(QStringLiteral("refused: one two\nthree"),
                        40,
                        QStringLiteral("  "),
                        QStringLiteral("    ")),
             QStringLiteral("  refused: one two\n    three\n"));
    // An unreachable server's line wraps under itself.
    Answers::StatusInput input = attic();
    input.server.reachable = false;
    input.server.problem = Answers::Problem{
        QStringLiteral("attic is unreachable"),
        QStringLiteral("Connection refused at 192.168.1.20:8080. Is qBittorrent running?"),
        0};
    const QString text = lines(input, false, 40);
    QVERIFY2(text.contains(
                 QStringLiteral("\n  Connection refused at\n  192.168.1.20:8080. Is qBittorrent\n"
                                "  running?\n")),
             qPrintable(text));
    QCOMPARE(Text::failure(QStringLiteral("omaseed isn't running, so it can't answer."),
                           Text::TextStyle{false, 20, kNow}),
             QStringLiteral("omaseed isn't\nrunning, so it can't\nanswer.\n"));
}

// C45 V9: the board's mock, at its width: the head, each torrent's name and fact, the sentence
// under it, the time and the fix, the log line wrapped under itself, the dismissed one.
void TestAgentText::errorsAsTheBoard()
{
    QCOMPARE(lines(board(), false, 60),
             QStringLiteral("attic · 2 need you\n"
                            "\n"
                            "Lantern Festival Field Recordings  no access\n"
                            "  qBittorrent can't write to /data/music/Lantern Festival\n"
                            "  Field Recordings.\n"
                            "  since 14:03 · fix: move…\n"
                            "  log 14:03:11  File error alert. Torrent: \"Lantern Festival\n"
                            "                Field Recordings\". … Reason: \"Permission\n"
                            "                denied\"\n"
                            "\n"
                            "Arcade Set 01                      didn't move\n"
                            "  The move to /mnt/fast/games stopped: no space left on the\n"
                            "  drive.\n"
                            "  since yesterday 21:10 · fix: retry\n"
                            "\n"
                            "1 dismissed in the window is left out.\n"));

    // The colours: the names bold, an error's fact red, a failure's yellow.
    const QString painted = lines(board(), true, 60);
    QVERIFY(painted.contains(QStringLiteral("\x1b[1mArcade Set 01\x1b[0m")));
    QVERIFY(painted.contains(QStringLiteral("\x1b[31mno access\x1b[0m")));
    QVERIFY(painted.contains(QStringLiteral("\x1b[33mdidn't move\x1b[0m")));
    QVERIFY(painted.contains(QStringLiteral("\x1b[31m2 need you\x1b[0m")));

    // #299: missing files' fix is the agent's locate, not the window's words ("move…").
    Answers::ErrorsInput missing = board();
    missing.torrents[0].problemCause = QStringLiteral("missingFiles");
    const QString text = lines(missing, false, 60);
    QVERIFY2(text.contains(QStringLiteral("since 14:03 · fix: locate --to FOLDER\n")),
             qPrintable(text));
}

void TestAgentText::nothingNeedsYou()
{
    Answers::ErrorsInput input = board();
    input.torrents.clear();
    input.dismissed = 0;
    QCOMPARE(lines(input), QStringLiteral("attic · nothing needs you.\n"));
    QCOMPARE(lines(input, true),
             QStringLiteral("\x1b[1mattic\x1b[0m · \x1b[32mnothing needs you.\x1b[0m\n"));

    // Unreachable: its problem first, never "nothing needs you".
    input.server.reachable = false;
    input.server.problem = Answers::Problem{QStringLiteral("attic isn't answering"),
                                            QStringLiteral("Nothing answers at 192.168.1.20:8080."),
                                            12};
    QCOMPARE(lines(input),
             QStringLiteral("attic · unreachable\n"
                            "  Nothing answers at 192.168.1.20:8080.\n"
                            "  omaseed tries again in 12 s.\n"));
}

void TestAgentText::dismissedLine()
{
    Answers::ErrorsInput input = board();
    input.torrents.resize(1);
    input.dismissed = 3;
    const QString text = lines(input);
    QVERIFY2(text.startsWith(QStringLiteral("attic · 1 needs you\n")), qPrintable(text));
    QVERIFY(text.endsWith(QStringLiteral("\n\n3 dismissed in the window are left out.\n")));
    input.dismissed = 0;
    QVERIFY(!lines(input).contains(QStringLiteral("dismissed")));
}

void TestAgentText::logAsTheBoard()
{
    // docs/62 V10: the time, the level padded to its column, the message wrapped under itself.
    QCOMPARE(lines(logBoard(), false, 72),
             QStringLiteral(
                 "attic · qBittorrent's log · warnings and worse · the last 3 of 61\n"
                 "The oldest of these qBittorrent still keeps is from yesterday 09:02.\n"
                 "13:58:40 warning  Failed to move torrent. Torrent: \"Arcade Set 01\".\n"
                 "                  Destination: \"/mnt/fast/games\". Reason: \"No space left\n"
                 "                  on device\"\n"
                 "14:01:02 warning  UPnP/NAT-PMP: Port mapping failure. Message: …\n"
                 "14:03:11 critical File error alert. Torrent: \"Lantern Festival Field\n"
                 "                  Recordings\". … Reason: \"Permission denied\"\n"));

    // Colour: critical red, warning yellow, the name bold; nothing else painted.
    const QString colour = lines(logBoard(), true, 72);
    QVERIFY(colour.startsWith(QStringLiteral("\x1b[1mattic\x1b[0m · ")));
    QVERIFY(colour.contains(QStringLiteral("13:58:40 \x1b[33mwarning \x1b[0m Failed")));
    QVERIFY(colour.contains(QStringLiteral("14:03:11 \x1b[31mcritical\x1b[0m File")));

    // Every level from line 0: the memory begins at qBittorrent's start (DECISIONS C45).
    Answers::LogInput input = logBoard();
    input.options.level = QStringLiteral("normal");
    QString text = lines(input, false, 72);
    QVERIFY(text.contains(QStringLiteral(
        "\nqBittorrent's memory of its log begins at its start, yesterday 09:02.\n")));
    // Its memory not from the start, other levels, and nothing new.
    input.log.remove(0, 10);
    text = lines(input, false, 72);
    QVERIFY(text.startsWith(QStringLiteral("attic · qBittorrent's log · every level · the last 3 "
                                           "of 51\nqBittorrent keeps its last 20 000 lines in "
                                           "memory; these start yesterday 09:12.\n")));
    input.options.level = QStringLiteral("info");
    QVERIFY(lines(input).contains(QStringLiteral(" · info and worse · ")));
    input.options.level = QStringLiteral("critical");
    QVERIFY(
        lines(input).startsWith(QStringLiteral("attic · qBittorrent's log · critical · 1 line\n")));
    input.options.level = QStringLiteral("warning");
    input.options.since = 4121;
    QVERIFY(lines(input).startsWith(QStringLiteral(
        "attic · qBittorrent's log · warnings and worse · nothing new since 4121\n")));
}

void TestAgentText::movesAsTheBoard()
{
    // docs/62 V11: the band's figures, each landed one's move back, how many more are kept;
    // each landed one's id first, its first 8 characters, for do move-back (#297).
    QCOMPARE(lines(movesBoard()),
             QStringLiteral("attic · 1 running · 5 landed\n"
                            "\n"
                            "running  games → /mnt/fast/games                since 13:40\n"
                            "         5 of 12 there · 20.0 of 48.0 GB · moving Arcade Set 02\n"
                            "\n"
                            "landed   3 torrents → /data/music               today 12:10\n"
                            "         id 09ae4c1b · move back: all 3 go back\n"
                            "landed   Night Market Field Recordings → /data/archive\n"
                            "                                                yesterday 21:10\n"
                            "         id 07f1d2e3 · move back: it stays; moved again by today "
                            "12:10's move\n"
                            "… 3 more: omaseed moves --landed 20\n"));

    // Nothing: the head alone.
    Answers::MovesInput none = movesBoard();
    none.running.clear();
    none.landed.clear();
    none.kept = 0;
    QCOMPARE(lines(none), QStringLiteral("attic · no move running · none landed\n"));

    // The other move back words, mixed parts, and another server's.
    Answers::MovesInput mixed = movesBoard();
    mixed.running.clear();
    mixed.kept = 2;
    mixed.landed[0].back = Answers::MoveBack{2, 0, 1, 1, {}};
    mixed.landed[1].back = Answers::MoveBack{0, 0, 1, 0, {}};
    QString text = lines(mixed, false, 120);
    QVERIFY(text.contains(QStringLiteral(
        "move back: 2 go back · 1 stays; moved outside omaseed · 1 is gone from the library\n")));
    QVERIFY(text.contains(QStringLiteral("move back: it stays; moved outside omaseed\n")));
    QVERIFY(!text.contains(QStringLiteral("more:")));
    mixed.landed[1].back = Answers::MoveBack{0, 0, 0, 1, {}};
    QVERIFY(lines(mixed).contains(QStringLiteral("move back: it's gone from the library\n")));
    mixed.landed[1].back = Answers::MoveBack{1, 0, 0, 0, {}};
    QVERIFY(lines(mixed).contains(QStringLiteral("move back: it goes back\n")));
    mixed.landed[1].back.reset();
    QVERIFY(lines(mixed).contains(QStringLiteral("move back: known once omaseed is on attic\n")));

    // Colour: running blue, landed green, titles bold.
    const QString colour = lines(movesBoard(), true);
    QVERIFY(colour.contains(QStringLiteral("\x1b[34mrunning\x1b[0m  \x1b[1mgames\x1b[0m → ")));
    QVERIFY(colour.contains(QStringLiteral("\x1b[32mlanded \x1b[0m  \x1b[1m3 torrents\x1b[0m")));
}

// DECISIONS C61 FT8 (board 72 §8): moves marks a copy used, its check and what its source lost.
void TestAgentText::movesSayACopyUsed()
{
    Answers::MovesInput input = movesBoard();
    input.running.clear();
    input.kept = 1;
    input.landed.removeFirst();
    Answers::MovedTorrent torrent;
    torrent.hash = QStringLiteral("71ad02bc");
    torrent.name = QStringLiteral("Lantern Festival");
    torrent.from = QStringLiteral("/mnt/media/Archive");
    torrent.to = QStringLiteral("/data/archive");
    Answers::MovedTorrent::UsedCopy copy;
    copy.filesDeleted = 12;
    copy.bytesDeleted = qint64(34) << 27; // 4.25 GiB
    copy.kept = 2;
    torrent.usedCopy = copy;
    input.landed[0].torrents = {torrent};

    const QJsonObject answer = QJsonDocument::fromJson(Answers::moves(input)).object();
    const QJsonObject one = answer.value(QLatin1String("landed"))
                                .toArray()
                                .first()
                                .toObject()
                                .value(QLatin1String("torrents"))
                                .toArray()
                                .first()
                                .toObject();
    QCOMPARE(one.value(QLatin1String("used")).toString(), QStringLiteral("copy"));
    QCOMPARE(one.value(QLatin1String("checked")).toInt(), 100);
    QCOMPARE(
        one.value(QLatin1String("deleted")).toObject(),
        (QJsonObject{{QStringLiteral("files"), 12}, {QStringLiteral("bytes"), qint64(34) << 27}}));
    QCOMPARE(one.value(QLatin1String("kept")).toInt(), 2);
    QVERIFY2(lines(input, false, 200)
                 .contains(QStringLiteral("         used the copy there, checked 100 % · 12 files "
                                          "(4.25 GB) deleted from /mnt/media/Archive · 2 files no "
                                          "torrent owns kept\n")),
             qPrintable(lines(input, false, 200)));

    // Kept for a sharer outside the move: nothing deleted, said; a move of others names it.
    copy.filesDeleted = -1;
    copy.bytesDeleted = -1;
    copy.kept = 0;
    copy.sharedWith = {QStringLiteral("Night Market")};
    input.landed[0].torrents[0].usedCopy = copy;
    Answers::MovedTorrent other = torrent;
    other.hash = QStringLiteral("5b17d3f0");
    other.name = QStringLiteral("Harbour Bells");
    other.usedCopy.reset();
    input.landed[0].torrents << other;
    QCOMPARE(QJsonDocument::fromJson(Answers::moves(input))
                 .object()
                 .value(QLatin1String("landed"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("torrents"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QLatin1String("deleted")),
             QJsonValue());
    QVERIFY2(lines(input, false, 200)
                 .contains(QStringLiteral("         Lantern Festival: used the copy there, checked "
                                          "100 % · its copy stays there: Night Market seeds it\n")),
             qPrintable(lines(input, false, 200)));
}

void TestAgentText::pausedSaysTheBand()
{
    // C15 T3: the band's line says why; going on or ending stays the window's.
    Answers::MovesInput input = movesBoard();
    input.landed.clear();
    input.kept = 0;
    input.running[0].state = QStringLiteral("paused");
    input.running[0].pausedFor = QStringLiteral("nearly-full");
    input.running[0].line = QStringLiteral("The next one would leave /mnt/fast under 5 GB free.");
    QCOMPARE(lines(input),
             QStringLiteral("attic · 1 running · none landed\n"
                            "\n"
                            "paused   games → /mnt/fast/games                since 13:40\n"
                            "         The next one would leave /mnt/fast under 5 GB free.\n"
                            "         5 of 12 there · the window can go on or end it\n"));
    QVERIFY(lines(input, true)
                .startsWith(QStringLiteral(
                    "\x1b[1mattic\x1b[0m · 1 running · none landed\n\n\x1b[33mpaused \x1b[0m")));

    // C56 RF7: paused for room, what waits, the room, and do's words for the band's choices.
    Answers::RoomPause room;
    room.hash = QStringLiteral("c41e09aa");
    room.name = QStringLiteral("Quake");
    room.needs = 3LL * 1024 * 1024 * 1024;
    room.drive = QStringLiteral("/mnt/fast");
    room.free = 4LL * 1024 * 1024 * 1024;
    room.keep = 5LL * 1024 * 1024 * 1024;
    room.choices = {QStringLiteral("move-resume"), QStringLiteral("move-end")};
    input.running[0].room = room;
    const QString text = lines(input);
    QVERIFY2(text.contains(QStringLiteral("         Quake needs 3.00 GB · 4.00 GB free · keeps "
                                          "5.00 GB\n")),
             qPrintable(text));
    QVERIFY2(text.contains(
                 QStringLiteral("do move-resume or move-end %1 (asks)").arg(input.running[0].id)),
             qPrintable(text));
    QVERIFY(!text.contains(QStringLiteral("the window can go on")));
}

namespace {

QJsonObject doJson(const char *json)
{
    return QJsonDocument::fromJson(QByteArray(json)).object();
}

QString doLines(const QJsonObject &answer, bool colour = false, int width = 80)
{
    return Text::lines(answer, Text::TextStyle{colour, width, kNow});
}

} // namespace

// C45 V15, docs/62 §5: the outcome strip's words; "Allowed." only when it asked.
void TestAgentText::doAnswerSaysTheOutcome()
{
    QJsonObject answer = doJson(
        R"({"v":1,"command":"do","action":"recheck","asked":false,"answer":"not-asked",
            "done":[{"hash":"3f9a","name":"Lantern Festival"}],"failed":[],
            "outcome":"Lantern Festival sent to recheck"})");
    QCOMPARE(doLines(answer), QStringLiteral("Lantern Festival sent to recheck\n"));
    QCOMPARE(doLines(answer, true), QStringLiteral("Lantern Festival sent to recheck\n"));
    answer.insert(QStringLiteral("asked"), true);
    answer.insert(QStringLiteral("answer"), QStringLiteral("allowed"));
    QCOMPARE(doLines(answer), QStringLiteral("Allowed. Lantern Festival sent to recheck\n"));

    // #293: a move's job, as omaseed moves names it; a queued one has none.
    const QJsonObject move = doJson(
        R"({"v":1,"command":"do","action":"move","asked":true,"answer":"allowed","to":"/data/music",
            "job":"j-5e02","done":[{"hash":"3f9a","name":"Lantern Festival"}],"failed":[],
            "outcome":"Moving 1 torrent to /data/music: omaseed moves follows it"})");
    QCOMPARE(doLines(move),
             QStringLiteral("Allowed. Moving 1 torrent to /data/music: omaseed moves follows it "
                            "(job j-5e02)\n"));
    QJsonObject queued = move;
    queued.insert(QStringLiteral("job"), QJsonValue());
    queued.insert(QStringLiteral("outcome"), QStringLiteral("Queued"));
    QCOMPARE(doLines(queued), QStringLiteral("Allowed. Queued\n"));
}

void TestAgentText::doAnswerSaysWhatFailed()
{
    const QJsonObject mixed = doJson(
        R"({"v":1,"command":"do","action":"recheck","asked":false,"answer":"not-asked",
            "done":[{"hash":"3f9a","name":"Lantern Festival"}],
            "failed":[{"hash":"5b17","name":"Harbour Bells","code":"failed",
                       "message":"attic refused: Conflict"}],
            "outcome":"1 sent to recheck, 1 didn't"})");
    QCOMPARE(doLines(mixed),
             QStringLiteral("1 sent to recheck, 1 didn't\n"
                            "  Harbour Bells: attic refused: Conflict\n"));
    QCOMPARE(doLines(mixed, true),
             QStringLiteral("\x1b[33m1 sent to recheck, 1 didn't\x1b[0m\n"
                            "\x1b[31m  Harbour Bells: attic refused: Conflict\x1b[0m\n"));
    QJsonObject failed = mixed;
    failed.insert(QStringLiteral("done"), QJsonArray());
    failed.insert(QStringLiteral("outcome"), QStringLiteral("Harbour Bells didn't recheck"));
    QVERIFY(doLines(failed, true).startsWith(QStringLiteral("\x1b[31mHarbour Bells didn't")));
}

// C50 GT2, docs/67 §2: a locate says its find, then the outcome.
void TestAgentText::doAnswerSaysLocatesFind()
{
    const QJsonObject one = doJson(
        R"({"v":1,"command":"do","action":"locate","to":"/data/shelf-b/recordings",
            "asked":false,"answer":"not-asked",
            "done":[{"hash":"71ad","name":"Lantern Festival","found":12,"files":12,
                     "bytes":2048,"rechecking":true}],"failed":[],
            "outcome":"Located · Lantern Festival · rechecking"})");
    QCOMPARE(doLines(one),
             QStringLiteral("Found 12 of 12 files in /data/shelf-b/recordings (2 KB).\n"
                            "Located · Lantern Festival · rechecking\n"));
    QJsonObject two = one;
    QJsonArray done = one.value(QStringLiteral("done")).toArray();
    done.append(done.first());
    two.insert(QStringLiteral("done"), done);
    two.insert(QStringLiteral("outcome"), QStringLiteral("Located 2 torrents · rechecking"));
    QVERIFY2(doLines(two).startsWith(QStringLiteral(
                 "Found every file of 2 torrents in /data/shelf-b/recordings (4 KB).\n")),
             qPrintable(doLines(two)));
}

// C50 GT3, C53 DF2, C54 QD3: the six lines as they stand, the never line last.
void TestAgentText::doListSaysTheLines()
{
    omaseed::core::AgentGate gate;
    gate.setLevel(omaseed::core::AgentGate::Kind::Fixes, QStringLiteral("allow"));
    gate.setLevel(omaseed::core::AgentGate::Kind::Moves, QStringLiteral("ask"));
    QJsonObject answer{{QStringLiteral("v"), 1},
                       {QStringLiteral("command"), QStringLiteral("do")},
                       {QStringLiteral("list"), true},
                       {QStringLiteral("lines"), gate.listLines()},
                       {QStringLiteral("never"),
                        QJsonArray::fromStringList(omaseed::core::AgentGate::neverActions())}};
    QCOMPARE(
        doLines(answer),
        QStringLiteral(
            "Settings › General › Agents\n"
            "  Reads    on    agents read the library\n"
            "                 status · errors · log · moves · space · files · do\n"
            "  Fixes    allow run at once\n"
            "                 retry · start-here · recheck · reannounce · pause · resume ·\n"
            "                 dismiss · locate --to FOLDER · stop · start · top · bottom · up\n"
            "                 · down\n"
            "  Moves    ask   ask each time\n"
            "                 move --to FOLDER · move-back MOVE · move-resume MOVE · move-end\n"
            "                 MOVE\n"
            "  Remove   off   not allowed\n"
            "                 remove\n"
            "  Delete   off   not allowed\n"
            "                 delete\n"
            "  Queueing off   not allowed\n"
            "                 queueing on|off\n"
            "Never through omaseed do: rename, categories and tags, adds, settings, servers,\n"
            "quit.\n"));
    const QString coloured = doLines(answer, true);
    QVERIFY(coloured.contains(QStringLiteral("\x1b[32mallow \x1b[0m")));
    QVERIFY(coloured.contains(QStringLiteral("\x1b[33mask   \x1b[0m")));
}

void TestAgentText::doDryRunSaysWhatWould()
{
    QJsonObject answer = doJson(
        R"({"v":1,"command":"do","action":"recheck","dryRun":true,"would":"run",
            "torrents":[{"hash":"3f9a","name":"Lantern Festival"}],
            "outcome":"recheck would run · Lantern Festival"})");
    QCOMPARE(doLines(answer),
             QStringLiteral("Dry run, nothing done: recheck would run · Lantern Festival\n"));
    answer.insert(QStringLiteral("would"), QStringLiteral("ask"));
    answer.insert(QStringLiteral("outcome"),
                  QStringLiteral("recheck would ask in omaseed's window · Lantern Festival"));
    QCOMPARE(doLines(answer, true, 60),
             QStringLiteral("\x1b[33mDry run, nothing done: recheck would ask in omaseed's "
                            "window\n  · Lantern Festival\x1b[0m\n"));

    // #324: a move's left-out torrents, each with why, under its line.
    answer = doJson(
        R"({"v":1,"command":"do","action":"move","dryRun":true,"would":"ask",
            "torrents":[{"hash":"b1","name":"Harbour Bells"}],
            "skipped":[{"hash":"3f9a1c0eaa","name":"Lantern Festival",
                        "why":"exists-at-destination",
                        "message":"its folder Lantern Festival is already in /music"}],
            "outcome":"move would ask in omaseed's window · 1 of 2 torrents to /music · 1 left out: their folder is already there"})");
    QCOMPARE(doLines(answer, false, 200),
             QStringLiteral("Dry run, nothing done: move would ask in omaseed's window · 1 of 2 "
                            "torrents to /music · 1 left out: their folder is already there\n"
                            "  3f9a1c0e Lantern Festival: its folder Lantern Festival is already "
                            "in /music\n"));
}

// C50 GT4, GT5 (board 67 §6): a plan's head, a line each, its last line.
void TestAgentText::doPlanSaysEachLine()
{
    const QJsonObject dry = doJson(
        R"({"v":1,"command":"do","plan":true,"server":"attic","dryRun":true,"torrents":3,
            "lines":[{"action":"recheck","would":"run","torrents":[{"hash":"a","name":"A"}]},
                     {"action":"locate","to":"/data/b","would":"run",
                      "torrents":[{"hash":"b","name":"B","found":12,"files":12}]},
                     {"action":"remove","would":"refused","torrents":[],
                      "error":{"code":"not-removable","message":"C has its files."}}],
            "outcome":"1 line refused: nothing would run. Fix the plan and try again.",
            "error":{"code":"not-removable","message":"…"}})");
    // The last line is the failure the CLI says on stderr (#303: said once).
    QCOMPARE(doLines(dry),
             QStringLiteral("Plan for attic · 3 torrents · dry run, nothing done\n"
                            "  recheck     1  would run\n"
                            "  locate      1 → /data/b  12 files found · would run\n"
                            "  remove        refused\n"
                            "              refused: C has its files.\n"));
    // #303: a refused line lists every torrent it refuses, with its count and each why.
    const QJsonObject many = doJson(
        R"({"v":1,"command":"do","plan":true,"server":"attic","dryRun":true,"torrents":5,
            "lines":[{"action":"locate","to":"/data/b","would":"run",
                      "torrents":[{"hash":"b1","name":"B","found":3,"files":4},
                                  {"hash":"b2","name":"B2","found":8,"files":8}]},
                     {"action":"remove","would":"refused","of":3,
                      "torrents":[{"hash":"c1c1c1c1c1","name":"C","code":"not-removable",
                                   "message":"Not removed: C has its files.\nTry recheck."},
                                  {"hash":"d1d1d1d1d1","name":"D","code":"not-removable",
                                   "message":"its drive is gone.\nTry recheck."}],
                      "error":{"code":"not-removable","message":"Not removed: C has its files."}}],
            "outcome":"1 line refused: nothing would run. Fix the plan and try again.",
            "error":{"code":"not-removable","message":"…"}})");
    QCOMPARE(doLines(many),
             QStringLiteral("Plan for attic · 5 torrents · dry run, nothing done\n"
                            "  locate      2 → /data/b  11 of 12 files found · would run\n"
                            "  remove      2 of 3  refused\n"
                            "              c1c1c1c1 Not removed: C has its files.\n"
                            "              d1d1d1d1 D: its drive is gone.\n"
                            "              Try recheck.\n"));
    const QJsonObject ran = doJson(
        R"({"v":1,"command":"do","plan":true,"server":"attic","asked":true,"answer":"allowed",
            "torrents":3,
            "lines":[{"action":"recheck","done":[{"hash":"a","name":"A"}],"failed":[],
                      "outcome":"A sent to recheck"},
                     {"action":"remove","done":[{"hash":"b","name":"B"}],"failed":[],
                      "unticked":[{"hash":"c","name":"C"}],"outcome":"Removed from attic · B"}],
            "outcome":"Done: 2 of 3 · by an agent"})");
    QCOMPARE(doLines(ran),
             QStringLiteral("Plan for attic · 3 torrents\n"
                            "Allowed, 1 of 2 ticked.\n"
                            "  recheck     1  A sent to recheck\n"
                            "  remove      1  Removed from attic · B\n"
                            "              1 left: unticked in the window · C\n"
                            "Done: 2 of 3 · by an agent\n"));
}

QTEST_GUILESS_MAIN(TestAgentText)
#include "tst_agenttext.moc"
