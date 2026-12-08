import QtQuick
import QtTest
import Omaseed
import Omaseed.Kit
import Omaseed.Views

// #156: Main.qml's own sizes once Theme.space() follows the base size live. What is inside the
// window follows it; the window keeps the size it opened at, so a tiled one never asks for more
// than its tile.
TestCase {
    id: testCase

    name: "MainWindow"
    // The MainView cases draw in the test's window: a rail in a hidden item reads as hidden.
    visible: true
    when: windowShown

    Component {
        id: mainComponent

        Main {}
    }

    Component {
        id: viewComponent

        MainView {
            height: 820
            width: 1360
        }
    }

    Component {
        id: spyComponent

        SignalSpy {}
    }

    function spyOn(target: var, signalName: string): SignalSpy {
        return createTemporaryObject(spyComponent, testCase, {
            "target": target,
            "signalName": signalName
        }) as SignalSpy;
    }

    function cleanup() {
        TestTheme.setBaseSize(0); // qmllint disable unqualified
        App.layout.edit("rail.side", undefined);
        App.layout.edit("details.placement", undefined);
        App.layout.edit("statusLine", undefined);
    }

    function xOf(view: Item, item: Item): real {
        return item.mapToItem(view, 0, 0).x;
    }

    // DECISIONS C59 PL1 a: under omarchy the rail is on the left, as it always was: the title
    // bar, the body and the status line start at its edge and end at the window's.
    function test_leftDrawsToday() {
        App.loadDemo(4);
        const view = createTemporaryObject(viewComponent, testCase) as MainView;
        compare(App.layout.railSide, "left");
        const rail = view.rail;
        compare(rail.side, "left");
        compare(rail.x, 0);
        compare(testCase.xOf(view, view.titleBar), rail.width);
        compare(testCase.xOf(view, view.titleBar) + view.titleBar.width, view.width);
        compare(testCase.xOf(view, view.statusLine), rail.width);
        compare(testCase.xOf(view, view.split) + view.split.width, view.width);
    }

    // C59 PL1 a, PL2 a, PL3 a: `rail.side: right` puts the rail on the window's right edge,
    // full height; details on the right read list · details · rail; `l` walks table → details
    // → rail and `h` back; folded details or details below, `l` goes from the table to the rail.
    function test_rightOrder() {
        App.loadDemo(4);
        const view = createTemporaryObject(viewComponent, testCase) as MainView;
        verify(App.layout.edit("rail.side", "right"));
        verify(App.layout.edit("details.placement", "right"));
        wait(0); // the view's startup state (Qt.callLater) takes the keys home first
        const rail = view.rail;
        compare(rail.side, "right");
        compare(rail.x + rail.width, view.width);
        compare(rail.y, 0);
        compare(rail.height, view.height);
        compare(testCase.xOf(view, view.titleBar), 0);
        compare(testCase.xOf(view, view.titleBar) + view.titleBar.width, rail.x);
        compare(testCase.xOf(view, view.statusLine) + view.statusLine.width, rail.x);
        compare(testCase.xOf(view, view.split) + view.split.width, rail.x);
        verify(view.split.docked);
        const tableX = testCase.xOf(view, view.table);
        const detailsX = testCase.xOf(view, view.details);
        verify(tableX < detailsX, "the table is not left of the details");
        verify(detailsX + view.details.width <= rail.x, "the details are not left of the rail");

        view.setView("library");
        view.table.forceActiveFocus();
        verify(view.detailsColumnOpen);
        keyClick(Qt.Key_L);
        verify(view.details.activeFocus, "l from the table: not the details");
        keyClick(Qt.Key_L);
        verify(rail.activeFocus, "l from the details: not the rail");
        keyClick(Qt.Key_L);
        verify(rail.activeFocus, "l at the window's edge left the rail");
        keyClick(Qt.Key_H);
        verify(view.details.activeFocus, "h from the rail: not the details");
        keyClick(Qt.Key_H);
        verify(view.table.activeFocus, "h from the details: not the table");
        keyClick(Qt.Key_H);
        verify(view.table.activeFocus, "h from the table went somewhere");

        // Details below: `l` from the table to the rail, `h` back to the table.
        verify(App.layout.edit("details.placement", "bottom"));
        verify(!view.detailsColumnOpen);
        view.table.forceActiveFocus();
        keyClick(Qt.Key_L);
        verify(rail.activeFocus, "l with the details below: not the rail");
        keyClick(Qt.Key_H);
        verify(view.table.activeFocus, "h with the details below: not the table");
    }

    function yOf(view: Item, item: Item): real {
        return item.mapToItem(view, 0, 0).y;
    }

    // DECISIONS C59 PL5 a, PL6 a: `statusLine: top` puts the line right under the title bar,
    // as wide as it, beside the rail; the list runs to the window's foot. The alt-speed
    // choice and the note's details open downward from it. Under omarchy it is at the foot.
    function test_statusLineOnTop() {
        App.loadDemo(4);
        const view = createTemporaryObject(viewComponent, testCase) as MainView;
        compare(App.layout.statusLine, "bottom");
        compare(testCase.yOf(view, view.statusLine) + view.statusLine.height, view.height);
        verify(!view.statusLine.atTop);

        verify(App.layout.edit("statusLine", "top"));
        wait(0); // the view's startup state (Qt.callLater) takes the keys home first
        const line = view.statusLine;
        verify(line.atTop);
        compare(testCase.yOf(view, line), testCase.yOf(view, view.titleBar) + view.titleBar.height);
        compare(testCase.xOf(view, line), testCase.xOf(view, view.titleBar));
        compare(line.width, view.titleBar.width);
        compare(testCase.xOf(view, line), view.rail.width);
        verify(testCase.yOf(view, view.split) >= testCase.yOf(view, line) + line.height);
        compare(testCase.yOf(view, view.split) + view.split.height, view.height);

        view.openAltSpeedMenu();
        const menu = findChild(view, "altSpeedMenu");
        verify(menu.opened);
        const chip = line.altChip;
        verify(menu.panel.mapToItem(view, 0, 0).y >= testCase.yOf(view, chip) + chip.height,
               "the alt-speed choice does not open under the chip");
        keyClick(Qt.Key_Escape);
        verify(!menu.opened);

        view.footerFailure = {
            "headline": "Couldn't pause",
            "line": "The server said no.",
            "details": "HTTP 403"
        };
        view.footerNoticeOpen = true;
        const notice = view.footerNoticeItem;
        compare(notice.edge, "bottom");
        compare(testCase.yOf(view, notice), testCase.yOf(view, line) + line.height);
        view.footerNoticeOpen = false;
    }

    // #289: a live `layout use` flips the side and the line both ways and back; nothing is left
    // stretched. Flipping a left/right (top/bottom) anchor pair anchored both edges for a moment:
    // the rail stayed as wide as the window, its hairline over it and its rows drawn nowhere.
    function test_liveFlipsKeepSizes() {
        App.loadDemo(4);
        const view = createTemporaryObject(viewComponent, testCase) as MainView;
        wait(0); // the view's startup state (Qt.callLater) takes the keys home first
        const rail = view.rail;
        const width = rail.width;
        const mark = findChild(rail, "railMark");
        const edge = findChild(rail, "railEdge");
        const edgeWidth = edge.width;
        const lineHeight = view.statusLine.height;
        verify(width > 0 && width < view.width / 2);
        for (const side of ["right", "left", "right", "left"]) {
            verify(App.layout.edit("rail.side", side));
            verify(App.layout.edit("statusLine", side === "right" ? "top" : "bottom"));
            compare(rail.width, width, side);
            compare(rail.x, side === "right" ? view.width - width : 0, side);
            compare(edge.width, edgeWidth, side);
            compare(edge.x, side === "right" ? 0 : width - edgeWidth, side);
            verify(mark.width > width / 2, side + ": the rail's mark is drawn " + mark.width + " wide");
            compare(view.statusLine.height, lineHeight, side);
            compare(testCase.yOf(view, view.statusLine), side === "right"
                    ? testCase.yOf(view, view.titleBar) + view.titleBar.height
                    : view.height - lineHeight, side);
        }
    }

    function test_a_base_size_change_keeps_the_window_size() {
        App.loadDemo(4); // past setup: first run's window is sized by setupSize instead
        const window = createTemporaryObject(mainComponent, null, {
            "visible": false
        });
        verify(window !== null);
        compare(window.setup, false);
        compare(window.width, Theme.space(1360));
        compare(window.height, Theme.space(800));
        compare(window.minimumWidth, Theme.space(480));
        const width = window.width;
        const height = window.height;

        TestTheme.setBaseSize(18); // qmllint disable unqualified
        compare(Theme.font.baseSize, 18);
        compare(window.width, width);
        compare(window.height, height);
        compare(window.minimumWidth, Theme.space(480)); // the floor still scales
    }

    // DECISIONS C35 W1 (#218): App's add-window route reaches an AddWindow made on the first
    // add and kept; what it hands back reaches the main window.
    function test_the_add_window_route_opens_the_add_window() {
        App.loadDemo(4);
        const window = createTemporaryObject(mainComponent, null, {
            "visible": false
        });
        verify(window !== null);
        compare(window.addWindow, null, "made before anything asked for it");

        const magnet = "magnet:?xt=urn:btih:0102030405060708090a0b0c0d0e0f1011121314&dn=second";
        App.addWindowRequested([magnet]);
        const addWindow = window.addWindow;
        verify(addWindow !== null);
        compare(addWindow.transientParent, null, "a transient child could map with the main window");
        compare(addWindow.addSheet.opened, true);
        compare(addWindow.visible, true);
        compare(window.visible, false, "the main window came up for it");

        // A second hand-off joins the same sheet; the empty list (the menu's add) is the same
        // window again, on a blank sheet once the add is dropped.
        App.addWindowRequested(["magnet:?xt=urn:btih:2222222222222222222222222222222222222222&dn=third"]);
        compare(window.addWindow, addWindow);
        compare(addWindow.addSheet.batchCount, 2);
        addWindow.cancel();
        compare(addWindow.visible, false);
        App.addWindowRequested([]);
        compare(window.addWindow, addWindow);
        compare(addWindow.addSheet.opened, true);

        // `show it` travels as the notice's show; `manage…` opens Settings › Servers here.
        const shown = testCase.spyOn(App, "showTorrentRequested");
        addWindow.showRequested("abc");
        compare(shown.count, 1);
        compare(shown.signalArguments[0][0], "abc");
        addWindow.settingsRequested(App.serverId);
        compare(window.visible, true, "Settings opened in a window nobody sees");
        addWindow.cancel();
    }
}
