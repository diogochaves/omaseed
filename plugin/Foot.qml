import QtQuick
import qs.Commons
import qs.Commons as Commons

// The popup's foot (board 74 `popup()`, DECISIONS C67 WT4), one row (C67, amended
// 2026-12-08): "keys ?" at the left, which shows or hides the key lines under it (`?` from
// anywhere; hidden at first, remembered in folds.json as `keys`), and the button "quit
// omaseed" at the right, where ⋯ had it, only while omaseed runs. Quit is the popup's last
// j/k stop (`quit`): ↵ on it quits. The widget's settings are the head's gear; shift+,
// still opens them.
Item {
  id: root

  property bool running: false
  // Acts through it: invoke("quit") (Service.qml, omaseed's Invoke).
  property var service: null
  // The key lines are shown (not folded).
  property bool keysShown: false
  property string cursorKey: ""
  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property color accent: Commons.Color.accent
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  readonly property string quitKey: "quit"

  // omaseed was asked to quit: the popup closes.
  signal quit()
  signal toggleKeys()
  signal hovered(string key)
  signal cursorItem(var item)

  // A click on quit, its screen reader's press, or ↵ with the cursor on it.
  function quitNow() {
    if (!running) return false
    if (service) service.invoke("quit")
    quit()
    return true
  }

  implicitHeight: Math.max(keysButton.implicitHeight, quitButton.visible ? quitButton.implicitHeight : 0)

  FootButton {
    id: keysButton
    anchors.left: parent.left
    anchors.verticalCenter: parent.verticalCenter
    skin: root.skin
    text: "keys"
    keyText: "?"
    on: root.keysShown
    spokenName: root.keysShown ? "Hide the keys" : "Show the keys"
    spokenDescription: "shortcut ?"
    foreground: root.foreground
    dim: root.dim
    accent: root.accent
    fontFamily: root.fontFamily
    onClicked: root.toggleKeys()
  }

  FootButton {
    id: quitButton
    visible: root.running
    anchors.right: parent.right
    anchors.verticalCenter: parent.verticalCenter
    skin: root.skin
    text: "quit omaseed"
    spokenName: "Quit omaseed"
    spokenDescription: "shortcut enter"
    hasCursor: root.cursorKey === root.quitKey
    onHasCursorChanged: if (hasCursor) root.cursorItem(quitButton)
    foreground: root.foreground
    dim: root.dim
    accent: root.accent
    fontFamily: root.fontFamily
    onClicked: root.quitNow()
    onHovered: root.hovered(root.quitKey)
  }
}
