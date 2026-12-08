import QtQuick
import qs.Commons
import qs.Commons as Commons

// The popup's foot (board 74 `popup()`, DECISIONS C67 WT4): "widget settings" with its key,
// shift+,, at the left and "quit omaseed" at the right, where ⋯ had them. Quit only while
// omaseed runs.
Item {
  id: root

  property bool running: false
  property color dim: Qt.darker(Commons.Color.foreground, 1.55)
  property color accent: Commons.Color.accent
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9): its label voice; Omarchy's without one.
  property Skin skin: Skin {}
  readonly property string labelFamily: skin.labelFamily(fontFamily)

  signal widgetSettings()
  signal quit()

  implicitHeight: Math.max(settingsLink.implicitHeight, quitLink.implicitHeight)

  Text {
    id: settingsLink
    anchors.left: parent.left
    textFormat: Text.StyledText
    text: root.skin.cased("widget settings", root.skin.labelUpper) + " <font color=\"" + root.accent + "\">shift ,</font>"
    color: root.dim
    font.family: root.labelFamily
    font.weight: root.skin.labelWeight
    font.letterSpacing: root.skin.track(root.skin.labelTrack, Style.font.caption)
    font.pixelSize: Style.font.caption
    // A screen reader (#80): a button, its key in the description.
    Accessible.role: Accessible.Button
    Accessible.name: "Widget settings"
    Accessible.description: "shortcut shift+,"
    Accessible.onPressAction: root.widgetSettings()

    MouseArea {
      anchors.fill: parent
      cursorShape: Qt.PointingHandCursor
      onClicked: root.widgetSettings()
    }
  }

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
