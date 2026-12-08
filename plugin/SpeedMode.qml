import QtQuick
import qs.Commons
import qs.Commons as Commons
import "Format.js" as Format
import "Status.js" as Status

// The speed block at the top of the popup (board 74 §2, DECISIONS C67 WT1–WT3): ↓ and ↑,
// then Normal · Turtle · Burst as three segments with each preset's limits, the one in
// force lit (turtle yellow, burst green, normal the foreground), and one line saying when it
// ends and who chose it. While a burst runs, chips 30 min · 1 h · until I stop it move its
// end, counted from now, without saving a new default (WT2).
//
// A segment picks through `PickAltSpeed`; Burst through `PickAltSpeedFor` with the server's
// length, so a click starts it at once. Dimmed and inert while the server doesn't answer.
//
// The cursor's stops are `targets` ("seg:off", "seg:turtle", "seg:burst", then "len:30",
// "len:60", "len:0" while a burst runs); the popup puts them first in its j/k order and
// hands ↵ to `activate`.
Column {
  id: root

  property var status: null
  property bool reachable: false
  property var speed: ({ dl: 0, up: 0 })
  // Acts through it: pickAltSpeed(kind), pickAltSpeedFor(kind, minutes) (Service.qml).
  property var service: null
  property string cursorKey: ""

  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property color accent: Commons.Color.accent
  property color green: foreground
  property color yellow: Commons.Color.urgent
  property color downInk: accent
  property color upInk: accent
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  // The length this popup last asked a running burst for (minutes, -1 none): the status
  // file carries the end, not the length, so a chip stays lit for what was asked.
  property int askedMinutes: -1

  readonly property string mode: Status.speedMode(status)
  readonly property bool held: mode === "turtle"
  readonly property bool bursting: mode === "burst"
  readonly property int litMinutes: Status.burstLengthLit(status, askedMinutes)
  readonly property color hairline: Qt.rgba(foreground.r, foreground.g, foreground.b, 0.12)

  readonly property var targets: {
    if (!reachable) return []
    var out = ["seg:off", "seg:turtle", "seg:burst"]
    if (bursting) for (var i = 0; i < Status.BURST_LENGTHS.length; i++) out.push("len:" + Status.BURST_LENGTHS[i][0])
    return out
  }

  signal hovered(string key)
  signal cursorItem(var item)

  onBurstingChanged: if (!bursting) askedMinutes = -1

  function tint(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }
  function toneOf(m) { return m === "turtle" ? yellow : (m === "burst" ? green : foreground) }

  // A segment: Normal and Turtle as `PickAltSpeed` does; Burst for the server's length.
  function pick(m) {
    if (!reachable || !service || Status.SPEED_MODES.indexOf(m) < 0) return false
    askedMinutes = -1
    if (m === "burst") service.pickAltSpeedFor("burst", Status.burstMinutes(status))
    else service.pickAltSpeed(m)
    return true
  }

  // A chip: the running burst ends `minutes` from now (0: when stopped).
  function setLength(minutes) {
    if (!reachable || !service || !bursting) return false
    askedMinutes = minutes
    service.pickAltSpeedFor("burst", minutes)
    return true
  }

  function activate(key) {
    if (key.indexOf("seg:") === 0) return pick(key.slice(4))
    if (key.indexOf("len:") === 0) return setLength(Number(key.slice(4)))
    return false
  }

  // Parts { text, tone } as styled text: "strong" the foreground, a mode its colour.
  function rich(parts) {
    var out = ""
    for (var i = 0; i < parts.length; i++) {
      var t = parts[i].text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
      var tone = parts[i].tone
      if (tone === "strong") out += "<font color=\"" + foreground + "\">" + t + "</font>"
      else if (tone === "turtle" || tone === "burst") out += "<font color=\"" + toneOf(tone) + "\">" + t + "</font>"
      else out += t
    }
    return out
  }

  function endLineRich() {
    return reachable ? rich(Status.endLineParts(status)) : Status.SPEED_DEAD_LINE
  }

  // The line the block keeps while folded (C67, amended 2026-12-08): the mode word in its
  // colour, its end, then ↓ ↑ now (Status.speedFoldParts).
  function foldSummaryRich() {
    return rich(Status.speedFoldParts(status, speed, reachable))
  }

  width: parent ? parent.width : implicitWidth
  spacing: Style.space(8)
  opacity: reachable ? 1 : 0.45

  // ↓ and ↑, yellow while turtle holds them (docs/20 §2).
  Row {
    spacing: Style.space(20)

    Repeater {
      model: [["↓", "Download", "dl"], ["↑", "Upload", "up"]]

      delegate: Row {
        id: now
        required property var modelData
        spacing: Style.space(5)
        Accessible.role: Accessible.StaticText
        // a11y-ignore A6: a label, not a control; a screen reader reads it when it gets there, and its changes are not announced
        Accessible.name: now.modelData[1] + " " + valueText.text + (root.held ? ", held by turtle" : "")

        Text {
          anchors.baseline: valueText.baseline
          textFormat: Text.PlainText
          text: now.modelData[0]
          color: root.held ? root.yellow : (now.modelData[2] === "dl" ? root.downInk : root.upInk)
          font.family: root.fontFamily
          font.pixelSize: Style.font.body
        }

        Text {
          id: valueText
          textFormat: Text.PlainText
          text: root.reachable ? Format.speed(Number((root.speed || {})[now.modelData[2]]) || 0) : "—"
          color: root.held ? root.yellow : root.foreground
          font.family: root.skin.valueFamily(root.fontFamily)
          font.pixelSize: Style.font.title
        }
      }
    }
  }

  // Normal · Turtle · Burst.
  // The skin's cut corner on the block and on each segment (board 74 `.pop.console .seg`).
  Item {
    width: root.width
    height: segRow.height + 2

    CutFrame {
      anchors.fill: parent
      cut: root.skin.cutKey
      stroke: root.hairline
      strokeWidth: 1
    }

    Row {
      id: segRow
      x: 1
      y: 1

      Repeater {
        model: Status.SPEED_MODES

        delegate: Rectangle {
          id: seg
          required property string modelData
          required property int index
          readonly property bool on: root.mode === seg.modelData
          readonly property color tone: root.toneOf(seg.modelData)
          readonly property bool hasCursor: root.cursorKey === "seg:" + seg.modelData
          readonly property string limits: Status.presetLimits(root.status, seg.modelData)
          readonly property var lines: Status.presetLimitLines(root.status, seg.modelData)

          width: (root.width - 2) / 3
          // One height for the row: every segment has its name and the same two lines, in the
          // same fonts, so each measures what the others do.
          height: Math.max(Style.space(44), segText.implicitHeight + Style.space(12))
          color: "transparent"

          CutFrame {
            anchors.fill: parent
            cut: root.skin.cutKey
            fill: seg.on ? root.tint(seg.tone, seg.modelData === "off" ? 0.08 : 0.18) : "transparent"
          }

          onHasCursorChanged: if (hasCursor) root.cursorItem(seg)

          // A screen reader (#80): a button named by the mode, its limits and whether it is in
          // force in the description, as the head's buttons have it (c8da54f5).
          Accessible.role: Accessible.Button
          Accessible.name: Status.SPEED_MODE_NAMES[seg.modelData]
          Accessible.description: (seg.on ? "on, " : "") + (seg.limits !== "" ? Status.spoken(seg.limits) + ", " : "")
                                  + "shortcut " + (seg.index + 1)
          Accessible.checkable: true
          Accessible.checked: seg.on
          Accessible.onPressAction: root.pick(seg.modelData)

          Rectangle {
            visible: seg.index > 0
            width: 1
            height: parent.height
            color: root.hairline
          }

          Column {
            id: segText
            x: Style.space(9)
            width: parent.width - Style.space(18)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Style.space(1)

            Text {
              textFormat: Text.PlainText
              text: root.skin.cased(Status.SPEED_MODE_NAMES[seg.modelData], root.skin.labelUpper)
              color: seg.on ? seg.tone : root.foreground
              font.family: root.skin.labelFamily(root.fontFamily)
              font.pixelSize: Style.font.bodySmall
              font.weight: root.skin.labelWeight
              font.letterSpacing: root.skin.track(root.skin.labelTrack, Style.font.bodySmall)
            }

            // ↓ on one line and ↑ on the next, always (C67, amended 2026-12-08): each line
            // is drawn even while empty and never wraps, so every segment is as tall as the
            // others whatever its values.
            Repeater {
              model: 2

              delegate: Text {
                required property int index
                width: segText.width
                textFormat: Text.PlainText
                text: seg.lines.length > index ? seg.lines[index] : ""
                color: root.dim
                font.family: root.fontFamily
                font.pixelSize: Style.font.caption
                elide: Text.ElideRight
              }
            }
          }

          // The one in force: its colour under it.
          Rectangle {
            visible: seg.on
            anchors.bottom: parent.bottom
            width: parent.width
            height: 2
            color: seg.tone
          }

          // The cursor: the skin's brackets, or a hairline inside the segment.
          CursorMark { shown: seg.hasCursor && root.skin.cursorMark; color: root.accent }

          Rectangle {
            visible: seg.hasCursor && !root.skin.cursorMark
            anchors.fill: parent
            anchors.margins: 2
            color: "transparent"
            border.width: 1
            border.color: root.accent
          }

          MouseArea {
            anchors.fill: parent
            enabled: root.reachable
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onEntered: root.hovered("seg:" + seg.modelData)
            onClicked: root.pick(seg.modelData)
          }
        }
      }
    }
  }

  // While a burst runs: when it ends, counted from now (WT2).
  Row {
    visible: root.bursting && root.reachable
    spacing: Style.space(6)

    Text {
      anchors.verticalCenter: parent.verticalCenter
      textFormat: Text.PlainText
      text: "ends after"
      color: root.dim
      font.family: root.fontFamily
      font.pixelSize: Style.font.caption
    }

    Repeater {
      model: Status.BURST_LENGTHS

      delegate: Rectangle {
        id: chip
        required property var modelData
        readonly property bool on: root.litMinutes === chip.modelData[0]
        readonly property bool hasCursor: root.cursorKey === "len:" + chip.modelData[0]

        width: chipText.implicitWidth + Style.space(16)
        height: chipText.implicitHeight + Style.space(4)
        color: chip.on ? root.tint(root.green, 0.08) : "transparent"
        border.width: 1
        border.color: chip.hasCursor ? root.accent : (chip.on ? root.green : root.hairline)
        radius: root.skin.cornerRadius(0)

        onHasCursorChanged: if (hasCursor) root.cursorItem(chip)

        Accessible.role: Accessible.Button
        Accessible.name: "Burst " + chip.modelData[1]
        Accessible.description: chip.on ? "on" : ""
        Accessible.checkable: true
        Accessible.checked: chip.on
        Accessible.onPressAction: root.setLength(chip.modelData[0])

        Text {
          id: chipText
          anchors.centerIn: parent
          textFormat: Text.PlainText
          text: chip.modelData[1]
          color: chip.on ? root.green : root.foreground
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
        }

        MouseArea {
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: Qt.PointingHandCursor
          onEntered: root.hovered("len:" + chip.modelData[0])
          onClicked: root.setLength(chip.modelData[0])
        }
      }
    }
  }

  // When it ends and who chose it (board 74 `endLine()`).
  Text {
    width: root.width
    wrapMode: Text.Wrap
    textFormat: Text.StyledText
    text: root.endLineRich()
    color: root.dim
    font.family: root.fontFamily
    font.pixelSize: Style.font.caption
    Accessible.role: Accessible.StaticText
    // a11y-ignore A6: a label, not a control; a screen reader reads it when it gets there, and its changes are not announced
    Accessible.name: root.reachable ? Status.endLineText(root.status) : Status.SPEED_DEAD_LINE
  }
}
