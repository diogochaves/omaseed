import QtQuick
import QtQuick.Layouts
import Omaseed.Kit

// The program check's line (board 68 §5, DECISIONS C57 AX3–AX5): between a file pane's toolbar
// and its tree, when a video's or an album's torrent carries a program. One yellow line on the
// warning tint, "A video with a program inside: Codec/codec_pack.exe, 1.4 MB. skip it", over a
// dim one that says why; once every program is skipped, "Skipped codec_pack.exe. undo" in green
// over "It won't download, so this torrent won't seed whole." The words are ProgramCheck's
// (`check`, TorrentFilesModel::programCheck); the line only draws them. Skip it and undo are the
// programs chip's box: the owner sends them (the add window's toggleKindWanted, details'
// toggleFilesWanted). Nothing is unticked here (AX4).
//
// Hand-formatted (qmlformat rewrites typed function bodies).
//
//     FilesProgramLine {
//         check: App.addFiles.tree.programCheck
//         onSkipRequested: App.addFiles.toggleKindWanted("programs")
//         onUndoRequested: App.addFiles.toggleKindWanted("programs")
//     }
Rectangle {
    id: root

    /// ProgramCheck::Result::toMap: `speaks`, `headline`, `detail`, `action`, `skipped`,
    /// `skippedLine`, `skippedDetail`, `undo`.
    property var check: ({})

    /// "skip it" / "skip them": skip every program.
    signal skipRequested
    /// "undo": tick the programs back.
    signal undoRequested

    readonly property bool speaks: root.check !== null && root.check !== undefined
                                   && root.check.speaks === true
    readonly property bool skipped: root.speaks && root.check.skipped === true
    /// The first line's words and its link.
    readonly property string lineText: root.speaks ? (root.skipped ? root.check.skippedLine || ""
                                                                   : root.check.headline || "") : ""
    readonly property string linkText: root.speaks ? (root.skipped ? root.check.undo || ""
                                                                   : root.check.action || "") : ""
    readonly property string detailText: root.speaks ? (root.skipped ? root.check.skippedDetail || ""
                                                                     : root.check.detail || "") : ""
    /// The line's own colour: yellow while a program is ticked, green once skipped.
    readonly property color tone: root.skipped ? Theme.green : Theme.on.warning.yellow

    /// The link, as a click on it (tests and the accessible press take this way).
    function activateLink(): void {
        if (!root.speaks)
            return;
        if (root.skipped)
            root.undoRequested();
        else
            root.skipRequested();
    }

    function _escaped(text: string): string {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }

    // The warning band's 8 % (C30 F5); skipped, the same 8 % of green.
    color: root.skipped ? Qt.alpha(Theme.green, Theme.warningTintAlpha) : Theme.on.warning.fill
    implicitHeight: column.implicitHeight + 2 * Theme.space(6)
    implicitWidth: Theme.space(400)
    objectName: "filesProgramLine"
    visible: root.speaks

    ColumnLayout {
        id: column

        anchors.left: parent.left
        anchors.leftMargin: Theme.space(10)
        anchors.right: parent.right
        anchors.rightMargin: Theme.space(10)
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.space(1)

        // The words, then the link drawn inline at their end (a no-break space keeps "skip it"
        // whole on one line). The link's own item sits over it: a button a screen reader and a
        // walk find by name, and the click.
        Label {
            id: headline

            /// Where the last line ends, from the layout: the link is its tail.
            property rect lastLine: Qt.rect(0, 0, 0, 0)

            Accessible.name: root.lineText
            Accessible.role: Accessible.StaticText
            Layout.fillWidth: true
            color: root.tone
            objectName: "filesProgramHeadline"
            size: "caption"
            text: root._escaped(root.lineText) + " <font color='%1'>%2</font>".arg(
                      root.skipped ? Theme.accent : Theme.on.warning.accent).arg(
                      root._escaped(root.linkText).replace(/ /g, "&nbsp;"))
            textFormat: Text.StyledText
            wrapMode: Text.Wrap

            onLineLaidOut: line => {
                if (line.isLast)
                    headline.lastLine = Qt.rect(line.x, line.y, line.implicitWidth, line.height);
            }

            TextMetrics {
                id: linkMetrics

                font: headline.font
                text: root.linkText
            }

            Item {
                id: link

                Accessible.name: root.linkText
                Accessible.role: Accessible.Button
                Accessible.onPressAction: root.activateLink()
                height: headline.lastLine.height
                objectName: "filesProgramLink"
                width: Math.ceil(linkMetrics.advanceWidth)
                x: headline.lastLine.x + headline.lastLine.width - link.width
                y: headline.lastLine.y

                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -Theme.space(2)
                    cursorShape: Qt.PointingHandCursor

                    onClicked: root.activateLink()
                }
            }
        }

        Label {
            Accessible.name: text
            Accessible.role: Accessible.StaticText
            Layout.fillWidth: true
            color: root.skipped ? Theme.dimForeground : Theme.on.warning.dimForeground
            objectName: "filesProgramDetail"
            size: "caption"
            text: root.detailText
            visible: text.length > 0
            wrapMode: Text.Wrap
        }
    }
}
