import QtQuick
import QtTest
import Omaseed
import Omaseed.Views

// The seed console's blocks as the layout in force arranges them (DECISIONS C49 LY5 a, #288):
// omarchy's draws today's console, a layout's `console.columns` orders the blocks and
// `console.hidden` leaves some out, attention first whatever the file says (LY4 a).
TestCase {
    id: testCase

    name: "Console"
    visible: true
    when: windowShown
    width: 1360
    height: 820

    readonly property var omarchyColumns: [["attention", "totals", "tide", "year"], ["keepingAlive",
                                                                                     "ratioLadder",
                                                                                     "trackers",
                                                                                     "earning"],
        ["holding", "onAir", "lately"]]

    Component {
        id: consoleComponent

        Console {
            height: 800
            seed: App.console
        }
    }

    function initTestCase() {
        App.loadDemo(16);
    }

    function make(width: int): Item {
        const view = createTemporaryObject(consoleComponent, testCase, {
                                               "width": width
                                           });
        waitForRendering(view);
        return view;
    }

    /// The blocks drawn, top to bottom, then left to right.
    function drawn(view: Item): var {
        const names = [];
        for (const band of view.bands)
            for (const name of band) {
                const block = findChild(view, "consoleBlock_" + name);
                verify(block !== null, name);
                names.push({
                               "name": name,
                               "y": block.mapToItem(view.contentItem, 0, 0).y,
                               "x": block.mapToItem(view.contentItem, 0, 0).x
                           });
            }
        return names;
    }

    // omarchy: today's console, wide (the half blocks in their pairs) and narrow (one column).
    function test_omarchy_draws_todays_console() {
        compare(App.layout.consoleColumns, testCase.omarchyColumns);
        const wide = testCase.make(1300);
        verify(wide.wide);
        compare(wide.bands, [["attention"], ["totals"], ["tide"], ["year", "keepingAlive"],
                             ["ratioLadder"], ["trackers"], ["earning", "holding"], ["onAir",
                                                                                     "lately"]]);
        // A pair shares its band: same top, the first on the left, wider by its share.
        const year = findChild(wide, "consoleBlock_year");
        const alive = findChild(wide, "consoleBlock_keepingAlive");
        compare(year.mapToItem(wide.contentItem, 0, 0).y, alive.mapToItem(wide.contentItem, 0,
                                                                          0).y);

        verify(year.x < alive.x);
        verify(year.width > alive.width);

        const narrow = testCase.make(600);
        verify(!narrow.wide);
        compare(narrow.bands.length, 11);
        compare(narrow.blocks, [].concat(...testCase.omarchyColumns));
        const places = testCase.drawn(narrow).filter(block => findChild(narrow, "consoleBlock_"
                                                                        + block.name).visible);
        for (let i = 1; i < places.length; ++i)
            verify(places[i].y > places[i - 1].y, places[i].name + " not under " + places[i
                                                                                          - 1].name);
    }

    // A layout's order, column by column, its hidden blocks out; narrow, the same order.
    function test_the_layout_orders_and_hides_the_blocks() {
        verify(App.layout.edit("console.columns", [["tide", "lately"], ["onAir", "totals",
                                                                        "trackers"], ["year",
                                                                                      "ratioLadder"]]));
        verify(App.layout.edit("console.hidden", ["trackers"]));
        try {
            const narrow = testCase.make(600);
            // Attention first (the guard), then the file's columns, each block it left out
            // after its neighbour in omarchy's (LayoutReader's arrange), trackers hidden.
            compare(narrow.blocks, ["attention", "tide", "lately", "keepingAlive", "onAir", "totals",
                                    "earning", "holding", "year", "ratioLadder"]);
            compare(findChild(narrow, "consoleBlock_trackers"), null);
            compare(narrow.bands.length, 10);

            const wide = testCase.make(1300);
            compare(wide.blocks, narrow.blocks);
            // Two half blocks next to each other share a band; a half block alone takes one.
            compare(wide.bands, [["attention"], ["tide"], ["lately", "keepingAlive"], ["onAir"],
                                 ["totals"], ["earning", "holding"], ["year"], ["ratioLadder"]]);
            const places = testCase.drawn(wide).filter(block => findChild(wide, "consoleBlock_"
                                                                          + block.name).visible);
            for (let i = 1; i < places.length; ++i)
                verify(places[i].y > places[i - 1].y || places[i].x > places[i - 1].x,
                       places[i].name);
        } finally {
            App.layout.edit("console.columns", testCase.omarchyColumns);
            App.layout.edit("console.hidden", []);
        }
    }
}
