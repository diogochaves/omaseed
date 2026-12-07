import QtQuick
import QtTest
import Omaseed
import Omaseed.Kit
import Omaseed.Views

// DECISIONS C24 H3–H4 (#168): the library's three displays in the window, on the demo
// library. Rows grouped under the five questions and space (C32 D12 a) are faces of the table: the
// table keeps the cursor, the selection and the keys, so j/k, space, the click rules, the
// action bar and the outcome strip's "show" hold in each. The display is remembered per scope;
// rows for a new install, the table for an existing one. The whole runner shares one App, so
// every case leaves it on the table, as ctest starts it (tests/CMakeLists.txt).
TestCase {
    id: testCase

    height: 820
    name: "Library"
    visible: true
    when: windowShown
    width: 1360

    MainView {
        id: view

        anchors.fill: parent
        focus: true
    }

    function initTestCase() {
        App.loadDemo(16);
    }

    function init() {
        testCase.width = 1360;
        testCase.height = 820;
        view.actionsMenuPanel.close();
        view.displayMenu.close();
        view.renameSheetPanel.close();
        view.table.cancelRename();
        view.table.clearSelection();
        App.outcomes.clear();
        App.filtered.text = "";
        App.filtered.question = TorrentFilterModel.AnyQuestion;
        App.filtered.folder = "";
        App.filtered.clearCategory();
        App.filtered.clearTag();
        App.filtered.clearTracker();
        App.filtered.setSortByRoleName("name");
        App.filtered.sortOrder = Qt.AscendingOrder;
        App.resetDisplays(true);
        view.setView("library");
        view.table.moveCursorTo(0);
        view.table.forceActiveFocus();
    }

    function cleanupTestCase() {
        App.resetDisplays(true);
    }

    function rowsShown(): void {
        App.setDisplay("rows");
        compare(App.display, "rows");
        verify(view.libraryRows.visible);
        compare(view.table.face, view.libraryRows);
        waitForRendering(view);
    }

    /// The delegate drawing proxy row `row` in the rows display.
    function rowItem(row: int): Item {
        return findChild(view.libraryRows, "libraryRow_" + row);
    }

    /// The first row of the next group after the one `row` is in.
    function groupStarts(): var {
        return App.filtered.groups.map(group => group.first);
    }

    // H4: rows for a new install, the table for an existing one, through the window.
    function test_a_new_install_shows_rows_an_existing_one_the_table() {
        App.resetDisplays(false);
        compare(App.display, "rows");
        compare(App.filtered.groupBy, TorrentFilterModel.ByQuestion);
        compare(view.table.face, view.libraryRows);
        verify(view.libraryRows.visible);
        compare(view.titleBar.displayTool.text, "rows · name ▾");
        App.resetDisplays(true);
        compare(App.display, "table");
        compare(App.filtered.groupBy, TorrentFilterModel.NoGroups);
        compare(view.table.face, null);
        verify(!view.libraryRows.visible);
        verify(findChild(view.table, "rows").visible);
        compare(view.titleBar.displayTool.text, "table · name ▾");
    }

    // H3: rows grouped under the questions, in the rail's order, each under its head; the
    // table stays one sorted list.
    function test_rows_are_grouped_under_the_questions() {
        testCase.rowsShown();
        const groups = App.filtered.groups;
        verify(groups.length >= 3, "the demo answers fewer than 3 questions");
        for (let i = 1; i < groups.length; ++i)
            verify(groups[i].question > groups[i - 1].question, "the groups out of the rail's order");
        let first = 0;
        for (const group of groups) {
            compare(group.first, first);
            for (let row = group.first; row < group.first + group.count; ++row)
                compare(App.filtered.data(App.filtered.index(row, 0), TorrentFilterModel.QuestionRole),
                        group.question);
            first += group.count;
        }
        compare(first, App.filtered.count);
        // The first head is drawn with its question and count; the first row says its words.
        const head = findChild(view.libraryRows, "groupTitle");
        verify(head !== null);
        compare(head.text, groups[0].title);
        // #171: the bar before the words (board 46 `.gh::before`) where the skin draws one,
        // the accent for needs you.
        const bar = findChild(view.libraryRows, "groupBar");
        compare(bar.visible, Theme.libraryGroupHeadBar > 0);
        compare(bar.color, groups[0].question === TorrentFilterModel.NeedsYou ? Theme.accent
                                                                             : Theme.hairColor);
        if (Theme.skin.name === "console")
            compare(bar.width, Theme.space(3));
        const row = testCase.rowItem(0);
        verify(row !== null);
        compare(findChild(row, "libraryRowName_0").text, App.filtered.data(App.filtered.index(0, 0),
                                                                             TorrentModel.NameRole));
        verify(findChild(row, "libraryRowFact_0").text.length > 0);
        // Board 46 `.row .fact b`: Console's fact is a step up the type scale (18 px at 13).
        compare(findChild(row, "libraryRowFact_0").font.pixelSize, Theme.libraryRowFactSize);
        compare(Theme.libraryRowFactSize, Theme.skin.name === "console" ? Theme.font.heading
                                                                        : Theme.font.body);
        verify(findChild(row, "libraryRowSentence_0").text.length > 0);
        App.setDisplay("table");
        compare(App.filtered.groups.length, 0);
    }

    // DECISIONS C49 LY5 a (#288): the rows display's groups in the layout's order (`landed` is
    // the model's landedToday, build call 2), its hidden ones left out of the rows display only:
    // the table and the rail's own question still show them.
    function test_rows_follow_the_layouts_groups() {
        const names = ["needsYou", "arriving", "landed", "givingBack", "resting"];
        const keyOf = name => name === "landed" ? "landedToday" : name;
        testCase.rowsShown();
        const before = App.filtered.groups.map(group => group.key);
        verify(before.length >= 3, "the demo answers fewer than 3 questions");
        const all = App.filtered.count;
        // Reversed, needs you aside: it stays first (LY4 a).
        const reversed = names.slice(1).reverse();
        verify(App.layout.edit("rows.order", reversed));
        try {
            const expected = ["needsYou"].concat(reversed).map(keyOf).filter(key => before.indexOf(key) >= 0);
            compare(App.filtered.groups.map(group => group.key), expected);
            compare(findChild(view.libraryRows, "groupTitle").text, App.filtered.groups[0].title);

            // The last group shown, hidden: gone from the rows, not from the table.
            const hidden = expected[expected.length - 1];
            const hiddenName = names.find(name => keyOf(name) === hidden);
            const hiddenCount = App.filtered.groups[expected.length - 1].count;
            verify(App.layout.edit("rows.hidden", [hiddenName]));
            compare(App.filtered.groups.map(group => group.key), expected.slice(0, -1));
            compare(App.filtered.count, all - hiddenCount);
            App.setDisplay("table");
            compare(App.filtered.count, all);
            testCase.rowsShown();
            compare(App.filtered.count, all - hiddenCount);
        } finally {
            App.layout.edit("rows.order", names);
            App.layout.edit("rows.hidden", []);
        }
        compare(App.filtered.groups.map(group => group.key), before);
        compare(App.filtered.count, all);
        App.setDisplay("table");
    }

    // The keys are the table's: j and k cross from one group into the next, space selects
    // across groups, the cursor stays in view.
    function test_keys_and_selection_cross_the_groups() {
        testCase.rowsShown();
        const starts = testCase.groupStarts();
        verify(starts.length >= 2);
        view.table.moveCursorTo(starts[1] - 1);
        keyClick(Qt.Key_Space);
        keyClick(Qt.Key_J);
        compare(view.table.cursorIndex, starts[1]);
        keyClick(Qt.Key_Space);
        compare(view.table.selectedCount, 2);
        verify(view.selectionBar.visible, "the action bar while a selection is on");
        verify(view.libraryRows.rowInView(starts[1]));
        // The picked row's rule, or the picked ground alone where the skin says (#171 step 6);
        // the cursor's mark is on the cursor's row.
        compare(findChild(testCase.rowItem(starts[1]), "libraryRowEdge_" + starts[1]).visible, !Theme.pickedGround);
        compare(testCase.rowItem(starts[1]).ink.ground, Theme.rowGround(true, true, false, false));
        verify(findChild(testCase.rowItem(starts[1]), "libraryRowCursor_" + starts[1]).visible);
        keyClick(Qt.Key_K);
        compare(view.table.cursorIndex, starts[1] - 1);
        // G to the end: the last row is scrolled into view.
        keyClick(Qt.Key_G, Qt.ShiftModifier);
        compare(view.table.cursorIndex, App.filtered.count - 1);
        verify(view.table.hashInView(App.filtered.hashAt(App.filtered.count - 1)));
        keyClick(Qt.Key_Escape);
        compare(view.table.selectedCount, 0);
    }

    // "The click rules every list follows", on the rows.
    function test_the_click_rules_hold_on_rows() {
        testCase.rowsShown();
        const starts = testCase.groupStarts();
        mouseClick(testCase.rowItem(0), view.width / 3, Theme.libraryRowHeight / 2);
        compare(view.table.cursorIndex, 0);
        compare(view.table.selectedCount, 1);
        // shift+click into the next group: the range from the anchor.
        mouseClick(testCase.rowItem(starts[1]), view.width / 3, Theme.libraryRowHeight / 2, Qt.LeftButton,
                   Qt.ShiftModifier);
        compare(view.table.selectedCount, starts[1] + 1);
        // ctrl+click takes one out.
        mouseClick(testCase.rowItem(0), view.width / 3, Theme.libraryRowHeight / 2, Qt.LeftButton,
                   Qt.ControlModifier);
        compare(view.table.selectedCount, starts[1]);
        // A right-click inside the selection keeps it and opens the row's menu.
        mouseClick(testCase.rowItem(1), view.width / 3, Theme.libraryRowHeight / 2, Qt.RightButton);
        compare(view.table.selectedCount, starts[1]);
        tryVerify(() => view.actionsMenuPanel.opened);
        view.actionsMenuPanel.close();
        // enter opens it under the cursor's row.
        view.table.forceActiveFocus();
        keyClick(Qt.Key_Return);
        tryVerify(() => view.actionsMenuPanel.opened);
        view.actionsMenuPanel.close();
        // A click below the last row clears the selection.
        view.table.forceActiveFocus();
        const empty = findChild(view.libraryRows, "libraryRowsEmpty");
        if (empty.height > 2) {
            mouseClick(empty, empty.width / 2, empty.height - 2);
            compare(view.table.selectedCount, 0);
        }
    }

    // `r` renames inline on a row, and opens the sheet on a block of space.
    function test_rename_inline_in_rows_and_the_sheet_on_space() {
        // The table's own editor first: the faces leave it alone.
        compare(view.table.face, null);
        keyClick(Qt.Key_R);
        verify(view.table.renaming);
        // The cursor row's editor: a narrow case before can leave a delegate of another row
        // with one too, which a plain findChild may find first.
        tryVerify(() => {
                      const row = findChild(view.table, "row_" + view.table.renameIndex);
                      const editor = row !== null ? findChild(row, "renameEditor") : null;
                      return editor !== null && editor.active;
                  });
        keyClick(Qt.Key_Escape);
        verify(!view.table.renaming);
        testCase.rowsShown();
        keyClick(Qt.Key_R);
        verify(view.table.renaming);
        const editor = findChild(testCase.rowItem(view.table.cursorIndex), "libraryRowRename");
        verify(editor !== null && editor.active, "no editor over the row");
        keyClick(Qt.Key_Escape);
        verify(!view.table.renaming);
        App.setDisplay("space");
        view.table.forceActiveFocus();
        keyClick(Qt.Key_R);
        verify(!view.table.renaming);
        tryVerify(() => view.renameSheetPanel.opened);
        view.renameSheetPanel.close();
    }

    // Board 51 D12 a (C32): space, a size map by folder, then torrent. The folders go the
    // largest first, each torrent a block as big as its share, what is under 1 % in the line
    // of chips; j goes block by block in the map's order, a click selects as on a row.
    function test_space_maps_where_the_space_goes() {
        App.setDisplay("space");
        compare(App.filtered.groupBy, TorrentFilterModel.BySpace);
        compare(view.table.face, view.librarySpace);
        verify(view.librarySpace.visible);
        waitForRendering(view);
        const groups = App.filtered.groups;
        verify(groups.length >= 1);
        for (let i = 1; i < groups.length; ++i)
            verify(groups[i - 1].bytes >= groups[i].bytes, "the folders are not the largest first");
        const layout = view.librarySpace.layout;
        const total = groups.reduce((sum, group) => sum + group.bytes, 0);
        compare(layout.total, total);
        compare(layout.count, App.filtered.count);
        // Every row is a block or behind a chip, once.
        let shown = layout.tiles.length;
        for (const chip of layout.chips)
            shown += chip.count;
        compare(shown, App.filtered.count);
        verify(layout.tiles.length > 0);
        // A block's area is its share of the map's (the folders' frames and heads aside).
        const map = findChild(view.librarySpace, "spaceMap");
        const first = layout.tiles[0];
        verify(first.w * first.h > 0);
        const tile = findChild(view.librarySpace, "spaceTile_" + first.row);
        verify(tile !== null);
        compare(tile.name, App.filtered.data(App.filtered.index(first.row, 0), TorrentModel.NameRole));
        verify(Qt.colorEqual(findChild(tile, "spaceTileLine").color, tile.stateColor));
        compare(findChild(view.librarySpace, "spaceHeadWord").text, "Where the space goes");
        // C58 SB1: by folder, picked in the map's line; the legend says where thin ends (SB4).
        verify(findChild(view.librarySpace, "spaceBy_folder").on);
        compare(findChild(view.librarySpace, "spaceLegendThin").text, "thin: under 10");

        // The cursor: its block's edge, its name over the map, its folder's line.
        view.table.moveCursorTo(first.row);
        waitForRendering(view);
        compare(findChild(tile, "spaceTileEdge").edgeWidth, Theme.spaceCursorEdge);
        verify(findChild(view.librarySpace, "spaceHeadLine").text.indexOf("the cursor on " + tile.name) > 0);
        verify(findChild(view.librarySpace, "spaceFolderWords").text.startsWith(view.librarySpace.cursorFolder.title));
        // j in the map's order, which is the rows'.
        keyClick(Qt.Key_J);
        compare(view.table.cursorIndex, first.row + 1);
        verify(view.librarySpace.rowInView(first.row + 1));
        compare(findChild(tile, "spaceTileEdge").edgeWidth, 0);

        // A click selects that block only; rowAt finds it.
        mouseClick(tile, 4, 4);
        compare(view.table.cursorIndex, first.row);
        compare(view.table.selectedCount, 1);
        verify(view.table.isRowSelected(first.row));
        const inSpace = tile.mapToItem(view.librarySpace, 4, 4);
        compare(view.librarySpace.rowAt(inSpace.x, inSpace.y), first.row);
        // The chips that fit are drawn, none wider than the cap (a long name elides), and
        // only those are made (#309): the rest are "… n more".
        const small = findChild(view.librarySpace, "spaceSmall");
        compare(small.visible, layout.chips.length > 0);
        compare(small.fitted + small.hidden, layout.chips.length);
        layout.chips.forEach((chip, i) => {
            const item = findChild(view.librarySpace, (chip.folder ? "spaceFolderChip_" : "spaceChip_") + chip.first);
            compare(item !== null, i < small.fitted, "chip " + i);
            if (item !== null)
                verify(item.width <= Theme.spaceChipMaxWidth + 2 * Theme.spaceChipPadX);
        });
        compare(findChild(view.librarySpace, "spaceMore").visible, small.hidden > 0);
        // The map keeps its place while the action bar shows over its foot.
        compare(map.height, findChild(view.librarySpace, "spaceSmall").y - Theme.spaceGap - map.y);
        view.table.clearSelection();

        // "move this folder…" moves the cursor's folder.
        const move = findChild(view.librarySpace, "spaceMoveFolder");
        verify(move.visible);
        let asked = "";
        const take = folder => asked = folder;
        view.librarySpace.moveFolderRequested.connect(take);
        mouseClick(move);
        view.librarySpace.moveFolderRequested.disconnect(take);
        compare(asked, view.librarySpace.cursorFolder.key);
        tryVerify(() => view.moveSheet.opened);
        view.moveSheet.close();
        tryVerify(() => !view.moveSheet.opened);
    }

    // DECISIONS C58 SB1–SB3, SB9: `b` cycles what space groups by, folder · drive · tracker,
    // as a click on the map's line does; every group keeps its torrents the largest first, and
    // its name has its health strip under it. By drive, the map groups by folder until the
    // drives are read (the demo's are made up, never this machine's).
    function test_b_cycles_the_grouping() {
        App.setDisplay("space");
        waitForRendering(view);
        compare(App.spaceBy, "folder");
        keyClick(Qt.Key_B);
        compare(App.spaceBy, "drive");
        tryVerify(() => App.filtered.spaceBy === TorrentFilterModel.SpaceByDrive);
        verify(!App.spaceDrivesReading);
        verify(findChild(view.librarySpace, "spaceBy_drive").on);
        verify(!findChild(view.librarySpace, "spaceMoveFolder").visible, "a drive is not a folder to move");
        compare(App.filtered.groups.every(group => group.by === "drive"), true);
        keyClick(Qt.Key_B);
        compare(App.spaceBy, "tracker");
        compare(App.filtered.spaceBy, TorrentFilterModel.SpaceByTracker);
        waitForRendering(view);
        const groups = App.filtered.groups;
        verify(groups.length > 1);
        // The largest first, and inside each its torrents the largest first (SB2).
        for (let i = 1; i < groups.length; ++i)
            verify(groups[i - 1].bytes >= groups[i].bytes);
        for (const group of groups) {
            let last = Infinity;
            for (let row = group.first; row < group.first + group.count; ++row) {
                const size = App.filtered.data(App.filtered.index(row, 0), TorrentModel.SizeRole) ?? 0;
                verify(size <= last, group.key + " row " + row);
                last = size;
            }
        }
        // Each framed group's name, then its strip, as wide as its frame.
        const frames = view.librarySpace.layout.folders.filter(folder => folder.head > 0);
        verify(frames.length > 0);
        const strip = findChild(findChild(view.librarySpace, "spaceFolder_0"), "spaceFolderStrip");
        verify(strip.visible);
        compare(strip.height, Theme.spaceHealthHeight);
        // A click on the line picks too; the choice is kept for the window.
        mouseClick(findChild(view.librarySpace, "spaceBy_folder"));
        compare(App.spaceBy, "folder");
        compare(App.filtered.spaceBy, TorrentFilterModel.SpaceByFolder);
        // `b` does nothing outside space.
        App.setDisplay("table");
        view.table.forceActiveFocus();
        keyClick(Qt.Key_B);
        compare(App.spaceBy, "folder");
    }

    /// The legend's words in the health paint, from the groups' splits: "well seeded 42 % · … ·
    /// thin: under 10".
    function healthLegendWords(): string {
        const words = ["wellSeeded", "thin", "alone", "notCounted", "unknown", "incomplete"];
        const names = {
            "wellSeeded": "well seeded",
            "thin": "thin",
            "alone": "alone",
            "notCounted": "no count",
            "unknown": "unknown",
            "incomplete": "incomplete"
        };
        const sums = {};
        let total = 0;
        for (const group of App.filtered.groups)
            for (const word of words) {
                const bytes = ((group.health ?? {})[word] ?? {}).bytes ?? 0;
                sums[word] = (sums[word] ?? 0) + bytes;
                total += bytes;
            }
        const parts = words.filter(word => sums[word] > 0).map(word => {
            const percent = Math.round(100 * sums[word] / total);
            return names[word] + " " + (percent < 1 ? "under 1 %" : percent + " %");
        });
        return parts.concat(["thin: under 10"]).join(" · ");
    }

    // DECISIONS C58 SB3: `B` flips the blocks' paint, state · health, as a click on the map's
    // line does; the grouping stays. In the health paint the legend's line says the scope's
    // split in words; in the state paint it names the six healths.
    function test_B_flips_the_paint() {
        App.setDisplay("space");
        waitForRendering(view);
        compare(App.spacePaint, "state");
        const legend = findChild(view.librarySpace, "spaceLegend");
        compare(legend.words, "well seeded · thin · alone · no count · unknown · incomplete · thin: under 10");
        verify(findChild(view.librarySpace, "spacePaint_state").on);
        keyClick(Qt.Key_B, Qt.ShiftModifier);
        compare(App.spacePaint, "health");
        compare(App.spaceBy, "folder", "B paints, b groups");
        verify(findChild(view.librarySpace, "spacePaint_health").on);
        verify(view.librarySpace.healthPaint);
        tryCompare(legend, "words", testCase.healthLegendWords());
        verify(legend.words.indexOf(" %") > 0);
        // The split follows the scope: one folder alone.
        App.filtered.folder = App.filtered.groups[0].key;
        tryCompare(legend, "words", testCase.healthLegendWords());
        App.filtered.folder = "";
        // By tracker too.
        App.setSpaceBy("tracker");
        tryCompare(legend, "words", testCase.healthLegendWords());
        App.setSpaceBy("folder");
        keyClick(Qt.Key_B, Qt.ShiftModifier);
        compare(App.spacePaint, "state");
        // A click on the line picks too.
        mouseClick(findChild(view.librarySpace, "spacePaint_health"));
        compare(App.spacePaint, "health");
        mouseClick(findChild(view.librarySpace, "spacePaint_state"));
        compare(App.spacePaint, "state");
        // `B` does nothing outside space.
        App.setDisplay("table");
        view.table.forceActiveFocus();
        keyClick(Qt.Key_B, Qt.ShiftModifier);
        compare(App.spacePaint, "state");
    }

    // SB5: in the health paint each block's ground and line are its health's (C++'s
    // SpaceHealthRole): well seeded green, thin yellow, alone and no count red (no count
    // striped), incomplete the downloading blue, each at the selected fill under a line of it;
    // unknown the plain 8 % fill with no line. Its fact is the health's (SpaceFactRole).
    function test_health_paint_colours() {
        App.setDisplay("space");
        App.setSpacePaint("health");
        waitForRendering(view);
        const colours = {
            "wellSeeded": Theme.green,
            "thin": Theme.yellow,
            "alone": Theme.red,
            "notCounted": Theme.red,
            "incomplete": Theme.stateDownloading
        };
        const seen = {};
        let checked = 0;
        for (const t of view.librarySpace.layout.tiles) {
            const tile = findChild(view.librarySpace, "spaceTile_" + t.row);
            if (tile === null)
                continue;
            const health = App.filtered.data(App.filtered.index(t.row, 0), TorrentFilterModel.SpaceHealthRole);
            compare(tile.health, health);
            compare(tile.fact, App.filtered.data(App.filtered.index(t.row, 0), TorrentFilterModel.SpaceFactRole));
            seen[health] = true;
            const ground = findChild(tile, "spaceTileGround");
            const line = findChild(tile, "spaceTileLine");
            if (health === "unknown") {
                verify(Qt.colorEqual(ground.fill, Theme.fill(Theme.fillHover)), t.row);
                verify(!line.visible);
            } else {
                verify(Qt.colorEqual(ground.fill, Qt.alpha(colours[health], Theme.fillSelected)), health);
                verify(Qt.colorEqual(line.color, colours[health]), health);
                verify(line.visible);
            }
            compare(findChild(tile, "spaceTileStripes") !== null, health === "notCounted");
            ++checked;
        }
        verify(checked > 0);
        verify(Object.keys(seen).length > 1, JSON.stringify(seen));
        // Back to the state paint: the state colours and the row's fact.
        App.setSpacePaint("state");
        waitForRendering(view);
        const first = view.librarySpace.layout.tiles[0];
        const tile = findChild(view.librarySpace, "spaceTile_" + first.row);
        compare(tile.health, "");
        verify(Qt.colorEqual(findChild(tile, "spaceTileLine").color, Theme[App.filtered.data(App.filtered.index(
                                                                                        first.row, 0),
                                                                                    TorrentModel.StateColorRoleRole)]));
        compare(tile.fact, App.filtered.data(App.filtered.index(first.row, 0), TorrentFilterModel.RowFactRole));
    }

    // SB5's words on a block's line: "4.2 GB · 38 seeders" where it is tall enough for them.
    function test_health_paint_fact_line() {
        App.setDisplay("space");
        App.setSpacePaint("health");
        waitForRendering(view);
        let checked = 0;
        for (const t of view.librarySpace.layout.tiles) {
            const tile = findChild(view.librarySpace, "spaceTile_" + t.row);
            if (tile === null || tile.height < Theme.spaceTileFactHeight || tile.bytes <= 0)
                continue;
            compare(tile.line, App.sizeText(tile.bytes) + " · " + tile.fact);
            ++checked;
        }
        verify(checked > 0);
        App.setSpacePaint("state");
    }

    Component {
        id: driveLineComponent

        SpaceDriveLine {
            height: Theme.spaceDriveLineHeight
            width: 600
        }
    }

    /// A drive's line as SpaceDriveLine says it, from its entry in App.spaceDrives.
    function driveWords(drive: var): string {
        return App.sizeText(drive.torrentBytes) + " torrents · " + App.sizeText(drive.notTorrents)
                + " not torrents · " + App.sizeText(drive.free) + " free of " + App.sizeText(
                    drive.total);
    }

    // DECISIONS C58 SB8: by drive, under each drive's name and strip, a bar and the words
    // "N torrents · N not torrents · N free of N" from SpaceDrives' reading (the demo's drives
    // are made up: 8 TB, 1.4 TB free). Not torrents is the drive's used bytes less its torrents'.
    function test_drive_line_says_torrents_not_torrents_free() {
        App.setDisplay("space");
        App.setSpaceBy("drive");
        tryVerify(() => App.filtered.spaceBy === TorrentFilterModel.SpaceByDrive);
        tryVerify(() => App.spaceDrives.length > 0);
        waitForRendering(view);
        for (const drive of App.spaceDrives)
            compare(drive.notTorrents, Math.max(0, drive.total - drive.free - drive.torrentBytes));
        const folders = view.librarySpace.layout.folders;
        let checked = 0;
        folders.forEach((folder, i) => {
                            const drive = view.librarySpace.driveOf(folder.key, App.spaceDrives);
                            verify(drive !== null, folder.key);
                            const line = folders.length === 1
                                       ? findChild(view.librarySpace, "spaceOneDriveLine")
                                       : findChild(findChild(view.librarySpace, "spaceFolder_" + i),
                                                   "spaceDriveLine");
                            verify(line !== null);
                            if (folders.length > 1 && folder.head === 0)
                                return; // too small for its head: no words, no line
                            verify(line.visible);
                            compare(line.words, testCase.driveWords(drive));
                            compare(findChild(line, "spaceDriveWords").text, line.words);
                            const bar = findChild(line, "spaceDriveBar");
                            verify(bar.visible);
                            fuzzyCompare(findChild(bar, "driveBarTorrents").width, bar.width
                                         * drive.torrentBytes / drive.total, 0.5);
                            fuzzyCompare(findChild(bar, "driveBarNotTorrents").x, findChild(bar,
                                                                                            "driveBarTorrents").width,
                                         0.01);
                            ++checked;
                        });
        verify(checked > 0);
        // The blocks start under the line: the head holds the name, the strip and the line.
        compare(view.librarySpace.groupHead, Theme.spaceFolderHead + Theme.spaceHealthHeight + 2
                * Theme.spaceTileGap + Theme.spaceDriveLineHeight);
        // By tracker, no drive line.
        App.setSpaceBy("tracker");
        waitForRendering(view);
        compare(view.librarySpace.driveHead, 0);
        verify(!findChild(findChild(view.librarySpace, "spaceFolder_0"), "spaceDriveLine").visible);
        App.setSpaceBy("folder");
    }

    // SB8: a drive omaseed can't see (the group `elsewhere`, C52 S2) says so, with no bar.
    function test_elsewhere_line() {
        compare(view.librarySpace.driveOf("elsewhere", App.spaceDrives), null);
        const line = createTemporaryObject(driveLineComponent, testCase, {
                                               "drive": null
                                           });
        verify(!line.seen);
        compare(line.words, "omaseed can't see this drive");
        compare(findChild(line, "spaceDriveWords").text, "omaseed can't see this drive");
        verify(!findChild(line, "spaceDriveBar").visible);
        const seen = createTemporaryObject(driveLineComponent, testCase, {
                                               "drive": {
                                                   "root": "/mnt/a",
                                                   "total": 8000,
                                                   "free": 1400,
                                                   "torrentBytes": 5600,
                                                   "notTorrents": 1000
                                               }
                                           });
        verify(seen.seen);
        verify(findChild(seen, "spaceDriveBar").visible);
        compare(seen.words, testCase.driveWords(seen.drive));
    }

    // The map's layout, on rows of known sizes: board 51's halves, the 1 % floor, the chips.
    // A block names its row's torrent after other torrents come to its row (a scope, another
    // grouping): its words were kept from the first torrent there, as a QModelIndex for the
    // same row compares equal.
    function test_space_blocks_follow_their_rows() {
        App.setDisplay("space");
        waitForRendering(view);
        const names = () => view.librarySpace.layout.tiles.map(t => {
            const tile = findChild(view.librarySpace, "spaceTile_" + t.row);
            return tile === null ? null : [tile.name, App.filtered.data(App.filtered.index(t.row, 0),
                                                                      TorrentModel.NameRole)];
        }).filter(pair => pair !== null);
        const same = () => names().length > 0 && names().every(pair => pair[0] === pair[1]);
        tryVerify(same);
        const groups = App.filtered.groups;
        verify(groups.length >= 2);
        const firstName = names()[0][0];
        // The second folder alone: its largest is row 0 now, where the first folder's was.
        App.filtered.folder = groups[1].key;
        tryVerify(() => App.filtered.data(App.filtered.index(0, 0), TorrentModel.NameRole) !== firstName);
        tryVerify(same);
        App.filtered.folder = "";
        tryVerify(same);
        App.setSpaceBy("tracker");
        tryVerify(same);
        App.setSpaceBy("folder");
        tryVerify(same);
        // In the health paint a block's health follows its row the same way (C58 SB3).
        App.setSpacePaint("health");
        const healths = () => view.librarySpace.layout.tiles.map(t => {
            const tile = findChild(view.librarySpace, "spaceTile_" + t.row);
            return tile === null ? null : [tile.health, App.filtered.data(App.filtered.index(t.row, 0),
                                                                        TorrentFilterModel.SpaceHealthRole)];
        }).filter(pair => pair !== null);
        const sameHealth = () => healths().length > 0 && healths().every(pair => pair[0] === pair[1]);
        tryVerify(sameHealth);
        App.filtered.folder = groups[1].key;
        tryVerify(() => same() && sameHealth());
        App.filtered.folder = "";
        tryVerify(() => same() && sameHealth());
        App.setSpacePaint("state");
    }

    function test_space_lays_out_by_halves_and_gathers_the_small() {
        const out = [];
        view.librarySpace.treemap([{ "weight": 3 }, { "weight": 1 }], 0, 0, 400, 100, out);
        compare(out.length, 2);
        compare(out[0].w, 300);
        compare(out[0].h, 100);
        compare(out[1].x, 300);
        const tall = [];
        view.librarySpace.treemap([{ "weight": 1 }, { "weight": 1 }], 0, 0, 100, 400, tall);
        compare(tall[1].y, 200);
        compare(tall[1].w, 100);

        App.setDisplay("space");
        waitForRendering(view);
        // Groups as the proxy gives them, one folder under the floor.
        const groups = [
            { "key": "/a", "title": "/a", "line": "", "first": 0, "count": 2, "bytes": 9900, "question": 0,
              "drawn": [0, 1], "drawnSizes": [9000, 900], "drawnBytes": 9900, "small": [] },
            { "key": "/b", "title": "/b", "line": "", "first": 2, "count": 3, "bytes": 50, "question": 0,
              "drawn": [2, 3, 4], "drawnSizes": [20, 20, 10], "drawnBytes": 50, "small": [] }
        ];
        const layout = view.librarySpace.layOut(view.librarySpace.gather(0, groups), 400, 200);
        compare(layout.total, 9950);
        compare(layout.count, 5);
        compare(layout.folders.length, 1);
        compare(layout.folders[0].framed, false, "one folder needs no frame: the line over the map names it");
        const folderChip = layout.chips.find(chip => chip.folder);
        verify(folderChip !== undefined);
        compare(folderChip.first, 2);
        compare(folderChip.count, 3);
        verify(folderChip.text.startsWith("/b · 3"));
    }

    // #314: gather() takes the blocks and the chips from the groups' lists (C++, once a poll),
    // never reading a row back; the split is still the 1 % rule over the rows' own sizes.
    function test_space_gathers_from_the_groups() {
        App.setDisplay("space");
        waitForRendering(view);
        const groups = App.filtered.groups;
        const gathered = view.librarySpace.gathered;
        verify(gathered.big.length > 0);
        const smallRows = [];
        for (const area of gathered.big) {
            const group = groups.find(g => g.key === area.group.key);
            compare(area.drawn.map(d => d.row), group.drawn);
            compare(area.drawn.map(d => d.weight), group.drawnSizes);
            compare(area.weight, group.drawnBytes);
            for (const row of group.small)
                smallRows.push(row);
            // The C++ split is the rule over the rows' sizes.
            for (let row = group.first; row < group.first + group.count; ++row) {
                const size = Math.max(0, App.filtered.data(App.filtered.index(row, 0), TorrentModel.SizeRole) ?? 0);
                compare(group.drawn.indexOf(row) >= 0, size >= group.bytes * Theme.spaceSmallShare, "row " + row);
            }
            verify(group.health !== undefined);
            const counted = Object.values(group.health).reduce((sum, slot) => sum + slot.count, 0);
            compare(counted, group.count);
        }
        // The chips: the small folders first, one each, then the torrents of the drawn ones.
        const torrentChips = gathered.chips.slice(groups.length - gathered.big.length);
        compare(torrentChips.map(chip => chip.first), smallRows);
        verify(torrentChips.every(chip => chip.count === 1 && !chip.folder));
    }

    // #309: thousands under 1 % measure a line's worth of chips, at once. The chips that fit
    // leave room for "… n more", and every one fits when the line holds them all.
    function test_space_fits_the_small_line_in_one_pass() {
        const space = view.librarySpace;
        const width = space.chipWidth("a torrent · 1.0 MB");
        const many = [];
        for (let i = 0; i < 5000; ++i)
            many.push({ "first": i, "count": 1, "folder": false, "text": "a torrent · 1.0 MB" });
        const started = Date.now();
        const fitted = space.fitChips(many, 10 * width);
        verify(Date.now() - started < 200, "measuring took " + (Date.now() - started) + " ms");
        verify(fitted > 0 && fitted < 10, "fitted " + fitted);
        const room = 10 * width + 9 * Theme.spaceChipGap;
        compare(space.fitChips(many.slice(0, 10), room), 10, "ten that fit exactly need no words");
        verify(space.fitChips(many.slice(0, 11), room) < 10, "one more brings the words");
        compare(space.fitChips(many, 0), 0);
        compare(space.fitChips([], 100), 0);
    }

    // #201 F16: h / l move the keys across rail, list and details; the list's cursor keeps its
    // fill but shows its edge only while the list has them, and the details' tab line is lit
    // only while the pane has them. The same in rows, table and space.
    function test_h_and_l_show_where_the_keys_are() {
        const tabLine = () => findChild(findChild(findChild(view.details, "detailsTabs"),
                                                  "tab_" + view.details.currentTab), "tabLine");
        const edges = {
            "rows": () => findChild(testCase.rowItem(view.table.cursorIndex),
                                    "libraryRowCursor_" + view.table.cursorIndex).visible,
            "table": () => findChild(findChild(view.table, "row_" + view.table.cursorIndex),
                                     "tableRowCursor").visible,
            "space": () => {
                const tile = findChild(view.librarySpace, "spaceTile_" + view.table.cursorIndex);
                const chip = view.librarySpace.chipOf(view.table.cursorIndex);
                return tile !== null ? findChild(tile, "spaceTileEdge").edgeWidth === Theme.spaceCursorEdge
                                     : chip !== null && findChild(chip, "spaceChipPlate").edgeWidth === Theme.spaceCursorEdge;
            }
        };
        for (const display of ["rows", "table", "space"]) {
            App.setDisplay(display);
            view.table.clearSelection();
            view.table.moveCursorTo(1);
            view.table.forceActiveFocus();
            waitForRendering(view);
            verify(view.table.keysHere, display);
            verify(edges[display](), display + ": the cursor had no edge with the keys");
            compare(tabLine().height, Theme.hairWidth);

            keyClick("l");
            compare(view.focusArea, "details");
            verify(!view.table.keysHere);
            verify(!edges[display](), display + ": the cursor kept its edge without the keys");
            compare(tabLine().height, Theme.litWidth);
            compare(tabLine().color, Theme.litColor);

            keyClick("h");
            compare(view.focusArea, "table");
            verify(edges[display](), display + ": h from details left no sign on the list");
            verify(!Qt.colorEqual(tabLine().color, Theme.litColor));

            keyClick("h");
            compare(view.focusArea, "rail");
            verify(!edges[display](), display + ": the rail has the keys, not the list");
            keyClick("l");
        }
    }

    // H4: remembered per scope, folders included; a scope without its own shows the
    // library's.
    function test_the_display_is_remembered_per_scope() {
        App.setDisplay("rows");
        const folder = App.torrentRow(App.filtered.hashAt(0)).savePath;
        App.filtered.folder = folder;
        compare(App.display, "rows");
        // The shelves' old name picks space (C32 D12 a).
        App.setDisplay("overview");
        compare(App.display, "space");
        compare(view.table.face, view.librarySpace);
        App.filtered.folder = "";
        compare(App.display, "rows");
        compare(view.table.face, view.libraryRows);
        App.filtered.question = TorrentFilterModel.GivingBack;
        compare(App.display, "rows");
        App.filtered.question = TorrentFilterModel.AnyQuestion;
        App.filtered.folder = folder;
        compare(App.display, "space");
        // Size orders the map: the tool says the display alone.
        compare(view.titleBar.displayTool.text, "space ▾");
        App.filtered.folder = "";
    }

    // #201 F17 (C32 "Questions"): a question from the rail or 1–5 replaces the place, as the
    // library does, and keeps a display of its own; a place picked leaves the question. The
    // place's display never changes through the question.
    function test_a_question_replaces_the_place() {
        App.setDisplay("rows");
        const folder = App.torrentRow(App.filtered.hashAt(0)).savePath;
        view.rail._pickFolder(folder, false);
        compare(App.filtered.folder, folder);
        App.setDisplay("table");
        compare(App.displayScope, "folder:" + folder);

        keyClick("4"); // giving back, from the folder
        compare(App.filtered.question, TorrentFilterModel.GivingBack);
        compare(App.filtered.folder, "");
        compare(App.displayScope, "question:givingBack");
        compare(App.display, "rows", "the question took the folder's display");
        App.setDisplay("space");
        compare(App.displayFor("folder:" + folder), "table");

        // A category picked leaves the question; the question asked again leaves the category.
        view.rail._rowMap[view.rail.categoriesBase + 1].select(); // the first named category
        compare(App.filtered.question, TorrentFilterModel.AnyQuestion);
        verify(App.filtered.category !== undefined);
        view.rail.selectQuestion(TorrentFilterModel.GivingBack);
        compare(App.filtered.category, undefined);
        compare(App.display, "space");

        view.rail._pickFolder(folder, false);
        compare(App.filtered.question, TorrentFilterModel.AnyQuestion);
        compare(App.filtered.folder, folder);
        compare(App.display, "table");
        App.filtered.folder = "";
        compare(App.display, "rows");
    }

    // The tool's menu: the three, the scope's checked; a pick sets it.
    function test_the_display_tool_opens_its_menu() {
        verify(view.titleBar.displayTool.visible);
        mouseClick(view.titleBar.displayTool);
        tryVerify(() => view.displayMenu.opened);
        compare(view.displayMenu.items.slice(0, 3).map(item => item.action), ["rows", "table", "space"]);
        compare(view.displayMenu.items.filter(item => item.checked && item.radio !== true).map(item => item.action),
                ["table"]);
        view.displayMenu.activated("rows");
        view.displayMenu.close();
        compare(App.display, "rows");
        // The palette's rows run the same.
        view.runCommand("displaySpace");
        compare(App.display, "space");
        // Space has no sort block: size orders its map, and the footer says so. Its block
        // is what the map groups by (C58 SB1).
        compare(view.displayMenu.items.filter(item => item.radio === true).map(item => item.action),
                ["by:folder", "by:drive", "by:tracker"]);
        compare(view.displayMenu.items.find(item => item.checked && item.radio === true).action, "by:folder");
        view.displayMenu.activated("by:tracker");
        compare(App.spaceBy, "tracker");
        compare(view.displayMenu.items.find(item => item.checked && item.radio === true).action, "by:tracker");
        App.setSpaceBy("folder");
        compare(view.displayMenu.footer, "size orders the map, the largest first");
        view.runCommand("displayTable");
        compare(App.display, "table");
        // Not on the seed console or the log.
        view.setView("seed");
        verify(!view.titleBar.displayTool.visible);
        view.setView("library");
    }

    // #201 F13: however narrow the list, a row never draws its words over each other: the
    // progress line stays in the words' column, the fact and caption right of it, and the name
    // keeps its floor; the caption drops, then the fact shortens, first.
    function test_narrow_rows_never_draw_over_themselves() {
        testCase.rowsShown();
        App.filtered.question = TorrentFilterModel.Arriving;
        const placement = App.detailsPlacement;
        const hidden = App.railHidden;
        // The window's widths, then the narrowest list it allows: the rail held open by hand
        // and the details beside the list.
        const cases = [[1360, false], [760, false], [600, false], [480, false], [760, true], [600, true]];
        let captionsDropped = false;
        for (const [width, crowded] of cases) {
            testCase.width = width;
            if (crowded) {
                view.setRailFoldedByHand(false);
                App.detailsPlacement = "right";
            }
            waitForRendering(view);
            for (let row = 0; row < App.filtered.count; ++row) {
                const item = testCase.rowItem(row);
                if (item === null)
                    continue;
                const at = name => findChild(item, name + "_" + row);
                const name = at("libraryRowName");
                const line = at("libraryRowLine");
                const fact = at("libraryRowFact");
                const caption = at("libraryRowCaption");
                const factLeft = fact.parent.mapToItem(item, 0, 0).x;
                const right = part => part.mapToItem(item, part.width, 0).x;
                verify(right(name) <= factLeft, width + ": the name ran into the fact on row " + row);
                verify(right(line) <= factLeft, width + ": the line ran into the fact on row " + row);
                // The floor, or all the words' column has when the list is narrower still.
                verify(name.width >= Math.min(name.implicitWidth, Theme.libraryRowNameFloor, name.parent.width) - 1,
                       width + ": the name lost its floor on row " + row);
                if (caption.visible)
                    verify(caption.implicitWidth <= caption.width + 1, width + ": the caption was cut");
                else if (item.rowCaption.length > 0)
                    captionsDropped = true;
            }
        }
        verify(captionsDropped, "the narrowest list never squeezed a row");
        App.detailsPlacement = placement;
        view.railHeldOpen = false;
        App.railHidden = hidden;
        testCase.width = 1360;
    }

    // Board 51 D13 a (C32): the menu's sort block, the order in use picked with its direction
    // in words; a pick sorts, "reverse" turns it, and the tool's word says it.
    function test_the_display_tool_sorts() {
        testCase.rowsShown();
        const sorts = () => view.displayMenu.items.filter(item => (item.action ?? "").startsWith("sort:")
                                                           && item.action !== "sort:reverse");
        compare(sorts().map(item => item.text), ["added", "name", "size", "progress", "time to ready", "ratio"]);
        compare(view.displayMenu.items.find(item => item.caption === true).text, "sort, inside each group");
        compare(sorts().filter(item => item.checked).map(item => item.action), ["sort:name"]);
        compare(sorts().find(item => item.checked).note, "a to z");
        compare(view.displayMenu.footer, "also s, the sort palette");

        mouseClick(view.titleBar.displayTool);
        tryVerify(() => view.displayMenu.opened);
        view.displayMenu.activated("sort:addedOn");
        view.displayMenu.close();
        compare(App.filtered.sortRoleName, "addedOn");
        compare(App.filtered.sortOrder, Qt.DescendingOrder);
        compare(App.display, "rows", "a sort keeps the display");
        compare(view.titleBar.displayTool.text, "rows · added ▾");
        compare(view.titleBar.displayTool.Accessible.name, "display: rows, sorted by added");
        compare(sorts().find(item => item.checked).note, "newest first");
        // The one in use again keeps it; "reverse" turns it.
        view.displayMenu.activated("sort:addedOn");
        compare(App.filtered.sortOrder, Qt.DescendingOrder);
        view.displayMenu.activated("sort:reverse");
        compare(App.filtered.sortOrder, Qt.AscendingOrder);
        compare(sorts().find(item => item.checked).note, "oldest first");

        // A sort the block doesn't list joins it, picked, at its top.
        App.filtered.setSortByRoleName("dlspeed");
        compare(sorts()[0].text, "download speed");
        verify(sorts()[0].checked);
        compare(sorts().length, 7);
        compare(view.titleBar.displayTool.text, "rows · download speed ▾");
        App.setDisplay("table");
        compare(view.displayMenu.items.find(item => item.caption === true).text, "sort");
    }

    // C30 F8–F11 in rows: "show" sees what the rows show, and brings them back.
    function test_the_strips_show_in_rows() {
        testCase.height = 420;
        testCase.rowsShown();
        const last = App.filtered.count - 1;
        const hashes = [App.filtered.hashAt(last)];
        view.table.selectHashes(hashes);
        view.table.moveCursorTo(last);
        App.outcomes.reportMap({
                                   "action": "addTags",
                                   "hashes": hashes,
                                   "name": App.torrentRow(hashes[0]).name
                               });
        verify(view.outcomeStrip.visible);
        compare(view.outcomeShowReason, "");
        view.table.moveCursorTo(0);
        verify(!view.table.hashInView(hashes[0]), "the window shows every row");
        verify(view.outcomeShowReason.indexOf("out of view") >= 0, view.outcomeShowReason);
        const show = findChild(view.outcomeStrip, "outcomeShow");
        waitForItemPolished(findChild(view.outcomeStrip, "outcomeActions"));
        verify(show.visible);
        mouseClick(show);
        compare(view.table.cursorHash, hashes[0]);
        verify(view.table.hashInView(hashes[0]));
        compare(view.outcomeShowReason, "");
        App.outcomes.dismiss();
    }

    // A row's fix: a needs-you torrent's first action, on the row.
    function test_a_needs_you_row_offers_its_fix() {
        testCase.rowsShown();
        const groups = App.filtered.groups;
        if (groups[0].question !== TorrentFilterModel.NeedsYou)
            skip("the demo has no torrent that needs you");
        const fix = findChild(testCase.rowItem(0), "libraryRowFix_0");
        verify(fix !== null);
        compare(fix.visible, App.filtered.data(App.filtered.index(0, 0), TorrentFilterModel.RowFixRole).length > 0);
        // #171: Console's fix is a filled accent tag in the control voice (board 46 `.row
        // .fix`); Omarchy's its words in an accent outline.
        const words = findChild(testCase.rowItem(0), "libraryRowFixText_0");
        compare(fix.border.width, Theme.libraryRowFixTag ? 0 : Theme.hairWidth);
        compare(words.font.family, Theme.libraryRowFixTag ? Theme.labelFamily : Theme.valueFamily);
        if (Theme.libraryRowFixTag) {
            compare(fix.color, Theme.accent);
            compare(words.color, Theme.background);
            compare(words.font.pixelSize, Theme.font.caption);
        }
        compare(Theme.libraryRowFixTag, Theme.skin.name === "console");
        const caption = findChild(testCase.rowItem(0), "libraryRowCaption_0");
        compare(caption.text, "needs you");
        // C25 K24: only an engine's "stopped" or "paused" is red; qBittorrent's caption isn't.
        verify(!testCase.rowItem(0).rowCaptionAlert);
        compare(caption.color, testCase.rowItem(0).ink.dimForeground);
    }

    // Narrow: the group's line and the meta go before the name and the fact do.
    function test_narrow_rows_keep_the_name_and_the_fact() {
        testCase.rowsShown();
        testCase.width = 620;
        waitForRendering(view);
        verify(view.libraryRows.level >= 1);
        compare(findChild(view.libraryRows, "groupLine").text, "");
        const row = testCase.rowItem(0);
        verify(findChild(row, "libraryRowName_0").width > 0);
        verify(findChild(row, "libraryRowFact_0").visible);
    }

    // DECISIONS C60 BZ6: the drive card's "show the N" lists that drive's downloads, all
    // selected (the existing `s` stops them); esc twice gives the library back.
    function test_show_the_n_lists_the_drives_downloads_selected() {
        const all = App.filtered.count;
        const hashes = [App.filtered.hashAt(0), App.filtered.hashAt(2), "not-in-the-library"];
        view.showDriveHashes("/data/archive", hashes);
        compare(App.filtered.count, 2);
        compare(view.table.selectedCount, 2);
        compare(view.scopeTitle, "Downloading on /data/archive");
        verify(!view.moveShowingJob);
        compare(view.titleBar.backText, "all torrents");
        view.leaveMoveShow();
        compare(view.driveShowFolder, "");
        compare(App.filtered.count, all);
        view.table.clearSelection();
    }

    /// The first framed group of Space's map: `{index, folder}` (layout's), or null.
    function firstFramed(): var {
        const folders = view.librarySpace.layout.folders;
        for (let i = 0; i < folders.length; ++i)
            if (folders[i].framed && folders[i].head > 0)
                return {
                    "index": i,
                    "folder": folders[i]
                };
        return null;
    }

    function leaveSpacePlaces(): void {
        view.clearFilter();
        App.filtered.folder = "";
        App.filtered.clearTracker();
        App.setSpaceBy("folder");
        App.resetDisplays(true);
    }

    // DECISIONS C58 SB6: a click on a group's name goes to its place in the rail, the tracker,
    // the folder or the drive's deepest rail row; Space stays the display and nothing is
    // selected.
    function test_name_click_goes_to_place() {
        App.setDisplay("space");
        App.setSpaceBy("tracker");
        waitForRendering(view);
        let first = testCase.firstFramed();
        verify(first !== null);
        mouseClick(findChild(findChild(view.librarySpace, "spaceFolder_" + first.index), "spaceFolderName"));
        compare(App.filtered.tracker, first.folder.key);
        compare(App.display, "space");
        compare(view.table.selectedCount, 0);
        verify(App.filtered.count > 0);
        // By folder, the folder; the tracker goes, as a place replaces a place.
        App.filtered.clearTracker();
        App.setSpaceBy("folder");
        waitForRendering(view);
        first = testCase.firstFramed();
        verify(first !== null);
        mouseClick(findChild(findChild(view.librarySpace, "spaceFolder_" + first.index), "spaceFolderName"));
        compare(App.filtered.folder, first.folder.key);
        compare(App.filtered.tracker, undefined);
        compare(App.display, "space");
        // By drive, the drive's rail row, or it stays put and says so.
        App.filtered.folder = "";
        App.setSpaceBy("drive");
        tryVerify(() => App.filtered.spaceBy === TorrentFilterModel.SpaceByDrive);
        waitForRendering(view);
        // The demo's drives may be one group, with no frame to click: then as its click would.
        first = testCase.firstFramed();
        const drive = first !== null ? first.folder.key : App.filtered.groups[0].key;
        const place = drive === "elsewhere" ? "" : App.filtered.drivePlace(drive, App.move.folders);
        if (first !== null)
            mouseClick(findChild(findChild(view.librarySpace, "spaceFolder_" + first.index), "spaceFolderName"));
        else
            compare(view.goToSpacePlace("drive", drive), place.length > 0);
        compare(App.filtered.folder, place);
        if (place.length === 0 && drive !== "elsewhere")
            compare(view.footerNote, "no place in the rail for this drive");
        compare(App.display, "space");
        testCase.leaveSpacePlaces();
    }

    // DECISIONS C58 SB7: a click on a piece of a strip sets the group's place and the health's
    // `seeds:` word, the same torrents in every display; it selects nothing, and `esc` clears
    // the word.
    function test_strip_click_sets_seeds_word_and_selects_nothing() {
        App.setDisplay("space");
        App.setSpaceBy("tracker");
        waitForRendering(view);
        const first = testCase.firstFramed();
        verify(first !== null);
        const strip = findChild(findChild(view.librarySpace, "spaceFolder_" + first.index), "spaceFolderStrip");
        verify(strip.clickable);
        const piece = strip.pieces[strip.pieces.length - 1];
        const word = App.filtered.seedsWordOfHealth(piece.word);
        verify(word.length > 0);
        const pieceItem = findChild(strip, "healthPiece_" + piece.word);
        verify(pieceItem !== null && pieceItem.width > 0);
        mouseClick(findChild(pieceItem, "healthPieceMouse"));
        compare(App.filtered.tracker, first.folder.key);
        compare(App.filtered.text, "seeds:" + word);
        compare(view.titleBar.searchField.text, "seeds:" + word);
        compare(view.table.selectedCount, 0);
        compare(App.display, "space");
        const count = App.filtered.count;
        verify(count > 0);
        for (let row = 0; row < count; ++row)
            compare(App.filtered.data(App.filtered.index(row, 0), TorrentFilterModel.SpaceHealthRole), piece.word);
        // The same torrents in rows.
        App.setDisplay("rows");
        compare(App.filtered.count, count);
        App.setDisplay("space");
        waitForRendering(view);
        // esc clears it; the place stays.
        view.table.forceActiveFocus();
        keyClick(Qt.Key_Escape);
        compare(App.filtered.text, "");
        compare(App.filtered.tracker, first.folder.key);
        testCase.leaveSpacePlaces();
    }
}
