import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Status.js" as Status

// The launcher's rows under the speed block (board 74 §3, DECISIONS C67 WT4): Pause Torrents
// (Resume Torrents · N held while a pause is held, C36 M10), Add Torrent with what is ready
// (today's .torrent files, what is on the clipboard), Search Torrents, Settings. Each row has
// its glyph, the launcher's words, its detail and its key at the right.
//
// What each does, through `service` (Service.qml): pause and resume `Invoke`, Add the add
// window with what is ready (`OpenAddSheet`), Search and Settings omaseed's own pages
// (`ActivateAction`). Rows that need the server are inert while it doesn't answer; Settings
// never is.
//
// The cursor's stops are `targets` ("row:pause" or "row:resume", "row:add", "row:search",
// "row:settings"); the popup puts them after the speed block's, opens on `openingKey` and
// hands ↵ to `activate`.
Column {
  id: root

  property var status: null
  property bool reachable: false
  // The sources on the clipboard when the popup opened (Status.addable).
  property var clipboard: []
  // Said on Add Torrent's row in place of its detail ("nothing to add on the clipboard").
  property string note: ""
  // Acts through it: invoke(id), openAddSheet(sources), openSearch(), openSettings().
  property var service: null
  property string cursorKey: ""

  property color foreground: Commons.Color.foreground
  property color dim: Qt.darker(foreground, 1.55)
  property color accent: Commons.Color.accent
  property string fontFamily: Style.font.family
  // omaseed's skin (Skin.qml, C67 WT9); Omarchy's without one.
  property Skin skin: Skin {}

  readonly property var rows: Status.launcherRows(status, clipboard, reachable).map(function(r) {
    if (r.id !== "add" || note === "") return r
    return Object.assign({}, r, { detail: note, ready: false })
  })
  readonly property var targets: rows.filter(function(r) { return r.live }).map(function(r) { return "row:" + r.id })
  // Where the popup's cursor opens: the first row that changes nothing (Add Torrent; Settings
  // while the server doesn't answer), never Pause or Resume, so ↵ right after opening
  // stops nothing. "" with none.
  readonly property string openingKey: {
    for (var i = 0; i < targets.length; i++)
      if (targets[i] !== "row:pause" && targets[i] !== "row:resume") return targets[i]
    return ""
  }

  signal hovered(string key)
  signal cursorItem(var item)
  // A row ran; the popup closes unless it was pause or resume.
  signal ran(string id)

  function rowById(id) {
    for (var i = 0; i < rows.length; i++) if (rows[i].id === id) return rows[i]
    return null
  }

  // Runs a row by its id; false when it is not there or can't run now.
  function run(id) {
    var r = rowById(id)
    if (!r || !r.live || !service) return false
    if (id === "pause" || id === "resume") service.invoke(id)
    else if (id === "add") service.openAddSheet(Status.addReady(status, clipboard))
    else if (id === "search") service.openSearch()
    else if (id === "settings") service.openSettings()
    else return false
    ran(id)
    return true
  }

  function activate(key) {
    return key.indexOf("row:") === 0 ? run(key.slice(4)) : false
  }

  width: parent ? parent.width : implicitWidth
  spacing: Style.space(2)

  Repeater {
    model: root.rows

    delegate: CursorSurface {
      id: row
      required property var modelData
      readonly property string key: "row:" + modelData.id

      width: root.width
      height: Style.spacing.popupRowHeight
      hasCursor: root.cursorKey === row.key
      foreground: root.foreground
      opacity: row.modelData.live ? 1 : 0.45
      onHasCursorChanged: if (hasCursor) root.cursorItem(row)

      CursorMark { shown: row.hasCursor && root.skin.cursorMark; color: root.accent }

      // A screen reader (#80): a button named by the launcher's words, its detail and key as
      // the description. Not `accessibleName` (an Omarchy without PR #13212 would fail to load
      // the widget); `ignored`: with #13212 the kit leaves an unnamed CursorSurface out. The
      // kit presses no CursorSurface, so no guard.
      Accessible.role: Accessible.Button
      Accessible.name: row.modelData.label
      Accessible.description: (row.modelData.detail !== "" ? Status.spoken(row.modelData.detail) + ", " : "")
                              + "shortcut " + row.modelData.key
      Accessible.ignored: false
      // a11y-ignore A9: a CursorSurface; #13212's kit presses no row, so there is no second press
      Accessible.onPressAction: root.run(row.modelData.id)

      Text {
        id: glyph
        anchors.left: parent.left
        anchors.leftMargin: Style.space(8)
        anchors.verticalCenter: parent.verticalCenter
        width: Style.font.body
        horizontalAlignment: Text.AlignHCenter
        textFormat: Text.PlainText
        text: row.modelData.glyph
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.body
      }

      // The launcher's words in the skin's label voice, and its kana word where it has one
      // (board 74 `.pop.console .mrow .lb`, `.kana`): Add, Search and Settings; none is
      // invented for Pause or Resume.
      Row {
        anchors.left: glyph.right
        anchors.leftMargin: Style.space(10)
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, aside.x - x - Style.space(10))
        clip: true
        spacing: Style.space(6)

        Text {
          id: labelText
          width: Math.min(implicitWidth, parent.width)
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: root.skin.cased(row.modelData.label, root.skin.labelUpper)
          color: root.foreground
          font.family: root.skin.labelFamily(root.fontFamily)
          font.pixelSize: Style.font.body
          font.weight: root.skin.labelWeight
          font.letterSpacing: root.skin.track(root.skin.labelTrack, Style.font.body)
          elide: Text.ElideRight
        }

        Text {
          readonly property string word: root.skin.kana(row.modelData.id)
          // Whole or not at all: a kana cut in half reads as another word.
          visible: word !== "" && labelText.implicitWidth + parent.spacing + implicitWidth <= parent.width
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: word
          color: root.dim
          font.family: root.skin.kanaFamily(root.fontFamily)
          font.pixelSize: Style.font.bodySmall
          Accessible.ignored: true
        }
      }

      Row {
        id: aside
        anchors.right: parent.right
        anchors.rightMargin: Style.space(8)
        anchors.verticalCenter: parent.verticalCenter
        spacing: Style.space(10)

        Text {
          visible: text !== ""
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: row.modelData.detail + (row.modelData.ready ? " ›" : "")
          color: row.modelData.ready ? root.accent : root.dim
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
        }

        Text {
          anchors.verticalCenter: parent.verticalCenter
          textFormat: Text.PlainText
          text: row.modelData.key
          color: root.accent
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
        }
      }

      MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        enabled: row.modelData.live
        cursorShape: Qt.PointingHandCursor
        onEntered: root.hovered(row.key)
        onClicked: root.run(row.modelData.id)
      }
    }
  }
}
