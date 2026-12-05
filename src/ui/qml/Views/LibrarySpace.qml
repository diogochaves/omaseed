pragma ComponentBehavior: Bound

import QtQuick
import Omaseed
import Omaseed.Kit

// Space, the library's third display (board 51 D12 a, `spaceView()`; DECISIONS C32, in the
// place of C24 H3–H4's shelves): where the space goes, as a size map by folder, then torrent.
// Over the map, its line ("1.36 GB in 117 torrents · by folder, then torrent · the cursor on
// …") and the cursor's folder with "move this folder…"; the map fills the rest, each folder an
// area as big as its share (outlined and named when there is more than one), each torrent a
// block of it (SpaceTile); under it, what is under 1 % of the scope gathered in a line of chips
// (SpaceChip), folders first, "… n more" past the room. The map is laid out by board 51's
// `treemap()`: halves by size, split along the longer side. It never scrolls.
//
// Board 69 (DECISIONS C58): the map groups by folder, drive or tracker (`App.spaceBy`; SB1, the
// map's line "by folder · drive · tracker", a click or `b`), its torrents the largest first in
// every grouping (SB2). Each group's name has its health strip under it (SB3, Kit/HealthStrip),
// the one group's under the cursor's line; the legend's line names the six healths, "thin:
// under 10" (SB4). A tracker whose torrents are all private says "private" (SB9). The groups,
// their bytes and their split come from C++ once a poll (TorrentFilterModel, SB11). By drive,
// each drive's second line under its strip says its torrents · not torrents · free (SB8,
// SpaceDriveLine, from SpaceDrives' reading off the window's thread). The line's "paint state ·
// health" (SB3, a click or `B`) paints the blocks by their state or by their swarm's health
// (SpaceTile, the health from C++); in the health paint the legend's line gives the scope's
// split, "well seeded 42 % · thin 20 % · …". A click on a group's name asks for its place in the
// rail (SB6, `placeRequested`), on a piece of its strip for that place and the health's
// `seeds:` word (SB7, `seedsRequested`); neither selects anything.
//
// A face of the table (TorrentTable `face`), as the rows display is: the same proxy, grouped by
// folder the largest first, the torrents the largest first inside each (App sets
// TorrentFilterModel::BySpace for the display), the table's cursor, selection and keys (j/k go
// block by block in that order, which is the map's). `r` opens the rename sheet.
Item {
    id: root

    required property TorrentTable table
    readonly property TorrentFilterModel filtered: root.table.filtered
    /// The table's room for what floats over the list's foot. Space never scrolls, so it keeps
    /// `reserve` free there instead, whether the bar shows or not: a click that selects never
    /// moves the map under the pointer.
    property real bottomRoom: 0
    property real reserve: 0

    /// Moves whenever the rows' words may have: a poll, a sort, rows come or go.
    property int revision: 0

    /// "move this folder…" on the cursor's folder.
    signal moveFolderRequested(string folder)
    /// C58 SB6: a group's name clicked; `by` is "folder", "drive" or "tracker", `key` the
    /// group's (a save path, a drive's root or "elsewhere", a host or the trackerless key).
    signal placeRequested(string by, string key)
    /// C58 SB7: a piece of a group's strip clicked, its health ("alone").
    signal seedsRequested(string by, string key, string health)

    // ---- the face the table asks (TorrentTable `face`) ----------------------------------
    readonly property real scrollY: 0
    readonly property bool hovered: spaceHover.hovered
    readonly property bool inlineRename: false

    /// What the map draws and what it gathers, whatever its size (gather()): `{total, count,
    /// big: [{group, weight, drawn: [{row, weight}]}], chips: [{first, count, folder, text}]}`.
    readonly property var gathered: root.visible ? root.gather(root.revision, root.filtered.groups) :
                                                   root.gather(0, [])
    /// The map, laid out (layOut()): the gathered, plus `folders: [{key, title, line, first,
    /// count, bytes, x, y, w, h, head, framed}]` and `tiles: [{row, x, y, w, h}]`, in `map`'s
    /// coordinates.
    readonly property var layout: root.layOut(root.gathered, map.width, map.height)

    /// What a framed group's head holds: its words, then its health strip, and by drive the
    /// drive's line (SB8).
    readonly property int groupHead: Theme.spaceFolderHead + Theme.spaceHealthHeight
                                     + Theme.spaceTileGap + root.driveHead
    /// By drive, the drive's line under the strip, and the room over it.
    readonly property int driveHead: root.byDrive ? Theme.spaceDriveLineHeight + Theme.spaceTileGap
                                                  : 0
    /// Space by folder (also while the drives are first read): "move this folder…" offered.
    readonly property bool byFolder: root.filtered.spaceBy === TorrentFilterModel.SpaceByFolder
    /// Space by drive, once the drives are read: each group a drive, with its line (SB8).
    readonly property bool byDrive: root.filtered.spaceBy === TorrentFilterModel.SpaceByDrive
    /// What the groups are, as placeRequested() names it.
    readonly property string groupedBy: root.byDrive ? "drive" : root.filtered.spaceBy
                                                       === TorrentFilterModel.SpaceByTracker
                                                       ? "tracker" : "folder"
    /// SB3: the blocks painted by their swarm's health (`App.spacePaint`, `B`).
    readonly property bool healthPaint: App.spacePaint === "health"
    /// The six healths, in core/SpaceSums' order.
    readonly property var healthWords: ["wellSeeded", "thin", "alone", "notCounted", "unknown",
        "incomplete"]
    /// SB3: in the health paint, the scope's split as the legend's line says it, `[{word,
    /// bytes, share}]` for every health that holds bytes, summed over the groups' splits (made
    /// in C++ once a poll; nothing per torrent here). Empty in the state paint.
    readonly property var scopeHealth: {
        if (!root.healthPaint || !root.visible)
            return [];
        const sums = {};
        let total = 0;
        for (const group of root.filtered.groups) {
            for (const word of root.healthWords) {
                const bytes = Math.max(0, Number(((group.health ?? {})[word] ?? {}).bytes ?? 0));
                sums[word] = (sums[word] ?? 0) + bytes;
                total += bytes;
            }
        }
        return root.healthWords.filter(word => (sums[word] ?? 0) > 0).map(word => ({
                                                                                 "word": word,
                                                                                 "bytes": sums[word],
                                                                                 "share": sums[word]
                                                                                 / total
                                                                             }));
    }

    /// A health's share as the legend's line says it: "42 %", "under 1 %".
    function shareText(share: real): string {
        const percent = Math.round(100 * share);
        return percent < 1 ? qsTr("under 1 %") : qsTr("%1 %").arg(percent);
    }

    /// A drive group's entry in `App.spaceDrives` by its key (the drive's root), or null for
    /// `elsewhere` and a drive no reading has.
    function driveOf(key: string, drives: var): var {
        for (const drive of drives ?? []) {
            if (drive.root === key)
                return drive;
        }
        return null;
    }

    /// The group holding the cursor, or null.
    readonly property var cursorFolder: {
        const row = root.table.cursorIndex;
        for (const group of root.filtered.groups) {
            if (row >= group.first && row < group.first + group.count)
                return group;
        }
        return null;
    }
    readonly property string cursorName: root.revision >= 0 && root.table.cursorIndex >= 0
                                         && root.table.cursorIndex < root.filtered.count
                                         ? root.filtered.data(root.filtered.index(
                                                                  root.table.cursorIndex, 0),
                                                              TorrentModel.NameRole) ?? "" : ""

    /// Board 51 `treemap()`: `items` ({weight}) into the rectangle, halves by weight along the
    /// longer side, in their order; each laid out item is pushed onto `out` with its x, y, w, h.
    function treemap(items: var, x: real, y: real, w: real, h: real, out: var): void {
        if (items.length === 0)
            return;
        if (items.length === 1) {
            out.push({
                         "item": items[0],
                         "x": x,
                         "y": y,
                         "w": w,
                         "h": h
                     });
            return;
        }
        const total = items.reduce((sum, item) => sum + item.weight, 0);
        let acc = 0;
        let i = 0;
        for (; i < items.length - 1; ++i) {
            if (acc + items[i].weight > total / 2 && i > 0)
                break;
            acc += items[i].weight;
        }
        const f = total > 0 ? acc / total : 0.5;
        const a = items.slice(0, i);
        const b = items.slice(i);
        if (w >= h) {
            root.treemap(a, x, y, w * f, h, out);
            root.treemap(b, x + w * f, y, w * (1 - f), h, out);
        } else {
            root.treemap(a, x, y, w, h * f, out);
            root.treemap(b, x, y + h * f, w, h * (1 - f), out);
        }
    }

    /// Which folders and torrents get an area (the "big"), and the chips of the rest: a folder
    /// under `Theme.spaceSmallShare` of the scope's size, a torrent under that share of its
    /// folder's (a folder of many like-sized torrents keeps them all as blocks; a speck beside
    /// a big one goes to the line; the torrents' split comes with the groups, `drawn` and
    /// `small`, TorrentFilterModel's kSpaceSmallShare). `revision` is only read, for a binding.
    function gather(revision: int, groups: var): var {
        const total = groups.reduce((sum, group) => sum + Math.max(0, group.bytes), 0);
        const floor = total * Theme.spaceSmallShare;
        const big = [];
        const smallFolders = [];
        const smallTorrents = [];
        let count = 0;
        for (const group of groups) {
            count += group.count;
            const bytes = Math.max(0, group.bytes);
            if (total <= 0 || bytes < floor) {
                smallFolders.push(group);
                continue;
            }
            // The split is made in C++ once a poll (TorrentFilterModel BySpace, #314): reading
            // every row back here held the window for half a second on thousands.
            // (A grouping other than space's, for the turn the display switches, has none.)
            const rows = group.drawn ?? [];
            const sizes = group.drawnSizes ?? [];
            const drawn = [];
            for (let i = 0; i < rows.length; ++i)
                drawn.push({
                               "row": rows[i],
                               "weight": sizes[i]
                           });
            for (const row of group.small ?? [])
                smallTorrents.push(row);
            const weight = group.drawnBytes ?? 0;
            big.push({
                         "group": group,
                         "weight": weight,
                         "drawn": drawn
                     });
        }

        // Under 1 %: the folders (a lone torrent's folder as that torrent), then the torrents.
        const chips = [];
        for (const group of smallFolders) {
            if (group.count === 1) {
                chips.push({
                               "first": group.first,
                               "count": 1,
                               "folder": false,
                               "text": root.torrentWords(group.first)
                           });
                continue;
            }
            const parts = [group.title, String(group.count)];
            if (group.bytes > 0)
                parts.push(App.sizeText(group.bytes));
            chips.push({
                           "first": group.first,
                           "count": group.count,
                           "folder": true,
                           "text": parts.join(" · ")
                       });
        }
        // A torrent's words wait for chipText(): only the few that fit the line are said (#314).
        for (const row of smallTorrents)
            chips.push({
                           "first": row,
                           "count": 1,
                           "folder": false,
                           "text": null
                       });
        return {
            "total": total,
            "count": count,
            "big": big,
            "chips": chips
        };
    }

    /// `gathered`'s areas in a map `width` by `height`.
    function layOut(gathered: var, width: real, height: real): var {
        const big = gathered.big;
        const placed = [];
        if (width > 0 && height > 0)
            root.treemap(big, 0, 0, width, height, placed);
        const framed = placed.length > 1;
        const folders = [];
        const tiles = [];
        for (const area of placed) {
            const group = area.item.group;
            // More than one folder: each is outlined, its words in a head over its blocks.
            const gap = framed ? Theme.spaceFolderGap / 2 : 0;
            const fx = area.x + gap;
            const fy = area.y + gap;
            const fw = Math.max(0, area.w - 2 * gap);
            const fh = Math.max(0, area.h - 2 * gap);
            const head = framed && fh >= 2 * root.groupHead ? root.groupHead : 0;
            folders.push({
                             "key": group.key,
                             "title": group.title,
                             "private": group.private === true,
                             "health": group.health ?? ({}),
                             "line": group.line,
                             "first": group.first,
                             "count": group.count,
                             "bytes": group.bytes,
                             "x": fx,
                             "y": fy,
                             "w": fw,
                             "h": fh,
                             "head": head,
                             "framed": framed
                         });
            const inset = framed ? Theme.hairWidth : 0;
            const out = [];
            root.treemap(area.item.drawn, fx + inset, fy + head + inset, fw - 2 * inset, fh - head
                         - 2 * inset, out);
            for (const tile of out)
                tiles.push({
                               "row": tile.item.row,
                               "x": tile.x,
                               "y": tile.y,
                               "w": tile.w,
                               "h": tile.h
                           });
        }
        return {
            "total": gathered.total,
            "count": gathered.count,
            "folders": folders,
            "tiles": tiles,
            "chips": gathered.chips
        };
    }

    /// A torrent chip's words: "tiny-notes.txt · 4 KB".
    function torrentWords(row: int): string {
        const at = root.filtered.index(row, 0);
        const name = root.filtered.data(at, TorrentModel.NameRole) ?? "";
        const size = root.filtered.data(at, TorrentModel.SizeRole) ?? 0;
        return size > 0 ? qsTr("%1 · %2").arg(name).arg(App.sizeText(size)) : name;
    }

    function tileOf(row: int): var {
        for (const tile of root.layout.tiles) {
            if (tile.row === row)
                return tile;
        }
        return null;
    }

    /// A gathered chip's words, said the first time they are asked.
    function chipText(chip: var): string {
        if (chip.text === null || chip.text === undefined)
            chip.text = root.torrentWords(chip.first);
        return chip.text;
    }

    /// A chip's width for `text`, as SpaceChip draws it.
    function chipWidth(text: string): real {
        return Math.min(Math.ceil(chipMetrics.advanceWidth(text)), Theme.spaceChipMaxWidth) + 2
                * Theme.spaceChipPadX;

    }

    /// How many of `all` (gathered chips, in order) fit a line `room` wide: every one when they
    /// all do, else as many as leave room for "… n more". Stops at the first that doesn't, so a
    /// library of thousands measures a line's worth (#309).
    function fitChips(all: var, room: real): int {
        const gap = Theme.spaceChipGap;
        const widths = [];
        let end = 0;
        for (const chip of all) {
            const width = root.chipWidth(root.chipText(chip));
            const next = (widths.length > 0 ? end + gap : 0) + width;
            if (next > room)
                break;
            widths.push(width);
            end = next;
        }
        if (widths.length === all.length)
            return all.length;
        // Some are left out: the words take their room (sized for the most they could say).
        const words = Math.ceil(chipMetrics.advanceWidth(qsTr("… %1 more").arg(all.length)));
        const left = room - words - 2 * Theme.spaceChipPadX - gap;
        let count = 0;
        end = 0;
        for (const width of widths) {
            const next = (count > 0 ? end + gap : 0) + width;
            if (next > left)
                break;
            ++count;
            end = next;
        }
        return count;
    }

    /// The chip standing for `row` (its own, or its folder's), when drawn, else null.
    function chipOf(row: int): Item {
        for (let i = 0; i < chipRepeater.count; ++i) {
            const chip = chipRepeater.itemAt(i) as SpaceChip;
            if (chip !== null && row >= chip.first && row < chip.first + chip.count)
                return chip;
        }
        return null;
    }

    function positionAt(row: int): void {
        // Nothing to scroll: every block is in view, and every chip that fits.
    }

    function rowInView(row: int): bool {
        return root.tileOf(row) !== null || root.chipOf(row) !== null;
    }

    function rowAnchor(row: int): point {
        const tile = root.tileOf(row);
        if (tile !== null)
            return map.mapToItem(root, tile.x, tile.y + tile.h);
        const chip = root.chipOf(row);
        if (chip !== null)
            return chip.mapToItem(root, 0, chip.height);
        return Qt.point(Theme.libraryMenuInset, root.height / 2);
    }

    function rowAt(x: real, y: real): int {
        const at = root.mapToItem(map, x, y);
        for (const tile of root.layout.tiles) {
            if (at.x >= tile.x && at.x < tile.x + tile.w && at.y >= tile.y && at.y < tile.y
                    + tile.h)
                return tile.row;
        }
        for (let i = 0; i < chipRepeater.count; ++i) {
            const chip = chipRepeater.itemAt(i) as SpaceChip;
            if (chip === null || chip.folder)
                continue;
            const inChip = root.mapToItem(chip, x, y);
            if (inChip.x >= 0 && inChip.x < chip.width && inChip.y >= 0 && inChip.y < chip.height)
                return chip.first;
        }
        return -1;
    }

    /// How many blocks are made in one turn of the event loop (#314).
    readonly property int tileBatch: 64

    /// `layout.tiles` as the model of the blocks: syncTiles() keeps it in step, so a poll that
    /// moves nothing remakes nothing (a JS array as a Repeater's model remade every block on
    /// every change), and makes `tileBatch` new blocks a turn, so opening Space on thousands of
    /// torrents never holds the window while every block is made.
    ListModel {
        id: tileModel
    }

    Timer {
        id: moreTiles

        interval: 1

        onTriggered: root.syncTiles()
    }

    function tileEntry(tile: var): var {
        return {
            "tileRow": tile.row,
            "tileX": tile.x,
            "tileY": tile.y,
            "tileW": tile.w,
            "tileH": tile.h
        };
    }

    /// Brings `tileModel` in step with `layout.tiles`: the blocks made change in place, the
    /// extra go, and up to `tileBatch` more are made, the rest on the next turn.
    function syncTiles(): void {
        const tiles = root.layout.tiles;
        const kept = Math.min(tileModel.count, tiles.length);
        for (let i = 0; i < kept; ++i) {
            const tile = tiles[i];
            const made = tileModel.get(i);
            if (made.tileRow !== tile.row || made.tileX !== tile.x || made.tileY !== tile.y
                    || made.tileW !== tile.w || made.tileH !== tile.h)
                tileModel.set(i, root.tileEntry(tile));
        }
        if (tileModel.count > tiles.length)
            tileModel.remove(tiles.length, tileModel.count - tiles.length);
        const end = Math.min(tiles.length, tileModel.count + root.tileBatch);
        for (let i = tileModel.count; i < end; ++i)
            tileModel.append(root.tileEntry(tiles[i]));
        if (tileModel.count < tiles.length)
            moreTiles.restart();
    }

    onLayoutChanged: root.syncTiles()

    /// One `revision` for everything a turn of the event loop changed (#314): a poll's changes
    /// arrive as one dataChanged per run of rows, hundreds of them on a large library, and a
    /// pass over the map for each held the window for seconds.
    function noteChange(): void {
        bump.restart();
    }

    Timer {
        id: bump

        interval: 0

        onTriggered: root.revision += 1
    }

    Connections {
        function onDataChanged(): void {
            root.noteChange();
        }

        function onLayoutChanged(): void {
            root.noteChange();
        }

        function onModelReset(): void {
            root.noteChange();
        }

        function onRowsInserted(): void {
            root.noteChange();
        }

        function onRowsRemoved(): void {
            root.noteChange();
        }

        enabled: root.visible
        target: root.filtered
    }

    HoverHandler {
        id: spaceHover
    }

    // Off the blocks: a click clears the selection.
    // a11y-ignore A2: empty space, not a control; esc clears the selection too (#77)
    MouseArea {
        anchors.fill: parent
        objectName: "librarySpaceEmpty"

        onClicked: {
            root.table.forceActiveFocus();
            root.table.clearSelection();
        }
    }

    // The line over the map (`.sh`): what it shows, and where the cursor is.
    Row {
        id: headLine

        objectName: "spaceHead"
        spacing: Theme.spaceLineGap
        width: parent.width - 2 * Theme.spaceInset
        x: Theme.spaceInset
        y: Theme.spaceInsetTop

        Text {
            id: headWord

            color: Theme.brightForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceHeadSize
            font.weight: Theme.spaceHeadWeight
            objectName: "spaceHeadWord"
            text: qsTr("Where the space goes")
            textFormat: Text.PlainText

            Accessible.name: headWord.text
            Accessible.role: Accessible.Heading
        }

        Text {
            id: headSize

            anchors.baseline: headWord.baseline
            color: Theme.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            objectName: "spaceHeadSize"
            text: (root.layout.count === 1 ? qsTr("%1 in 1 torrent").arg(App.sizeText(
                                                                             root.layout.total)) :
                                             qsTr("%1 in %2 torrents").arg(App.sizeText(
                                                                               root.layout.total)).arg(
                                                 root.layout.count)) + " · " + qsTr("by")
            textFormat: Text.PlainText
        }

        // C58 SB1: folder · drive · tracker, the one shown on the selected fill; a click picks.
        Row {
            id: byRow

            anchors.baseline: headWord.baseline
            // A Row has no baseline of its own: its words'.
            baselineOffset: byRow.children.length > 0 ? byRow.children[0].baselineOffset : 0
            objectName: "spaceBy"

            Repeater {
                model: [["folder", qsTr("folder")], ["drive", qsTr("drive")], ["tracker", qsTr(
                                                                                   "tracker")]]

                Item {
                    id: byWord

                    required property var modelData
                    readonly property bool on: App.spaceBy === byWord.modelData[0]

                    baselineOffset: byText.baselineOffset
                    height: byText.implicitHeight
                    objectName: "spaceBy_" + byWord.modelData[0]
                    width: byText.implicitWidth + 2 * Theme.spaceChipPadX

                    Accessible.checkable: true
                    Accessible.checked: byWord.on
                    Accessible.name: qsTr("by %1").arg(byText.text)
                    Accessible.role: Accessible.RadioButton
                    Accessible.onPressAction: App.setSpaceBy(byWord.modelData[0])

                    Rectangle {
                        anchors.fill: parent
                        color: byWord.on ? Theme.on.selected.fill : "transparent"
                    }

                    Text {
                        id: byText

                        color: byWord.on ? Theme.on.selected.brightForeground : Theme.dimForeground
                        font.family: Theme.valueFamily
                        font.pixelSize: Theme.spaceLineSize
                        text: byWord.modelData[1]
                        textFormat: Text.PlainText
                        x: Theme.spaceChipPadX
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor

                        onClicked: {
                            App.setSpaceBy(byWord.modelData[0]);
                            root.table.forceActiveFocus();
                        }
                    }
                }
            }
        }

        Text {
            id: paintLabel

            anchors.baseline: headWord.baseline
            color: Theme.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            text: "· " + qsTr("paint")
            textFormat: Text.PlainText
        }

        // C58 SB3: state · health, the one shown on the selected fill; a click picks (`B` flips).
        Row {
            id: paintRow

            anchors.baseline: headWord.baseline
            baselineOffset: paintRow.children.length > 0 ? paintRow.children[0].baselineOffset : 0
            objectName: "spacePaint"

            Repeater {
                model: [["state", qsTr("state")], ["health", qsTr("health")]]

                Item {
                    id: paintWord

                    required property var modelData
                    readonly property bool on: App.spacePaint === paintWord.modelData[0]

                    baselineOffset: paintText.baselineOffset
                    height: paintText.implicitHeight
                    objectName: "spacePaint_" + paintWord.modelData[0]
                    width: paintText.implicitWidth + 2 * Theme.spaceChipPadX

                    Accessible.checkable: true
                    Accessible.checked: paintWord.on
                    Accessible.name: qsTr("paint %1").arg(paintText.text)
                    Accessible.role: Accessible.RadioButton
                    Accessible.onPressAction: App.setSpacePaint(paintWord.modelData[0])

                    Rectangle {
                        anchors.fill: parent
                        color: paintWord.on ? Theme.on.selected.fill : "transparent"
                    }

                    Text {
                        id: paintText

                        color: paintWord.on ? Theme.on.selected.brightForeground :
                                              Theme.dimForeground
                        font.family: Theme.valueFamily
                        font.pixelSize: Theme.spaceLineSize
                        text: paintWord.modelData[1]
                        textFormat: Text.PlainText
                        x: Theme.spaceChipPadX
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor

                        onClicked: {
                            App.setSpacePaint(paintWord.modelData[0]);
                            root.table.forceActiveFocus();
                        }
                    }
                }
            }
        }

        Text {
            anchors.baseline: headWord.baseline
            color: Theme.dimForeground
            elide: Text.ElideRight
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            objectName: "spaceHeadLine"
            text: {
                const parts = [""];
                // The drives are read off the window's thread; until then, by folder.
                if (App.spaceDrivesReading)
                    parts.push(qsTr("reading drives…"));
                if (root.cursorName.length > 0)
                    parts.push(qsTr("the cursor on %1").arg(root.cursorName));
                return parts.length > 1 ? parts.join(" · ") : "";
            }
            textFormat: Text.PlainText
            width: Math.max(0, headLine.width - headWord.width - headSize.width - byRow.width
                            - paintLabel.width - paintRow.width - 5 * headLine.spacing)
        }
    }

    // The legend (board 69's `#legend`): the strip's six healths, and where thin ends (SB4).
    // In the health paint it says the scope's split (SB3): each health that holds bytes with
    // its share, "well seeded 42 % · thin 20 % · … · thin: under 10".
    Row {
        id: legendLine

        /// `[{word, share}]`: the six with no share, or the scope's split (share 0 to 1).
        readonly property var entries: root.healthPaint ? root.scopeHealth : root.healthWords.map(
                                                              word => ({
                                                                           "word": word,
                                                                           "share": -1
                                                                       }))
        /// The line's words, as it reads.
        readonly property string words: legendLine.entries.map(entry => entry.share < 0
                                                                 ? legendLine.wordOf(entry.word)
                                                                 : qsTr("%1 %2").arg(
                                                                       legendLine.wordOf(
                                                                           entry.word)).arg(
                                                                       root.shareText(
                                                                           entry.share))).concat(
                                            [legendThin.text]).join(" · ")

        function wordOf(word: string): string {
            return legendWords.wordOf(word);
        }

        objectName: "spaceLegend"
        spacing: Theme.spaceLineGap
        x: Theme.spaceInset
        y: headLine.y + headLine.height + Theme.spaceGap

        HealthStrip {
            id: legendWords

            visible: false
        }

        Repeater {
            id: legendEntries

            model: legendLine.entries

            Row {
                id: legendEntry

                required property var modelData

                objectName: "spaceLegend_" + legendEntry.modelData.word
                spacing: Theme.space(4)

                HealthStrip {
                    id: swatch

                    anchors.verticalCenter: parent.verticalCenter
                    health: ({
                                 [legendEntry.modelData.word]: {
                                     "count": 1,
                                     "bytes": 1
                                 }
                             })
                    height: Theme.spaceHealthHeight
                    width: Theme.spaceHealthSwatch
                }

                Text {
                    color: Theme.dimForeground
                    font.family: Theme.valueFamily
                    font.pixelSize: Theme.spaceLineSize
                    objectName: "spaceLegendWords"
                    text: legendEntry.modelData.share < 0 ? swatch.wordOf(legendEntry.modelData.word) :
                                                            qsTr("%1 %2").arg(swatch.wordOf(
                                                                                  legendEntry.modelData.word)).arg(
                                                                root.shareText(legendEntry.modelData.share))
                    textFormat: Text.PlainText

                    Accessible.name: text
                    Accessible.role: Accessible.StaticText
                }
            }
        }

        Text {
            id: legendThin

            color: Theme.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            objectName: "spaceLegendThin"
            text: qsTr("thin: under %1").arg(root.filtered.spaceThinBelow)
            textFormat: Text.PlainText
        }
    }

    // The cursor's folder, and "move this folder…" (board 51's second `.sh`).
    Item {
        id: folderLine

        // Room for the one group's strip (and by drive its line), whether it shows or not:
        // the map never moves.
        height: folderWords.implicitHeight + Theme.spaceTileGap + Theme.spaceHealthHeight
                + root.driveHead
        objectName: "spaceFolderLine"
        width: parent.width - 2 * Theme.spaceInset
        x: Theme.spaceInset
        y: legendLine.y + legendLine.height + Theme.spaceGap

        Text {
            id: folderWords

            color: Theme.dimForeground
            elide: Text.ElideMiddle
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            objectName: "spaceFolderWords"
            text: root.cursorFolder !== null ? qsTr("%1 · %2").arg(root.cursorFolder.title).arg(
                                                   root.cursorFolder.line) : ""
            textFormat: Text.PlainText
            width: Math.max(0, folderLine.width - moveFolder.width - Theme.spaceLineGap)
        }

        Text {
            id: moveFolder

            Accessible.name: moveFolder.text
            Accessible.role: Accessible.Button
            Accessible.onPressAction: root.moveFolderRequested(root.cursorFolder.key)
            anchors.right: parent.right
            color: Theme.accent
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            font.underline: moveFolderPointer.containsMouse
            objectName: "spaceMoveFolder"
            text: qsTr("move this folder…")
            textFormat: Text.PlainText
            visible: root.byFolder && root.cursorFolder !== null && root.cursorFolder.key.length > 0

            MouseArea {
                id: moveFolderPointer

                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                hoverEnabled: true

                onClicked: root.moveFolderRequested(root.cursorFolder.key)
            }
        }

        // One group has no frame (the line names it): its strip under the line (SB3).
        HealthStrip {
            id: oneStrip

            clickable: true
            health: root.cursorFolder !== null ? root.cursorFolder.health ?? ({}) : ({})
            height: Theme.spaceHealthHeight
            objectName: "spaceOneStrip"
            visible: root.layout.folders.length === 1
            width: parent.width
            y: folderWords.implicitHeight + Theme.spaceTileGap

            onPieceClicked: word => {
                if (root.cursorFolder !== null)
                    root.seedsRequested(root.groupedBy, root.cursorFolder.key, word);
            }
        }

        // By drive, the one drive's line under its strip (SB8).
        SpaceDriveLine {
            drive: root.cursorFolder !== null ? root.driveOf(root.cursorFolder.key,
                                                             App.spaceDrives) : null
            height: Theme.spaceDriveLineHeight
            objectName: "spaceOneDriveLine"
            visible: root.byDrive && root.layout.folders.length === 1
            width: parent.width
            y: oneStrip.y + oneStrip.height + Theme.spaceTileGap
        }
    }

    // The map: the folders' frames, then the blocks.
    Item {
        id: map

        height: Math.max(0, smallLine.y - Theme.spaceGap - map.y)
        objectName: "spaceMap"
        width: parent.width - 2 * Theme.spaceInset
        x: Theme.spaceInset
        y: folderLine.y + folderLine.height + Theme.spaceGap

        Accessible.name: qsTr("torrents by size")
        Accessible.role: Accessible.List

        Repeater {
            model: root.layout.folders

            Item {
                id: frame

                required property var modelData
                required property int index

                height: frame.modelData.h
                objectName: "spaceFolder_" + frame.index
                visible: frame.modelData.framed
                width: frame.modelData.w
                x: frame.modelData.x
                y: frame.modelData.y

                Rectangle {
                    anchors.fill: parent
                    anchors.topMargin: frame.modelData.head
                    border.color: Theme.hairColor
                    border.width: Theme.hairWidth
                    color: "transparent"
                }

                // Its words over its blocks, then its health strip (SB3); a click on the words
                // goes to its place in the rail (SB6).
                Row {
                    id: label

                    // A narrow group's words stop at its frame, as one elided line did.
                    clip: true
                    height: Theme.spaceFolderHead
                    objectName: "spaceFolderLabel"
                    spacing: Theme.space(4)
                    visible: frame.modelData.head > 0
                    width: parent.width

                    Accessible.name: labelTitle.text + (frame.modelData.private ? " "
                                                                                  + labelPrivate.text :
                                                                                  "") + " "
                                     + labelSize.text
                    Accessible.role: Accessible.Button
                    Accessible.onPressAction: root.placeRequested(root.groupedBy, frame.modelData.key)

                    Text {
                        id: labelTitle

                        color: Theme.dimForeground
                        elide: Text.ElideMiddle
                        font.family: Theme.valueFamily
                        font.letterSpacing: Theme.spaceFolderLabelTracking
                        font.pixelSize: Theme.spaceFolderLabelSize
                        height: parent.height
                        objectName: "spaceFolderTitle"
                        text: frame.modelData.title
                        textFormat: Text.PlainText
                        verticalAlignment: Text.AlignVCenter
                        width: Math.min(implicitWidth, Math.max(0, label.width
                                                                - labelSize.implicitWidth - (
                                                                    labelPrivate.visible
                                                                    ? labelPrivate.implicitWidth
                                                                      + label.spacing : 0)
                                                                - label.spacing))
                    }

                    // C58 SB9: every torrent on this tracker is private.
                    Text {
                        id: labelPrivate

                        color: Theme.magenta
                        font.family: Theme.valueFamily
                        font.letterSpacing: Theme.spaceFolderLabelTracking
                        font.pixelSize: Theme.spaceFolderLabelSize
                        height: parent.height
                        objectName: "spaceFolderPrivate"
                        text: qsTr("private")
                        textFormat: Text.PlainText
                        verticalAlignment: Text.AlignVCenter
                        visible: frame.modelData.private
                    }

                    Text {
                        id: labelSize

                        color: Theme.dimForeground
                        font.family: Theme.valueFamily
                        font.letterSpacing: Theme.spaceFolderLabelTracking
                        font.pixelSize: Theme.spaceFolderLabelSize
                        height: parent.height
                        text: qsTr("· %1").arg(App.sizeText(frame.modelData.bytes))
                        textFormat: Text.PlainText
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                MouseArea {
                    cursorShape: Qt.PointingHandCursor
                    height: Theme.spaceFolderHead
                    objectName: "spaceFolderName"
                    visible: label.visible
                    width: parent.width

                    onClicked: {
                        root.table.forceActiveFocus();
                        root.placeRequested(root.groupedBy, frame.modelData.key);
                    }
                }

                HealthStrip {
                    clickable: true
                    health: frame.modelData.health
                    height: Theme.spaceHealthHeight
                    objectName: "spaceFolderStrip"

                    onPieceClicked: word => root.seedsRequested(root.groupedBy, frame.modelData.key, word)
                    visible: label.visible
                    width: parent.width - 2 * Theme.spaceTileGap
                    x: Theme.spaceTileGap
                    y: Theme.spaceFolderHead
                }

                // By drive, the drive's line under its strip (SB8).
                SpaceDriveLine {
                    drive: root.driveOf(frame.modelData.key, App.spaceDrives)
                    height: Theme.spaceDriveLineHeight
                    visible: label.visible && root.byDrive
                    width: parent.width - 2 * Theme.spaceTileGap
                    x: Theme.spaceTileGap
                    y: Theme.spaceFolderHead + Theme.spaceHealthHeight + Theme.spaceTileGap
                }
            }
        }

        Repeater {
            model: tileModel

            SpaceTile {
                required property real tileX
                required property real tileY
                required property real tileW
                required property real tileH

                healthPaint: root.healthPaint
                height: tileH
                revision: root.revision
                table: root.table
                width: tileW
                x: tileX
                y: tileY
            }
        }
    }

    // Under 1 % (`.small`): the label, the chips that fit, "… n more". Which chips fit is
    // measured here in one pass, and only those are made (#309): a chip deciding for itself
    // from its place in the row looped through every one of thousands.
    Item {
        id: smallLine

        /// How many of the gathered chips the line has room for.
        readonly property int fitted: root.fitChips(root.gathered.chips, smallLine.width - chips.x)
        /// How many chips the line has no room for.
        readonly property int hidden: root.gathered.chips.length - smallLine.fitted

        height: root.gathered.chips.length > 0 ? chips.height : 0
        objectName: "spaceSmall"
        visible: root.gathered.chips.length > 0
        width: parent.width - 2 * Theme.spaceInset
        x: Theme.spaceInset
        y: root.height - Math.max(root.reserve, Theme.spaceInsetBottom) - smallLine.height

        FontMetrics {
            id: chipMetrics

            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
        }

        Text {
            id: smallLabel

            anchors.verticalCenter: chips.verticalCenter
            color: Theme.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            objectName: "spaceSmallLabel"
            text: qsTr("under 1 %:")
            textFormat: Text.PlainText
        }

        Row {
            id: chips

            spacing: Theme.spaceChipGap
            x: smallLabel.width + Theme.spaceChipGap

            Repeater {
                id: chipRepeater

                model: root.gathered.chips.slice(0, smallLine.fitted).map(chip => ({
                    "first": chip.first,
                    "count": chip.count,
                    "folder": chip.folder,
                    "text": root.chipText(chip)
                }))

                SpaceChip {
                    required property var modelData

                    count: modelData.count
                    first: modelData.first
                    folder: modelData.folder
                    revision: root.revision
                    table: root.table
                    text: modelData.text
                }
            }
        }

        Text {
            id: moreWords

            anchors.verticalCenter: chips.verticalCenter
            color: Theme.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.spaceLineSize
            objectName: "spaceMore"
            text: qsTr("… %1 more").arg(smallLine.hidden)
            textFormat: Text.PlainText
            visible: smallLine.hidden > 0
            x: chips.x + chips.width + Theme.spaceChipGap + Theme.spaceChipPadX
        }
    }
}
