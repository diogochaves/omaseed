import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Status.js" as Status

// An agent's open ask, as a band at the popup's top (board 74 §3, DECISIONS C67 WT7): the
// ask window's own words, how long it has waited, and "show the ask ↵", which brings that
// window forward (`ActivateAction("ask")`). It never allows or refuses: the answer is the
// ask window's. Shown only while `ask.open`; its one cursor stop is `key` ("ask").
CursorSurface {
  id: root

  readonly property string key: "ask"

  property var status: null
  property real now: Date.now() / 1000
  // Acts through it: openAsk().
  property var service: null
  property string cursorKey: ""

  // `foreground` and `accent` are the kit's own (CursorSurface).
  property color dim: Qt.darker(foreground, 1.55)
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  readonly property bool open: Status.askOpen(status)
  readonly property string words: Status.askWords(status)
  readonly property string waitLine: Status.askWaitLine(status, now)

  signal hovered(string key)
  signal cursorItem(var item)
  // The ask window was asked forward: the popup closes.
  signal ran()

  function activate() {
    if (!open || !service) return false
    service.openAsk()
    ran()
    return true
  }

  visible: open
  width: parent ? parent.width : implicitWidth
  implicitHeight: body.implicitHeight + Style.space(16)
  hasCursor: root.cursorKey === root.key
  onHasCursorChanged: if (hasCursor) root.cursorItem(root)

  // A screen reader (#80): a button named by the ask's words, its wait and key as the
  // description. Not `accessibleName` (an Omarchy without PR #13212 would fail to load the
  // widget); the kit presses no CursorSurface, so no guard.
  Accessible.role: Accessible.Button
  Accessible.name: root.words
  Accessible.description: Status.spoken(root.waitLine) + ", show the ask, shortcut enter"
  Accessible.ignored: false
  // a11y-ignore A9: a CursorSurface; #13212's kit presses no row, so there is no second press
  Accessible.onPressAction: root.activate()

  // The band's tint, a child: the kit's own `color` is the cursor's fill.
  // The skin's cut corner on it (board 74 `.pop.console .band`).
  CutFrame {
    anchors.fill: parent
    cut: root.skin.cutKey
    fill: Qt.rgba(root.accent.r, root.accent.g, root.accent.b, 0.06)
  }

  CursorMark { shown: root.hasCursor && root.skin.cursorMark; color: root.accent }

  // The band's rule, in the accent.
  Rectangle {
    anchors.left: parent.left
    anchors.top: parent.top
    anchors.bottom: parent.bottom
    width: Style.space(2)
    color: root.accent
  }

  Row {
    id: body
    anchors.left: parent.left
    anchors.leftMargin: Style.space(10)
    anchors.right: parent.right
    anchors.rightMargin: Style.space(10)
    anchors.verticalCenter: parent.verticalCenter
    spacing: Style.space(8)

    Text {
      id: mark
      textFormat: Text.PlainText
      text: "?"
      color: root.accent
      font.family: root.fontFamily
      font.pixelSize: Style.font.body
      font.bold: true
    }

    Column {
      width: parent.width - mark.implicitWidth - go.implicitWidth - parent.spacing * 2
      spacing: Style.space(2)

      Text {
        width: parent.width
        textFormat: Text.PlainText
        text: root.skin.cased(root.words, root.skin.rowUpper)
        color: root.foreground
        font.family: root.skin.labelFamily(root.fontFamily)
        font.weight: root.skin.nameWeight
        font.letterSpacing: root.skin.track(root.skin.nameTrack, Style.font.bodySmall)
        font.pixelSize: Style.font.bodySmall
        wrapMode: Text.WordWrap
      }

      Text {
        width: parent.width
        textFormat: Text.PlainText
        text: root.waitLine
        color: root.dim
        font.family: root.skin.valueFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
        wrapMode: Text.WordWrap
      }
    }

    Text {
      id: go
      textFormat: Text.PlainText
      text: root.skin.cased("show the ask", root.skin.labelUpper) + " ↵"
      color: root.accent
      font.family: root.skin.labelFamily(root.fontFamily)
      font.pixelSize: Style.font.caption
      font.weight: root.skin.labelWeight
      font.letterSpacing: root.skin.track(root.skin.labelTrack, Style.font.caption)
    }
  }

  MouseArea {
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onEntered: root.hovered(root.key)
    onClicked: root.activate()
  }
}
