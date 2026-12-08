import QtQuick
import QtTest
import Omaseed
import Omaseed.Views

// `Views/HelpSheet.qml` on a short window (batch-2 pre-walk P1): the list is capped at 60 % of
// the window, so the rows below the fold need a scrollbar that shows, and keys that reach them
// without a mouse.
TestCase {
    id: testCase

    name: "HelpSheet"

    height: 500
    visible: true
    when: windowShown
    width: 1100

    Component {
        id: sheetComponent

        HelpSheet {
            anchors.left: parent.left
            anchors.right: parent.right
        }
    }

    /// Depth-first search by objectName; QML's TestCase has no findChild of its own.
    function childNamed(item, name) {
        if (item.objectName === name)
            return item;
        for (let i = 0; i < item.children.length; ++i) {
            const found = testCase.childNamed(item.children[i], name);
            if (found)
                return found;
        }
        return null;
    }

    function init() {
        const sheet = createTemporaryObject(sheetComponent, testCase);
        verify(sheet);
        sheet.forceActiveFocus();
        return sheet;
    }

    // Board 47 §I (C25 K30): only what the server can do, and one foot line for the rest;
    // none on qBittorrent, and none while a filter is typed.
    function test_the_foot_line_names_what_the_server_lacks() {
        const sheet = init();
        const line = testCase.childNamed(sheet, "helpMissingLine");
        sheet.features = {}; // a server that lacks none of them
        sheet.serverVersion = "5.3.0";
        verify(!line.visible, "a foot line with nothing missing: " + sheet.missingText);
        sheet.serverVersion = "";
        sheet.features = {
            "engineLog": false,
            "search": false,
            "superSeeding": false
        };
        verify(!line.visible, "a line before the version is known");
        sheet.serverVersion = "4.1.3";
        verify(line.visible);
        verify(sheet.missingText.indexOf(": the log, search, super seeding.") > 0, sheet.missingText);
        verify(sheet.missingText.indexOf("Not on ") === 0, sheet.missingText);
        sheet.filterField.text = "stop";
        verify(!line.visible);
    }

    // #237: ctrl+shift+,'s row names the server's engine's settings, on every engine with a
    // group in Settings (qbtSettings, or its own sections: sessionSettings).
    function test_the_settings_row_names_the_servers_engine() {
        const sheet = init();
        const settingsRow = () => sheet.sections.reduce((rows, section) => rows.concat(section.rows), []).find(
                              row => row.action === "qbtSettings");
        sheet.features = {
            "engineName": "qBittorrent"
        };
        compare(settingsRow().help, "qBittorrent settings");
        for (const engine of ["Transmission", "Deluge"]) {
            sheet.features = {
                "qbtSettings": false,
                "sessionSettings": true,
                "engineName": engine
            };
            compare(settingsRow().help, engine + " settings");
            compare(settingsRow().helpKeys, "ctrl+shift+,");
        }
        sheet.filterField.text = "deluge settings";
        compare(sheet.matchedRows.map(row => row.action), ["qbtSettings"]);
        sheet.filterField.text = "";
        // An engine omaseed has no settings for: no row.
        sheet.features = {
            "qbtSettings": false,
            "engineName": "Other"
        };
        compare(settingsRow(), undefined);
    }

    // K15 (E6): Deluge's labels with the Label plugin off point at Settings › Deluge › Plugins.
    function test_the_foot_line_points_at_deluges_plugins() {
        const sheet = init();
        sheet.serverVersion = "2.2.0";
        sheet.features = {
            "categories": false,
            "categoriesAreLabels": true,
            "engineName": "Deluge"
        };
        verify(sheet.missingText.indexOf("labels (its Label plugin is off: Settings › Deluge › Plugins)") > 0,
               sheet.missingText);
    }

    // DECISIONS C18 D6 (board 45 M2): a mouse block right after the select keys.
    function test_the_mouse_has_its_own_block_after_select() {
        const sheet = init();
        const keys = sheet.sections.map(section => section.key);
        compare(keys.indexOf("mouse"), keys.indexOf("select") + 1);
        const mouse = sheet.sections[keys.indexOf("mouse")];
        compare(mouse.title, "select with the mouse");
        compare(mouse.rows.map(row => row.helpKeys), ["click □", "ctrl+click", "shift+click", "middle click",
                                                      "right click"]);
        verify(sheet.totalRows >= mouse.rows.length + 4);
        // A search finds them too.
        sheet.filterField.text = "middle";
        compare(sheet.matchedRows.map(row => row.action), ["mouse:middle"]);
    }

    // DECISIONS C59 PL3 a: h l's line reads in the order drawn, from the layout's rail side.
    function test_hlLineFollowsTheRailSide() {
        const sheet = init();
        const navigate = () => sheet.sections.find(section => section.key === "navigate");
        const line = () => navigate().rows.find(row => row.helpKeys === "h l").help;
        compare(sheet.railSide, App.layout.railSide);
        sheet.railSide = "left";
        compare(line(), "rail · table · details");
        sheet.railSide = "right";
        compare(line(), "table · details · rail");
    }

    // DECISIONS C24 H10: what sheets' feet printed (v2's hints, C11 D4's "s next server") is
    // a block of its own, "in a sheet", after view: the first column's last, so "act on
    // torrents" still heads the second.
    function test_the_sheets_keys_have_a_block_after_view() {
        const sheet = init();
        const keys = sheet.sections.map(section => section.key);
        compare(keys.indexOf("sheet"), keys.indexOf("view") + 1);
        compare(sheet._columnSections(1)[0].key, "act");
        const block = sheet.sections[keys.indexOf("sheet")];
        compare(block.title, "in a sheet");
        const helpKeys = block.rows.map(row => row.helpKeys);
        for (const key of ["enter", "shift+enter", "tab", "esc", "ctrl+o", "↓", "ctrl+s", "alt+s", "s"])
            verify(helpKeys.indexOf(key) >= 0, key + " is not in the block");
        sheet.filterField.text = "next server";
        compare(sheet.matchedRows.map(row => row.action), ["sheet:nextServer"]);
    }

    function test_scrollbarShowsWhenRowsOverflow() {
        const sheet = init();
        const bar = childNamed(sheet, "helpScrollBar");
        verify(bar);
        tryVerify(() => bar.needed);
        verify(bar.visible);
        verify(bar.flickable.height < bar.flickable.contentHeight);
    }

    function test_arrowsAndPageKeysScrollWithoutAFilter() {
        const sheet = init();
        const list = childNamed(sheet, "helpScrollBar").flickable;
        tryVerify(() => list.contentHeight > list.height);
        compare(list.contentY, 0);
        keyClick(Qt.Key_Down);
        verify(list.contentY > 0);
        const afterDown = list.contentY;
        keyClick(Qt.Key_PageDown);
        verify(list.contentY > afterDown);
        for (let i = 0; i < 20; ++i)
            keyClick(Qt.Key_PageDown);
        compare(list.contentY, list.contentHeight - list.height); // clamped at the end
        keyClick(Qt.Key_Up);
        verify(list.contentY < list.contentHeight - list.height);
    }

    function test_arrowsMoveTheCursorWhileFiltering() {
        const sheet = init();
        const list = childNamed(sheet, "helpScrollBar").flickable;
        childNamed(sheet, "helpFilter").focusInput();
        keyClick("s"); // a character, so the filter field receives text
        tryCompare(sheet, "query", "s");
        verify(sheet.matchedRows.length > 1);
        compare(sheet.cursor, -1);
        keyClick(Qt.Key_Down);
        verify(sheet.cursor >= 0);
        compare(list.contentY, 0);
    }

    // The command list advertises "↑↓ move · enter run": the mouse gets the same. A click
    // moves the cursor to a row, a click on the row under it runs it, and the keyboard stays
    // in the filter.
    function test_a_click_moves_the_cursor_and_a_second_runs_the_row() {
        const sheet = init();
        const filter = childNamed(sheet, "helpFilter");
        filter.focusInput();
        keyClick("s");
        tryCompare(sheet, "query", "s");
        verify(sheet.matchedRows.length > 1);
        const runs = [];
        sheet.runRequested.connect(action => runs.push(action));

        const target = sheet.cursorIndex === 0 ? sheet.matchedRows[1] : sheet.matchedRows[0];
        const row = childNamed(sheet, "helpRow_" + target.action);
        verify(row);
        waitForRendering(row, 500);
        mouseClick(row, 20, row.height / 2);
        compare(sheet.cursorRow.action, target.action, "the click did not move the cursor");
        compare(runs, [], "the first click ran the row");
        verify(filter.editing, "the click took the keyboard from the filter");

        mouseClick(row, 20, row.height / 2);
        compare(runs, [target.action]);
    }

    // #77: a row is a list item named by what its key does, the key its description; while
    // searching, a screen reader's press is the click: the cursor there, then it runs.
    function test_a_row_takes_the_accessible_press() {
        const sheet = init();
        const first = Keymap.helpRows(Keymap.columns[0])[0];
        let row = childNamed(sheet, "helpRow_" + first.action);
        compare(row.Accessible.role, Accessible.ListItem);
        compare(row.Accessible.description, first.helpKeys);
        verify(row.Accessible.name.length > 0);
        const runs = [];
        sheet.runRequested.connect(action => runs.push(action));
        row.Accessible.pressAction();
        compare(runs, [], "a press without a filter ran");

        const filter = childNamed(sheet, "helpFilter");
        filter.focusInput();
        keyClick("s");
        tryCompare(sheet, "query", "s");
        const target = sheet.cursorIndex === 0 ? sheet.matchedRows[1] : sheet.matchedRows[0];
        row = childNamed(sheet, "helpRow_" + target.action);
        row.Accessible.pressAction();
        compare(sheet.cursorRow.action, target.action);
        verify(row.Accessible.selected);
        row.Accessible.pressAction();
        compare(runs, [target.action]);
    }

    // Without a filter there is no command list: a click runs nothing.
    function test_a_click_without_a_filter_does_nothing() {
        const sheet = init();
        const runs = [];
        sheet.runRequested.connect(action => runs.push(action));
        const first = Keymap.helpRows(Keymap.columns[0])[0];
        const row = childNamed(sheet, "helpRow_" + first.action);
        mouseClick(row, 20, row.height / 2);
        mouseClick(row, 20, row.height / 2);
        compare(runs, []);
        compare(sheet.cursorIndex, -1);
    }
}
