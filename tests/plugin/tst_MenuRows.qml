import QtQuick
import QtTest
import "../../plugin"
import "../../plugin/Status.js" as Status

// DECISIONS C67 WT4, board 74 §3 and §8: the launcher's rows under the speed block, from
// status objects. Pause Torrents or Resume Torrents from `paused.count`, Add Torrent's detail
// from today's files and the clipboard, the calls each row makes, the keys, and the foot.
Item {
    id: stage
    width: 420
    height: 400

    QtObject {
        id: bus
        property var calls: []
        function invoke(id) {
            calls = calls.concat([["Invoke", id]]);
        }
        function openAddSheet(sources) {
            calls = calls.concat([["OpenAddSheet", sources]]);
        }
        function openSearch() {
            calls = calls.concat([["ActivateAction", "search"]]);
        }
        function openSettings() {
            calls = calls.concat([["ActivateAction", "settings"]]);
        }
    }

    Component {
        id: block
        MenuRows {
            width: 400
            reachable: true
            service: bus
        }
    }

    Component {
        id: foot
        Foot {
            width: 400
            property var said: []
            onQuit: said = said.concat(["quit"])
            onToggleKeys: said = said.concat(["keys"])
        }
    }

    function status(extra) {
        var s = {
            v: 3,
            t: 0,
            counts: { all: 142, downloading: 6, seeding: 118, completed: 121, stopped: 138, stalled: 3, checking: 1, errored: 0 },
            downloads: [],
            paused: { count: 0 },
            menu: []
        };
        for (var k in extra)
            s[k] = extra[k];
        return s;
    }

    TestCase {
        name: "PluginMenuRows"
        when: windowShown

        function init() {
            bus.calls = [];
        }

        function findAll(item, pred) {
            var out = [];
            if (pred(item))
                out.push(item);
            var kids = item.children || [];
            for (var i = 0; i < kids.length; i++)
                out = out.concat(findAll(kids[i], pred));
            return out;
        }

        function buttons(item) {
            return findAll(item, function (it) {
                return it.visible && it.Accessible.role === Accessible.Button;
            });
        }

        function words(rows) {
            return rows.map(function (r) {
                return [r.label, r.detail, r.key];
            });
        }

        function test_the_launchers_rows_in_its_order_and_words() {
            var rows = Status.launcherRows(status({}), [], true);
            compare(words(rows), [["Pause Torrents", "stops 4 running", "p"], ["Add Torrent", "", "a"], ["Search Torrents", "", "/"], ["Settings", "", ","]]);
            compare(rows.map(function (r) {
                return r.glyph;
            }), ["‖", "＋", "⌕", "≡"]);
            // Nothing running: nothing for pause to stop, and no figure.
            var idle = status({ counts: { all: 3, stopped: 3 } });
            compare(Status.launcherRows(idle, [], true)[0].detail, "");
        }

        // C36 M10: Resume Torrents · N held while a pause is held; `p` is whichever it is.
        function test_pause_or_resume_from_paused_count() {
            var rows = Status.launcherRows(status({ paused: { count: 14 } }), [], true);
            compare([rows[0].id, rows[0].label, rows[0].detail, rows[0].glyph], ["resume", "Resume Torrents", "14 held", "▷"]);
            compare(Status.launcherKey("p", false, rows), "row:resume");
            rows = Status.launcherRows(status({ paused: {} }), [], true);
            compare(rows[0].id, "pause");
            compare(Status.launcherKey("p", false, rows), "row:pause");
            // The app's own row says one is on its way: not pickable meanwhile.
            rows = Status.launcherRows(status({ menu: [{ id: "pause", kind: "action", enabled: false }] }), [], true);
            compare(rows[0].live, false);
        }

        function test_add_says_what_is_ready() {
            var two = status({ downloads: [{ path: "/d/a.torrent", inLibrary: false }, { path: "/d/b.torrent" }, { path: "/d/c.torrent", inLibrary: true }] });
            compare(Status.addDetail(two, []), "2 .torrent files from today");
            compare(Status.addDetail(status({ downloads: [{ path: "/d/a.torrent" }] }), []), "1 .torrent file from today");
            compare(Status.addDetail(status({}), ["magnet:?xt=urn:btih:abc"]), "a magnet on the clipboard");
            compare(Status.addDetail(status({}), ["https://x.org/a.torrent"]), "a link on the clipboard");
            compare(Status.addDetail(status({}), ["magnet:?xt=urn:btih:a", "magnet:?xt=urn:btih:b"]), "2 magnets on the clipboard");
            compare(Status.addDetail(two, ["magnet:?xt=urn:btih:abc"]), "2 .torrent files from today · a magnet on the clipboard");
            compare(Status.addDetail(status({}), []), "");
            var rows = Status.launcherRows(two, [], true);
            verify(rows[1].ready);
            verify(!Status.launcherRows(status({}), [], true)[1].ready);
            // What Add hands over: the files not on the server, then the clipboard, once each.
            compare(Status.addReady(two, ["magnet:?xt=urn:btih:abc", "/d/a.torrent"]), ["/d/a.torrent", "/d/b.torrent", "magnet:?xt=urn:btih:abc"]);
        }

        function test_each_row_makes_its_call() {
            var two = status({ downloads: [{ path: "/d/a.torrent" }] });
            // Set from script, as the popup sets them: arrays given to createTemporaryObject
            // come back as lists Array.isArray doesn't take.
            var b = createTemporaryObject(block, stage);
            b.status = two;
            b.clipboard = ["magnet:?xt=urn:btih:abc"];
            var ran = [];
            b.ran.connect(function (id) {
                ran.push(id);
            });
            compare(b.targets, ["row:pause", "row:add", "row:search", "row:settings"]);
            // The popup's cursor opens on the first row that changes nothing (C67 WT4).
            compare(b.openingKey, "row:add");
            verify(b.activate("row:pause"));
            verify(b.activate("row:add"));
            verify(b.activate("row:search"));
            verify(b.activate("row:settings"));
            compare(bus.calls, [["Invoke", "pause"], ["OpenAddSheet", ["/d/a.torrent", "magnet:?xt=urn:btih:abc"]], ["ActivateAction", "search"], ["ActivateAction", "settings"]]);
            compare(ran, ["pause", "add", "search", "settings"]);
            verify(!b.activate("seg:off"));

            b.status = status({ paused: { count: 3 } });
            verify(b.run("resume"));
            verify(!b.run("pause"));
            compare(bus.calls[bus.calls.length - 1], ["Invoke", "resume"]);
        }

        // The rows reach a screen reader as buttons, their detail and key in the description.
        function test_rows_are_buttons_with_their_keys() {
            var b = createTemporaryObject(block, stage);
            b.status = status({ downloads: [{ path: "/d/a.torrent" }] });
            var bs = buttons(b);
            compare(bs.map(function (x) {
                return x.Accessible.name;
            }), ["Pause Torrents", "Add Torrent", "Search Torrents", "Settings"]);
            compare(bs[0].Accessible.description, "stops 4 running, shortcut p");
            compare(bs[1].Accessible.description, "1 .torrent file from today, shortcut a");
            compare(bs[3].Accessible.description, "shortcut ,");
            bs[2].Accessible.pressAction();
            compare(bus.calls, [["ActivateAction", "search"]]);
        }

        // ↵ right after opening never stops or resumes anything: the cursor opens past Pause
        // or Resume, on Add Torrent.
        function test_the_cursor_opens_on_a_row_that_changes_nothing() {
            var b = createTemporaryObject(block, stage);
            b.status = status({});
            compare(b.targets[0], "row:pause");
            compare(b.openingKey, "row:add");
            b.status = status({ paused: { count: 3 } });
            compare(b.targets[0], "row:resume");
            compare(b.openingKey, "row:add");
        }

        // While the server doesn't answer, only Settings runs.
        function test_unreachable_leaves_only_settings() {
            var b = createTemporaryObject(block, stage, { status: status({}), reachable: false });
            compare(b.targets, ["row:settings"]);
            compare(b.openingKey, "row:settings");
            verify(!b.run("pause"));
            verify(!b.run("add"));
            verify(!b.run("search"));
            verify(b.run("settings"));
            compare(bus.calls, [["ActivateAction", "settings"]]);
        }

        // ctrl+v that found nothing says so on Add's row, in place of its detail.
        function test_a_note_takes_adds_detail() {
            var b = createTemporaryObject(block, stage, { note: "nothing to add on the clipboard" });
            b.status = status({ downloads: [{ path: "/d/a.torrent" }] });
            compare(b.rows[1].detail, "nothing to add on the clipboard");
            verify(!b.rows[1].ready);
            b.note = "";
            compare(b.rows[1].detail, "1 .torrent file from today");
        }

        // Board 74 §8: p a / , the rows; shift+, the widget's settings; the gone keys nothing.
        function test_the_keys() {
            var rows = Status.launcherRows(status({}), [], true);
            compare(Status.launcherKey("p", false, rows), "row:pause");
            compare(Status.launcherKey("a", false, rows), "row:add");
            compare(Status.launcherKey("/", false, rows), "row:search");
            compare(Status.launcherKey(",", false, rows), "row:settings");
            compare(Status.launcherKey("<", true, rows), "widget-settings");
            compare(Status.launcherKey(",", true, rows), "widget-settings");
            compare(Status.launcherKey(";", true, rows), "widget-settings");
            compare(Status.launcherKey(";", false, rows), "");
            var gone = ["b", "x", "m", "."];
            for (var i = 0; i < gone.length; i++)
                compare(Status.launcherKey(gone[i], false, rows), "", gone[i]);
        }

        // C67, amended 2026-12-08: the foot is one row, "keys ?" at the left (it shows or hides
        // the key lines) and the button "quit omaseed" at the right, which asks omaseed to
        // quit (Invoke "quit") on a click, a screen reader's press or ↵ on its stop.
        function test_the_foot() {
            var f = createTemporaryObject(foot, stage, { running: true, service: bus });
            var bs = buttons(f);
            compare(bs.map(function (x) {
                return x.Accessible.name;
            }), ["Show the keys", "Quit omaseed"]);
            verify(bs[0].x < bs[1].x, "keys at the left, quit at the right");
            compare(bs[1].x + bs[1].width, f.width);
            compare(bs[0].Accessible.description, "shortcut ?");
            bs[0].Accessible.pressAction();
            compare(f.said, ["keys"]);
            f.keysShown = true;
            compare(buttons(f)[0].Accessible.name, "Hide the keys");
            var before = bus.calls.length;
            mouseClick(bs[1]);
            compare(f.said, ["keys", "quit"]);
            compare(bus.calls.slice(before), [["Invoke", "quit"]]);
            bs[1].Accessible.pressAction();
            verify(f.quitNow());
            compare(bus.calls.slice(before), [["Invoke", "quit"], ["Invoke", "quit"], ["Invoke", "quit"]]);
            // Its cursor stop: the popup's cursor on `quit` marks it.
            verify(!bs[1].hasCursor);
            f.cursorKey = "quit";
            verify(bs[1].hasCursor);
            // Not running: nothing to quit; the keys button stays.
            f.running = false;
            compare(buttons(f).map(function (x) {
                return x.Accessible.name;
            }), ["Hide the keys"]);
            verify(!f.quitNow());
            compare(bus.calls.length, before + 3);
        }

        // The head's buttons: open omaseed, then the gear beside it, the same kind of button
        // with its name, tooltip and key; on the settings page the gear alone, the way back.
        function test_the_head() {
            var main = Status.headButtons("main", true);
            compare(main.map(function (b) {
                return b.id;
            }), ["open", "gear"]);
            compare(main[0].name, "Open omaseed");
            compare(main[0].tooltip, "Open omaseed (o)");
            compare(main[1].icon, "gear");
            compare(main[1].name, "Widget settings");
            compare(main[1].tooltip, "Widget settings (shift+,)");
            compare(main[1].description, "shortcut shift+,");
            // Not running: start omaseed, and the gear all the same.
            var stopped = Status.headButtons("main", false);
            compare(stopped[0].name, "Start omaseed");
            compare(stopped[1].name, "Widget settings");
            var settings = Status.headButtons("settings", true);
            compare(settings.length, 1);
            compare(settings[0].id, "gear");
            compare(settings[0].name, "Back to the popup");
            compare(settings[0].tooltip, "Back to the popup (esc)");
            compare(settings[0].description, "shortcut esc");
        }
    }
}
