pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import Omaseed
import Omaseed.Kit
import Omaseed.Views

// #293 (docs/62 §5 V17, DECISIONS C45 V17): `Views/AgentAskWindow.qml`, the ask, against a
// stand-in for App.agentAsk. Its fixed first title, never a transient child, a size fixed to
// the sheet's; what it says (head, names, "and N more", who, the yellow line); no key allows:
// ↵ with no button focused does nothing, tab then ↵ answers on the button it reached; esc,
// refuse and the window's close refuse; the ask closing (two minutes) hides it; the Console
// skin's kana on the head. #296 (C50 GT4, board 67 §4): a plan's groups, boxes only on the
// lines that ask, space ticks the row with the cursor, "allow these" answers with the ticks.
TestCase {
    id: testCase

    height: 300
    name: "AgentAskWindow"
    visible: true
    when: windowShown
    width: 400

    Component {
        id: askComponent

        QtObject {
            id: ask

            property bool open: false
            property var request: ({})
            property int allowed: 0
            property int refused: 0
            property var ticks: null

            function allow(ticks) {
                ask.ticks = ticks;
                ask.allowed += 1;
                ask.open = false;
            }

            function refuse() {
                ask.refused += 1;
                ask.open = false;
            }
        }
    }

    Component {
        id: windowComponent

        AgentAskWindow {
            keyboardAskLimit: 0
        }
    }

    // The longest the loop went without turning while it watches (#323), on TestClock: wall
    // time less the GUI thread's wait for a CPU, so a busy machine is not read as a stall but
    // a freeze still is (#355, tests/OwnClock.hpp).
    Timer {
        id: stallWatch

        property double last: 0
        property double longest: 0

        function watch() {
            stallWatch.longest = 0;
            stallWatch.last = TestClock.now();
            stallWatch.start();
        }

        function watched() {
            stallWatch.stop();
            return Math.max(stallWatch.longest, TestClock.now() - stallWatch.last);
        }

        interval: 5
        repeat: true

        onTriggered: {
            const now = TestClock.now();
            stallWatch.longest = Math.max(stallWatch.longest, now - stallWatch.last);
            stallWatch.last = now;
        }
    }

    function recheckRequest(count) {
        const torrents = [];
        for (let i = 0; i < Math.min(count, 4); ++i)
            torrents.push({
                              "name": "Lantern Festival " + (i + 1),
                              "line": "in /data/music · 1.2 GB · stopped"
                          });
        return {
            "action": "recheck",
            "head": count === 1 ? "An agent asks to recheck a torrent" :
                                  "An agent asks to recheck " + count + " torrents",
            "torrents": torrents,
            "more": count > 4 ? "and " + (count - 4) + " more" : "",
            "word": "omaseed do",
            "wordPid": 900,
            "parent": "claude",
            "parentPid": 48213,
            "at": "15:19",
            "allowText": "allow"
        };
    }

    /// A window over a stand-in ask now open with `request`.
    function makeOpen(request) {
        const ask = createTemporaryObject(askComponent, testCase);
        const window = createTemporaryObject(windowComponent, testCase, {
                                                 "ask": ask
                                             });
        verify(window !== null);
        ask.request = request;
        ask.open = true;
        window.openAsk();
        tryCompare(window, "active", true);
        return {
            "ask": ask,
            "window": window
        };
    }

    function buttonText(button) {
        return button.modelData.text;
    }

    function test_it_opens_under_its_first_title_and_alone() {
        const ask = createTemporaryObject(askComponent, testCase);
        const window = createTemporaryObject(windowComponent, testCase, {
                                                 "ask": ask
                                             });
        compare(window.title, "omaseed · agent");
        compare(window.transientParent, null);
        window.openAsk();
        compare(window.visible, false, "nothing asked, nothing opens");

        ask.request = testCase.recheckRequest(1);
        ask.open = true;
        window.openAsk();
        compare(window.visible, true);
        compare(window.sheet.opened, true);
        compare(window.sheet.framed, false);
        tryCompare(window.sheet.panel, "height", window.height);
        compare(window.minimumWidth, window.maximumWidth);
        compare(window.minimumHeight, window.maximumHeight);
        compare(window.width, window.sheet.sheetWidth);
        window.refuse();
    }

    function test_it_says_what_and_who() {
        const opened = testCase.makeOpen(testCase.recheckRequest(6));
        const window = opened.window;
        compare(window.sheet.title, "An agent asks to recheck 6 torrents");
        const names = findChild(window.sheet, "askNames");
        verify(names !== null);
        compare(findChild(window.sheet, "askMore").text, "and 2 more");
        const who = findChild(window.sheet, "askWho").text;
        verify(who.indexOf("omaseed do") > 0 && who.indexOf("claude") > 0 && who.indexOf(
                   "(process 48213), at 15:19.") > 0, who);
        compare(findChild(window.sheet, "askWarning").text,
                "omaseed can't tell who is behind a command. Allow it only if you asked for this.");
        // The head carries the skin's kana word where it draws one (Console's 依頼).
        const head = findChild(window.sheet, "sheetTitle");
        compare(head.labelId, "agentAsk");
        compare(head.kana, Theme.labelKana ? "依頼" : "");
        window.refuse();
    }

    // #293 (docs/62 §5's move ask): names alone, then where to, how much and the room, the
    // sheet's lines, and that the move's own checks run; the allow button says the move.
    function test_a_move_says_where_how_much_and_the_room() {
        const opened = testCase.makeOpen({
                                             "action": "move",
                                             "head": "An agent asks to move 2 torrents",
                                             "torrents": [
                                                 {
                                                     "name": "Lantern Festival",
                                                     "line": ""
                                                 },
                                                 {
                                                     "name": "Harbour Bells",
                                                     "line": ""
                                                 }
                                             ],
                                             "more": "",
                                             "where": "to /data/music-new · 48.0 GB · 512 GB free there",
                                             "checks": ["1 is already in /data/music-new: left out."],
                                             "note": "The move's own checks still run: room on the drive, names already there. Moves always ask, whatever Settings says.",
                                             "word": "omaseed do",
                                             "wordPid": 900,
                                             "parent": "claude",
                                             "parentPid": 48213,
                                             "at": "15:19",
                                             "allowText": "allow the move"
                                         });
        const window = opened.window;
        compare(window.sheet.title, "An agent asks to move 2 torrents");
        compare(findChild(window.sheet, "askWhere").text,
                "to /data/music-new · 48.0 GB · 512 GB free there");
        compare(findChild(window.sheet, "askWhere").visible, true);
        compare(findChild(window.sheet, "askCheck").text,
                "1 is already in /data/music-new: left out.");
        verify(findChild(window.sheet, "askNote").text.indexOf("Moves always ask") > 0);
        window.refuse();
        compare(opened.ask.refused, 1);

        // A fix's ask has none of them.
        const fix = testCase.makeOpen(testCase.recheckRequest(1));
        compare(findChild(fix.window.sheet, "askWhere").visible, false);
        compare(findChild(fix.window.sheet, "askNote").visible, false);
        compare(findChild(fix.window.sheet, "askCheck"), null);
        fix.window.refuse();
    }

    function test_enter_with_no_button_does_nothing() {
        const opened = testCase.makeOpen(testCase.recheckRequest(1));
        keyClick(Qt.Key_Return);
        keyClick(Qt.Key_Enter);
        compare(opened.ask.allowed, 0, "a key allowed it");
        compare(opened.ask.refused, 0);
        compare(opened.window.visible, true);
        compare(opened.window.sheet.focusedIndex(), -1, "a button had the keyboard from the start");
        opened.window.refuse();
    }

    function test_tab_then_enter_answers_on_that_button() {
        let opened = testCase.makeOpen(testCase.recheckRequest(1));
        const sheet = opened.window.sheet;
        keyClick(Qt.Key_Tab);
        compare(testCase.buttonText(sheet.focusables()[sheet.focusedIndex()]), "refuse");
        keyClick(Qt.Key_Tab);
        compare(testCase.buttonText(sheet.focusables()[sheet.focusedIndex()]), "allow");
        keyClick(Qt.Key_Return);
        compare(opened.ask.allowed, 1);
        compare(opened.ask.refused, 0);
        compare(opened.window.visible, false);

        opened = testCase.makeOpen(testCase.recheckRequest(1));
        keyClick(Qt.Key_Tab);
        keyClick(Qt.Key_Return);
        compare(opened.ask.refused, 1);
        compare(opened.ask.allowed, 0);
        compare(opened.window.visible, false);
    }

    function test_escape_refuses() {
        const opened = testCase.makeOpen(testCase.recheckRequest(1));
        keyClick(Qt.Key_Escape);
        compare(opened.ask.refused, 1);
        compare(opened.ask.allowed, 0);
        compare(opened.window.visible, false);
    }

    function test_closing_refuses() {
        const opened = testCase.makeOpen(testCase.recheckRequest(1));
        opened.window.close();
        compare(opened.ask.refused, 1);
        compare(opened.window.visible, false);
    }

    function test_the_ask_closing_hides_it() {
        // Two minutes without an answer: AgentAsk closes the ask, the window goes.
        const opened = testCase.makeOpen(testCase.recheckRequest(1));
        opened.ask.open = false;
        compare(opened.window.visible, false);
        compare(opened.window.sheet.opened, false);
        compare(opened.ask.refused, 0);
    }

    function planRequest() {
        return {
            "action": "plan",
            "plan": true,
            "head": "An agent asks to run a plan",
            "groups": [
                {
                    "action": "recheck",
                    "asks": false,
                    "head": "Recheck 20",
                    "count": 20,
                    "unit": "recheck",
                    "units": "rechecks",
                    "more": "Harbour Bells, Lantern Festival…"
                },
                {
                    "action": "remove",
                    "asks": true,
                    "head": "Remove 2 from attic",
                    "count": 2,
                    "unit": "remove",
                    "units": "removes",
                    "more": "none of their files is on disk (checked) · each kept 30 days to add back",
                    "checks": [],
                    "rows": [
                        {
                            "key": "1:aaaa",
                            "name": "Night Market",
                            "line": "/data/archive/field · 2.1 GB"
                        },
                        {
                            "key": "1:bbbb",
                            "name": "Public Domain Reel 03",
                            "line": "/data/archive/films · 1.4 GB"
                        }
                    ]
                }
            ],
            "word": "omaseed do --plan",
            "wordPid": 900,
            "parent": "claude",
            "parentPid": 48213,
            "at": "15:19",
            "allowText": "allow these"
        };
    }

    // #390 (C56 RF2): a delete's row names the files in its folder no torrent has, in full.
    function test_a_plans_row_says_what_stays_in_its_folder() {
        const request = testCase.planRequest();
        const said = "also in its folder: 1 file not in any torrent (night-market.en.srt, 112 KB): kept";
        request.groups[1].rows[0].kept = said;
        const window = testCase.makeOpen(request).window;
        const row = findChild(window.sheet, "askTick-1:aaaa");
        tryVerify(() => findChild(row, "askTickKept").visible);
        compare(findChild(row, "askTickKept").text, said);
        compare(row.Accessible.description, "/data/archive/field · 2.1 GB · " + said);
        const plain = findChild(window.sheet, "askTick-1:bbbb");
        verify(!findChild(plain, "askTickKept").visible);
        verify(row.height > plain.height);
        compare(plain.Accessible.description, "/data/archive/films · 1.4 GB");
    }

    function test_a_plan_lists_groups_and_boxes() {
        const opened = testCase.makeOpen(testCase.planRequest());
        const window = opened.window;
        const sheet = window.sheet;
        compare(sheet.title, "An agent asks to run a plan");
        compare(findChild(sheet, "askNames").visible, false);
        compare(findChild(sheet, "askPlan").visible, true);
        // #305: what is ticked by action, the allowed lines apart, then the keys.
        compare(sheet.note,
                "2 removes ticked · 20 allowed in Settings\nspace ticks · tab · ↵ on a button · esc refuses");
        const allowed = findChild(sheet, "askGroupAllowed");
        compare(findChild(allowed, "askGroupSide").text, "allowed in Settings");
        compare(findChild(allowed, "askTick-1:aaaa"), null, "an allowed line has no box");
        const asking = findChild(sheet, "askGroup");
        compare(findChild(asking, "askGroupHead").text, "Remove 2 from attic");
        compare(findChild(asking, "askGroupSide").text, "2 ticked");
        verify(findChild(asking, "askTick-1:aaaa") !== null);

        // tab reaches the first box; space unticks it; ↵ there allows nothing.
        keyClick(Qt.Key_Tab);
        compare(sheet.focusables()[sheet.focusedIndex()].objectName, "askTick-1:aaaa");
        keyClick(Qt.Key_Space);
        compare(window.isTicked("1:aaaa"), false);
        compare(findChild(asking, "askGroupSide").text, "1 ticked");
        verify(sheet.note.startsWith("1 remove ticked · 20 allowed in Settings\n"), sheet.note);
        keyClick(Qt.Key_Return);
        compare(opened.ask.allowed, 0, "↵ on a box allowed it");
        // A click ticks it back, and again off.
        mouseClick(findChild(asking, "askTick-1:aaaa"));
        compare(window.isTicked("1:aaaa"), true);
        mouseClick(findChild(asking, "askTick-1:aaaa"));

        // tab past the second box and refuse to "allow these", then ↵.
        keyClick(Qt.Key_Tab);
        keyClick(Qt.Key_Tab);
        keyClick(Qt.Key_Tab);
        compare(testCase.buttonText(sheet.focusables()[sheet.focusedIndex()]), "allow these");
        keyClick(Qt.Key_Return);
        compare(opened.ask.allowed, 1);
        compare(opened.ask.ticks, ["1:bbbb"]);
        compare(opened.window.visible, false);

        // Opened again, every box starts ticked.
        const again = testCase.makeOpen(testCase.planRequest());
        compare(again.window.ticks(), ["1:aaaa", "1:bbbb"]);
        again.window.refuse();
    }

    // #305: a plan past a screenful: the bar shows, the top group's heading stays while its
    // rows scroll under it, the next group's pushes it away, and the foot counts per action.
    function test_a_long_plan_keeps_its_headings_and_counts() {
        const request = testCase.planRequest();
        const group = (line, action, head, n) => {
            const rows = [];
            for (let i = 0; i < n; ++i)
                rows.push({
                              "key": line + ":" + action + i,
                              "name": action + " " + i,
                              "line": "/data/" + action
                          });
            return {
                "action": action,
                "asks": true,
                "head": head,
                "count": n,
                "unit": action,
                "units": action + "s",
                "more": "",
                "checks": [],
                "rows": rows
            };
        };
        request.groups = [group(0, "locate", "Locate 10 → /data/films", 10), group(1, "locate",
                                                                                   "Locate 8 → /data/albums",
                                                                                   8), group(2,
                                                                                             "remove", "Remove 9 from attic",
                                                                                             9)];
        const opened = testCase.makeOpen(request);
        const window = opened.window;
        const sheet = window.sheet;
        const list = findChild(sheet, "askPlan");
        const bar = findChild(sheet, "askPlanBar");
        const head = findChild(sheet, "askStuckHead");
        verify(list.contentHeight > list.height, "the plan fits: no scrolling to check");
        verify(bar.visible, "no scrollbar on a list that scrolls");
        verify(!head.visible, "a heading pinned before any scroll");
        verify(sheet.note.startsWith("27 ticked: 18 locates, 9 removes\n"), sheet.note);

        // Into the first group's rows: its heading pinned at the top.
        list.contentY = findChild(sheet, "askTick-0:locate3").mapToItem(list.contentItem, 0, 0).y;
        tryVerify(() => head.visible);
        compare(findChild(head, "askStuckHeadText").text, "Locate 10 → /data/films");
        compare(findChild(head, "askStuckHeadSide").text, "10 ticked");
        compare(head.y, 0);
        // Into the second: its heading instead; unticking there counts at once.
        list.contentY = findChild(sheet, "askTick-1:locate4").mapToItem(list.contentItem, 0, 0).y;
        tryCompare(findChild(head, "askStuckHeadText"), "text", "Locate 8 → /data/albums");
        window.toggle("1:locate4");
        compare(findChild(head, "askStuckHeadSide").text, "7 ticked");
        verify(sheet.note.startsWith("26 ticked: 17 locates, 9 removes\n"), sheet.note);
        // Just above the third group: the second's heading pushed up out of its way.
        const third = findChild(sheet, "askTick-2:remove0").parent.parent;
        list.contentY = third.mapToItem(list.contentItem, 0, 0).y - head.height / 2;
        tryVerify(() => head.y < 0);
        // At the bottom: the last group's.
        list.contentY = list.contentHeight - list.height;
        tryCompare(findChild(head, "askStuckHeadText"), "text", "Remove 9 from attic");
        // Every remove unticked: they leave the count.
        for (let i = 0; i < 9; ++i)
            window.toggle("2:remove" + i);
        verify(sheet.note.startsWith("17 locates ticked\n"), sheet.note);
        window.refuse();
    }

    // #323: a plan of 1,370 rechecks in three lines, as the issue's, opens, ticks and closes
    // without holding the window.
    function test_a_big_plan_opens_and_closes_quickly() {
        const request = testCase.planRequest();
        const group = (line, n) => {
            const rows = [];
            for (let i = 0; i < n; ++i)
                rows.push({
                              "key": line + ":" + (1e6 + line * 1e4 + i).toString(16),
                              "name": "Lantern Festival " + line + "." + i,
                              "line": "/data/music · 1.2 GB · stopped"
                          });
            return {
                "action": "recheck",
                "asks": true,
                "head": "Recheck " + n,
                "count": n,
                "unit": "recheck",
                "units": "rechecks",
                "more": "",
                "checks": [],
                "rows": rows
            };
        };
        request.groups = [group(0, 264), group(1, 338), group(2, 768)];
        let clock = TestClock.now();
        const opened = testCase.makeOpen(request);
        const openMs = TestClock.now() - clock;
        const window = opened.window;
        // The rest of the boxes made over the next turns, each in its group's order.
        const last = "askTick-2:" + (1e6 + 2e4 + 767).toString(16);
        verify(findChild(window.sheet, last) === null, "every box made at once");
        stallWatch.watch();
        tryVerify(() => findChild(window.sheet, last) !== null, 10000);
        const fillStall = stallWatch.watched();
        compare(findChild(window.sheet, "askTick-1:" + (1e6 + 1e4 + 337).toString(16)).modelData.name,
                "Lantern Festival 1.337");
        clock = TestClock.now();
        window.toggle("1:" + (1e6 + 1e4 + 5).toString(16));
        const toggleMs = TestClock.now() - clock;
        verify(window.sheet.note.startsWith("1369 rechecks ticked\n"), window.sheet.note);
        clock = TestClock.now();
        keyClick(Qt.Key_Tab);
        keyClick(Qt.Key_Tab);
        const tabMs = (TestClock.now() - clock) / 2;
        compare(window.sheet.focusables()[window.sheet.focusedIndex()].objectName,
                "askTick-0:" + (1e6 + 1).toString(16));
        clock = TestClock.now();
        window.allow();
        wait(0);
        const closeMs = TestClock.now() - clock;
        console.log(("#323: open %1 ms, the rest of the boxes at most %2 ms a turn, a tick %3 ms, "
                     + "a tab %4 ms, allow and close %5 ms").arg(openMs).arg(fillStall).arg(
                        toggleMs).arg(tabMs).arg(closeMs));
        compare(opened.ask.ticks.length, 1369);
        // Generous, for a Debug build on a CI runner; on TestClock, so load doesn't trip them.
        // A slow runner took 377 ms to open and 210 ms for a turn, where a desktop takes 100 and
        // 50 (#355): a turn's limit follows the opening's time where that says the machine is slow.
        verify(openMs < 600, openMs);
        verify(toggleMs < 200, toggleMs);
        verify(tabMs < 200, tabMs);
        verify(fillStall < Math.max(200, openMs), fillStall);
        verify(closeMs < 400, closeMs);
    }

    function test_the_window_goes_before_the_answer_runs() {
        // The agent walk (#296): an allowed remove's answer ran with the window still mapped,
        // and the next plan's ask hung in a layout loop. Now the window is gone first, on
        // allow and on refuse alike.
        const opened = testCase.makeOpen(testCase.recheckRequest(1));
        let shownAtAllow = null;
        opened.ask.allowed = 0;
        opened.ask.allowedChanged.connect(() => shownAtAllow = opened.window.visible);
        opened.window.allow();
        compare(opened.ask.allowed, 1);
        compare(shownAtAllow, false, "the answer ran with the window up");

        opened.ask.request = testCase.planRequest();
        opened.ask.open = true;
        opened.window.openAsk();
        tryCompare(opened.window, "active", true);
        compare(findChild(opened.window.sheet, "askPlan").visible, true);
        let shownAtRefuse = null;
        opened.ask.refusedChanged.connect(() => shownAtRefuse = opened.window.visible);
        opened.window.refuse();
        compare(opened.ask.refused, 1);
        compare(shownAtRefuse, false, "the refusal ran with the window up");
    }

    function test_the_real_ask_is_apps() {
        const window = createTemporaryObject(windowComponent, testCase);
        compare(window.ask, App.agentAsk);
        compare(App.agentAsk.open, false);
        compare(App.agentAsk.timeoutMs > 0, true);
    }
}
