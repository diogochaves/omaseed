import QtQuick
import qs.Commons
import qs.Commons as Commons

// A text button of the popup's foot (C67, amended 2026-12-08): "keys ?" and "quit omaseed".
// Drawn as the speed block's segments are: a hairline frame with the skin's cut corner
// (Skin.qml `cutKey`) and its radius, the label in the skin's control voice (`controlCase`,
// `controlTrack`, `controlWeight`), the cursor as the skin marks it (brackets, or an accent
// hairline inside). `keyText`, when set, follows the label in the foreground: its key.
Item {
  id: root

  property string text: ""
  property string keyText: ""
  property string spokenName: text
  property string spokenDescription: ""
  property bool hasCursor: false
  // On: the thing it shows is shown (the keys button while the keys are).
  property bool on: false
  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property color accent: Commons.Color.accent
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  readonly property color hairline: Qt.rgba(foreground.r, foreground.g, foreground.b, 0.12)
  readonly property bool hot: hasCursor || mouse.containsMouse

  signal clicked()
  signal hovered()

  implicitWidth: label.implicitWidth + Style.space(16)
  implicitHeight: label.implicitHeight + Style.space(8)

  // A screen reader (#80): a button with its name, its key in the description.
  Accessible.role: Accessible.Button
  Accessible.name: root.spokenName
  Accessible.description: root.spokenDescription
  Accessible.onPressAction: root.clicked()

  CutFrame {
    anchors.fill: parent
    cut: root.skin.cutKey
    radius: root.skin.cornerRadius(Style.cornerRadius)
    fill: root.hot || root.on ? Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, root.hot ? 0.08 : 0.04)
                              : "transparent"
    stroke: root.hairline
    strokeWidth: 1
  }

  CursorMark { shown: root.hasCursor && root.skin.cursorMark; color: root.accent }

  Rectangle {
    visible: root.hasCursor && !root.skin.cursorMark
    anchors.fill: parent
    anchors.margins: 2
    radius: root.skin.cornerRadius(Style.cornerRadius)
    color: "transparent"
    border.width: 1
    border.color: root.accent
  }

  Text {
    id: label
    anchors.centerIn: parent
    textFormat: Text.StyledText
    text: "<font color=\"" + (root.hot ? root.foreground : root.dim).toString() + "\">"
          + root.skin.cased(root.text, root.skin.labelUpper).replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</font>"
          + (root.keyText !== "" ? " <font color=\"" + root.foreground.toString() + "\">" + root.keyText + "</font>" : "")
    font.family: root.skin.labelFamily(root.fontFamily)
    font.weight: root.skin.labelWeight
    font.letterSpacing: root.skin.track(root.skin.labelTrack, Style.font.caption)
    font.pixelSize: Style.font.caption
  }

  MouseArea {
    id: mouse
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onEntered: root.hovered()
    onClicked: root.clicked()
  }
}
