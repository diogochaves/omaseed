import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Status.js" as Status

// What is below the launcher's rows (board 74 §3, DECISIONS C67 WT5, WT6): needs you (red,
// only while anything does: up to 3 rows, then "and N more in omaseed ›"), arriving
// (downloads fastest first with their bars, then a move and the rechecks), landed today
// (`landedCount` rows). Each group hides while it is empty; with all of them empty, one calm
// line. Every row is in the app's own words (the status file's RowWords).
//
// What ↵ (or a click) does, through `service` (Service.qml): a needs-you row or a download
// raises omaseed on that torrent (`ShowTorrent`); "and N more" raises it on its needs-you
// group (`ActivateAction("needs-you")`); a landed row opens its folder (`OpenFolder`). `s`
// shows any row that has a torrent (`show`). A fix never runs here: fixes stay in the window.
//
// The cursor's stops are `targets` ({ key, hash }), in the order drawn; the popup puts them
// after the launcher's rows and hands ↵ to `activate`, `s` to `show`.
Column {
  id: root

  property var status: null
  property bool reachable: false
  property int landedCount: 3
  // Acts through it: showTorrent(hash), openNeedsYou(), openFolder(hash).
  property var service: null
  property string cursorKey: ""

  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property color accent: Commons.Color.accent
  property color urgent: Commons.Color.urgent
  property color blue: accent
  property color green: foreground
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  readonly property var needsRows: Status.needsYouRows(status)
  readonly property int needsCount: Status.needsYouCount(status)
  readonly property string moreText: Status.needsYouMoreText(status)
  readonly property var arrivingRows: Status.arrivingRows(status)
  readonly property var landedRows: Status.landedRows(status, landedCount)
  readonly property bool calm: needsCount === 0 && arrivingRows.length === 0 && landedRows.length === 0

  readonly property var targets: {
    var out = []
    if (!reachable) return out
    var rows = needsRows.concat(moreText !== "" ? [{ key: "needs:more", hash: "" }] : [])
      .concat(arrivingRows).concat(landedRows)
    for (var i = 0; i < rows.length; i++) if (rows[i].key !== "") out.push({ key: rows[i].key, hash: rows[i].hash })
    return out
  }

  signal hovered(string key)
  signal cursorItem(var item)
  // A row acted (its window or folder opened): the popup closes.
  signal ran(string key)

  function hashOf(key) {
    for (var i = 0; i < targets.length; i++) if (targets[i].key === key) return targets[i].hash
    return ""
  }

  // ↵ on a stop: false when it is not one of these or can't act now.
  function activate(key) {
    if (!service || !reachable) return false
    if (key === "needs:more") service.openNeedsYou()
    else if (key.indexOf("landed:") === 0) service.openFolder(hashOf(key))
    else if (key.indexOf("needs:") === 0 || key.indexOf("arr:") === 0) service.showTorrent(hashOf(key))
    else return false
    ran(key)
    return true
  }

  // `s`: the stop's torrent in omaseed.
  function show(key) {
    var hash = hashOf(key)
    if (!service || !reachable || hash === "") return false
    service.showTorrent(hash)
    ran(key)
    return true
  }

  width: parent ? parent.width : implicitWidth
  spacing: Style.space(10)

  component GroupHead: Item {
    id: head
    property string title: ""
    // The skin's kana word for the group (`needsYou`, `arriving`, `landed`).
    property string kanaId: ""
    property int count: 0
    property string aside: ""
    property bool red: false
    readonly property string kanaWord: root.skin.kana(kanaId)

    width: root.width
    implicitHeight: headTitle.implicitHeight

    Row {
      anchors.left: parent.left
      anchors.leftMargin: Style.space(4)
      spacing: Style.space(6)

      // The skin's bar before the title (board 74 `.pop.console .gh::before`), red for needs
      // you where the skin edges what needs you.
      Rectangle {
        visible: root.skin.headBar > 0
        anchors.verticalCenter: parent.verticalCenter
        width: root.skin.headBar
        height: root.skin.headBarHeight
        color: head.red && root.skin.needsEdge ? root.urgent : root.dim
      }

      Text {
        id: headTitle
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: head.title.toUpperCase()
        color: head.red ? root.urgent : root.dim
        font.family: root.skin.labelFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
        font.weight: root.skin.captionWeight(Font.Normal)
        font.letterSpacing: root.skin.token("label", "captionTrack", -1) >= 0
                            ? root.skin.track(root.skin.captionTrack(0), Style.font.caption) : Style.space(1)
        Accessible.role: Accessible.Heading
        Accessible.name: head.title + ", " + head.count
      }

      Text {
        visible: head.kanaWord !== ""
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: head.kanaWord
        color: root.dim
        font.family: root.skin.kanaFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
        Accessible.ignored: true
      }

      Text {
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.skin.numeral(head.count)
        color: root.foreground
        font.family: root.skin.valueFamily(root.fontFamily)
        font.pixelSize: Style.font.caption
      }
    }

    Text {
      visible: head.aside !== ""
      anchors.right: parent.right
      anchors.rightMargin: Style.space(4)
      textFormat: Text.PlainText
      text: head.aside
      color: root.dim
      font.family: root.fontFamily
      font.pixelSize: Style.font.caption
    }
  }

  component TorrentRow: ListRow {
    id: row
    required property var modelData
    property color factColor: root.dim

    title: modelData.name
    aside: modelData.meta
    meta: modelData.fact
    metaColor: factColor
    caption: modelData.caption
    subline: modelData.sentence
    glyph: modelData.glyph
    progress: modelData.progress
    readOnly: modelData.key === "" || !root.reachable
    stacked: true
    skin: root.skin
    cursorColor: root.accent
    hasCursor: modelData.key !== "" && root.cursorKey === modelData.key
    foreground: root.foreground
    dim: root.dim
    fontFamily: root.fontFamily
    // A row with nothing to do on ↵ (a move, a recheck) is drawn at full strength all the same.
    opacity: root.reachable ? 1 : 0.45
    onHasCursorChanged: if (hasCursor) root.cursorItem(row)
    onHovered: if (modelData.key !== "") root.hovered(modelData.key)
    onClicked: root.activate(modelData.key)
  }

  // ====================================================== needs you

  Column {
    visible: root.needsCount > 0
    width: root.width
    spacing: Style.space(2)

    GroupHead { title: "needs you"; kanaId: "needsYou"; count: root.needsCount; aside: Status.needsYouAside(root.status); red: true }

    Repeater {
      model: root.needsRows
      delegate: TorrentRow { glyphColor: root.urgent; factColor: root.urgent; edgeColor: root.urgent }
    }

    CursorSurface {
      id: moreRow
      visible: root.moreText !== ""
      width: root.width
      height: Style.spacing.popupRowHeight
      hasCursor: root.cursorKey === "needs:more"
      foreground: root.foreground
      onHasCursorChanged: if (hasCursor) root.cursorItem(moreRow)

      CursorMark { shown: moreRow.hasCursor && root.skin.cursorMark; color: root.accent }

      Accessible.role: Accessible.Button
      Accessible.name: Status.spoken(root.moreText.replace(" ›", ""))
      Accessible.description: "shortcut n"
      Accessible.ignored: false
      // a11y-ignore A9: a CursorSurface; #13212's kit presses no row, so there is no second press
      Accessible.onPressAction: root.activate("needs:more")

      Text {
        anchors.left: parent.left
        anchors.leftMargin: Style.space(8)
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: root.moreText
        color: root.accent
        font.family: root.fontFamily
        font.pixelSize: Style.font.bodySmall
      }

      Text {
        anchors.right: parent.right
        anchors.rightMargin: Style.space(8)
        anchors.verticalCenter: parent.verticalCenter
        textFormat: Text.PlainText
        text: "n"
        color: root.accent
        font.family: root.fontFamily
        font.pixelSize: Style.font.caption
      }

      MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        enabled: root.reachable
        cursorShape: Qt.PointingHandCursor
        onEntered: root.hovered("needs:more")
        onClicked: root.activate("needs:more")
      }
    }
  }

  // ====================================================== arriving

  Column {
    visible: root.arrivingRows.length > 0
    width: root.width
    spacing: Style.space(2)

    GroupHead { title: "arriving"; kanaId: "arriving"; count: root.arrivingRows.length }

    Repeater {
      model: root.arrivingRows
      delegate: TorrentRow {
        glyphColor: modelData.kind === "download" ? root.blue : root.accent
        progressColor: modelData.kind === "download" ? root.blue : root.accent
      }
    }
  }

  // ====================================================== landed today

  Column {
    visible: root.landedRows.length > 0
    width: root.width
    spacing: Style.space(2)

    GroupHead { title: "landed today"; kanaId: "landed"; count: root.landedRows.length }

    Repeater {
      model: root.landedRows
      delegate: TorrentRow { glyphColor: root.green }
    }
  }

  // ====================================================== all calm

  Text {
    visible: root.calm
    width: root.width
    leftPadding: Style.space(8)
    textFormat: Text.PlainText
    text: Status.calmLine(root.status)
    color: Status.pausedCount(root.status) > 0 ? root.dim : root.green
    font.family: root.fontFamily
    font.pixelSize: Style.font.bodySmall
    wrapMode: Text.WordWrap
    Accessible.role: Accessible.StaticText
    Accessible.name: text
  }
}
