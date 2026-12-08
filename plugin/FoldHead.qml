import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Status.js" as Status

// A block's head that folds it (DECISIONS C67, amended 2026-12-08): the group heads' look
// (board 74 `.gh`: the skin's bar, the title in caps, its kana word, the count, an aside at
// the right), with ▾ or ▸ at its right. A cursor stop: a click, `space` or ↵ folds or unfolds
// it. Folded, one dim line under it says what the block holds (`summary`, styled text for the
// speed mode's colour; `spokenSummary` for a screen reader).
//
// The speed block (SPEEDS) and the launcher's rows (TORRENTS) take it in the popup; needs
// you, arriving and landed today in Groups.qml. The folds themselves live in Service.qml
// (folds.json); this only draws one and says when it is toggled.
Column {
  id: root

  property string title: ""
  // The skin's kana word for the block (Skin.qml `kana`), "" for none.
  property string kanaId: ""
  // The group's count; -1 draws none (the speed block, the rows).
  property int count: -1
  property string aside: ""
  property bool red: false
  property bool folded: false
  property string summary: ""
  property string spokenSummary: ""
  property bool hasCursor: false

  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property color accent: Commons.Color.accent
  property color urgent: Commons.Color.urgent
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  readonly property string kanaWord: skin.kana(kanaId)

  signal toggled()
  signal hovered()
  signal cursorItem(var item)

  width: parent ? parent.width : implicitWidth
  spacing: Style.space(2)

  CursorSurface {
    id: head
    width: root.width
    height: headTitle.implicitHeight + Style.space(6)
    hasCursor: root.hasCursor
    foreground: root.foreground
    onHasCursorChanged: if (hasCursor) root.cursorItem(head)

    CursorMark { shown: head.hasCursor && root.skin.cursorMark; color: root.accent }

    // A screen reader (#80): a heading that folds is a button; its description says whether
    // it is folded, with the line it keeps then (Qt Quick has no `Accessible.expanded`). Not
    // `accessibleName` (an Omarchy without PR #13212 would fail to load the widget);
    // `ignored`: with #13212 the kit leaves an unnamed CursorSurface out. The kit presses no
    // CursorSurface, so no guard.
    Accessible.role: Accessible.Button
    Accessible.name: root.title + (root.count >= 0 ? ", " + root.count : "")
    Accessible.description: root.folded
                            ? (root.spokenSummary !== "" ? "folded: " + Status.spoken(root.spokenSummary) : "folded")
                            : "unfolded"
    Accessible.ignored: false
    // a11y-ignore A9: a CursorSurface; #13212's kit presses no row, so there is no second press
    Accessible.onPressAction: root.toggled()

    Row {
      anchors.left: parent.left
      anchors.leftMargin: Style.space(4)
      anchors.verticalCenter: parent.verticalCenter
      spacing: Style.space(6)

      // The skin's bar before the title (board 74 `.pop.console .gh::before`), red for needs
      // you where the skin edges what needs you.
      Rectangle {
        visible: root.skin.headBar > 0
        anchors.verticalCenter: parent.verticalCenter
        width: root.skin.headBar
        height: root.skin.headBarHeight
        color: root.red && root.skin.needsEdge ? root.urgent : root.dim
      }

      Text {
        id: headTitle
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.title.toUpperCase()
        color: root.red ? root.urgent : root.dim
        font.family: root.skin.labelFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
        font.weight: root.skin.captionWeight(Font.Normal)
        font.letterSpacing: root.skin.token("label", "captionTrack", -1) >= 0
                            ? root.skin.track(root.skin.captionTrack(0), Style.font.caption) : Style.space(1)
        Accessible.ignored: true
      }

      Text {
        visible: root.kanaWord !== ""
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.kanaWord
        color: root.dim
        font.family: root.skin.kanaFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
        Accessible.ignored: true
      }

      Text {
        visible: root.count >= 0
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.skin.numeral(Math.max(0, root.count))
        color: root.foreground
        font.family: root.skin.valueFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
        Accessible.ignored: true
      }
    }

    Row {
      anchors.right: parent.right
      anchors.rightMargin: Style.space(4)
      anchors.verticalCenter: parent.verticalCenter
      spacing: Style.space(8)

      Text {
        visible: root.aside !== "" && !root.folded
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.aside
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.caption
        Accessible.ignored: true
      }

      Text {
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.folded ? "▸" : "▾"
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.caption
        Accessible.ignored: true
      }
    }

    MouseArea {
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onEntered: root.hovered()
      onClicked: root.toggled()
    }
  }

  // Folded: the one line it keeps.
  Text {
    visible: root.folded && root.summary !== ""
    width: root.width
    leftPadding: Style.space(8)
    rightPadding: Style.space(8)
    textFormat: Text.StyledText
    text: root.summary
    color: root.dim
    font.family: root.fontFamily
    font.pixelSize: Style.font.caption
    elide: Text.ElideRight
    Accessible.ignored: true
  }
}
