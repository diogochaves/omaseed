import QtQuick
import QtTest
import Omaseed
import Omaseed.Kit
import Omaseed.Views

// Review RUN-1, #288 step 4 (DECISIONS C49 LY7 a). The table's columns, their order and widths
// and the details' sizes are the layout's (`App.layout`), one for every server; the sort and
// the folds stay the server's own in `state.json`. A fresh window shows both and writes
// neither over them at startup; each change in the window writes its one key, once. The
// harness pins OMASEED_LAYOUT=omarchy, so every edit stays in memory.
TestCase {
    id: testCase

    height: 800
    name: "TableState"
    visible: true
    when: windowShown
    width: 1360

    Component {
        id: viewComponent

        MainView {
            anchors.fill: parent
        }
    }

    SignalSpy {
        id: layoutSpy

        signalName: "changed"
        target: App.layout
    }

    function initTestCase() {
        App.loadDemo(16);
    }

    function cleanup() {
        TestTheme.setBaseSize(0); // qmllint disable unqualified
        App.layout.edit("table", undefined);
        App.layout.edit("details", undefined);
        App.saveTableState("demo", {});
    }

    /// A window open on the demo with the layout and the server's state read.
    function openView(): var {
        const view = createTemporaryObject(viewComponent, testCase);
        verify(view !== null);
        tryCompare(view, "_stateKey", "demo");
        verify(view._layoutShown);
        layoutSpy.clear();
        return view;
    }

    /// The layout's table: `order` first, every other column hidden.
    function editShown(order: var): void {
        verify(App.layout.edit("table.order", order));
        const hidden = App.layout.tableOrder.filter(key => order.indexOf(key) < 0);
        verify(App.layout.edit("table.hidden", hidden));
    }

    function test_a_new_window_shows_the_layouts_columns_and_the_saved_sort_and_keeps_them() {
        const order = ["name", "addedOn", "size", "progress"];
        editShown(order);
        App.saveTableState("demo", {
                               "sortRole": "size",
                               "sortOrder": Qt.AscendingOrder
                           });

        const view = openView();
        wait(50);

        compare(view.table.visibleColumns.join(","), order.join(","));
        compare(view.table.columnOrder.filter(key => view.table.visibleColumns.indexOf(key)
                                              >= 0).join(","), order.join(","));
        compare(App.filtered.sortRoleName, "size");
        compare(App.filtered.sortOrder, Qt.AscendingOrder);
        compare(layoutSpy.count, 0, "startup wrote over the layout");
        compare(App.tableState("demo").sortRole, "size", "state.json lost the saved sort");
    }

    // C49 LY7 a: a server's state carries its sort and folds; the columns are the layout's,
    // whatever an older state file kept for the server. A server switch reads only that.
    function test_the_servers_state_no_longer_picks_the_columns() {
        const view = openView();
        const shown = view.table.visibleColumns.join(",");
        App.saveTableState("demo", {
                               "sortRole": "name",
                               "sortOrder": Qt.DescendingOrder
                           });
        // What an older omaseed wrote for the server (and v0.27.x still mirrors).
        const state = App.tableState("demo");
        state.columns = ["name", "size"];
        state.columnOrder = ["name", "size"];
        App.saveTableState("demo", state);
        view.reloadTableState();

        compare(view.table.visibleColumns.join(","), shown);
        compare(App.filtered.sortRoleName, "name");
        compare(layoutSpy.count, 0);
    }

    // docs/17 M10.5: a folded pane reopens folded, with the layout's size kept for unfolding.
    function test_a_new_window_reopens_the_details_folded_as_left() {
        verify(App.layout.edit("details.height", 300));
        App.saveTableState("demo", {
                               "detailsFolded": true
                           });

        const view = openView();
        compare(view.split.folded, true);
        compare(view.details.collapsed, true);
        compare(view.split.sideHeight, Theme.space(300));

        view.toggleDetails();
        compare(view.split.folded, false);
        compare(App.tableState("demo").detailsFolded, false, "unfolding was not saved");
        compare(App.layout.detailsHeight, 300, "the kept size changed on unfolding");
        compare(layoutSpy.count, 0);
    }

    // #34, C49 LY3 a: another layout drawn (an edit, a restore, its file saved) shows at once,
    // and a restore's sort with it; nothing is written back.
    function test_a_layout_change_and_a_restore_show_at_once() {
        const view = openView();
        const order = ["name", "addedOn", "size", "progress"];
        editShown(order);
        compare(view.table.visibleColumns.join(","), order.join(","));
        compare(view.table.columnOrder.filter(key => view.table.visibleColumns.indexOf(key)
                                              >= 0).join(","), order.join(","));
        compare(layoutSpy.count, 2, "the table wrote its columns back");

        App.saveTableState("demo", {
                               "sortRole": "size",
                               "sortOrder": Qt.AscendingOrder
                           });
        App.tableStatesRestored();
        compare(App.filtered.sortRoleName, "size");
        compare(App.filtered.sortOrder, Qt.AscendingOrder);
        compare(view._stateKey, "demo");
        compare(layoutSpy.count, 2);
    }

    // #52: the layout's widths come back in base-12 units; none gives the defaults.
    function test_a_new_window_shows_the_layouts_widths() {
        verify(App.layout.edit("table.widths", {
                                   "size": 140,
                                   "name": 300
                               }));
        const view = openView();
        compare(view.table.columnWidths.size, 140);
        compare(view.table.columnWidths.name, 300);
        compare(view.table.columnLayout.size.w, Theme.space(140));
        verify(view.table.columnLayout.name.w >= Theme.space(300));
        compare(App.layout.tableWidths.size, 140, "startup wrote over the widths");

        verify(App.layout.edit("table.widths", undefined));
        verify(view.table.columnWidthsAreDefault, "the layout's defaults kept the last widths");
        compare(layoutSpy.count, 1);
    }

    // A grip's release (or a fit) writes its column's width, once; the columns palette's
    // "default order" takes them out with the order.
    function test_a_width_change_writes_its_one_key_once() {
        const view = openView();
        view.table.setColumnWidth("eta", 90);
        compare(layoutSpy.count, 1);
        compare(App.layout.tableWidths.eta, 90);
        view.table.setColumnWidth("size", 150);
        compare(layoutSpy.count, 2);
        compare(App.layout.tableWidths.size, 150);
        compare(App.layout.tableWidths.eta, 90);

        view.table.placeColumn("eta", "size", false);
        layoutSpy.clear();
        view.table.resetColumns();
        compare(layoutSpy.count, 2, "the order and the widths, one write each");
        compare(JSON.stringify(App.layout.tableWidths), "{}");
        compare(view.table.normalizedColumnOrder(App.layout.tableOrder).join(","),
                view.table.defaultColumnOrder.join(","));
    }

    // The columns palette's tick and alt+arrows, and a header drag: one key each, once.
    function test_a_column_shown_hidden_or_moved_writes_its_one_key_once() {
        const view = openView();
        view.table.visibleColumns = view.table.visibleColumns.filter(key => key !== "eta");
        compare(layoutSpy.count, 1);
        verify(App.layout.tableHidden.indexOf("eta") >= 0);

        view.table.visibleColumns = view.table.visibleColumns.concat(["eta"]);
        compare(layoutSpy.count, 2);
        verify(App.layout.tableHidden.indexOf("eta") < 0);

        verify(view.table.moveColumn("eta", -1));
        compare(layoutSpy.count, 3);
        compare(view.table.normalizedColumnOrder(App.layout.tableOrder).join(","),
                view.table.columnOrder.join(","));
    }

    // The split's release writes the details' size, once, and the default goes back to null.
    function test_a_details_resize_writes_its_one_key_once() {
        const view = openView();
        view.split.sideWidth = Theme.space(500);
        view.split.resized();
        compare(layoutSpy.count, 1);
        compare(App.layout.detailsWidth, 500);

        view.split.sideWidth = view.split.defaultSideWidth;
        view.split.resized();
        compare(layoutSpy.count, 2);
        compare(App.layout.detailsWidth, 0);
    }

    // A state file from before docs/17 has no `detailsFolded`: the pane opens, as it always did.
    function test_an_older_state_file_opens_the_details() {
        App.saveTableState("demo", {});
        const view = openView();
        compare(view.split.folded, false);
        compare(view.details.collapsed, false);
    }

    // #184: the details pane's width follows a live base-size change, both ways, and the
    // change writes nothing over the layout (base-12 units).
    function test_the_details_width_follows_the_base_size() {
        verify(App.layout.edit("details.width", 450));
        verify(App.layout.edit("details.height", 300));
        const view = openView();
        compare(view.split.sideWidth, Theme.space(450));
        compare(view.split.sideHeight, Theme.space(300));

        TestTheme.setBaseSize(20); // qmllint disable unqualified
        compare(view.split.sideWidth, Theme.space(450));
        compare(view.split.sideHeight, Theme.space(300));
        TestTheme.setBaseSize(0); // qmllint disable unqualified
        compare(view.split.sideWidth, 450);
        compare(view.split.sideHeight, 300);
        compare(App.layout.detailsWidth, 450);
        compare(layoutSpy.count, 0);

        // The default, the layout's null, keeps following the default.
        verify(App.layout.edit("details.width", null));
        compare(view.split.sideWidth, view.split.defaultSideWidth);
        TestTheme.setBaseSize(18); // qmllint disable unqualified
        compare(view.split.sideWidth, Theme.space(400));
        compare(view.split.sideWidth, view.split.defaultSideWidth);
    }
}
