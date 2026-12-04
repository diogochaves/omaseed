import QtQuick
import QtQuick.Layouts
import Omaseed.Kit

// One line of the magnet's wait groups (board 68 §8, DECISIONS C57 AX10): a mark, the words,
// and a dim note after a dot ("Night Train (1959) · the link's name").
//
//     AddFetchItem { ink: root.ink; mark: Glyphs.check; markColor: root.ink.green; text: "…"; note: "…" }
RowLayout {
    id: root

    /// The ground's ink the words are painted on.
    property Ink ink: null
    property string mark: ""
    property color markColor: root.ink ? root.ink.dimForeground : Theme.dimForeground
    /// Plain words (escaped here).
    property string text: ""
    /// Plain words, dim, after " · "; "" for none.
    property string note: ""
    /// The whole line dim (coming with the list: nothing of it is known yet).
    property bool dim: false

    readonly property string spoken: root.note.length > 0 ? root.text + " · " + root.note : root.text

    function _escaped(text: string): string {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }

    spacing: Theme.space(4)

    Label {
        Layout.alignment: Qt.AlignTop
        Layout.preferredWidth: Theme.space(14)
        color: root.markColor
        size: "caption"
        text: root.mark
    }

    Label {
        Accessible.name: root.spoken
        Accessible.role: Accessible.StaticText
        Layout.fillWidth: true
        dim: root.dim
        ink: root.ink
        objectName: "addFetchItemText"
        size: "caption"
        text: root._escaped(root.text) + (root.note.length > 0
                                          ? " <font color=\"" + (root.ink ? root.ink.dimForeground : Theme.dimForeground)
                                            + "\">· " + root._escaped(root.note) + "</font>" : "")
        textFormat: Text.StyledText
        wrapMode: Text.Wrap
    }
}
