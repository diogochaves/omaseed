import QtQuick
import Omaseed
import Omaseed.Kit

// Space by drive: a drive's second line, under its name and health strip (board 69 `.db`,
// DECISIONS C58 SB8): a bar of its torrents · not torrents · free (Kit/DriveBar), then "5.6 TB
// torrents · 0.9 TB not torrents · 1.4 TB free of 8 TB", from SpaceDrives' reading
// (`App.spaceDrives`, C52 S2's sums). A drive omaseed can't see (the group `elsewhere`, or one
// no reading has) says so, with no bar.
Item {
    id: root

    /// The drive's entry in `App.spaceDrives` (`{root, total, free, torrentBytes, notTorrents}`),
    /// or null: omaseed can't see it.
    property var drive: null

    readonly property bool seen: root.drive !== null && root.drive !== undefined
                                 && Number(root.drive.total) > 0
    /// The words, as drawn.
    readonly property string words: root.seen ? qsTr("%1 torrents · %2 not torrents · %3 free of %4").arg(
                                                    App.sizeText(root.drive.torrentBytes)).arg(
                                                    App.sizeText(root.drive.notTorrents)).arg(
                                                    App.sizeText(root.drive.free)).arg(App.sizeText(
                                                                                           root.drive.total)) :
                                                qsTr("omaseed can't see this drive")

    implicitHeight: Theme.spaceDriveLineHeight
    objectName: "spaceDriveLine"

    Accessible.name: root.words
    Accessible.role: Accessible.StaticText

    DriveBar {
        id: bar

        anchors.verticalCenter: parent.verticalCenter
        height: Theme.spaceDriveBarHeight
        notTorrents: root.seen ? Number(root.drive.notTorrents) : 0
        objectName: "spaceDriveBar"
        torrents: root.seen ? Number(root.drive.torrentBytes) : 0
        total: root.seen ? Number(root.drive.total) : 0
        visible: root.seen
        width: Math.round(root.width * Theme.spaceDriveBarShare)
    }

    Text {
        anchors.left: bar.visible ? bar.right : parent.left
        anchors.leftMargin: bar.visible ? Theme.space(8) : 0
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.dimForeground
        elide: Text.ElideRight
        font.family: Theme.valueFamily
        font.pixelSize: Theme.spaceFolderLabelSize
        objectName: "spaceDriveWords"
        text: root.words
        textFormat: Text.PlainText
    }
}
