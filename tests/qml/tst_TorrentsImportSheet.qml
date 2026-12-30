pragma ComponentBehavior: Bound
import QtQuick
import QtTest
import Omaseed.Kit
import Omaseed.Views

// `Views/TorrentsImportSheet.qml` (#33, docs/24 §5): the preview of a torrents import. The plan
// as the mock's table (new, skipped, links, unfinished); "from → to" rows prefilled from a path
// map, edited in place, "+ another" for more, and the "!" line following them; D6 a's "then"
// choice; the "+" line for categories and tags; the button counts what is sent, and nothing to
// send offers nothing.
TestCase {
    id: testCase

    height: 900
    name: "TorrentsImportSheet"
    visible: true
    when: windowShown
    width: 1100

    Component {
        id: sheetComponent

        TorrentsImportSheet {
            anchors.fill: parent
            // App's count, without a file read: rows covering "/data/torrents" leave none.
            notesFor: list => {
                const active = list.filter(r => r.from.length > 0 && r.to.length > 0);
                if (active.length === 0)
                    return "save paths are kept as they are in the file";
                return active.some(r => r.from === "/data/torrents") ? ""
                                                                     : "21 save paths don't start with " + active[0].from + " and are kept as they are";
            }
        }
    }

    function info() {
        return {
            "ok": true,
            "title": "Import 312 torrents into home",
            "sub": "From torrents-home-2026-10-03.omaseed-torrents (qBittorrent 5.1.2).",
            "plan": [
                { "key": "new", "label": "new to home", "verb": "added", "count": 296, "sizeText": "2.3 TB", "dim": false },
                { "key": "present", "label": "already in home (same hash)", "verb": "skipped", "count": 13, "sizeText": "96 GB", "dim": true },
                { "key": "magnets", "label": "magnets without metadata", "verb": "added as links", "count": 3, "sizeText": "—", "dim": false }
            ],
            "paths": [{ "from": "/data/torrents", "to": "/mnt/media/torrents", "source": "home" }],
            "created": "4 categories and 7 tags they use are created first",
            "importCount": 299,
            "check": true
        };
    }

    function cell(sheet, key, name) {
        return findChild(findChild(sheet, "planRow-" + key), name).text;
    }

    function test_the_plan_as_the_mock_has_it() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(info());
        verify(sheet.opened);
        compare(sheet.title, "Import 312 torrents into home");
        compare(cell(sheet, "new", "planLabel"), "new to home");
        compare(cell(sheet, "new", "planVerb"), "added");
        compare(cell(sheet, "new", "planCount"), "296");
        compare(cell(sheet, "new", "planSize"), "2.3 TB");
        compare(cell(sheet, "present", "planVerb"), "skipped");
        compare(cell(sheet, "magnets", "planVerb"), "added as links");
        compare(cell(sheet, "magnets", "planSize"), "—");
        compare(findChild(sheet, "importCreated").text, "4 categories and 7 tags they use are created first");
        compare(sheet.importText, "import 299");
        verify(!sheet.actions[1].disabled);
    }

    // D7 a: the prefilled row says where it came from; an edit is the sheet's at once, and the
    // "!" line follows it.
    // #422: the damaged torrents the file left out; nothing when there were none.
    function test_what_the_file_left_out_is_said() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(info());
        verify(!findChild(sheet, "importLeftOut").visible);
        const line = "2 torrents aren't in this file: their .torrent files were damaged when it was made";
        sheet.openFor(Object.assign(info(), { "leftOut": line }));
        verify(findChild(sheet, "importLeftOut").visible);
        compare(findChild(sheet, "importLeftOut").text, line);
    }

    function test_path_rows_follow_edits() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(info());
        const from = sheet.fieldAt(0, "from");
        const to = sheet.fieldAt(0, "to");
        compare(from.text, "/data/torrents");
        compare(to.text, "/mnt/media/torrents");
        compare(findChild(sheet, "pathSource").text, "from home's path map");
        verify(!findChild(sheet, "pathsNote").visible);
        from.text = "/data";
        compare(sheet.rows[0].from, "/data");
        compare(findChild(sheet, "pathsNote").text, "21 save paths don't start with /data and are kept as they are");
        tryVerify(() => findChild(sheet, "pathsNote").visible);
        // #79: the note is text a screen reader hears.
        compare(findChild(sheet, "pathsNote").Accessible.role, Accessible.StaticText);
        compare(findChild(sheet, "pathsNote").Accessible.name, findChild(sheet, "pathsNote").text);
        to.text = "";
        compare(findChild(sheet, "pathsNote").text, "save paths are kept as they are in the file");
        // Half a row sends nothing.
        compare(sheet.choice().rows, []);
    }

    // Opened again (the same file once more), the rows are the new read's, not what was typed.
    function test_opened_again_shows_the_new_rows() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const first = info();
        first.paths = [{ "from": "/data/torrents", "to": "", "source": "" }];
        sheet.openFor(first);
        sheet.fieldAt(0, "to").text = "/mnt/typed";
        compare(sheet.rows[0].to, "/mnt/typed");
        sheet.close();
        sheet.openFor(first);
        compare(sheet.rows[0].to, "");
        tryCompare(sheet.fieldAt(0, "to"), "text", "");
    }

    function test_another_row_is_added_and_focused() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(info());
        sheet.addRow();
        compare(sheet.rows.length, 2);
        tryVerify(() => sheet.fieldAt(1, "from") !== null && sheet.fieldAt(1, "from").editing);
        // The first row kept what it had.
        compare(sheet.fieldAt(0, "to").text, "/mnt/media/torrents");
        sheet.fieldAt(1, "from").text = "/data/music";
        sheet.fieldAt(1, "to").text = "/srv/music";
        compare(sheet.choice().rows, [{ "from": "/data/torrents", "to": "/mnt/media/torrents" },
                                      { "from": "/data/music", "to": "/srv/music" }]);
    }

    // D6 a: checking and starting the complete ones is the default; the other chip leaves all
    // of them stopped.
    function test_then_picks_one() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(info());
        verify(findChild(sheet, "thenCheck").selected);
        verify(!findChild(sheet, "thenStopped").selected);
        const stopped = findChild(sheet, "thenStopped");
        stopped.forceActiveFocus();
        keyClick(Qt.Key_Space);
        verify(stopped.selected);
        verify(!findChild(sheet, "thenCheck").selected);
        compare(sheet.choice().check, false);
    }

    function test_import_closes_and_hands_over() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const applied = createTemporaryObject(spyComponent, testCase, {
                                                  "target": sheet,
                                                  "signalName": "applied"
                                              });
        sheet.openFor(info());
        sheet.actionTriggered(sheet.importText);
        compare(applied.count, 1);
        verify(!sheet.opened);
    }

    // Everything already there: nothing to import, and the button says so.
    function test_nothing_to_import_offers_nothing() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const all = info();
        all.plan[0].count = 0;
        all.importCount = 0;
        all.created = "";
        sheet.openFor(all);
        compare(sheet.importText, "nothing to import");
        verify(sheet.actions[1].disabled);
        verify(!findChild(sheet, "importCreated").visible);
        sheet.actionTriggered(sheet.importText);
        verify(sheet.opened);
    }

    /// A Transmission's file read for a qBittorrent (docs/57 §5, C40 X4, X5), as App hands it.
    function crossingInfo() {
        const map = info();
        map.sub = "From box's export of 11 Nov 2026 10:00, box.omaseed-torrents · Transmission 4.1.3";
        map.crossing = true;
        map.engine = "Transmission";
        map.namesTitle = "categories and tags";
        map.names = [
            { "name": "music", "kind": "label", "to": "category music", "left": false },
            { "name": "flac", "kind": "label", "to": "tag flac", "left": false },
            { "name": "Field Recordings", "kind": "label", "to": "left behind", "left": true }
        ];
        map.lostTitle = "can't be kept on qBittorrent";
        map.losses = [];
        map.kept = "Everything in the file has a place on qBittorrent.";
        return map;
    }

    // C40 X4, X5: a file another engine wrote shows what its names become and what can't be
    // kept; the head names the engine.
    function test_a_crossing_shows_names_and_losses() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(crossingInfo());
        verify(sheet.subtitle.endsWith("· Transmission 4.1.3"));
        tryVerify(() => findChild(sheet, "namesTitle").visible);
        compare(findChild(sheet, "namesTitle").text, "categories and tags");
        const first = findChild(sheet, "nameRow-0");
        compare(findChild(first, "nameFrom").text, "music");
        compare(findChild(first, "nameKind").text, "label");
        compare(findChild(first, "nameTo").text, "category music");
        compare(first.Accessible.name, "music label");
        compare(first.Accessible.description, "category music");
        compare(findChild(findChild(sheet, "nameRow-1"), "nameTo").text, "tag flac");
        const left = findChild(findChild(sheet, "nameRow-2"), "nameTo");
        compare(left.text, "left behind");
        verify(left.dim);
        verify(!findChild(sheet, "namesMore").visible);
        // Nothing lost: the one line, no "!" rows.
        verify(findChild(sheet, "lostTitle").visible);
        compare(findChild(sheet, "lostTitle").text, "can't be kept on qBittorrent");
        tryVerify(() => findChild(sheet, "lossNone").visible);
        compare(findChild(sheet, "lossNone").text, "Everything in the file has a place on qBittorrent.");
        compare(findChild(sheet, "lossNone").Accessible.role, Accessible.StaticText);
        compare(findChild(sheet, "lossRow-0"), null);
    }

    // X5: one counted line per thing the server can't keep, in place of the all-fine line.
    function test_a_crossing_lists_what_cant_be_kept() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const map = crossingInfo();
        map.namesTitle = "labels";
        map.lostTitle = "can't be kept on Deluge";
        map.losses = ["14 have a seeding-time limit: Deluge has none", "9 have an idle limit: Deluge has none"];
        map.kept = "";
        sheet.openFor(map);
        compare(findChild(sheet, "namesTitle").text, "labels");
        tryVerify(() => findChild(sheet, "lossRow-1") !== null);
        const line = findChild(findChild(sheet, "lossRow-0"), "lossText");
        compare(line.text, "14 have a seeding-time limit: Deluge has none");
        compare(line.Accessible.name, line.text);
        compare(findChild(findChild(sheet, "lossRow-1"), "lossText").text, "9 have an idle limit: Deluge has none");
        verify(!findChild(sheet, "lossNone").visible);
    }

    // docs/57 §5 on a Transmission (C40 X4, X5): a qBittorrent's file. The head names the
    // target and the file's engine; the block is "labels", the category and the tags each a
    // label; what Transmission can't keep is counted; the "then" choice is the same; and
    // nothing is created first, so there is no "+" line.
    function test_a_qbittorrents_file_on_a_transmission() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const map = info();
        map.title = "Import 312 torrents into shed";
        map.sub = "From attic's export of 11 Nov 2026 10:00, torrents-attic-2026-11-11.omaseed-torrents · qBittorrent 5.3.0";
        map.plan[1].label = "already in shed (same hash)";
        map.created = "";
        map.engine = "qBittorrent";
        map.crossing = true;
        map.namesTitle = "labels";
        map.names = [
            { "name": "music", "kind": "category", "to": "label music", "left": false },
            { "name": "flac", "kind": "tag", "to": "label flac", "left": false }
        ];
        map.lostTitle = "can't be kept on Transmission";
        map.losses = ["14 have a seeding-time limit: Transmission has none",
            "6 do something other than stop at their limit: Transmission only stops",
            "120 are managed automatically by their category's folder: they keep the folder they are in"];
        map.kept = "";
        sheet.openFor(map);
        compare(sheet.title, "Import 312 torrents into shed");
        verify(sheet.subtitle.endsWith("· qBittorrent 5.3.0"));
        tryVerify(() => findChild(sheet, "namesTitle").visible);
        compare(findChild(sheet, "namesTitle").text, "labels");
        const first = findChild(sheet, "nameRow-0");
        compare(findChild(first, "nameFrom").text, "music");
        compare(findChild(first, "nameKind").text, "category");
        compare(findChild(first, "nameTo").text, "label music");
        const second = findChild(sheet, "nameRow-1");
        compare(findChild(second, "nameKind").text, "tag");
        compare(findChild(second, "nameTo").text, "label flac");
        compare(findChild(sheet, "lostTitle").text, "can't be kept on Transmission");
        tryVerify(() => findChild(sheet, "lossRow-2") !== null);
        compare(findChild(findChild(sheet, "lossRow-1"), "lossText").text,
                "6 do something other than stop at their limit: Transmission only stops");
        verify(!findChild(sheet, "lossNone").visible);
        // The same choice, on by default.
        compare(findChild(sheet, "thenCheck").text, "check files, start the complete ones");
        compare(findChild(sheet, "thenStopped").text, "leave them stopped");
        verify(sheet.check);
        // Nothing to create first on a Transmission.
        verify(!findChild(sheet, "importCreated").visible);
        compare(sheet.importText, "import 299");
    }

    // docs/57 §5 on a Deluge (C40 X4, X5, X6): a qBittorrent's file. The block is "labels":
    // the category becomes the one label, in Deluge's spelling, and a tag is left behind,
    // dim; the "+" line counts the labels made first; what Deluge can't keep is counted.
    function delugeInfo() {
        const map = info();
        map.title = "Import 312 torrents into cellar";
        map.sub = "From attic's export of 11 Nov 2026 10:00, torrents-attic-2026-11-11.omaseed-torrents · qBittorrent 5.3.0";
        map.plan[1].label = "already in cellar (same hash)";
        map.created = "2 labels they use are made first";
        map.engine = "qBittorrent";
        map.crossing = true;
        map.namesTitle = "labels";
        map.names = [
            { "name": "music", "kind": "category", "to": "label music", "left": false },
            { "name": "Field Recordings", "kind": "category", "to": "label field-recordings", "left": false },
            { "name": "Field Recordings", "kind": "tag", "to": "left behind", "left": true }
        ];
        map.namesWarning = "";
        map.lostTitle = "can't be kept on Deluge";
        map.losses = ["31 have tags or labels Deluge can't keep: it keeps one label",
            "9 have an idle limit: Deluge has none", "14 have a seeding-time limit: Deluge has none",
            "6 do something other than stop at their limit: Deluge stops or removes"];
        map.kept = "";
        return map;
    }

    function test_a_qbittorrents_file_on_a_deluge() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(delugeInfo());
        compare(sheet.title, "Import 312 torrents into cellar");
        tryVerify(() => findChild(sheet, "namesTitle").visible);
        compare(findChild(sheet, "namesTitle").text, "labels");
        const first = findChild(sheet, "nameRow-0");
        compare(findChild(first, "nameFrom").text, "music");
        compare(findChild(first, "nameKind").text, "category");
        compare(findChild(first, "nameTo").text, "label music");
        verify(!findChild(first, "nameTo").dim);
        const spelled = findChild(sheet, "nameRow-1");
        compare(findChild(spelled, "nameFrom").text, "Field Recordings");
        compare(findChild(spelled, "nameTo").text, "label field-recordings");
        const left = findChild(sheet, "nameRow-2");
        compare(findChild(left, "nameKind").text, "tag");
        compare(findChild(left, "nameTo").text, "left behind");
        verify(findChild(left, "nameTo").dim);
        // The plugin is on: no warning.
        verify(!findChild(sheet, "namesWarningRow").visible);
        compare(findChild(sheet, "lostTitle").text, "can't be kept on Deluge");
        tryVerify(() => findChild(sheet, "lossRow-3") !== null);
        compare(findChild(findChild(sheet, "lossRow-0"), "lossText").text,
                "31 have tags or labels Deluge can't keep: it keeps one label");
        compare(findChild(findChild(sheet, "lossRow-3"), "lossText").text,
                "6 do something other than stop at their limit: Deluge stops or removes");
        verify(!findChild(sheet, "lossNone").visible);
        // Deluge needs a label made before a torrent has it.
        verify(findChild(sheet, "importCreated").visible);
        compare(findChild(sheet, "importCreated").text, "2 labels they use are made first");
    }

    // C40 X6: the Label plugin is off. Said under the names, before the import; nothing is
    // made first. The names block still says what each would become.
    function test_a_deluge_with_its_label_plugin_off_warns() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const map = delugeInfo();
        map.namesWarning = "Deluge's Label plugin is off: no label will be set.";
        map.created = "";
        sheet.openFor(map);
        tryVerify(() => findChild(sheet, "namesWarningRow").visible);
        const warning = findChild(sheet, "namesWarning");
        compare(warning.text, "Deluge's Label plugin is off: no label will be set.");
        // Under the names, above what can't be kept.
        tryVerify(() => warning.mapToItem(sheet, 0, 0).y > findChild(sheet, "nameRow-2").mapToItem(sheet, 0, 0).y);
        tryVerify(() => warning.mapToItem(sheet, 0, 0).y < findChild(sheet, "lostTitle").mapToItem(sheet, 0, 0).y);
        verify(!findChild(sheet, "importCreated").visible);

        // A Deluge's own file: neither block, the warning alone.
        const same = info();
        same.created = "";
        same.namesWarning = map.namesWarning;
        sheet.openFor(same);
        verify(!findChild(sheet, "namesTitle").visible);
        tryVerify(() => findChild(sheet, "namesWarningRow").visible);
    }

    // More names than the block lists: the first eight, then how many more.
    function test_a_crossing_folds_many_names() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const map = crossingInfo();
        map.names = [];
        for (let i = 0; i < 11; i++)
            map.names.push({ "name": "label-" + i, "kind": "label", "to": "tag label-" + i, "left": false });
        sheet.openFor(map);
        tryVerify(() => findChild(sheet, "nameRow-7") !== null);
        compare(findChild(sheet, "nameRow-8"), null);
        tryVerify(() => findChild(sheet, "namesMore").visible);
        compare(findChild(sheet, "namesMore").text, "and 3 more");
    }

    // A file of the server's own engine: neither block.
    function test_the_same_engine_shows_neither_block() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(info());
        verify(!findChild(sheet, "namesTitle").visible);
        verify(!findChild(sheet, "lostTitle").visible);
        verify(!findChild(sheet, "lossNone").visible);
        verify(!findChild(sheet, "namesMore").visible);
        verify(!findChild(sheet, "namesWarningRow").visible);
        compare(findChild(sheet, "nameRow-0"), null);
    }

    // C62 XC1, XC2 b: App's lines are {text, mark}, a red × for what can't be added and a
    // yellow ! for the rest, recounted as a save-path row changes (#349).
    function test_red_and_yellow_marks_follow_the_rows() {
        const sheet = createTemporaryObject(sheetComponent, testCase, {
            "lossesFor": list => {
                const seen = list.some(r => r.to.startsWith("/srv"));
                return [{ "text": "2 can't be added: Transmission reads no v2-only torrent, nor a hybrid whose padding repeats a name", "mark": "red" },
                        { "text": seen ? "1 has padding between its files: … omaseed writes it beside its files" : "1 has padding between its files: … It stays stopped short of 100 %", "mark": "yellow" }];
            }
        });
        const map = crossingInfo();
        map.paths = [{ "from": "/data/torrents", "to": "/srv/torrents", "source": "" }];
        map.kept = "";
        sheet.openFor(map);
        tryVerify(() => findChild(sheet, "lossRow-1") !== null);
        const red = findChild(findChild(sheet, "lossRow-0"), "lossMark");
        const yellow = findChild(findChild(sheet, "lossRow-1"), "lossMark");
        verify(Qt.colorEqual(red.color, Theme.red));
        compare(red.text, Glyphs.close);
        verify(Qt.colorEqual(yellow.color, Theme.yellow));
        compare(yellow.text, "!");
        verify(findChild(findChild(sheet, "lossRow-0"), "lossText").text.startsWith("2 can't be added"));
        verify(findChild(findChild(sheet, "lossRow-1"), "lossText").text.endsWith("beside its files"));
        verify(!findChild(sheet, "lossNone").visible);
        // The row sent elsewhere: the line says they stay stopped.
        sheet.setRow(0, "to", "/elsewhere");
        tryVerify(() => findChild(findChild(sheet, "lossRow-1"), "lossText").text.endsWith("short of 100 %"));
    }

    /// A qBittorrent's file on a Transmission that names unfinished files .part (C64), as App
    /// hands it: one line with the keep-their-names switch.
    function partialNamesInfo() {
        const map = crossingInfo();
        map.lostTitle = "can't be kept on Transmission";
        map.kept = "";
        map.losses = [{ "text": "1 will stay short of 100 %: Transmission names its unfinished files .part, and qBittorrent would then no longer find them", "mark": "yellow", "toggle": "keepNames" }];
        return map;
    }

    // C64: the line, its yellow mark and its switch, on.
    function test_partial_names_line_offers_its_switch() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(partialNamesInfo());
        tryVerify(() => findChild(sheet, "lossRow-0") !== null);
        const row = findChild(sheet, "lossRow-0");
        verify(findChild(row, "lossText").text.startsWith("1 will stay short of 100 %: Transmission names"));
        const mark = findChild(row, "lossMark");
        verify(Qt.colorEqual(mark.color, Theme.yellow));
        compare(mark.text, "!");
        const toggle = findChild(row, "keepNamesSwitch");
        verify(toggle.visible);
        verify(toggle.checked);
        compare(toggle.text, "keep their names");
        compare(sheet.choice().keepNames, true);
    }

    // C64: off reaches the choice (by the keyboard: tab order, space), and a sheet opened again
    // has it on.
    function test_the_switch_reaches_the_choice() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        sheet.openFor(partialNamesInfo());
        tryVerify(() => findChild(sheet, "lossRow-0") !== null);
        const toggle = findChild(findChild(sheet, "lossRow-0"), "keepNamesSwitch");
        // In the sheet's own tab cycle (Sheet takes `activeFocusOnTab` off what it collects).
        verify(sheet.focusables().indexOf(toggle) >= 0);
        toggle.forceActiveFocus();
        keyClick(Qt.Key_Space);
        verify(!toggle.checked);
        verify(!sheet.keepNames);
        compare(sheet.choice().keepNames, false);
        keyClick(Qt.Key_Space);
        verify(toggle.checked);
        compare(sheet.choice().keepNames, true);
        keyClick(Qt.Key_Space);
        compare(sheet.choice().keepNames, false);
        sheet.openFor(partialNamesInfo());
        verify(sheet.keepNames);
        tryVerify(() => findChild(findChild(sheet, "lossRow-0"), "keepNamesSwitch").checked);
    }

    // A line without `toggle` draws no switch, and the choice says nothing of it.
    function test_no_switch_without_the_line() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        const map = crossingInfo();
        map.kept = "";
        map.losses = [{ "text": "1 has padding between its files: It stays stopped short of 100 %", "mark": "yellow" }, "9 have an idle limit"];
        sheet.openFor(map);
        tryVerify(() => findChild(sheet, "lossRow-1") !== null);
        verify(!findChild(findChild(sheet, "lossRow-0"), "keepNamesSwitch").visible);
        verify(!findChild(findChild(sheet, "lossRow-1"), "keepNamesSwitch").visible);
        verify(!("keepNames" in sheet.choice()));
        verify(sheet.focusables().indexOf(findChild(findChild(sheet, "lossRow-0"), "keepNamesSwitch")) < 0);
    }

    Component {
        id: spyComponent

        SignalSpy {}
    }
}
