pragma ComponentBehavior: Bound
import QtQuick
import Omaseed.Kit

// A group's swarm health in one strip (board 69 `.hs`, DECISIONS C58 SB3, SB5): a piece per
// health that holds bytes, as wide as its bytes, in core/SpaceSums' order, 1 px apart. Well
// seeded green, thin yellow, alone red, no count red at the selected fill under red stripes,
// unknown the plain hover fill, incomplete the downloading blue. `health` is the group's split
// as TorrentFilterModel gives it: `{wellSeeded: {count, bytes}, thin: …}`. It draws nothing
// else; the caller sizes it (`Theme.spaceHealthHeight` tall). With `clickable` (C58 SB7) a
// piece is a button: its click emits `pieceClicked` with its health.
Item {
    id: root

    /// C58 SB7: each piece takes a click, a pointing hand over it.
    property bool clickable: false
    /// A piece clicked, by its health ("alone").
    signal pieceClicked(string word)

    /// The split, `{word: {count, bytes}}`; a word missing or at 0 bytes gets no piece.
    property var health: ({})

    /// The six healths in their order (core/SpaceSums::healths()).
    readonly property var words: ["wellSeeded", "thin", "alone", "notCounted", "unknown",
        "incomplete"]
    /// The pieces drawn, `[{word, bytes, count}]`, in order.
    readonly property var pieces: {
        const out = [];
        for (const word of root.words) {
            const slot = root.health !== null && root.health !== undefined ? root.health[word] :
                                                                             undefined;
            const bytes = slot !== undefined ? Math.max(0, Number(slot.bytes ?? 0)) : 0;
            if (bytes > 0)
                out.push({
                             "word": word,
                             "bytes": bytes,
                             "count": Number(slot.count ?? 0)
                         });
        }
        return out;
    }
    readonly property real total: root.pieces.reduce((sum, piece) => sum + piece.bytes, 0)

    /// A health's colour on the window's ground.
    function colorOf(word: string): color {
        switch (word) {
        case "wellSeeded":
            return Theme.green;
        case "thin":
            return Theme.yellow;
        case "alone":
            return Theme.red;
        case "notCounted":
            return Qt.alpha(Theme.red, Theme.fillSelected);
        case "incomplete":
            return Theme.stateDownloading;
        default:
            return Theme.fill(Theme.fillHover);
        }
    }

    /// A health in the legend's words.
    function wordOf(word: string): string {
        switch (word) {
        case "wellSeeded":
            return qsTr("well seeded");
        case "thin":
            return qsTr("thin");
        case "alone":
            return qsTr("alone");
        case "notCounted":
            return qsTr("no count");
        case "unknown":
            return qsTr("unknown");
        default:
            return qsTr("incomplete");
        }
    }

    implicitHeight: Theme.spaceHealthHeight

    Accessible.name: root.pieces.map(piece => qsTr("%1 %2 %").arg(root.wordOf(piece.word)).arg(
                                                  Math.round(100 * piece.bytes / Math.max(1,
                                                                                          root.total)))).join(
                         " · ")
    Accessible.role: Accessible.Graphic

    Row {
        id: row

        /// The room the pieces share, the gaps taken out.
        readonly property real room: Math.max(0, root.width - Math.max(0, root.pieces.length - 1)
                                              * Theme.spaceHealthGap)

        height: parent.height
        spacing: Theme.spaceHealthGap

        Repeater {
            model: root.pieces

            Rectangle {
                id: piece

                required property var modelData

                color: root.colorOf(piece.modelData.word)
                height: row.height
                objectName: "healthPiece_" + piece.modelData.word
                width: root.total > 0 ? row.room * piece.modelData.bytes / root.total : 0

                Hatch {
                    anchors.fill: parent
                    color: Theme.red
                    objectName: "healthStripes"
                    spacing: Theme.space(3)
                    visible: piece.modelData.word === "notCounted"
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    enabled: root.clickable
                    objectName: "healthPieceMouse"
                    visible: root.clickable

                    Accessible.name: root.wordOf(piece.modelData.word)
                    Accessible.role: Accessible.Button
                    Accessible.onPressAction: root.pieceClicked(piece.modelData.word)

                    onClicked: root.pieceClicked(piece.modelData.word)
                }
            }
        }
    }
}
