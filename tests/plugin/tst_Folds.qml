import QtQuick
import QtTest
import "../../plugin"
import "../../plugin/Format.js" as Format
import "../../plugin/Status.js" as Status

// DECISIONS C67, amended 2026-12-08: every block of the popup folds from its head and the
// widget remembers it. The folds as folds.json keeps them, `space` and `z`, the stops a
// folded block leaves, where the cursor opens with the rows folded, the line each block
// keeps, and the head itself (FoldHead.qml) in both skins.
Item {
    id: stage
    width: 420
    height: 400

    Component {
        id: headC
        FoldHead {
            width: 400
            title: "speeds"
            property int toggles: 0
            onToggled: toggles++
        }
    }

    Component {
        id: speedC
        SpeedMode {
            width: 380
            reachable: true
            green: "#00ff00"
            yellow: "#ffff00"
            foreground: "#ffffff"
        }
    }

    function status(alt) {
        var a = { on: false, pick: "off", until: "", byHand: false, kind: "turtle", then: "normal" };
        for (var k in alt)
            a[k] = alt[k];
        return { v: 3, t: 0, alt: a, paused: { count: 0 } };
    }

    // The stops a popup has with these folds: two segments, two rows, a group of two.
    function stops(folds) {
        return Status.popupStops({
            ask: false,
            speed: ["seg:off", "seg:turtle"],
            menu: ["row:pause", "row:add"],
            groups: [{ key: "fold:arriving", hash: "", block: "arriving" }, { key: "arr:d", hash: "d", block: "arriving" }],
            folds: folds
        });
    }

    function keysOf(list) {
        return list.map(function (t) {
            return t.key;
        });
    }

    TestCase {
        name: "PluginFolds"
        when: windowShown

        function findAll(item, pred) {
            var out = [];
            if (pred(item))
                out.push(item);
            var kids = item.children || [];
            for (var i = 0; i < kids.length; i++)
                out = out.concat(findAll(kids[i], pred));
            return out;
        }

        function isShown(item) {
            for (var p = item; p; p = p.parent)
                if (!p.visible)
                    return false;
            return true;
        }

        function shownText(item, text) {
            var found = findAll(item, function (it) {
                return it.text === text && it.textFormat !== undefined && isShown(it);
            });
            return found.length > 0 ? found[0] : null;
        }

        // Remembered: folds.json's text read back as it was left; all open the first time;
        // the folds of before C67 and anything not a boolean dropped.
        function test_folds_as_saved() {
            var fresh = Status.foldsFrom(null);
            compare(Object.keys(fresh).sort(), Status.FOLD_IDS.concat([Status.KEYS_FOLD]).sort());
            for (var i = 0; i < Status.FOLD_IDS.length; i++)
                verify(!fresh[Status.FOLD_IDS[i]]);
            var left = Status.toggleFold(Status.toggleFold(fresh, "speed"), "torrents");
            var text = JSON.stringify(left) + "\n";
            var back = Status.foldsFrom(Status.parse(text));
            compare(back, left);
            verify(back.speed && back.torrents && !back.needs);
            var old = Status.foldsFrom(Status.parse('{"share": true, "lately": true, "speed": "yes", "landed": true}'));
            verify(!("share" in old) && !("lately" in old));
            verify(!old.speed);
            verify(old.landed);
            compare(Status.foldsFrom(Status.parse("not json")), fresh);
        }

        // The key lines under the foot (C67, amended 2026-12-08): folded at first, `?` or the
        // foot's "keys" button shows them, folds.json remembers it; `z` leaves them alone.
        function test_the_keys_hidden_at_first_and_remembered() {
            var fresh = Status.foldsFrom(null);
            verify(Status.folded(fresh, "keys"), "hidden at first");
            verify(Status.folded(Status.foldsFrom(Status.parse('{"speed": true}')), "keys"), "a folds.json from before");
            var shown = Status.toggleFold(fresh, Status.KEYS_FOLD);
            verify(!Status.folded(shown, "keys"));
            var back = Status.foldsFrom(Status.parse(JSON.stringify(shown) + "\n"));
            verify(!Status.folded(back, "keys"), "shown, read back shown");
            verify(Status.folded(Status.toggleFold(back, "keys"), "keys"));
            var all = Status.foldAll(back, ["speed", "torrents"]);
            verify(all.speed && all.torrents && !all.keys, "z folds the blocks, not the keys");
        }

        // The key lines never follow the cursor, so they never re-wrap as it moves: one word
        // for ↵ (a head, a segment, a row, the ask, a torrent, quit), `s` listed everywhere.
        function test_the_key_lines_never_follow_the_cursor() {
            var base = { page: "main", running: true, menuOpen: false, paused: false, needsYou: true,
                         reachable: true, canSwitch: true };
            var keys = Status.popupKeys(base);
            var enter = keys.filter(function (k) {
                return k[0] === "↵";
            });
            compare(enter, [["↵", "press"]]);
            verify(keys.some(function (k) {
                return k[0] === "s" && k[1] === "show";
            }));
            verify(keys.some(function (k) {
                return k[0] === "?" && k[1] === "keys";
            }));
            var targets = ["fold:speed", "seg:turtle", "len:1h", "row:add", "ask", "needs:more", "landed:a", "arr:d", "quit", ""];
            for (var i = 0; i < targets.length; i++) {
                var p = JSON.parse(JSON.stringify(base));
                p.cursor = targets[i];
                p.hash = targets[i] === "arr:d" ? "d" : "";
                compare(Status.popupKeys(p), keys, targets[i]);
            }
            // `?` on every page.
            ["settings", "main"].forEach(function (page) {
                verify(Status.popupKeys({ page: page, running: true }).some(function (k) {
                    return k[0] === "?";
                }), page);
            });
            verify(Status.popupKeys({ page: "main", running: true, menuOpen: true }).some(function (k) {
                return k[0] === "?";
            }));
        }

        // `space` and ↵ on a head: one block. `z`: every block drawn, or all open again.
        function test_keys_fold_one_or_all() {
            compare(Status.foldOf("fold:needs"), "needs");
            compare(Status.foldOf("row:add"), "");
            var f = Status.toggleFold({}, "arriving");
            verify(f.arriving);
            verify(!Status.toggleFold(f, "arriving").arriving);
            compare(Status.toggleFold(f, "nope"), f);
            var shown = ["speed", "torrents", "arriving"];
            var all = Status.foldAll(f, shown);
            verify(all.speed && all.torrents && all.arriving);
            verify(!all.needs, "a group not drawn is left as it was");
            var open = Status.foldAll(all, shown);
            verify(!open.speed && !open.torrents && !open.arriving);
        }

        // The heads are j/k stops; a folded block keeps its head and gives up the rest.
        function test_a_folded_block_keeps_only_its_head() {
            compare(keysOf(stops({})), ["fold:speed", "seg:off", "seg:turtle", "fold:torrents", "row:pause", "row:add",
                                        "fold:arriving", "arr:d"]);
            compare(keysOf(stops({ speed: true, torrents: true })), ["fold:speed", "fold:torrents", "fold:arriving", "arr:d"]);
            var s = stops({});
            compare(s[0].section, "fold");
            compare(s[0].block, "speed");
            compare(s[4].section, "menu");
            compare(s[4].block, "torrents");
            compare(s[6].section, "fold");
            compare(s[7].section, "groups");
            compare(s[7].hash, "d");
            var asked = Status.popupStops({ ask: true, folds: {} });
            compare(keysOf(asked), ["ask", "fold:speed", "fold:torrents"]);
            // Quit omaseed, the foot's button, is the last stop while omaseed runs.
            var withQuit = Status.popupStops({ folds: { speed: true, torrents: true }, quit: true });
            compare(keysOf(withQuit), ["fold:speed", "fold:torrents", "quit"]);
            compare(withQuit[2].section, "foot");
        }

        // The cursor opens on Add (MenuRows.openingKey), never on a head; with the rows folded,
        // on the first head instead.
        function test_the_opening_cursor() {
            compare(Status.openingStop(stops({}), "row:add", {}), "row:add");
            compare(Status.openingStop(stops({ speed: true }), "row:add", { speed: true }), "row:add");
            compare(Status.openingStop(stops({ torrents: true }), "row:add", { torrents: true }), "fold:speed");
            compare(Status.openingStop(stops({ speed: true, torrents: true }), "row:add", { speed: true, torrents: true }),
                    "fold:speed");
            // No row that changes nothing (none live): nowhere, as before.
            compare(Status.openingStop(stops({}), "", {}), "");
        }

        // The lines folded blocks keep.
        function test_summary_lines() {
            var turtle = status({ on: true, pick: "turtle", until: "07:00" });
            compare(Status.speedFoldText(turtle, { dl: 2076180, up: 513802 }, true), "turtle until 07:00 · ↓ 1.98 ↑ 0.49 MB/s");
            compare(Status.speedFoldParts(turtle, {}, true)[0].tone, "turtle");
            compare(Status.speedFoldText(status({ on: true, pick: "burst", kind: "burst" }), { dl: 0, up: 0 }, true),
                    "burst until you stop it · ↓ 0 ↑ 0 B/s");
            compare(Status.speedFoldText(status({}), { dl: 831488, up: 40960 }, true), "normal · ↓ 812 ↑ 40 KB/s");
            compare(Status.speedFoldText(status({}), {}, false), Status.SPEED_DEAD_LINE);
            compare(Format.speedPair(1048576, 0), "↓ 1.00 ↑ 0.00 MB/s");

            var rows = Status.launcherRows({ paused: { count: 0 } }, [], true);
            compare(Status.menuFoldSummary(rows), "Pause · Add · Search · Settings");
            var held = Status.launcherRows({ paused: { count: 14 } }, [], true);
            compare(Status.menuFoldSummary(held), "Resume · Add · Search · Settings");

            compare(Status.groupFoldSummary(3, [{ name: "Big Buck Bunny" }, { name: "Sintel" }]), "3 · Big Buck Bunny");
            compare(Status.groupFoldSummary(0, []), "0");
        }

        // The speed block's line drawn: the mode word in its colour.
        function test_speed_summary_in_colour() {
            var b = createTemporaryObject(speedC, stage, { status: status({ on: true, pick: "turtle", until: "07:00" }), speed: { dl: 2076180, up: 513802 } });
            var rich = b.foldSummaryRich();
            verify(rich.indexOf("<font color=\"#ffff00\">turtle</font>") === 0, rich);
            verify(rich.indexOf(" until 07:00 · ↓ 1.98 ↑ 0.49 MB/s") > 0, rich);
        }

        // The head: ▾ open, ▸ folded with its one line; a click, or a screen reader's press,
        // toggles it.
        function test_the_head() {
            var h = createTemporaryObject(headC, stage, { summary: "Pause · Add · Search · Settings", spokenSummary: "Pause · Add · Search · Settings" });
            verify(shownText(h, "SPEEDS") !== null);
            verify(shownText(h, "▾") !== null);
            verify(shownText(h, "Pause · Add · Search · Settings") === null);
            h.folded = true;
            verify(shownText(h, "▸") !== null);
            verify(shownText(h, "Pause · Add · Search · Settings") !== null);
            var head = findAll(h, function (it) {
                return it.Accessible.role === Accessible.Button;
            });
            compare(head.length, 1);
            compare(head[0].Accessible.name, "speeds");
            compare(head[0].Accessible.description, "folded: Pause, Add, Search, Settings");
            head[0].Accessible.pressAction();
            mouseClick(head[0]);
            compare(h.toggles, 2);
        }

        // In the Console skin the heads follow the group heads' tokens: the bar before the
        // title, the caption's weight and track.
        function test_console_head() {
            var h = createTemporaryObject(headC, stage, {});
            var plain = shownText(h, "SPEEDS");
            h.skin.read(readFile("../../src/ui/skins/console/skin.json"));
            var title = shownText(h, "SPEEDS");
            verify(title !== null);
            compare(title.font.weight, h.skin.captionWeight(Font.Normal));
            var bars = findAll(h, function (it) {
                return it.width === h.skin.headBar && it.height === h.skin.headBarHeight && isShown(it);
            });
            verify(h.skin.headBar > 0);
            compare(bars.length, 1);
            verify(plain !== null);
        }

        function readFile(path) {
            var xhr = new XMLHttpRequest();
            xhr.open("GET", Qt.resolvedUrl(path), false);
            xhr.send();
            return xhr.responseText;
        }
    }
}
