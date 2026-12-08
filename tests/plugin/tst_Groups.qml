import QtQuick
import QtTest
import "../../plugin"
import "../../plugin/Status.js" as Status

// DECISIONS C67 WT5–WT8, board 74 §3 and §4: what is below the launcher's rows (needs you,
// arriving, landed today, the calm line), the ask band and the mark's corner, from status
// objects. What each shows, its cursor stops, and the call each makes.
Item {
    id: stage
    width: 420
    height: 900

    QtObject {
        id: bus
        property var calls: []
        function showTorrent(hash) {
            calls = calls.concat([["ShowTorrent", hash]]);
        }
        function openFolder(hash) {
            calls = calls.concat([["OpenFolder", hash]]);
        }
        function openNeedsYou() {
            calls = calls.concat([["ActivateAction", "needs-you"]]);
        }
        function openAsk() {
            calls = calls.concat([["ActivateAction", "ask"]]);
        }
    }

    Component {
        id: groupsC
        Groups {
            width: 400
            reachable: true
            service: bus
            property var ranKeys: []
            onRan: function (key) {
                ranKeys = ranKeys.concat([key]);
            }
        }
    }

    Component {
        id: bandC
        AskBand {
            width: 400
            service: bus
            property int ranCount: 0
            onRan: ranCount++
        }
    }

    Component {
        id: markC
        Mark {
            size: 16
            width: 16
            height: 16
        }
    }

    readonly property int now: 1789346626

    function needs(h) {
        return { hash: h, name: "torrent " + h, meta: "films · 2.10 GB", fact: "missing files", caption: "needs you",
                 sentence: "Its files aren't where qBittorrent left them.", fix: "problem:locate", fixWords: "locate…" };
    }

    function status(extra) {
        var s = {
            v: 3,
            t: now,
            counts: { all: 10, stopped: 2 },
            paused: { count: 0 },
            sentence: "",
            needsYou: { count: 0, rows: [] },
            arriving: [],
            landed: [],
            ask: { open: false, words: "", since: 0 }
        };
        for (var k in extra)
            s[k] = extra[k];
        return s;
    }

    TestCase {
        name: "PluginGroups"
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

        function shownTexts(item) {
            return findAll(item, function (it) {
                return it.visible && typeof it.text === "string" && it.text !== "" && it.textFormat !== undefined && isShown(it);
            }).map(function (it) {
                return it.text;
            });
        }

        function isShown(item) {
            for (var p = item; p; p = p.parent)
                if (!p.visible)
                    return false;
            return true;
        }

        function keys(groups) {
            return groups.targets.map(function (t) {
                return t.key;
            });
        }

        function test_all_calm_is_one_line() {
            var g = createTemporaryObject(groupsC, stage, { status: status({ landed: [] }) });
            verify(g.calm);
            compare(keys(g), []);
            var texts = shownTexts(g);
            compare(texts, ["nothing arriving · nothing landed today"]);
        }

        function test_needs_you_shows_only_while_any_and_says_the_rest() {
            var s = status({ needsYou: { count: 5, rows: [needs("a"), needs("b"), needs("c")] } });
            var g = createTemporaryObject(groupsC, stage, { status: s });
            verify(!g.calm);
            compare(keys(g), ["needs:a", "needs:b", "needs:c", "needs:more"]);
            var texts = shownTexts(g);
            verify(texts.indexOf("NEEDS YOU") >= 0, texts);
            verify(texts.indexOf("5 fixes wait") >= 0, texts);
            verify(texts.indexOf("and 2 more in omaseed ›") >= 0, texts);
            verify(texts.indexOf("missing files") >= 0, texts);
            // No arriving and no landed: their heads are hidden.
            verify(texts.indexOf("ARRIVING") < 0, texts);
            verify(texts.indexOf("LANDED TODAY") < 0, texts);

            // WT6: ↵ raises omaseed on the torrent; "and N more" on its needs-you group.
            verify(g.activate("needs:b"));
            verify(g.activate("needs:more"));
            compare(bus.calls, [["ShowTorrent", "b"], ["ActivateAction", "needs-you"]]);
            compare(g.ranKeys, ["needs:b", "needs:more"]);
            // `s` shows; "and N more" has no torrent.
            bus.calls = [];
            verify(g.show("needs:a"));
            verify(!g.show("needs:more"));
            compare(bus.calls, [["ShowTorrent", "a"]]);
        }

        function test_arriving_and_landed() {
            var s = status({
                arriving: [
                    { kind: "download", hash: "d", name: "Big Buck Bunny", meta: "films · 1.96 GB", fact: "3 min", caption: "to ready",
                      sentence: "48.9 % of 1.96 GB · from 3 seeds at 1.40 MB/s", progress: 0.489 },
                    { kind: "move", job: "folder", name: "12 torrents to films", meta: "a move", fact: "5 of 12", caption: "there",
                      sentence: "moving · 41 GB of 96 GB", progress: 0.43 }],
                landed: [
                    { hash: "l1", name: "Night of the Living Dead", meta: "films · 1.42 GB", at: now - 60, path: "/d/n" },
                    { hash: "l2", name: "Field Recordings", meta: "audiobooks · 310 MB", at: now - 600, path: "/d/f" },
                    { hash: "l3", name: "Third", meta: "", at: now - 900, path: "/d/t" }]
            });
            var g = createTemporaryObject(groupsC, stage, { status: s, landedCount: 2 });
            // A move has no torrent to show: no stop. Landed: two rows of three.
            compare(keys(g), ["arr:d", "landed:l1", "landed:l2"]);
            var texts = shownTexts(g);
            verify(texts.indexOf("ARRIVING") >= 0, texts);
            verify(texts.indexOf("LANDED TODAY") >= 0, texts);
            verify(texts.indexOf("in films · ↵ opens its folder") >= 0, texts);
            verify(texts.indexOf("Third") < 0, texts);
            verify(texts.indexOf("NEEDS YOU") < 0, texts);
            // ↵ on a landed row opens its folder; on a download shows it.
            verify(g.activate("landed:l2"));
            verify(g.activate("arr:d"));
            compare(bus.calls, [["OpenFolder", "l2"], ["ShowTorrent", "d"]]);
            // landedCount 0 hides the group.
            g.landedCount = 0;
            compare(keys(g), ["arr:d"]);
        }

        function test_nothing_acts_while_the_server_does_not_answer() {
            var s = status({ needsYou: { count: 1, rows: [needs("a")] } });
            var g = createTemporaryObject(groupsC, stage, { status: s, reachable: false });
            compare(keys(g), []);
            verify(!g.activate("needs:a"));
            compare(bus.calls, []);
        }

        // WT7: the band shows only while an ask is open, says its words and wait, and ↵ brings
        // the ask window forward; nothing answers it here.
        function test_the_ask_band() {
            var band = createTemporaryObject(bandC, stage, { status: status({}), now: now });
            verify(!band.visible);
            verify(!band.activate());
            band.status = status({ ask: { open: true, words: "Claude asks to move 3 torrents to films", since: now - 42 } });
            verify(band.visible);
            var texts = shownTexts(band);
            compare(texts, ["?", "Claude asks to move 3 torrents to films", "waiting 0:42 · answered in the ask window", "show the ask ↵"]);
            verify(band.activate());
            compare(bus.calls, [["ActivateAction", "ask"]]);
            compare(band.ranCount, 1);
            compare(band.Accessible.name, "Claude asks to move 3 torrents to films");
        }

        // WT8: the corner's count is drawn over the mark, never changing its size.
        function test_the_marks_corner_never_reflows() {
            var mark = createTemporaryObject(markC, stage);
            compare(mark.implicitWidth, 16);
            var texts = shownTexts(mark);
            compare(texts, []);
            mark.badge = "2";
            compare(shownTexts(mark), ["2"]);
            compare(mark.implicitWidth, 16);
            compare(mark.implicitHeight, 16);
        }
    }
}
