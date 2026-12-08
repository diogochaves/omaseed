import QtQuick
import QtTest
import "../../plugin"

// DECISIONS C67 WT9, board 74 §5: the popup's skin from the skin.json omaseed keeps beside
// the status file. Both built-in files as the app ships them, and what is not a skin
// (broken, missing, someone else's) drawn as Omarchy's; then the popup's parts under the
// Console skin: the groups' head (kana, padded count, its bar), the rows' layout (the name
// keeps the line, the fact over its caption at the right) and the cursor's brackets.
Item {
    id: stage
    width: 420
    height: 900

    function readFile(path) {
        var xhr = new XMLHttpRequest();
        xhr.open("GET", Qt.resolvedUrl(path), false);
        xhr.send();
        return xhr.responseText;
    }

    Component {
        id: skinC
        Skin {
            installedFonts: []
        }
    }

    Component {
        id: groupsC
        Groups {
            width: 400
            reachable: true
        }
    }

    Component {
        id: menuC
        MenuRows {
            width: 400
            reachable: true
        }
    }

    readonly property int now: 1789346626

    function status(extra) {
        var s = {
            v: 3,
            t: now,
            counts: { all: 10, stopped: 2 },
            paused: { count: 0 },
            sentence: "",
            needsYou: { count: 2, rows: [
                    { hash: "a", name: "Night of the Living Dead (1968)", meta: "films · 1.42 GB",
                      fact: "missing files", caption: "needs you", sentence: "Its files aren't where qBittorrent left them." },
                    { hash: "b", name: "Field Recordings Vol. 2", meta: "audiobooks · 310 MB",
                      fact: "no access", caption: "stopped", sentence: "qBittorrent can't write in its folder." }] },
            arriving: [],
            landed: [],
            ask: { open: false, words: "", since: 0 }
        };
        for (var k in extra)
            s[k] = extra[k];
        return s;
    }

    TestCase {
        name: "PluginSkin"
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
                return typeof it.text === "string" && it.text === text && it.textFormat !== undefined && isShown(it);
            });
            return found.length > 0 ? found[0] : null;
        }

        function consoleSkin() {
            var skin = createTemporaryObject(skinC, stage);
            skin.read(readFile("../../src/ui/skins/console/skin.json"));
            return skin;
        }

        function test_omarchys_file_is_the_popup_as_drawn() {
            var skin = createTemporaryObject(skinC, stage);
            skin.read(readFile("../../src/ui/skins/omarchy/skin.json"));
            compare(skin.name, "omarchy");
            verify(!skin.labelUpper);
            verify(!skin.titleUpper);
            verify(!skin.rowUpper);
            compare(skin.cutKey, 0);
            compare(skin.cutPanel, 0);
            compare(skin.radius, -1);
            compare(skin.cornerRadius(6), 6);
            compare(skin.kana("needsYou"), "");
            verify(!skin.cursorMark);
            verify(!skin.fixTag);
            verify(!skin.meterDots);
            verify(!skin.needsEdge);
            compare(skin.numeral(2), "2");
            compare(skin.headBar, 0);
            compare(skin.labelFamily("Sans"), "Sans");
        }

        function test_consoles_file() {
            var skin = consoleSkin();
            compare(skin.name, "console");
            verify(skin.labelUpper);
            verify(skin.titleUpper);
            verify(skin.rowUpper);
            compare(skin.labelTrack, 0.16);
            compare(skin.titleTrack, 0.22);
            compare(skin.titleWeight, 700);
            compare(skin.captionTrack(0.14), 0.18);
            compare(skin.cutPanel, 16);
            compare(skin.cutKey, 10);
            compare(skin.radius, 0);
            compare(skin.cornerRadius(6), 0);
            verify(skin.cursorMark);
            verify(skin.fixTag);
            verify(skin.meterDots);
            verify(skin.needsEdge);
            compare(skin.numeral(2), "02");
            compare(skin.numeral(12), "12");
            compare(skin.headBar, 3);
            compare(skin.headBarHeight, 11);
            // The skin's own words; none invented for what it has no word for.
            compare(skin.kana("needsYou"), "要対応");
            compare(skin.kana("arriving"), "受信中");
            compare(skin.kana("landed"), "完了");
            compare(skin.kana("add"), "追加");
            compare(skin.kana("search"), "検索");
            compare(skin.kana("settings"), "設定");
            compare(skin.kana("pause"), "");
            compare(skin.kana("resume"), "");
            compare(skin.cased("Add Torrent", skin.labelUpper), "ADD TORRENT");
        }

        function test_fonts_this_machine_lacks_fall_back() {
            var skin = consoleSkin();
            compare(skin.labelFamily("Sans"), "Sans");
            skin.installedFonts = ["chakra petch", "Share Tech Mono"];
            compare(skin.labelFamily("Sans"), "Chakra Petch");
            compare(skin.valueFamily("Sans"), "Share Tech Mono");
            compare(skin.kanaFamily("Sans"), "Sans");
        }

        function test_what_is_not_a_skin_is_omarchys() {
            var skin = consoleSkin();
            verify(skin.labelUpper);
            // Broken: half a file, as one caught mid-write.
            skin.read("{ \"skin\": \"console\", \"version\": 1, \"label\": { \"case\": ");
            compare(skin.name, "omarchy");
            verify(!skin.labelUpper);
            compare(skin.cutKey, 0);
            // No version, an array, nothing at all.
            skin.read("{ \"skin\": \"console\", \"label\": { \"controlCase\": \"upper\" } }");
            verify(!skin.labelUpper);
            skin.read("[1, 2]");
            compare(skin.name, "omarchy");
            skin.read("");
            compare(skin.name, "omarchy");
            // Missing: the Service clears it.
            skin.read(readFile("../../src/ui/skins/console/skin.json"));
            skin.clear();
            compare(skin.name, "omarchy");
            compare(skin.kana("add"), "");
        }

        function test_unknown_keys_and_wrong_types_are_ignored() {
            var skin = createTemporaryObject(skinC, stage);
            skin.read(JSON.stringify({ skin: "warm", version: 1, future: { x: 1 }, radius: "round",
                                       cut: { key: "big", panel: 12 }, label: { kana: "yes", controlCase: "upper" },
                                       numerals: 2 }));
            compare(skin.name, "warm");
            compare(skin.radius, -1);
            compare(skin.cutKey, 0);
            compare(skin.cutPanel, 12);
            verify(!skin.kanaOn);
            verify(skin.labelUpper);
            verify(!skin.padNumerals);
        }

        // Board 74 `.pop.console .gh`: its bar, the title in caps, the kana, the count padded.
        function test_console_group_head() {
            var g = createTemporaryObject(groupsC, stage, { status: status({}) });
            g.skin.read(readFile("../../src/ui/skins/console/skin.json"));
            verify(shownText(g, "NEEDS YOU") !== null);
            verify(shownText(g, "要対応") !== null);
            verify(shownText(g, "02") !== null);
            var omarchy = createTemporaryObject(groupsC, stage, { status: status({}) });
            verify(shownText(omarchy, "要対応") === null);
            verify(shownText(omarchy, "2") !== null);
        }

        // Board 74 `row()`: the name keeps its line; the meta after it gives way first; the
        // fact sits over its caption at the right, the sentence under the name.
        function test_a_row_gives_the_name_its_line() {
            var g = createTemporaryObject(groupsC, stage, { status: status({}) });
            waitForRendering(g);
            var name = shownText(g, "Night of the Living Dead (1968)");
            var fact = shownText(g, "missing files");
            var caption = shownText(g, "NEEDS YOU".toUpperCase());
            var sentence = shownText(g, "Its files aren't where qBittorrent left them.");
            verify(name && fact && sentence);
            // Not crushed: the whole name drawn.
            compare(name.width, name.implicitWidth);
            // The fact right of the name, over its caption; the sentence under the name.
            var f = fact.mapToItem(g, 0, 0);
            var n = name.mapToItem(g, 0, 0);
            var s = sentence.mapToItem(g, 0, 0);
            verify(f.x >= n.x + name.width, "fact " + f.x + " name ends " + (n.x + name.width));
            verify(s.y > n.y + name.height - 1);
            var captions = findAll(g, function (it) {
                return it.text === "NEEDS YOU" && it.textFormat !== undefined && isShown(it);
            });
            // The group's head and the row's caption.
            compare(captions.length, 2);
            var c = captions[1].mapToItem(g, 0, 0);
            verify(c.y > f.y, "caption under the fact");
            compare(Math.round(c.x + captions[1].width), Math.round(f.x + fact.width));
        }

        function test_console_menu_rows_kana_and_brackets() {
            var m = createTemporaryObject(menuC, stage, { status: status({}), cursorKey: "row:add" });
            m.skin.read(readFile("../../src/ui/skins/console/skin.json"));
            verify(shownText(m, "ADD TORRENT") !== null);
            verify(shownText(m, "追加") !== null);
            verify(shownText(m, "設定") !== null);
            var marks = findAll(m, function (it) {
                return it.shown === true && it.arm !== undefined && isShown(it);
            });
            compare(marks.length, 1);
            var plain = createTemporaryObject(menuC, stage, { status: status({}), cursorKey: "row:add" });
            verify(shownText(plain, "Add Torrent") !== null);
            compare(findAll(plain, function (it) {
                return it.shown === true && it.arm !== undefined;
            }).length, 0);
        }
    }
}
