import QtQuick
import QtQuick.Layouts
import Omaseed.Kit

// The guessed category's line (board 68 §6, DECISIONS C57 AX7–AX8): one dim line under the add
// window's Category | Tags row saying why a category is picked, with a way back: "guessed: 3
// of your 4 torrents from tracker.films.example are in films · clear" (on Deluge "are labelled
// films"). The words are App.guessCategory's (`guess.text`); the line only draws them and
// "clear". In the 440 px form column it wraps to two lines rather than elide.
//
// Hand-formatted (qmlformat rewrites typed function bodies).
//
//     AddGuessLine {
//         guess: sheet.guess
//         onClearRequested: sheet.clearGuess()
//     }
Label {
    id: root

    /// App.guessCategory's map: `category`, `matching`, `total`, `host`, `labelled`, `text`;
    /// empty for no guess.
    property var guess: ({})

    /// "clear": the person takes the guess back.
    signal clearRequested

    readonly property bool shown: root.guess !== null && root.guess !== undefined
                                  && (root.guess.category ?? "").length > 0
    readonly property string linkText: qsTr("clear")
    /// Where the last line ends, from the layout: the link is its tail.
    property rect lastLine: Qt.rect(0, 0, 0, 0)

    /// The link, as a click on it (tests and the accessible press take this way).
    function activateLink(): void {
        if (root.shown)
            root.clearRequested();
    }

    function _escaped(text: string): string {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }

    Accessible.name: root.shown ? root.guess.text : ""
    Accessible.role: Accessible.StaticText
    color: Theme.dimForeground
    maximumLineCount: 2
    objectName: "addGuessLine"
    size: "caption"
    // The words, then " · clear" drawn at their end (a no-break space keeps "· clear" whole).
    text: root.shown ? root._escaped(root.guess.text || "") + "&nbsp;·&nbsp;<font color='%1'>%2</font>".arg(
                           Theme.accent).arg(root._escaped(root.linkText)) : ""
    textFormat: Text.StyledText
    visible: root.shown
    wrapMode: Text.Wrap

    onLineLaidOut: line => {
        if (line.isLast)
            root.lastLine = Qt.rect(line.x, line.y, line.implicitWidth, line.height);
    }

    TextMetrics {
        id: linkMetrics

        font: root.font
        text: root.linkText
    }

    Item {
        id: link

        Accessible.name: root.linkText
        Accessible.role: Accessible.Button
        Accessible.onPressAction: root.activateLink()
        height: root.lastLine.height
        objectName: "addGuessClear"
        width: Math.ceil(linkMetrics.advanceWidth)
        x: root.lastLine.x + root.lastLine.width - link.width
        y: root.lastLine.y

        MouseArea {
            anchors.fill: parent
            anchors.margins: -Theme.space(2)
            cursorShape: Qt.PointingHandCursor

            onClicked: root.activateLink()
        }
    }
}
