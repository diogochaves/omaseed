import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Status.js" as Status

// One row of the popup: a cursor target with a name, a right-hand fact, and as needed a
// tick box, a leading icon or glyph, a dim aside beside the name, a caption after the fact,
// a second line, a badge, and a 2 px progress line. The groups below the rows (Groups.qml,
// DECISIONS C67 WT5) draw each torrent with it as the rows display says it: the glyph, the
// name and its meta, the fact and its caption, the sentence under. The panel owns the
// cursor; hovering a row moves it here.
CursorSurface {
  id: root

  property string title: ""
  property string meta: ""
  property color metaColor: dim
  // Dim, right after the name ("films · 2.10 GB").
  property string aside: ""
  // Dim, after the right-hand fact ("needs you", "to ready").
  property string caption: ""
  // A character in place of an icon ("!", "↓", "✓"), in `glyphColor`.
  property string glyph: ""
  property color glyphColor: foreground
  property string subline: ""
  property string badge: ""
  property color badgeColor: Commons.Color.accent
  // "" | "tick" | "check" | "mark"
  property string leading: ""
  property bool ticked: false
  property color leadingColor: foreground
  property real progress: -1
  property color progressColor: Commons.Color.accent
  property bool readOnly: false
  property color dim: Qt.darker(foreground, 1.55)
  property string fontFamily: Style.font.family
  // The rows display's layout (board 74 `row()`): the name over the sentence, the fact over
  // its caption in a column at the right spanning both lines. Off: the fact and caption at
  // the right of the name's line (the Add rows).
  property bool stacked: false
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}
  property color cursorColor: Commons.Color.accent
  // The alert edge down the row's left side, where the skin edges what needs you.
  property color edgeColor: "transparent"
  readonly property string nameFamily: skin.labelFamily(fontFamily)
  readonly property string labelFamily: skin.labelFamily(fontFamily)
  readonly property string valueFamily: skin.valueFamily(fontFamily)

  signal clicked()
  signal hovered()

  // A click and a screen reader's press both come here; a read-only row takes neither.
  function activate() {
    if (!readOnly) clicked()
  }

  width: parent ? parent.width : implicitWidth
  implicitHeight: Math.max(Style.spacing.popupRowHeight, body.implicitHeight + Style.space(root.stacked ? 12 : 8))
  opacity: readOnly ? 0.45 : 1

  // A screen reader (#80): a list item named by its title, the right-hand fact, second line
  // and badge as its description, an Add row's tick as its checked state. Not
  // `accessibleName` (an Omarchy without PR #13212 would fail to load the widget); with
  // #13212 the kit leaves a row it has no name for out of the tree, hence `ignored`. The kit
  // never presses a row (its owner does), so the press needs no guard.
  Accessible.role: Accessible.ListItem
  Accessible.name: root.title
  Accessible.description: Status.spoken([root.aside, root.meta, root.caption, root.subline, root.badge].filter(function(s) { return s !== "" }).join(" · "))
  Accessible.checkable: root.leading === "tick"
  Accessible.checked: root.ticked
  Accessible.ignored: false
  // a11y-ignore A9: a CursorSurface; #13212's kit presses no row, so there is no second press
  Accessible.onPressAction: root.activate()
  // a11y-ignore A9: as the press: the kit has no toggle for a row
  Accessible.onToggleAction: root.activate()

  // The Console skin's brackets in place of the kit's cursor fill alone (Skin.qml).
  CursorMark {
    shown: root.hasCursor && root.skin.cursorMark
    color: root.cursorColor
  }

  // What needs you, edged in the alert where the skin says so (`line.needsEdge`).
  Rectangle {
    visible: root.edgeColor.a > 0 && root.skin.needsEdge
    width: 2
    height: parent.height
    color: root.edgeColor
  }

  Row {
    id: body
    anchors.left: parent.left
    anchors.leftMargin: Style.space(8)
    anchors.right: parent.right
    anchors.rightMargin: Style.space(8)
    anchors.verticalCenter: parent.verticalCenter
    spacing: Style.space(10)

    Item {
      id: lead
      visible: root.leading !== "" || root.glyph !== ""
      width: Style.font.body
      height: Style.font.body
      // Level with the name, whether or not a second line follows.
      y: Math.round((titleText.implicitHeight - height) / 2)

      Rectangle {
        visible: root.leading === "tick"
        anchors.fill: parent
        anchors.margins: Style.space(1)
        color: root.ticked ? root.leadingColor : "transparent"
        border.width: root.ticked ? 0 : 1
        border.color: Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.4)
      }

      LineIcon {
        visible: root.leading === "check" || root.leading === "mark"
        anchors.fill: parent
        name: root.leading
        color: root.leadingColor
      }

      Text {
        visible: root.glyph !== "" && root.leading === ""
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: root.glyph
        color: root.glyphColor
        font.family: root.fontFamily
        font.pixelSize: Style.font.body
        font.bold: true
      }
    }

    Column {
      id: left
      width: parent.width - (lead.visible ? lead.width + parent.spacing : 0)
             - (factColumn.visible ? factColumn.width + parent.spacing : 0)
      spacing: Style.space(3)

      Item {
        width: parent.width
        height: Math.max(titleText.implicitHeight, metaText.visible ? metaText.implicitHeight : 0, badgeBox.visible ? badgeBox.height : 0)

        // Room for the name and its aside: up to the badge or the fact. Stacked, the name
        // has the whole line and the aside gives way first (board 74 `row()`).
        readonly property real room: (badgeBox.visible ? badgeBox.x : (metaText.visible ? metaText.x : width)) - (root.stacked ? 0 : Style.space(10))
        readonly property real asideRoom: root.stacked || !asideText.visible ? 0 : Math.min(asideText.implicitWidth, room * 0.3) + Style.space(8)

        Text {
          id: titleText
          anchors.left: parent.left
          width: Math.max(0, Math.min(implicitWidth, parent.room - parent.asideRoom))
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: root.skin.cased(root.title, root.skin.rowUpper)
          color: root.foreground
          font.family: root.nameFamily
          font.pixelSize: Style.font.body
          font.weight: root.skin.nameWeight
          font.letterSpacing: root.skin.track(root.skin.nameTrack, Style.font.body)
          elide: Text.ElideRight
        }

        Text {
          id: asideText
          visible: root.aside !== "" && width > Style.space(12)
          anchors.left: titleText.right
          anchors.leftMargin: Style.space(8)
          anchors.verticalCenter: parent.verticalCenter
          width: Math.max(0, Math.min(implicitWidth, parent.room - titleText.width - Style.space(8)))
          textFormat: Text.PlainText
          text: root.aside
          color: root.dim
          font.family: root.valueFamily
          font.pixelSize: Style.font.bodySmall
          elide: Text.ElideRight
        }

        Text {
          id: captionText
          visible: root.caption !== "" && metaText.visible
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: root.caption
          color: root.dim
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
        }

        Text {
          id: metaText
          visible: root.meta !== "" && !badgeBox.visible && !root.stacked
          anchors.right: captionText.visible ? captionText.left : parent.right
          anchors.rightMargin: captionText.visible ? Style.space(6) : 0
          anchors.verticalCenter: parent.verticalCenter
          width: Math.min(implicitWidth, parent.width * 0.55)
          horizontalAlignment: Text.AlignRight
          textFormat: Text.PlainText
          text: root.meta
          color: root.metaColor
          font.family: root.fontFamily
          font.pixelSize: Style.font.bodySmall
          elide: Text.ElideLeft
        }

        Rectangle {
          id: badgeBox
          visible: root.badge !== ""
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          width: badgeText.implicitWidth + Style.space(12)
          height: badgeText.implicitHeight + Style.space(4)
          color: "transparent"
          border.width: 1
          border.color: root.badgeColor
          radius: root.skin.cornerRadius(Style.cornerRadius)

          Text {
            id: badgeText
            anchors.centerIn: parent
            textFormat: Text.PlainText
            text: root.badge
            color: root.badgeColor
            font.family: root.fontFamily
            font.pixelSize: Style.font.bodySmall
          }
        }
      }

      Text {
        visible: root.subline !== ""
        width: parent.width
        textFormat: Text.PlainText
        text: root.subline
        color: root.dim
        font.family: root.stacked ? root.valueFamily : root.fontFamily
        font.pixelSize: Style.font.bodySmall
        elide: Text.ElideRight
      }

      // 2 px on a 12 % track; cells where the skin's meter has them.
      Item {
        visible: root.progress >= 0
        width: parent.width
        height: root.skin.meterDots ? Style.space(4) : Style.space(2)
        readonly property color track: Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.12)
        readonly property real fraction: Math.max(0, Math.min(1, root.progress))

        Rectangle {
          visible: !root.skin.meterDots
          anchors.fill: parent
          color: parent.track

          Rectangle {
            width: parent.width * parent.parent.fraction
            height: parent.height
            color: root.progressColor
          }
        }

        Row {
          id: cells
          visible: root.skin.meterDots
          spacing: 2
          readonly property int count: Math.max(1, Math.floor((parent.width + spacing) / (3 + spacing)))
          readonly property int have: Math.floor(parent.fraction * count)

          Repeater {
            model: cells.visible ? cells.count : 0
            delegate: Rectangle {
              required property int index
              width: 3
              height: Style.space(4)
              color: index < cells.have ? root.progressColor : cells.parent.track
            }
          }
        }
      }
    }

    // Stacked: the fact (big) over its caption (small caps), spanning both lines (board 74
    // `.row .fx`).
    Column {
      id: factColumn
      visible: root.stacked && (root.meta !== "" || root.caption !== "")
      anchors.verticalCenter: parent.verticalCenter
      width: Math.min(Math.max(factText.implicitWidth, factCaption.implicitWidth), body.width * 0.4)
      spacing: 0

      Text {
        id: factText
        anchors.right: parent.right
        width: Math.min(implicitWidth, parent.width)
        horizontalAlignment: Text.AlignRight
        textFormat: Text.PlainText
        text: root.meta
        color: root.metaColor
        font.family: root.valueFamily
        font.pixelSize: Style.font.body
        elide: Text.ElideLeft
      }

      Text {
        id: factCaption
        visible: root.caption !== ""
        anchors.right: parent.right
        width: Math.min(implicitWidth, parent.width)
        horizontalAlignment: Text.AlignRight
        textFormat: Text.PlainText
        text: root.caption.toUpperCase()
        color: root.dim
        font.family: root.labelFamily
        font.pixelSize: Style.font.caption
        font.weight: root.skin.captionWeight(Font.Normal)
        font.letterSpacing: root.skin.track(root.skin.captionTrack(0.14), Style.font.caption)
        elide: Text.ElideRight
      }
    }
  }

  MouseArea {
    anchors.fill: parent
    hoverEnabled: true
    enabled: !root.readOnly
    cursorShape: Qt.PointingHandCursor
    onEntered: root.hovered()
    onClicked: root.activate()
  }
}
