pragma ComponentBehavior: Bound
import QtQuick
import Omaseed.Kit

// docs/28 G1–S5 (#54): why the torrent is in error, at the top of the General tab. The Kit
// Banner's language on several lines: a 1 px rule in the kind's colour (red for an error,
// yellow for missing files, as the Status row), the kind glyph, a headline in the bright
// foreground, qBittorrent's own words under it, the folder, when the log said so, and the
// actions that fit the cause as clickable key hints. `problem` is TorrentProblem::toMap().
//
// docs/44 D13 (#121): a stuck move (`problem.stuckMove`) is red in the same place, with
// "show both folders", "c recheck" (DECISIONS C28, #158: once there is room, a recheck moves
// it) and "set location…", and its partial copies named when they are seen.
//
// docs/32 F1–F3 (#55): the same block for a move, rename or part file that failed while the
// torrent kept working (`problem` is then TorrentFailure::toMap(), which has a `kind`): always
// yellow with "!", since nothing is broken, its own actions, and `x dismiss` last.
//
// DECISIONS C61 FT5 (board 72 §4, #330's B2): a copy already there that checked short
// (`problem.kind` "copy", MoveController::copyShortBlock()) is red in the failure's place: the
// percentage, where the torrent is now, both copies kept; "download the rest there", "show both
// folders" and `x dismiss`. No log line: omaseed's own reading says it.
//
// DECISIONS C25 K24 (board 47 §F): on an engine with no log (`problem.engine`, Transmission)
// the block is read from the torrent's own text, in the engine's words: no log link, "copy
// Transmission's words", and a dim line on what the engine did ("Transmission stopped it ·
// retry starts it again"); a move it stopped the torrent on offers "start it here".
Rectangle {
    id: root

    property var problem: ({})
    /// docs/44 D13: a stuck move's partial copies, named where omaseed can see the destination
    /// (`App.stuckMoveCopies`); "" keeps the problem's own "may be left".
    property string partialText: ""
    /// "1.2 GB free" under the folder when the disk is full; empty leaves it out.
    property string freeText: ""
    /// The server can add a torrent again (EngineFeatures::addAgain, qBittorrent's): without
    /// it the "addAgain" action isn't offered (C14 E4).
    property bool canAddAgain: true

    /// One of the problem's actions: "location", "start", "recheck", "rename"; or "copy". A
    /// failure's: "location", "folder", "rename", "copy", "dismiss". Either's "log": its lines
    /// in the log (docs/32 D13).
    signal actionTriggered(string action)

    readonly property bool found: root.problem.found === true
    /// K24: the engine whose own words these are; "" for qBittorrent's log.
    readonly property string engine: root.problem.engine || ""
    /// docs/32: a failure rather than an error.
    readonly property bool failure: (root.problem.kind || "").length > 0
    readonly property bool missingFiles: root.problem.missingFiles === true
    /// docs/44 D13 (#121): finished, but its files never left the incomplete folder. Red, in
    /// board 28's place, on a torrent that still seeds.
    readonly property bool stuckMove: root.problem.stuckMove === true
    /// DECISIONS C61 FT5: a copy there that checked short; red, though the torrent works.
    readonly property bool copyShort: root.problem.kind === "copy"
    /// docs/DECISIONS.md C30 F1: the block's words on its own 4 % fill, or on the panel where
    /// the skin plates the blocks.
    readonly property Ink ink: Ink {
        animated: false
        ground: Theme.platedBlocks ? Theme.on.panel : Theme.on.idle
    }
    readonly property color kindColor: !root.copyShort && (root.missingFiles || root.failure)
                                       ? root.ink.yellow : root.ink.red
    readonly property var hints: {
        const keys = {
            // docs/44 M1: board 43's sheet.
            "location": ["m", root.stuckMove ? qsTr("set location…") : qsTr("move…")],
            "bothFolders": ["", qsTr("show both folders")],
            // C61 FT5: point it at the copy there again and let it fill; the source stays.
            "copyRest": ["", qsTr("download the rest there")],
            // DECISIONS C20 (#107): `p` stops an errored torrent; "retry" has a key of its own.
            "start": ["e", qsTr("retry")],
            // C25 K24: a move the engine stopped it on; started, it seeds where it is.
            "startHere": ["e", qsTr("start it here")],
            "recheck": ["c", qsTr("recheck")],
            "rename": ["2", qsTr("rename in Files")],
            "folder": ["o", qsTr("open folder")],
            // Board 44 §2 (C17 D3): libtorrent's hybrid error; only adding it again clears it.
            "addAgain": ["", qsTr("add it again…")],
            // #108: advice, not an action: the app can't check a disk, so no key, no click.
            "checkDisk": ["", qsTr("check the disk first")]
        };
        const list = [];
        for (const action of root.problem.actions || []) {
            const entry = keys[action];
            if (action === "addAgain" && !root.canAddAgain)
                continue;
            if (entry)
                list.push({
                              "key": entry[0],
                              "label": entry[1],
                              "action": action,
                              "clickable": action !== "checkDisk"
                          });
        }
        if (root.found)
            list.push({
                          "key": "",
                          "label": root.engine.length > 0 ? qsTr("copy %1's words").arg(root.engine)
                                                          : qsTr("copy the line"),
                          "action": "copy",
                          "clickable": true
                      });
        // docs/32 D13 (F1, L2): the log face, narrowed to this torrent's lines. C25 K24: none
        // where the words are the torrent's own.
        if ((root.found || root.failure) && root.engine.length === 0 && !root.copyShort)
            list.push({
                          "key": "",
                          "label": qsTr("its lines in the log"),
                          "action": "log",
                          "clickable": true
                      });
        // D3, D4: the last, and kept when the pane is too narrow for every hint.
        if (root.failure)
            list.push({
                          "key": "x",
                          "label": qsTr("dismiss"),
                          "action": "dismiss",
                          "clickable": true,
                          "keep": true
                      });
        return list;
    }
    readonly property string metaText: {
        // C25 K24: when omaseed saw it, and what the engine did.
        if (root.engine.length > 0)
            return [root.problem.loggedAtText, root.problem.note].filter(part => part && part.length > 0).join(" · ");
        // docs/44 D13: no line, no guess why; the log's limits are not the point here.
        if (!root.found && root.stuckMove)
            return "";
        // C61 FT5: omaseed's own reading, when it read it.
        if (root.copyShort)
            return root.problem.loggedAtText || "";
        if (!root.found)
            return qsTr(
                        "Its log starts at its last restart and keeps 20 000 lines. Trying again usually logs the reason again.");
        const parts = [qsTr("qBittorrent's log"), root.problem.loggedAtText];
        if (root.problem.count > 1)
            parts.push(qsTr("%n times", "", root.problem.count));
        if (root.problem.ambiguous === true)
            parts.push(qsTr("may be about the other torrent named this"));
        return parts.filter(part => part && part.length > 0).join(" · ");
    }
    readonly property string folderText: {
        const folder = root.problem.folder || "";
        if (folder.length === 0)
            return "";
        return root.freeText.length > 0 ? folder + " · " + root.freeText : folder;
    }

    // #79: the block is an alert named by its headline; its lines are text under it, and the
    // kind's glyph stays out.
    Accessible.name: root.problem.headline || ""
    Accessible.role: Accessible.AlertMessage
    color: Theme.platedBlocks ? "transparent" : root.ink.fill
    implicitHeight: column.implicitHeight + Theme.space(12)
    objectName: "errorBlock"

    // Its plate, where the skin stands blocks on one (board 46 `.blk.pn`): the panel tinted by
    // the kind's colour, edged in it all round.
    Plate {
        anchors.fill: parent
        edgeColor: root.kindColor
        edgeWidth: Theme.hairWidth
        fill: Qt.tint(Theme.on.panel.fill, Qt.alpha(root.kindColor, Theme.blockTint))
        objectName: "errorBlockPlate"
        visible: Theme.platedBlocks
    }

    Rectangle {
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.top: parent.top
        color: root.kindColor
        visible: !Theme.platedBlocks
        width: 1
    }

    Text {
        id: glyph

        anchors.left: parent.left
        anchors.leftMargin: Theme.space(12)
        anchors.top: column.top
        color: root.kindColor
        font.family: Theme.valueFamily
        font.pixelSize: Theme.font.body
        text: !root.copyShort && (root.missingFiles || root.failure) ? Glyphs.statusErrored : Glyphs.close
    }

    Column {
        id: column

        anchors.left: glyph.right
        anchors.leftMargin: Theme.space(8)
        anchors.right: parent.right
        anchors.rightMargin: Theme.space(12)
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.space(3)

        Text {
            color: root.ink.brightForeground
            // Board 46 `.blk b`: the label family, the name's tracking.
            font.family: Theme.labelFamily
            font.letterSpacing: Theme.font.body * Theme.nameTrack
            font.pixelSize: Theme.font.body
            font.weight: Font.Medium
            objectName: "errorHeadline"
            text: root.problem.headline || ""
            textFormat: Text.PlainText
            width: parent.width
            wrapMode: Text.Wrap
        }

        Text {
            Accessible.name: text
            Accessible.role: Accessible.StaticText
            color: root.ink.foreground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.font.small
            objectName: "errorDetail"
            text: root.problem.detail || ""
            textFormat: Text.PlainText
            visible: text.length > 0
            width: parent.width
            // C25 K24: an engine's own words are a sentence, broken between words; libtorrent's
            // short reason with its path anywhere.
            wrapMode: root.engine.length > 0 ? Text.WrapAtWordBoundaryOrAnywhere : Text.WrapAnywhere
        }

        // #108: what the cause may mean, when the words alone don't say ("may be damaged").
        Text {
            Accessible.name: text
            Accessible.role: Accessible.StaticText
            color: root.ink.foreground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.font.small
            objectName: "errorAdvice"
            text: root.partialText.length > 0 ? root.partialText : root.problem.advice || ""
            textFormat: Text.PlainText
            visible: text.length > 0
            width: parent.width
            wrapMode: Text.Wrap
        }

        Text {
            Accessible.name: text
            Accessible.role: Accessible.StaticText
            color: root.ink.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.font.small
            objectName: "errorFolder"
            text: root.folderText
            textFormat: Text.PlainText
            visible: text.length > 0
            width: parent.width
            wrapMode: Text.WrapAnywhere
        }

        Text {
            Accessible.name: text
            Accessible.role: Accessible.StaticText
            color: root.ink.dimForeground
            font.family: Theme.valueFamily
            font.pixelSize: Theme.font.small
            objectName: "errorMeta"
            text: root.metaText
            textFormat: Text.PlainText
            visible: text.length > 0
            width: parent.width
            wrapMode: Text.Wrap
        }

        // A little more room above the actions than between the lines.
        Item {
            height: Theme.space(2)
            width: 1
        }

        KeyHints {
            id: actions

            ink: root.ink
            model: root.hints
            objectName: "errorActions"
            size: "small"
            width: parent.width

            onHintClicked: (index, hint) => root.actionTriggered(hint.action)
        }

        // What the first line had no room for, on a second: in the pane's default width the
        // keyless "copy the line" and "its lines in the log" (docs/32 D13) would otherwise be
        // dropped, and the log link has no key to stand in for it.
        KeyHints {
            ink: root.ink
            model: root.hints.filter((hint, index) => actions._shown[index] !== true)
            objectName: "errorActionsMore"
            size: "small"
            visible: actions.shownCount < root.hints.length
            width: parent.width

            onHintClicked: (index, hint) => root.actionTriggered(hint.action)
        }
    }
}
