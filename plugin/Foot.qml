import QtQuick
import qs.Commons
import qs.Commons as Commons

// The popup's foot (board 74 `popup()`, DECISIONS C67 WT4): "quit omaseed" at the right,
// where ⋯ had it, only while omaseed runs. The widget's settings left it for the gear in the
// head (C67, amended 2026-12-08); shift+, still opens them.
Item {
  id: root

  property bool running: false
  property color dim: Qt.darker(Commons.Color.foreground, 1.55)
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9): its label voice; Omarchy's without one.
  property Skin skin: Skin {}
  readonly property string labelFamily: skin.labelFamily(fontFamily)

  signal quit()

  implicitHeight: quitLink.implicitHeight

  Text {
    id: quitLink
    visible: root.running
    anchors.right: parent.right
    textFormat: Text.PlainText
    text: root.skin.cased("quit omaseed", root.skin.labelUpper)
    color: root.dim
    font.family: root.labelFamily
    font.weight: root.skin.labelWeight
    font.letterSpacing: root.skin.track(root.skin.labelTrack, Style.font.caption)
    font.pixelSize: Style.font.caption
    Accessible.role: Accessible.Button
    Accessible.name: "Quit omaseed"
    Accessible.onPressAction: root.quit()

    MouseArea {
      anchors.fill: parent
      cursorShape: Qt.PointingHandCursor
      onClicked: root.quit()
    }
  }
}
