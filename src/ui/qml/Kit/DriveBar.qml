import QtQuick
import Omaseed.Kit

// A drive in one bar (board 69 `.db .bar`, DECISIONS C58 SB8): its torrents, then what no
// torrent owns, from the left, each as wide as its share of the drive's `total`; the rest of the
// bar, the free room, is the hover fill's plain ground. Torrents in the bright foreground, not
// torrents in the dim one. It draws nothing else; the caller sizes it
// (`Theme.spaceDriveBarHeight` tall).
Item {
    id: root

    /// The drive's size, its torrents' bytes on it and what no torrent owns (C52 S2), in bytes.
    property real total: 0
    property real torrents: 0
    property real notTorrents: 0

    /// Each share of the bar, held to 0..1 and to what is left of it.
    readonly property real torrentsShare: root.total > 0 ? Math.max(0, Math.min(1, root.torrents
                                                                                 / root.total)) :
                                                           0
    readonly property real notTorrentsShare: root.total > 0 ? Math.max(0, Math.min(1
                                                                                  - root.torrentsShare,
                                                                                  root.notTorrents
                                                                                  / root.total)) :
                                                              0

    implicitHeight: Theme.spaceDriveBarHeight

    Rectangle {
        anchors.fill: parent
        color: Theme.fill(Theme.fillHover)
        objectName: "driveBarFree"
    }

    Rectangle {
        color: Theme.brightForeground
        height: parent.height
        objectName: "driveBarTorrents"
        width: root.width * root.torrentsShare
    }

    Rectangle {
        color: Theme.dimForeground
        height: parent.height
        objectName: "driveBarNotTorrents"
        width: root.width * root.notTorrentsShare
        x: root.width * root.torrentsShare
    }
}
