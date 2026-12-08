import QtQuick
import QtQuick.Controls
import Quickshell
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Format.js" as Format
import "Status.js" as Status

// The popup behind the mark (docs/20 §3, board 74 §3): one view, in the shell's card style.
//
//   head      the live mark, "omaseed ↗", the server line (▾ with two servers or more:
//             the servers, ctrl+s) and open omaseed
//   speed     ↓ and ↑, Normal · Turtle · Burst and when the mode ends (SpeedMode.qml,
//             DECISIONS C67 WT1–WT3; `1` `2` `3` pick), then an hour of upload
//   rows      the launcher's rows (MenuRows.qml, C67 WT4): Pause Torrents or Resume Torrents,
//             Add Torrent with what is ready, Search Torrents, Settings; `p` `a` `/` `,`
//   sections  Your share, Keeping alive, In flight, Lately; each folds by its header or
//             `space`, keeps one line while folded, and is remembered
//   foot      widget settings (shift+,) and quit omaseed
//
// Add Torrent opens omaseed's add window with today's .torrent files in ~/Downloads and what
// was on the clipboard when the popup opened; ctrl+v anywhere opens it with what is pasted.
//
// Widget settings swaps the sections for the widget's settings page (SettingsPage.qml,
// docs/21): the manifest's settings, saved through Widget.qml as they change, and a row for
// omaseed's own Settings. `esc` comes back.
//
// Widget.qml owns the bar and the Service; this panel reads `host` and acts through it.
Panel {
  id: root
  moduleName: "chaves.omaseed"
  manageIpc: false

  property var anchorItem: null
  property var host: null
  property var hostWidget: null
  readonly property var barIdentity: hostWidget || root

  readonly property var service: host ? host.service : null
  readonly property var status: service ? service.status : null
  readonly property real now: service ? service.now : Date.now() / 1000
  readonly property var cfg: host ? host.cfg : Status.barOptions({})
  readonly property string state: service ? service.state : "notRunning"
  readonly property bool running: state !== "notRunning"
  readonly property bool reachable: running && state !== "unreachable"
  readonly property bool altOn: service ? service.altOn : false
  // docs/31: burst is green and holds nothing back; turtle and plain alt-speed are yellow.
  readonly property string altKind: service ? service.altKind : "alt"
  readonly property bool altSlows: altOn && altKind !== "burst"
  readonly property var mark: service ? service.markState : Status.markState(null, 0)

  readonly property color foreground: bar ? bar.foreground : Commons.Color.foreground
  readonly property color urgent: bar ? bar.urgent : Commons.Color.urgent
  readonly property color accent: Commons.Color.accent
  readonly property color dim: Qt.darker(foreground, 1.55)
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family
  readonly property color blue: service ? service.blue : accent
  readonly property color green: service ? service.green : foreground
  readonly property color yellow: service ? service.yellow : urgent
  readonly property color downInk: cfg.markColor === "single" ? accent : blue
  readonly property color upInk: cfg.markColor === "single" ? accent : green

  readonly property var server: status && status.server ? status.server : ({})
  readonly property string serverName: String(server.name || "omaseed")
  readonly property var folds: service ? service.folds : ({ share: true, alive: true, flight: false, lately: true })

  // ------------------------------------------------------------- open / close

  function openPanel() {
    if (service) service.now = Date.now() / 1000
    // Each opening starts on the sections; `omarchy-shell chaves.omaseed settings` asks
    // for the page after this.
    page = "main"
    menuPart = ""
    root.controller.show()
    addNote = ""
    probeClipboard()
    Qt.callLater(function() {
      if (root.opened) setCenterHoverRevealSuppressed(true)
      keys.forceActiveFocus()
      // Each opening shows the top (onOpenedChanged), so the cursor starts there too: one
      // left on a row further down would be out of sight, and j k would seem to do nothing.
      // The speed block's stops come first but the cursor starts past them, on the first
      // of the launcher's rows (board 74 `menuRows()`), so ↵ right after opening never
      // changes the speed mode.
      root.cursorKey = root.firstSectionKey()
    })
  }

  function close() {
    setCenterHoverRevealSuppressed(false)
    root.controller.hide()
  }

  // Open (or start) omaseed and let the popup go: the open button, Start omaseed, `o`, the
  // title, and ↵ while the app is not running.
  function openApp() {
    if (service) service.openApp()
    close()
  }

  function toggle() { root.opened ? root.close() : root.openPanel() }

  function switchPanel(direction) {
    if (root.bar && typeof root.bar.switchPanelFrom === "function")
      return root.bar.switchPanelFrom(root.barIdentity, direction)
    return false
  }

  function setCenterHoverRevealSuppressed(value) {
    if (root.bar && typeof root.bar.setCenterHoverRevealSuppressed === "function")
      root.bar.setCenterHoverRevealSuppressed(value)
  }

  onOpenedChanged: if (opened && flick) flick.contentY = 0

  // ------------------------------------------------------------- the servers

  // docs/33 §11 (W2; DECISIONS C13): the server line's ▾ (ctrl+s) opens the servers, the
  // app's shared menu's server rows. "" while closed. ⋯ and the rest of that menu left the
  // popup with C67 WT4: its rows are the launcher's rows now, always in view.
  property string menuPart: ""
  property int menuCursor: -1
  readonly property bool canSwitch: page === "main" && service !== null && service.canSwitch
  readonly property var menuShown: !service || menuPart === "" ? [] : service.serverRows

  function toggleMenu(part) {
    if (part !== "servers" || !canSwitch) return
    if (menuPart === part) { closeMenu(); return }
    menuPart = part
    // The cursor starts on the server the app is on, or on the first row.
    var targets = Status.menuTargets(menuShown)
    menuCursor = targets.length > 0 ? targets[0] : -1
    for (var i = 0; i < targets.length; i++)
      if (menuShown[targets[i]].kind === "radio" && menuShown[targets[i]].checked === true) { menuCursor = targets[i]; break }
    if (flick) flick.contentY = 0
    keys.forceActiveFocus()
  }

  function closeMenu() {
    menuPart = ""
    menuCursor = -1
    keys.forceActiveFocus()
  }

  function moveMenuCursor(dy) {
    var targets = Status.menuTargets(menuShown)
    if (targets.length === 0) return
    var at = targets.indexOf(menuCursor)
    at = at < 0 ? 0 : Math.max(0, Math.min(targets.length - 1, at + dy))
    menuCursor = targets[at]
  }

  // A server switches the app and the popup stays to refill (W1).
  function pickMenu(row) {
    if (!row || !service || row.enabled === false) return
    var effect = Status.menuEffect(row.id)
    if (effect === "switch") service.switchServer(Status.menuServerId(row.id))
    else service.invoke(row.id)
    closeMenu()
    if (effect === "close") close()
  }

  // ------------------------------------------------------------- settings page

  // "main" (the sections) or "settings" (the widget's own settings page).
  property string page: "main"
  property int settingsCursor: 0
  property string settingsNote: ""
  readonly property var settingRows: Status.settingRows()

  function openSettingsPage() {
    menuPart = ""
    page = "settings"
    settingsCursor = 0
    settingsNote = ""
    if (flick) flick.contentY = 0
    keys.forceActiveFocus()
  }

  function backToMain() {
    page = "main"
    if (flick) flick.contentY = 0
    keys.forceActiveFocus()
  }

  function moveSettingsCursor(dy) {
    settingsCursor = Math.max(0, Math.min(settingRows.length, settingsCursor + dy))
  }

  function saveSetting(index, value) {
    var r = settingRows[index]
    if (!r || value === null || value === undefined || value === cfg[r.key]) return
    if (!host || typeof host.saveSetting !== "function") return
    host.saveSetting(r.key, value)
    settingsNote = "saved · " + r.title.toLowerCase() + ": " + Status.settingValueText(r, value)
  }

  function stepSetting(index, dir) {
    settingsCursor = index
    if (index >= settingRows.length) { openAppSettings(); return }
    saveSetting(index, Status.settingStep(settingRows[index], cfg, dir))
  }

  function chooseSetting(index, value) {
    settingsCursor = index
    var r = settingRows[index]
    if (!r || Status.settingInactive(r, cfg)) return
    saveSetting(index, value)
  }

  function openAppSettings() {
    if (service) service.openSettings()
    close()
  }

  // ------------------------------------------------------------- folds

  function folded(id) { return folds[id] === true }

  function setFolded(id, value) {
    if (!service) return
    var next = {}
    for (var k in folds) next[k] = folds[k]
    next[id] = value
    service.setFolds(next)
  }

  function toggleFold(id) {
    setFolded(id, !folded(id))
    cursorKey = "h:" + id
  }

  // `z`: fold every section, or unfold them all when all are folded already.
  function toggleAllFolds() {
    if (!service) return
    var anyOpen = false
    var ids = visibleSections()
    for (var i = 0; i < ids.length; i++) if (!folded(ids[i])) anyOpen = true
    var next = {}
    for (var k in folds) next[k] = folds[k]
    for (var j = 0; j < ids.length; j++) next[ids[j]] = anyOpen
    service.setFolds(next)
    var t = targetAt(cursorKey)
    if (t && t.section !== "speed" && t.section !== "menu") cursorKey = "h:" + t.section
  }

  function visibleSections() {
    if (!running) return []
    var ids = ["share", "alive", "flight"]
    if (cfg.recentCount > 0) ids.push("lately")
    return ids
  }

  // ------------------------------------------------------------- data

  readonly property var speedNow: status && status.speed ? status.speed : ({ dl: 0, up: 0 })
  readonly property var share: status && status.share ? status.share : ({})
  readonly property var weekBars: Status.weekBars(status ? status.week : [])
  readonly property var hour: status && Array.isArray(status.uploadHour) ? status.uploadHour : []
  readonly property var aliveInfo: Status.alive(status, cfg.rareSeeds)
  readonly property var activeRows: status && Array.isArray(status.active) ? status.active.slice(0, 3) : []
  readonly property var recentRows: Status.recent(status, cfg.recentCount)
  readonly property var topRows: status && Array.isArray(status.topSeeders) ? status.topSeeders.slice(0, 2) : []

  // ------------------------------------------------------------- add, pause, quit

  // What is on the clipboard (Status.addable, never a bare hash: a commit id looks the
  // same), read when the popup opens: Add Torrent's detail names it and hands it over.
  property var clipboardSources: []
  // Says why ctrl+v added nothing, on Add Torrent's row, until the next opening.
  property string addNote: ""

  function probeClipboard() {
    clipboardSources = []
    if (service && reachable) service.readClipboard(function(text) { root.clipboardSources = Status.addable(text, false) })
  }

  // ctrl+v: what is pasted goes to the add window (a bare info hash too, #148).
  function paste() {
    if (!service || !reachable) return
    service.readClipboard(function(text) {
      var sources = Status.addable(text, true)
      if (sources.length === 0) { root.addNote = "nothing to add on the clipboard"; return }
      root.service.openAddSheet(sources)
      root.close()
    })
  }

  // A row's key (`p` `a` `/` `,`): run it as its click would.
  function runRow(id) {
    if (running && menuRows) menuRows.run(id)
  }

  // A row ran: pause and resume leave the popup open to show what changed; the others went
  // to omaseed's window.
  function rowRan(id) {
    addNote = ""
    if (id !== "pause" && id !== "resume") close()
  }

  function quitApp() {
    if (service && running) service.invoke("quit")
    close()
  }

  // ------------------------------------------------------------- cursor

  // Every cursor stop in order: the speed block's segments and chips (C67 WT3), then each
  // section's header, then its rows while unfolded.
  readonly property var targets: {
    var out = []
    if (!running) return out
    var speedKeys = speedMode ? speedMode.targets : []
    for (var s = 0; s < speedKeys.length; s++) out.push({ key: speedKeys[s], section: "speed", hash: "" })
    var rowKeys = menuRows ? menuRows.targets : []
    for (var m = 0; m < rowKeys.length; m++) out.push({ key: rowKeys[m], section: "menu", hash: "" })
    var ids = visibleSections()
    for (var i = 0; i < ids.length; i++) {
      var id = ids[i]
      out.push({ key: "h:" + id, section: id, hash: "" })
      if (folded(id)) continue
      if (id === "share")
        for (var t = 0; t < topRows.length; t++) out.push({ key: "top:" + topRows[t].hash, section: id, hash: topRows[t].hash })
      else if (id === "alive")
        for (var v = 0; v < aliveInfo.rows.length; v++) out.push({ key: "alive:" + aliveInfo.rows[v].hash, section: id, hash: aliveInfo.rows[v].hash })
      else if (id === "flight")
        for (var f = 0; f < activeRows.length; f++) out.push({ key: "flight:" + activeRows[f].hash, section: id, hash: activeRows[f].hash })
      else if (id === "lately")
        for (var l = 0; l < recentRows.length; l++) out.push({ key: latelyKey(recentRows[l]), section: id, hash: recentRows[l].hash })
    }
    return out
  }

  property string cursorKey: ""
  // While the shared menu is open its cursor is the only one drawn; the sections keep theirs.
  readonly property string shownCursorKey: menuPart === "" ? cursorKey : ""

  function latelyKey(row) { return "lately:" + row.kind + ":" + row.hash }

  function firstSectionKey() {
    for (var i = 0; i < targets.length; i++) if (targets[i].section !== "speed") return targets[i].key
    return targets.length > 0 ? targets[0].key : ""
  }

  function targetIndex(key) {
    for (var i = 0; i < targets.length; i++) if (targets[i].key === key) return i
    return -1
  }

  function targetAt(key) {
    var i = targetIndex(key)
    return i >= 0 ? targets[i] : null
  }

  function moveCursor(dy) {
    if (targets.length === 0) return
    var i = targetIndex(cursorKey)
    i = i < 0 ? 0 : Math.max(0, Math.min(targets.length - 1, i + dy))
    cursorKey = targets[i].key
  }

  // Keep the cursor on screen: rows report themselves when the cursor lands on them.
  function reveal(item) {
    if (!item || !flick) return
    var p = item.mapToItem(column, 0, 0)
    var margin = Style.space(8)
    if (p.y - margin < flick.contentY) flick.contentY = Math.max(0, p.y - margin)
    else if (p.y + item.height + margin > flick.contentY + flick.height)
      flick.contentY = Math.min(Math.max(0, flick.contentHeight - flick.height), p.y + item.height + margin - flick.height)
  }

  // ↵: a speed mode or a burst's length on the speed block; a launcher's row runs; open the
  // folder on a Lately row; show the torrent on any other row; fold on any other header.
  function activate() {
    if (!running) { openApp(); return }
    var t = targetAt(cursorKey)
    if (!t) return
    if (t.section === "speed") { if (speedMode) speedMode.activate(t.key); return }
    if (t.section === "menu") { if (menuRows) menuRows.activate(t.key); return }
    if (t.key.indexOf("h:") === 0) { toggleFold(t.section); return }
    if (!reachable) return
    if (t.section === "lately") { service.openFolder(t.hash); close() }
    else { service.showTorrent(t.hash); close() }
  }

  function showCursorTorrent() {
    var t = targetAt(cursorKey)
    if (!t || !t.hash || !reachable) return
    service.showTorrent(t.hash)
    close()
  }

  function foldCursorSection() {
    var t = targetAt(cursorKey)
    if (t && t.section !== "speed" && t.section !== "menu") toggleFold(t.section)
  }

  // The key line under the card: every key the popup answers, the ↵ word following the
  // cursor. Keys bright, words dim, unboxed (v2 delta 05).
  function hints() {
    var list
    if (page === "settings") {
      list = [["j k", "move"], ["space ↵", "change"], ["h l", "step"], ["o", "omaseed settings"], ["esc", "back"]]
    } else if (!running) {
      list = [["↵", "start"], ["esc", "close"]]
    } else if (menuPart !== "") {
      list = [["j k", "move"], ["↵", "pick"], ["ctrl+s", "close"], ["esc", "back"]]
    } else {
      var t = targetAt(cursorKey)
      var enter = !t ? "" : (t.section === "speed" ? (t.key.indexOf("len:") === 0 ? "length" : "pick")
                  : t.section === "menu" ? "run" : (t.key.indexOf("h:") === 0 ? "fold"
                  : (t.section === "lately" ? "folder" : "show")))
      list = [["1 2 3", "speeds"], ["p", Status.pausedCount(status) > 0 ? "resume" : "pause"], ["a", "add"],
              ["/", "search"], ["o", "omaseed"], ["j k", "move"], ["space", "fold"], ["z", "fold all"]]
      if (enter !== "") list.push(["↵", enter])
      if (t && t.hash) list.push(["s", "show"])
      if (!reachable) list.push(["r", "retry"])
      if (canSwitch) list.push(["ctrl+s", "servers"])
      list.push(["esc", "close"])
    }
    var bright = foreground.toString()
    var faint = dim.toString()
    var parts = []
    for (var i = 0; i < list.length; i++)
      parts.push("<font color=\"" + bright + "\">" + list[i][0] + "</font> <font color=\"" + faint + "\">" + list[i][1] + "</font>")
    return parts.join("<font color=\"" + faint + "\"> · </font>")
  }

  // ------------------------------------------------------------- card

  KeyboardPanel {
    id: panel
    anchorItem: root.anchorItem
    owner: root.barIdentity
    bar: root.bar
    open: root.opened
    focusTarget: keys
    contentWidth: panel.fittedContentWidth(Style.space(380))
    contentHeight: panel.fittedContentHeight(column.implicitHeight, Style.space(900))

    Item {
      id: keys
      anchors.fill: parent
      focus: true
      Keys.priority: Keys.BeforeItem
      Keys.onPressed: function(event) {
        var ctrl = (event.modifiers & Qt.ControlModifier) !== 0
        var shift = (event.modifiers & Qt.ShiftModifier) !== 0
        var handled = true
        if (root.page === "settings") {
          if (event.key === Qt.Key_Escape) root.backToMain()
          else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab)
            root.switchPanel(shift || event.key === Qt.Key_Backtab ? -1 : 1)
          else if (ctrl) handled = false
          else if (event.key === Qt.Key_Down || event.text === "j") root.moveSettingsCursor(1)
          else if (event.key === Qt.Key_Up || event.text === "k") root.moveSettingsCursor(-1)
          else if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter
                   || event.key === Qt.Key_Right || event.text === "l")
            root.stepSetting(root.settingsCursor, 1)
          else if (event.key === Qt.Key_Left || event.text === "h") {
            if (root.settingsCursor < root.settingRows.length && root.settingRows[root.settingsCursor].type !== "bool")
              root.stepSetting(root.settingsCursor, -1)
          }
          else if (event.text === "o") root.openAppSettings()
          else handled = false
          event.accepted = handled
          return
        }
        // docs/33 §11 change 4: ctrl+s the servers.
        if (ctrl && event.key === Qt.Key_S) { root.toggleMenu("servers"); event.accepted = true; return }
        if (root.menuPart !== "") {
          var menuKey = true
          if (event.key === Qt.Key_Escape) root.closeMenu()
          else if (event.key === Qt.Key_Down || event.text === "j") root.moveMenuCursor(1)
          else if (event.key === Qt.Key_Up || event.text === "k") root.moveMenuCursor(-1)
          else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space)
            root.pickMenu(root.menuShown[root.menuCursor])
          else menuKey = false
          if (menuKey) { event.accepted = true; return }
        }
        var launcher = Status.launcherKey(event.text, shift, menuRows.rows)
        if (event.key === Qt.Key_Escape) root.close()
        else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab)
          root.switchPanel(shift || event.key === Qt.Key_Backtab ? -1 : 1)
        else if (ctrl && event.key === Qt.Key_V) root.paste()
        else if (ctrl) handled = false
        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) root.activate()
        else if (event.key === Qt.Key_Down || event.text === "j") root.moveCursor(1)
        else if (event.key === Qt.Key_Up || event.text === "k") root.moveCursor(-1)
        else if (event.key === Qt.Key_Space) root.foldCursorSection()
        else if (event.text === "o") root.openApp()
        else if (event.text === "A") { if (root.service && root.reachable) root.service.toggleAltSpeed() }
        else if (event.text === "1" || event.text === "2" || event.text === "3")
          speedMode.pick(Status.SPEED_MODES[Number(event.text) - 1])
        else if (event.text === "z") root.toggleAllFolds()
        // Board 74 §8: p a / , run the launcher's rows; shift+, the widget's settings.
        else if (launcher === "widget-settings") root.openSettingsPage()
        else if (launcher !== "") root.runRow(launcher.slice(4))
        else if (event.text === "s") root.showCursorTorrent()
        else if (event.text === "r") { if (root.service && root.running && !root.reachable) root.service.retry() }
        else handled = false
        event.accepted = handled
      }

      Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        interactive: contentHeight > height
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Column {
          id: column
          width: flick.width
          spacing: Style.space(12)

          // ====================================================== head

          Item {
            width: parent.width
            implicitHeight: Math.max(headMark.height, headText.implicitHeight, headButtons.implicitHeight)

            PanelActionButton {
              id: backButton
              visible: root.page === "settings"
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
              bordered: true
              tooltipText: "Back (esc)"
              foreground: root.dim
              hoverColor: root.foreground
              fontFamily: root.fontFamily
              onClicked: root.backToMain()
              // A screen reader (#80): named without the key, which goes in the description.
              // Not `accessibleName` (an Omarchy without PR #13212 would fail to load the
              // widget); where the kit has it, the kit presses and this steps aside, so one
              // press is one click. The same on every kit button below.
              Accessible.role: Accessible.Button
              Accessible.name: "Back"
              Accessible.description: "shortcut esc"
              Accessible.onPressAction: if (!("accessibleName" in backButton)) backButton.clicked()
              LineIcon {
                anchors.centerIn: parent
                size: Style.font.icon
                name: "back"
                color: parent.foreground
              }
            }

            Mark {
              id: headMark
              visible: root.page === "main"
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
              size: Style.font.display
              width: size
              height: size
              opacity: root.mark.dim ? 0.45 : 1
              downLit: root.mark.down
              upLit: root.mark.up
              downColor: root.downInk
              upColor: root.upInk
              offColor: root.mark.dim ? root.foreground : Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.3)
              squareOutline: root.mark.square === "alt" || root.mark.square === "burst" || root.mark.square === "unreachable"
              squareColor: root.mark.square === "alt" ? root.yellow : root.mark.square === "burst" ? root.green
                : (root.mark.square === "error" || root.mark.square === "unreachable" ? root.urgent : root.foreground)
            }

            Column {
              id: headText
              anchors.left: root.page === "settings" ? backButton.right : headMark.right
              anchors.leftMargin: Style.space(12)
              anchors.right: headButtons.left
              anchors.rightMargin: Style.space(8)
              anchors.verticalCenter: parent.verticalCenter
              spacing: Style.space(3)

              Row {
                spacing: Style.space(4)

                Text {
                  id: titleText
                  textFormat: Text.PlainText
                  text: root.page === "settings" ? "Widget settings" : "omaseed"
                  color: root.foreground
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.title
                  font.bold: true
                  // Its click opens omaseed, as the open button does: a screen reader has that
                  // button, so the title is the heading it reads.
                  Accessible.role: Accessible.Heading
                  Accessible.name: text
                }

                LineIcon {
                  visible: root.page === "main"
                  anchors.verticalCenter: titleText.verticalCenter
                  name: "open"
                  size: Style.font.bodySmall
                  color: root.dim
                }
              }

              Row {
                id: serverLine
                width: parent.width
                spacing: Style.space(6)

                // A screen reader (#80): the line as written; with two servers or more it is
                // the servers button its ▾ shows (ctrl+s), and says whether they are open.
                Accessible.role: root.canSwitch ? Accessible.Button : Accessible.StaticText
                // a11y-ignore A6: the server's name and version: it changes when the server does
                Accessible.name: root.page === "settings" ? "omaseed in the bar"
                                 : (root.running ? Status.serverWords(root.status) : "not running")
                Accessible.description: !root.canSwitch ? ""
                                        : (root.menuPart === "servers" ? "servers, open, shortcut ctrl+s" : "servers, shortcut ctrl+s")
                Accessible.onPressAction: root.toggleMenu("servers")

                Rectangle {
                  visible: root.page === "main"
                  anchors.verticalCenter: parent.verticalCenter
                  width: Style.space(6)
                  height: width
                  radius: width / 2
                  color: !root.running ? root.dim : (root.reachable ? root.accent : root.urgent)
                }

                // DECISIONS C20 (#127): the longest form that fits beside the dot and ▾: the
                // engine's version goes first, then "qBittorrent"; the name alone elides.
                readonly property var forms: root.page === "settings" ? ["OMASEED IN THE BAR"]
                  : (root.running ? Status.serverLineForms(root.status) : ["NOT RUNNING"])
                readonly property real room: width - Style.space(12) - (chevron.visible ? chevron.width + spacing : 0)

                Text {
                  id: serverText
                  width: Math.min(implicitWidth, serverLine.room)
                  textFormat: Text.PlainText
                  text: Status.fittingForm(serverLine.forms,
                                           [formFull.implicitWidth, formNoVersion.implicitWidth, formName.implicitWidth],
                                           serverLine.room)
                  color: root.menuPart === "servers" ? root.foreground : root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                  font.letterSpacing: Style.space(1)
                  elide: Text.ElideRight
                }

                // W2: with two servers or more the line takes a click (and ctrl+s) and opens
                // the servers. One server: no ▾ (D19).
                Text {
                  id: chevron
                  visible: root.canSwitch
                  anchors.verticalCenter: parent.verticalCenter
                  textFormat: Text.PlainText
                  text: root.menuPart === "servers" ? "▴" : "▾"
                  color: root.menuPart === "servers" ? root.accent : root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                }
              }
            }

            // The server line's forms measured as drawn (its font, its letter spacing), so the
            // line picks the longest that fits (#127). Never shown.
            Text { id: formFull; visible: false; textFormat: Text.PlainText; font: serverText.font; text: serverLine.forms[0] || "" }
            Text { id: formNoVersion; visible: false; textFormat: Text.PlainText; font: serverText.font; text: serverLine.forms[1] || "" }
            Text { id: formName; visible: false; textFormat: Text.PlainText; font: serverText.font; text: serverLine.forms[2] || "" }

            // Not a dismiss area: the title's and the server line's click. A screen reader has
            // both without it: the open button opens omaseed, the server line is a button itself.
            // a11y-ignore A2: its two targets are published (the open button, the server line)
            MouseArea {
              anchors.fill: headText
              enabled: root.page === "main"
              cursorShape: Qt.PointingHandCursor
              onClicked: function(mouse) {
                var p = mapToItem(serverLine, mouse.x, mouse.y)
                if (root.canSwitch && p.y >= 0 && p.y <= serverLine.height) { root.toggleMenu("servers"); return }
                root.openApp()
              }
            }

            Row {
              id: headButtons
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              spacing: Style.space(6)

              PanelActionButton {
                id: openButton
                visible: root.page === "main"
                bordered: true
                tooltipText: root.running ? "Open omaseed (o)" : "Start omaseed"
                foreground: root.dim
                hoverColor: root.foreground
                fontFamily: root.fontFamily
                onClicked: root.openApp()
                Accessible.role: Accessible.Button
                Accessible.name: root.running ? "Open omaseed" : "Start omaseed"
                Accessible.description: root.running ? "shortcut o" : ""
                Accessible.onPressAction: if (!("accessibleName" in openButton)) openButton.clicked()
                LineIcon {
                  anchors.centerIn: parent
                  size: Style.font.icon
                  name: "mark"
                  color: parent.foreground
                }
              }

              // On the settings page only, the way back; the main page reaches it from the foot.
              PanelActionButton {
                id: gearButton
                visible: root.page === "settings"
                bordered: true
                tooltipText: root.page === "settings" ? "Back to the popup (esc)" : "Widget settings (,)"
                foreground: root.page === "settings" ? root.accent : root.dim
                hoverColor: root.page === "settings" ? root.accent : root.foreground
                fontFamily: root.fontFamily
                onClicked: root.page === "settings" ? root.backToMain() : root.openSettingsPage()
                Accessible.role: Accessible.Button
                Accessible.name: root.page === "settings" ? "Back to the popup" : "Widget settings"
                Accessible.description: root.page === "settings" ? "shortcut esc" : "shortcut ,"
                Accessible.onPressAction: if (!("accessibleName" in gearButton)) gearButton.clicked()
                LineIcon {
                  anchors.centerIn: parent
                  size: Style.font.icon
                  name: "gear"
                  color: parent.foreground
                }
              }
            }
          }

          PanelSeparator { width: parent.width; foreground: root.foreground }

          // ====================================================== the servers (▾)

          MenuList {
            visible: root.page === "main" && root.menuPart !== ""
            width: parent.width
            rows: root.menuShown
            cursorIndex: root.menuCursor
            foreground: root.foreground
            dim: root.dim
            urgent: root.urgent
            accent: root.accent
            fontFamily: root.fontFamily
            onPicked: function(row) { root.pickMenu(row) }
            onHoveredRow: function(index) { root.menuCursor = index }
            onCursorItem: function(item) { root.reveal(item) }
          }

          PanelSeparator {
            visible: root.page === "main" && root.menuPart !== ""
            width: parent.width
            foreground: root.foreground
          }

          // ====================================================== settings page

          SettingsPage {
            visible: root.page === "settings"
            width: parent.width
            cfg: root.cfg
            cursorIndex: root.settingsCursor
            note: root.settingsNote
            foreground: root.foreground
            dim: root.dim
            warn: root.yellow
            fontFamily: root.fontFamily
            onStepped: function(index, dir) { root.stepSetting(index, dir) }
            onChosen: function(index, value) { root.chooseSetting(index, value) }
            onHoveredRow: function(index) { root.settingsCursor = index }
            onAppSettings: root.openAppSettings()
            onCursorItem: function(item) { root.reveal(item) }
          }

          // ====================================================== not running

          Column {
            visible: root.page === "main" && !root.running
            width: parent.width
            spacing: Style.space(10)

            Text {
              width: parent.width
              textFormat: Text.PlainText
              Accessible.role: Accessible.StaticText
              Accessible.name: text
              text: "omaseed is not running."
              color: root.foreground
              font.family: root.fontFamily
              font.pixelSize: Style.font.body
              wrapMode: Text.WordWrap
            }

            Text {
              width: parent.width
              textFormat: Text.PlainText
              Accessible.role: Accessible.StaticText
              Accessible.name: text
              text: "The widget shows what the app reports."
              color: root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.bodySmall
              wrapMode: Text.WordWrap
            }

            Button {
              id: startButton
              text: "Start omaseed"
              bordered: true
              hasCursor: true
              foreground: root.accent
              fontFamily: root.fontFamily
              onClicked: root.openApp()
              Accessible.role: Accessible.Button
              Accessible.name: "Start omaseed"
              Accessible.description: "shortcut enter"
              Accessible.onPressAction: if (!("accessibleName" in startButton)) startButton.clicked()
            }
          }

          // ====================================================== speed

          Column {
            visible: root.page === "main" && root.running
            width: parent.width
            spacing: Style.space(10)

            // Board 74 §2 (DECISIONS C67 WT1–WT3): ↓ ↑ and Normal · Turtle · Burst.
            SpeedMode {
              id: speedMode
              width: parent.width
              status: root.status
              reachable: root.reachable
              speed: root.speedNow
              service: root.service
              cursorKey: root.shownCursorKey
              foreground: root.foreground
              dim: root.dim
              accent: root.accent
              green: root.green
              yellow: root.yellow
              downInk: root.downInk
              upInk: root.upInk
              fontFamily: root.fontFamily
              onHovered: function(key) { root.cursorKey = key }
              onCursorItem: function(item) { root.reveal(item) }
            }

            Column {
              visible: root.reachable && Status.sparkVisible(root.hour)
              width: parent.width
              spacing: Style.space(4)

              Sparkline {
                width: parent.width
                height: Style.space(34)
                points: root.hour
                color: root.upInk
              }

              Item {
                width: parent.width
                height: sparkCaption.implicitHeight
                // The two lines under the sparkline, in words; the sparkline draws the same.
                Accessible.role: Accessible.StaticText
                // a11y-ignore A6: a label, not a control; a screen reader reads it when it gets there, and its changes are not announced
                Accessible.name: "upload, last hour: now " + Format.speed(root.hour.length > 0 ? root.hour[root.hour.length - 1] : 0)
                                 + ", peak " + Format.speed(Status.peak(root.hour))

                Text {
                  id: sparkCaption
                  textFormat: Text.PlainText
                  text: "upload · last hour"
                  color: root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                }

                Text {
                  anchors.right: parent.right
                  textFormat: Text.PlainText
                  text: "now " + Format.speed(root.hour.length > 0 ? root.hour[root.hour.length - 1] : 0)
                        + " · peak " + Format.speed(Status.peak(root.hour))
                  color: root.dim
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                }
              }
            }
          }

          // ====================================================== the launcher's rows

          // Board 74 §3 (DECISIONS C67 WT4): Pause or Resume, Add, Search, Settings.
          MenuRows {
            id: menuRows
            visible: root.page === "main" && root.running
            width: parent.width
            status: root.status
            reachable: root.reachable
            clipboard: root.clipboardSources
            note: root.addNote
            service: root.service
            cursorKey: root.shownCursorKey
            foreground: root.foreground
            dim: root.dim
            accent: root.accent
            fontFamily: root.fontFamily
            onHovered: function(key) { root.cursorKey = key }
            onCursorItem: function(item) { root.reveal(item) }
            onRan: function(id) { root.rowRan(id) }
          }

          // ====================================================== warnings

          // I7: peers cannot connect in. The fix, in words, and where.
          Notice {
            visible: root.page === "main" && root.reachable && root.status && root.status.reachable === "firewalled"
            width: parent.width
            title: "Peers cannot reach you"
            detail: "qBittorrent reports its port as firewalled, so only peers you reach first can download from you. Forward the listening port on your router, or turn on UPnP / NAT-PMP in omaseed › Settings › qBittorrent › Connection."
            rule: root.urgent
            foreground: root.foreground
            fontFamily: root.fontFamily
          }

          Notice {
            visible: root.page === "main" && root.running && !root.reachable
            width: parent.width
            title: Status.unreachableLine(root.server)
            spokenTitle: root.server.error ? "unreachable, " + root.server.error : "unreachable"
            detail: "Showing the last known state. Press r to retry now."
            rule: root.urgent
            foreground: root.foreground
            fontFamily: root.fontFamily
            action: "Retry"
            onActionClicked: if (root.service) root.service.retry()
          }

          // ====================================================== sections

          Repeater {
            model: root.page === "main" ? root.visibleSections() : []

            delegate: Column {
              id: sectionBlock
              required property string modelData
              width: column.width
              spacing: Style.space(12)

              PanelSeparator { width: parent.width; foreground: root.foreground }

              Loader {
                width: parent.width
                sourceComponent: sectionBlock.modelData === "share" ? shareSection
                  : sectionBlock.modelData === "alive" ? aliveSection
                  : sectionBlock.modelData === "flight" ? flightSection
                  : latelySection
              }
            }
          }

          PanelSeparator { visible: root.page === "main"; width: parent.width; foreground: root.foreground }

          // ====================================================== foot

          // Board 74 `popup()`: widget settings (shift+,) and quit omaseed, where ⋯ had them.
          Foot {
            visible: root.page === "main"
            width: parent.width
            running: root.running
            dim: root.dim
            accent: root.accent
            fontFamily: root.fontFamily
            onWidgetSettings: root.openSettingsPage()
            onQuit: root.quitApp()
          }

          // ====================================================== keys

          Text {
            width: parent.width
            textFormat: Text.StyledText
            text: root.hints()
            font.family: root.fontFamily
            font.pixelSize: Style.font.caption
            wrapMode: Text.WordWrap
            lineHeight: 1.3
          }
        }
      }
    }
  }

  // ---------------------------------------------------------------- Your share

  Component {
    id: shareSection

    Section {
      title: "Your share"
      summary: Status.shareSummary(root.status)
      folded: root.folded("share")
      hasCursor: root.shownCursorKey === "h:share"
      foreground: root.foreground
      fontFamily: root.fontFamily
      onToggled: root.toggleFold("share")
      onHovered: root.cursorKey = "h:share"
      onHasCursorChanged: if (hasCursor) root.reveal(this)

      Row {
        spacing: Style.space(28)
        opacity: root.reachable ? 1 : 0.45

        Stat {
          value: Format.size(root.share.sessionUp)
          caption: "Given"
          valueSize: Style.font.title
          foreground: root.foreground
          fontFamily: root.fontFamily
        }

        Stat {
          value: Format.size(root.share.sessionDown)
          caption: "Taken"
          valueSize: Style.font.title
          foreground: root.foreground
          fontFamily: root.fontFamily
        }

        Stat {
          value: Format.ratio(root.share.sessionRatio)
          caption: "Ratio"
          valueSize: Style.font.title
          foreground: root.foreground
          fontFamily: root.fontFamily
        }
      }

      // The week: seven days of upload, today in the accent.
      Row {
        id: week
        visible: root.weekBars.length > 0
        width: parent.width
        spacing: Style.space(4)
        opacity: root.reachable ? 1 : 0.45
        readonly property real barWidth: (width - spacing * (Math.max(1, root.weekBars.length) - 1)) / Math.max(1, root.weekBars.length)

        Repeater {
          model: root.weekBars
          delegate: Column {
            required property var modelData
            width: week.barWidth
            spacing: Style.space(4)

            Item {
              width: parent.width
              height: Style.space(32)

              Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: Math.max(Style.space(2), parent.height * modelData.height)
                color: modelData.today ? root.upInk : Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.18)
              }
            }

            Text {
              width: parent.width
              horizontalAlignment: Text.AlignHCenter
              textFormat: Text.PlainText
              text: modelData.day
              color: modelData.today ? root.foreground : root.dim
              font.family: root.fontFamily
              font.pixelSize: Style.font.caption
            }
          }
        }
      }

      Text {
        width: parent.width
        textFormat: Text.PlainText
        text: Status.shareFacts(root.status)
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.bodySmall
        wrapMode: Text.WordWrap
        opacity: root.reachable ? 1 : 0.45
        Accessible.role: Accessible.StaticText
        // a11y-ignore A6: a label, not a control; a screen reader reads it when it gets there, and its changes are not announced
        Accessible.name: Status.spoken(text)
      }

      Text {
        visible: root.topRows.length > 0
        textFormat: Text.PlainText
        text: "TOP SEEDERS TODAY"
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.caption
        font.letterSpacing: Style.space(1)
        Accessible.role: Accessible.Heading
        Accessible.name: "Top seeders today"
      }

      Repeater {
        model: root.topRows
        delegate: ListRow {
          required property var modelData
          title: String(modelData.name || "")
          meta: Format.size(modelData.uploaded) + " · ratio " + Format.ratio(modelData.ratio)
          readOnly: !root.reachable
          hasCursor: root.shownCursorKey === "top:" + modelData.hash
          foreground: root.foreground
          fontFamily: root.fontFamily
          onHovered: root.cursorKey = "top:" + modelData.hash
          onClicked: { root.service.showTorrent(modelData.hash); root.close() }
          onHasCursorChanged: if (hasCursor) root.reveal(this)
        }
      }
    }
  }

  // ---------------------------------------------------------------- Keeping alive

  Component {
    id: aliveSection

    Section {
      title: "Keeping alive"
      summary: Status.aliveSummary(root.aliveInfo)
      folded: root.folded("alive")
      hasCursor: root.shownCursorKey === "h:alive"
      foreground: root.foreground
      fontFamily: root.fontFamily
      onToggled: root.toggleFold("alive")
      onHovered: root.cursorKey = "h:alive"
      onHasCursorChanged: if (hasCursor) root.reveal(this)

      Row {
        spacing: Style.space(8)
        opacity: root.reachable ? 1 : 0.45
        Accessible.role: Accessible.StaticText
        Accessible.name: String(root.aliveInfo.held) + " " + heldWords.text

        Text {
          anchors.baseline: heldWords.baseline
          textFormat: Text.PlainText
          text: String(root.aliveInfo.held)
          color: root.accent
          font.family: root.fontFamily
          font.pixelSize: Style.font.heading
        }

        Text {
          id: heldWords
          textFormat: Text.PlainText
          text: (root.aliveInfo.held === 1 ? "torrent" : "torrents") + " you hold with "
                + root.cfg.rareSeeds + " or fewer seeds"
          color: root.dim
          font.family: root.fontFamily
          font.pixelSize: Style.font.bodySmall
        }
      }

      Flow {
        visible: root.aliveInfo.held > 0
        width: parent.width
        spacing: Style.space(6)
        opacity: root.reachable ? 1 : 0.45

        Repeater {
          model: [
            { n: root.aliveInfo.onlyYou, words: "only you" },
            { n: root.aliveInfo.plusOne, words: "you + one" },
            { n: root.aliveInfo.peers, words: "peers waiting" },
            { n: root.aliveInfo.quiet, words: "nobody has asked for in a month" }
          ]
          delegate: Rectangle {
            required property var modelData
            Accessible.role: Accessible.StaticText
            Accessible.name: String(modelData.n) + " " + modelData.words
            width: tallyRow.implicitWidth + Style.space(12)
            height: tallyRow.implicitHeight + Style.space(6)
            color: "transparent"
            border.width: 1
            border.color: Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.25)
            radius: Style.cornerRadius

            Row {
              id: tallyRow
              anchors.centerIn: parent
              spacing: Style.space(5)

              Text {
                textFormat: Text.PlainText
                text: String(modelData.n)
                color: root.accent
                font.family: root.fontFamily
                font.pixelSize: Style.font.bodySmall
              }

              Text {
                textFormat: Text.PlainText
                text: modelData.words
                color: root.foreground
                font.family: root.fontFamily
                font.pixelSize: Style.font.bodySmall
              }
            }
          }
        }
      }

      Repeater {
        model: root.aliveInfo.rows
        delegate: ListRow {
          required property var modelData
          title: String(modelData.name || "")
          meta: Status.aliveRowText(modelData)
          metaColor: modelData.seeds <= 1 ? root.accent : root.dim
          readOnly: !root.reachable
          hasCursor: root.shownCursorKey === "alive:" + modelData.hash
          foreground: root.foreground
          fontFamily: root.fontFamily
          onHovered: root.cursorKey = "alive:" + modelData.hash
          onClicked: { root.service.showTorrent(modelData.hash); root.close() }
          onHasCursorChanged: if (hasCursor) root.reveal(this)
        }
      }
    }
  }

  // ---------------------------------------------------------------- In flight

  Component {
    id: flightSection

    Section {
      title: "In flight"
      summary: Status.activeSummary(root.status)
      folded: root.folded("flight")
      hasCursor: root.shownCursorKey === "h:flight"
      foreground: root.foreground
      fontFamily: root.fontFamily
      onToggled: root.toggleFold("flight")
      onHovered: root.cursorKey = "h:flight"
      onHasCursorChanged: if (hasCursor) root.reveal(this)

      Text {
        visible: root.activeRows.length === 0
        textFormat: Text.PlainText
        text: "nothing in flight"
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.bodySmall
        leftPadding: Style.space(8)
        Accessible.role: Accessible.StaticText
        Accessible.name: text
      }

      Repeater {
        model: root.activeRows
        delegate: ListRow {
          required property var modelData
          title: String(modelData.name || "")
          meta: Format.percent(modelData.progress) + " · " + Format.eta(modelData.eta)
          progress: Number(modelData.progress) || 0
          progressColor: root.altSlows ? root.yellow : root.downInk
          readOnly: !root.reachable
          hasCursor: root.shownCursorKey === "flight:" + modelData.hash
          foreground: root.foreground
          fontFamily: root.fontFamily
          onHovered: root.cursorKey = "flight:" + modelData.hash
          onClicked: { root.service.showTorrent(modelData.hash); root.close() }
          onHasCursorChanged: if (hasCursor) root.reveal(this)
        }
      }
    }
  }

  // ---------------------------------------------------------------- Lately

  Component {
    id: latelySection

    Section {
      title: "Lately"
      summary: Status.recentSummary(root.status, root.cfg.recentCount, root.now)
      folded: root.folded("lately")
      hasCursor: root.shownCursorKey === "h:lately"
      foreground: root.foreground
      fontFamily: root.fontFamily
      onToggled: root.toggleFold("lately")
      onHovered: root.cursorKey = "h:lately"
      onHasCursorChanged: if (hasCursor) root.reveal(this)

      Text {
        visible: root.recentRows.length === 0
        textFormat: Text.PlainText
        text: "nothing finished yet"
        color: root.dim
        font.family: root.fontFamily
        font.pixelSize: Style.font.bodySmall
        leftPadding: Style.space(8)
        Accessible.role: Accessible.StaticText
        Accessible.name: text
      }

      Repeater {
        model: root.recentRows
        delegate: ListRow {
          required property var modelData
          readonly property string key: root.latelyKey(modelData)
          title: String(modelData.name || "")
          subline: Status.recentMeta(modelData, root.now)
          leading: modelData.kind === "milestone" ? "mark" : "check"
          leadingColor: modelData.kind === "milestone" ? root.upInk : root.green
          badge: modelData.kind === "milestone" ? Format.milestone(Number(modelData.ratio)) : ""
          badgeColor: root.accent
          readOnly: !root.reachable
          hasCursor: root.shownCursorKey === key
          foreground: root.foreground
          fontFamily: root.fontFamily
          onHovered: root.cursorKey = key
          onClicked: {
            if (modelData.path) root.service.openFolder(modelData.hash)
            else root.service.showTorrent(modelData.hash)
            root.close()
          }
          onHasCursorChanged: if (hasCursor) root.reveal(this)
        }
      }
    }
  }
}
