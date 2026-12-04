pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Omaseed.Kit

// The card over the status line's drive word (board 71 `.pop`, DECISIONS C60 BZ5, BZ6): the
// saturated hard disk by its folder and how busy, a meter, what competes there counted, the
// queue in the engine's words, the way out in one line, the two links, and the figures in a
// dim line. It changes nothing on the server (BZ6): "queue settings" and "show the N" are the
// caller's, through the signals.
//
// Properties only: StatusLine feeds it `App.slowDrive`'s fields and the engine's name.
//
// Hand-formatted: qmlformat de-indents everything after a typed function (KIT-19).
Item {
    id: root

    /// The drive by its folder: the save path's mount point as this machine sees it (BZ5).
    property string folder: ""
    /// Busy over the last 30 s, in %.
    property int busy: 0
    /// What competes there (BZ5): torrents downloading (queued too), checking (and the size
    /// being read, in words), moving to or from it (omaseed's moves and the engine's), uploading.
    property int downloading: 0
    property int checking: 0
    property string checkingSize: ""
    property int moving: 0
    property int uploading: 0
    /// "qBittorrent", "Transmission" or "Deluge": a check's word is the engine's (C25).
    property string engine: ""
    /// The queue's state in the engine's words; "" when it isn't known.
    property string queueWords: ""
    /// The way out in one line (or "something else on this machine is busy there").
    property string wayOut: ""
    /// The dim line's figures: "214 writes/s · 3.4 MB/s".
    property string figures: ""
    /// BZ5: omaseed's torrents write little of what the drive does; the queue is no way out.
    property bool somethingElse: false
    /// The whole reason in one sentence, for a screen reader.
    property string sentence: ""
    /// "show the N": the drive's downloading torrents; none, no link.
    property int showCount: 0

    /// The pointer is over the card (the status line keeps it open while it is).
    readonly property bool hovered: cardHover.hovered

    /// The parts the tests read.
    readonly property alias queueLink: queueLink
    readonly property alias showLink: showLink

    signal queueSettingsClicked
    signal showClicked

    /// The rows of what competes: `[left, right]`, as board 71's `.comp` draws them.
    readonly property var rows: {
        const out = [];
        if (root.downloading > 0)
            // C54 QD5's 15: more than that at once is what the queue would stop.
            out.push([root.downloading > 15 ? qsTr("%n downloading at once", "", root.downloading)
                                            : qsTr("%n downloading", "", root.downloading),
                      qsTr("on this drive")]);
        if (root.checking > 0) {
            const words = root.engine === "Transmission" ? qsTr("%n verifying", "", root.checking)
                        : root.engine === "Deluge" ? qsTr("%n checking", "", root.checking)
                                                   : qsTr("%n rechecking", "", root.checking);
            out.push([words, root.checkingSize.length > 0 ? qsTr("%1 to read").arg(root.checkingSize) : ""]);
        }
        if (root.moving > 0)
            out.push([qsTr("%n moving to or from it", "", root.moving), ""]);
        if (root.uploading > 0)
            out.push([qsTr("%n uploading", "", root.uploading), qsTr("seeding")]);
        return out;
    }

    Accessible.description: root.sentence
    Accessible.name: qsTr("%1 is %2 % busy").arg(root.folder).arg(root.busy)
    Accessible.role: Accessible.Grouping
    implicitHeight: column.implicitHeight + 2 * root.padY
    implicitWidth: Theme.space(470)
    objectName: "driveCard"

    readonly property int padX: Theme.space(14)
    readonly property int padY: Theme.space(12)

    HoverHandler {
        id: cardHover
    }

    // Board 71 `.pop`: the panel's ground, its edge in the warning's colour (Omarchy's rule
    // down the leading edge, Console's whole edge).
    Plate {
        anchors.fill: parent
        fill: Qt.rgba(Theme.background.r, Theme.background.g, Theme.background.b, 1)
        key: true
        objectName: "driveCardPlate"
        rule: Theme.yellow
    }

    ColumnLayout {
        id: column

        anchors.fill: parent
        anchors.leftMargin: root.padX
        anchors.rightMargin: root.padX
        anchors.topMargin: root.padY
        anchors.bottomMargin: root.padY
        spacing: Theme.space(8)

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space(10)

            Text {
                Accessible.ignored: true
                Layout.fillWidth: true
                color: Theme.yellow
                elide: Text.ElideMiddle
                font.family: Theme.valueFamily
                font.pixelSize: Theme.font.body
                font.weight: Font.DemiBold
                objectName: "driveCardHead"
                text: qsTr("%1 is %2 % busy").arg(root.folder).arg(root.busy)
            }

            Text {
                Accessible.ignored: true
                color: Theme.dimForeground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.font.caption
                text: qsTr("a hard disk")
            }
        }

        Meter {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.space(4)
            color: Theme.yellow
            objectName: "driveCardMeter"
            value: Math.max(0, Math.min(1, root.busy / 100))
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.space(2)

            Repeater {
                model: root.rows

                RowLayout {
                    id: compRow

                    required property var modelData

                    Layout.fillWidth: true
                    spacing: Theme.space(10)

                    Text {
                        Accessible.ignored: true
                        Layout.fillWidth: true
                        color: Theme.foreground
                        elide: Text.ElideRight
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.font.small
                        objectName: "driveCardCount"
                        text: compRow.modelData[0]
                    }

                    Text {
                        Accessible.ignored: true
                        color: Theme.dimForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.font.small
                        text: compRow.modelData[1]
                        visible: text.length > 0
                    }
                }
            }

            Text {
                Accessible.ignored: true
                Layout.fillWidth: true
                color: Theme.yellow
                font.family: Theme.fontFamily
                font.pixelSize: Theme.font.small
                objectName: "driveCardQueue"
                text: root.queueWords
                visible: root.queueWords.length > 0
                wrapMode: Text.WordWrap
            }
        }

        // Board 71 `.way`: the way out, a hairline above it.
        Hairline {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.hairWidth
            visible: root.wayOut.length > 0
        }

        Text {
            Accessible.ignored: true
            Layout.fillWidth: true
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.font.small
            objectName: "driveCardWay"
            text: root.wayOut
            visible: root.wayOut.length > 0
            wrapMode: Text.WordWrap
        }

        Flow {
            Layout.fillWidth: true
            spacing: Theme.space(14)
            // From the links' own conditions: their `visible` reads false while the card is hidden.
            visible: !root.somethingElse || root.showCount > 0

            CardLink {
                id: queueLink

                objectName: "driveCardQueueSettings"
                // BZ5: when something else is the load, the queue is no way out.
                visible: !root.somethingElse
                words: qsTr("queue settings")

                onClicked: root.queueSettingsClicked()
            }

            CardLink {
                id: showLink

                objectName: "driveCardShow"
                visible: root.showCount > 0
                words: qsTr("show the %n", "", root.showCount)

                onClicked: root.showClicked()
            }
        }

        Text {
            Accessible.ignored: true
            Layout.fillWidth: true
            color: Theme.dimForeground
            elide: Text.ElideRight
            font.family: Theme.valueFamily
            font.pixelSize: Theme.font.caption
            objectName: "driveCardFigures"
            text: root.figures.length > 0 ? qsTr("%1 · read every 5 s").arg(root.figures) : ""
            visible: root.figures.length > 0
        }
    }

    // Board 71 `.lk`: an accent link with its " ›".
    component CardLink: Text {
        id: link

        property string words: ""

        signal clicked

        Accessible.name: link.words
        Accessible.role: Accessible.Link
        Accessible.onPressAction: link.clicked()
        color: linkMouse.containsMouse ? Theme.brightForeground : Theme.accent
        font.family: Theme.fontFamily
        font.pixelSize: Theme.font.small
        text: link.words + " " + Glyphs.chevronRight

        MouseArea {
            id: linkMouse

            anchors.fill: parent
            anchors.margins: -Theme.space(3)
            cursorShape: Qt.PointingHandCursor
            hoverEnabled: true

            onClicked: link.clicked()
        }
    }
}
