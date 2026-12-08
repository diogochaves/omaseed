import QtQuick
import QtQuick.Controls
import Quickshell
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Status.js" as Status

// The popup behind the mark (docs/20 §3, board 74 §3): one view, in the shell's card style.
//
//   head      the live mark, "omaseed ↗", the server line (▾ with two servers or more:
//             the servers, ctrl+s), open omaseed and the gear (the widget's settings,
//             shift+,; on that page the way back)
//   ask       while an agent asks: its words and wait, "show the ask ↵" (AskBand.qml,
//             DECISIONS C67 WT7); never an answer
//   speed     ↓ and ↑, Normal · Turtle · Burst and when the mode ends (SpeedMode.qml,
//             C67 WT1–WT3; `1` `2` `3` pick), and the library's sentence under it
//   rows      the launcher's rows (MenuRows.qml, C67 WT4): Pause Torrents or Resume Torrents,
//             Add Torrent with what is ready, Search Torrents, Settings; `p` `a` `/` `,`
//   groups    needs you (only while any; `n` the rest in omaseed), arriving, landed today,
//             or one calm line (Groups.qml, C67 WT5, WT6); ↵ shows a torrent or opens a
//             landed one's folder, `s` shows it
//   foot      "keys ?" (the key lines under it, hidden at first; `?` anywhere) and the
//             button "quit omaseed", the last j/k stop (C67, amended 2026-12-08)
//
// Every block (speeds, the rows as TORRENTS, each group) folds from its head (FoldHead.qml,
// C67 amended 2026-12-08): a click, `space` or ↵ on the head, `z` for all; folded it keeps
// one dim line. The Service remembers the folds (folds.json) across openings and restarts.
//
// Your share, Keeping alive, In flight, Lately and the hour of upload are gone (WT5).
//
// Add Torrent opens omaseed's add window with today's .torrent files in ~/Downloads and what
// was on the clipboard when the popup opened; ctrl+v anywhere opens it with what is pasted.
//
// The gear (or shift+,) swaps the main page for the widget's settings page (SettingsPage.qml,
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
  // omaseed's skin (Skin.qml, C67 WT9), read by the Service; Omarchy's without one.
  readonly property Skin skin: service ? service.skin : omarchySkin
  readonly property Skin omarchySkin: Skin {}
  readonly property color blue: service ? service.blue : accent
  readonly property color green: service ? service.green : foreground
  readonly property color yellow: service ? service.yellow : urgent
  readonly property color downInk: cfg.markColor === "single" ? accent : blue
  readonly property color upInk: cfg.markColor === "single" ? accent : green

  readonly property var server: status && status.server ? status.server : ({})
  readonly property bool askOpen: running && Status.askOpen(status)
  readonly property int needsYouCount: running ? Status.needsYouCount(status) : 0

  // The ask band's wait counts in seconds while the popup shows it; the status file is
  // written only when something changes.
  property real clock: now
  Timer {
    interval: 1000
    repeat: true
    running: root.opened && root.askOpen
    triggeredOnStart: true
    onTriggered: root.clock = Date.now() / 1000
  }
  readonly property string serverName: String(server.name || "omaseed")

  // ------------------------------------------------------------- open / close

  function openPanel() {
    if (service) service.now = Date.now() / 1000
    // Each opening starts on the main page; `omarchy-shell chaves.omaseed settings` asks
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
      // It starts on the first row that changes nothing (MenuRows.openingKey: Add Torrent),
      // past the speed block and Pause or Resume, so ↵ right after opening never changes
      // the speed mode or stops anything.
      root.cursorMoved = false
      root.cursorKey = root.openingKey()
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

  // The head's button `id` as Status.headButtons has it on this page, null when not drawn.
  function headButtonSpec(id) {
    var list = Status.headButtons(page, running)
    for (var i = 0; i < list.length; i++) if (list[i].id === id) return list[i]
    return null
  }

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

  // "main" (the speed block and the rows) or "settings" (the widget's own settings page).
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

  // ------------------------------------------------------------- data

  readonly property var speedNow: status && status.speed ? status.speed : ({ dl: 0, up: 0 })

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

  // ------------------------------------------------------------- cursor

  // Every cursor stop in order (Status.popupStops): the ask band, the speed block's head and
  // its segments and chips (C67 WT3), the rows' head and the launcher's rows, then the
  // groups' heads and rows; a folded block keeps only its head. A stop with a `hash` is a
  // torrent's row (`s` shows it).
  readonly property var targets: {
    if (!running) return []
    return Status.popupStops({
      ask: askOpen,
      speed: speedMode ? speedMode.targets : [],
      menu: menuRows ? menuRows.targets : [],
      groups: groups ? groups.targets : [],
      folds: folds,
      quit: true
    })
  }

  // ------------------------------------------------------------- folds

  // C67, amended 2026-12-08: every block folds from its head, remembered by the Service in
  // folds.json (one per bar, so all of them agree); without a Service, for this popup only.
  property var localFolds: Status.foldsFrom({})
  readonly property var folds: service ? service.folds : localFolds

  function isFolded(id) { return Status.folded(folds, id) }

  function setFolds(next) {
    // Folding the block the cursor is in leaves the cursor on its head.
    var t = targetAt(cursorKey)
    if (t && t.section !== "fold" && t.block !== "" && Status.folded(next, t.block)) cursorKey = Status.foldKey(t.block)
    if (service) service.setFolds(next)
    else localFolds = next
  }

  function toggleFold(id) { setFolds(Status.toggleFold(folds, id)) }

  // The key lines under the foot: folded (hidden) at first, `?` or the foot's "keys" button
  // shows them, folds.json remembers (C67, amended 2026-12-08).
  readonly property bool keysShown: !isFolded(Status.KEYS_FOLD)
  function toggleKeys() { toggleFold(Status.KEYS_FOLD) }

  // `z`: fold every block drawn, or open them all when all are folded.
  function toggleAllFolds() {
    var ids = targets.filter(function(t) { return t.section === "fold" }).map(function(t) { return t.block })
    setFolds(Status.foldAll(folds, ids))
  }

  // `space`: fold or unfold the block whose head has the cursor.
  function foldAtCursor() {
    var id = Status.foldOf(cursorKey)
    if (id !== "") toggleFold(id)
  }

  property string cursorKey: ""
  // While the shared menu is open its cursor is the only one drawn; the rows keep theirs.
  readonly property string shownCursorKey: menuPart === "" ? cursorKey : ""

  // Where the cursor opens: the first of the launcher's rows that changes nothing, never a
  // speed segment or Pause/Resume, never a head; with the rows folded, the first head.
  function openingKey() {
    return Status.openingStop(targets, menuRows ? menuRows.openingKey : "", folds)
  }

  function targetIndex(key) {
    for (var i = 0; i < targets.length; i++) if (targets[i].key === key) return i
    return -1
  }

  function targetAt(key) {
    var i = targetIndex(key)
    return i >= 0 ? targets[i] : null
  }

  // The person moved the cursor (a key or the mouse): the opening key no longer follows.
  property bool cursorMoved: false
  function moveCursorTo(key) {
    cursorMoved = true
    cursorKey = key
  }

  // Opened before the status arrived (omaseed starting), the cursor sat on Settings, the only
  // row live then: once the status comes, it goes where an opening puts it, unless the
  // person has moved it since.
  Connections {
    target: menuRows
    function onOpeningKeyChanged() {
      if (root.opened && root.page === "main" && !root.cursorMoved) root.cursorKey = root.openingKey()
    }
  }

  function moveCursor(dy) {
    cursorMoved = true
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

  // ↵: a speed mode or a burst's length on the speed block; a launcher's row runs; the ask
  // band brings the ask forward; a group's row shows its torrent or opens its folder.
  function activate() {
    if (!running) { openApp(); return }
    var t = targetAt(cursorKey)
    if (!t) return
    if (t.section === "fold") { toggleFold(t.block); return }
    if (t.section === "ask") { askBand.activate(); return }
    if (t.section === "speed") { if (speedMode) speedMode.activate(t.key); return }
    if (t.section === "menu") { if (menuRows) menuRows.activate(t.key); return }
    if (t.section === "groups") { groups.activate(t.key); return }
    if (t.section === "foot") { foot.quitNow(); return }
  }

  function showCursorTorrent() {
    var t = targetAt(cursorKey)
    if (!t || !t.hash || !reachable) return
    groups.show(t.key)
  }

  // `n` (C67 WT5): omaseed on its needs-you group, while anything needs you.
  function openNeedsYou() {
    if (!service || !reachable || needsYouCount === 0) return
    service.openNeedsYou()
    close()
  }

  // The key lines under the foot (Status.popupKeys): every key the popup answers, none
  // following the cursor, so they never re-wrap as it moves (C67, amended 2026-12-08). Keys
  // bright, words dim, unboxed (v2 delta 05).
  function hints() {
    var list = Status.popupKeys({ page: page, running: running, menuOpen: menuPart !== "",
                                  paused: Status.pausedCount(status) > 0, needsYou: needsYouCount > 0,
                                  reachable: reachable, canSwitch: canSwitch })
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
        // `?` shows or hides the key lines, on every page and over the servers' list.
        if (!ctrl && event.text === "?") { root.toggleKeys(); event.accepted = true; return }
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
        else if (event.key === Qt.Key_Space) root.foldAtCursor()
        else if (event.text === "z") root.toggleAllFolds()
        else if (event.key === Qt.Key_Down || event.text === "j") root.moveCursor(1)
        else if (event.key === Qt.Key_Up || event.text === "k") root.moveCursor(-1)
        else if (event.text === "o") root.openApp()
        else if (event.text === "A") { if (root.service && root.reachable) root.service.toggleAltSpeed() }
        else if (event.text === "1" || event.text === "2" || event.text === "3")
          speedMode.pick(Status.SPEED_MODES[Number(event.text) - 1])
        // Board 74 §8: p a / , run the launcher's rows; shift+, the widget's settings.
        else if (launcher === "widget-settings") root.openSettingsPage()
        else if (launcher !== "") root.runRow(launcher.slice(4))
        else if (event.text === "s") root.showCursorTorrent()
        else if (event.text === "n") root.openNeedsYou()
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
                : (root.mark.square === "needsYou" || root.mark.square === "unreachable" ? root.urgent : root.foreground)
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
                  text: root.skin.cased(root.page === "settings" ? "Widget settings" : "omaseed", root.skin.titleUpper)
                  color: root.foreground
                  font.family: root.skin.labelFamily(root.fontFamily)
                  font.pixelSize: Style.font.title
                  font.weight: root.skin.titleWeight
                  font.letterSpacing: root.skin.track(root.skin.titleTrack, Style.font.title)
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

              // Open omaseed, then the gear (C67, amended 2026-12-08): the widget's own
              // settings, and on that page the way back. Their words: Status.headButtons.
              PanelActionButton {
                id: openButton
                readonly property var spec: root.headButtonSpec("open")
                visible: spec !== null
                bordered: true
                tooltipText: spec ? spec.tooltip : ""
                foreground: root.dim
                hoverColor: root.foreground
                fontFamily: root.fontFamily
                onClicked: root.openApp()
                Accessible.role: Accessible.Button
                Accessible.name: spec ? spec.name : ""
                Accessible.description: spec ? spec.description : ""
                Accessible.onPressAction: if (!("accessibleName" in openButton)) openButton.clicked()
                LineIcon {
                  anchors.centerIn: parent
                  size: Style.font.icon
                  name: "mark"
                  color: parent.foreground
                }
              }

              PanelActionButton {
                id: gearButton
                readonly property var spec: root.headButtonSpec("gear")
                bordered: true
                tooltipText: spec ? spec.tooltip : ""
                foreground: root.page === "settings" ? root.accent : root.dim
                hoverColor: root.page === "settings" ? root.accent : root.foreground
                fontFamily: root.fontFamily
                onClicked: root.page === "settings" ? root.backToMain() : root.openSettingsPage()
                Accessible.role: Accessible.Button
                Accessible.name: spec ? spec.name : ""
                Accessible.description: spec ? spec.description : ""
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

          // ====================================================== the ask

          // Board 74 §3 (DECISIONS C67 WT7): an agent's ask, above the speed block.
          AskBand {
            id: askBand
            skin: root.skin
            visible: root.page === "main" && root.askOpen
            width: parent.width
            status: root.status
            now: root.clock
            service: root.service
            cursorKey: root.shownCursorKey
            foreground: root.foreground
            dim: root.dim
            accent: root.accent
            fontFamily: root.fontFamily
            onHovered: function(key) { root.moveCursorTo(key) }
            onCursorItem: function(item) { root.reveal(item) }
            onRan: root.close()
          }

          // ====================================================== speed

          // C67, amended 2026-12-08: the speed block's head; folded, the mode, its end and ↓ ↑.
          FoldHead {
            visible: root.page === "main" && root.running
            width: parent.width
            title: Status.FOLD_TITLES.speed
            kanaId: "speeds"
            folded: root.isFolded("speed")
            summary: speedMode.foldSummaryRich()
            spokenSummary: Status.speedFoldText(root.status, root.speedNow, root.reachable)
            hasCursor: root.shownCursorKey === Status.foldKey("speed")
            skin: root.skin
            foreground: root.foreground
            dim: root.dim
            accent: root.accent
            urgent: root.urgent
            fontFamily: root.fontFamily
            onToggled: root.toggleFold("speed")
            onHovered: root.moveCursorTo(Status.foldKey("speed"))
            onCursorItem: function(item) { root.reveal(item) }
          }

          // Board 74 §2 (DECISIONS C67 WT1–WT3): ↓ ↑ and Normal · Turtle · Burst.
          SpeedMode {
            id: speedMode
            skin: root.skin
            visible: root.page === "main" && root.running && !root.isFolded("speed")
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
            onHovered: function(key) { root.moveCursorTo(key) }
            onCursorItem: function(item) { root.reveal(item) }
          }

          // The library's sentence, in the app's words (ScopeSentence; C67 WT10's `sentence`).
          Text {
            visible: root.page === "main" && root.reachable && text !== "" && !root.isFolded("speed")
            width: parent.width
            leftPadding: Style.space(8)
            textFormat: Text.PlainText
            text: root.status && typeof root.status.sentence === "string" ? root.status.sentence : ""
            color: root.dim
            font.family: root.fontFamily
            font.pixelSize: Style.font.bodySmall
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
            Accessible.name: Status.spoken(text)
          }

          // ====================================================== the launcher's rows

          // C67, amended 2026-12-08: the rows' head; folded, each row's first word.
          FoldHead {
            visible: root.page === "main" && root.running
            width: parent.width
            title: Status.FOLD_TITLES.torrents
            kanaId: "torrents"
            folded: root.isFolded("torrents")
            summary: Status.menuFoldSummary(menuRows.rows)
            spokenSummary: summary
            hasCursor: root.shownCursorKey === Status.foldKey("torrents")
            skin: root.skin
            foreground: root.foreground
            dim: root.dim
            accent: root.accent
            urgent: root.urgent
            fontFamily: root.fontFamily
            onToggled: root.toggleFold("torrents")
            onHovered: root.moveCursorTo(Status.foldKey("torrents"))
            onCursorItem: function(item) { root.reveal(item) }
          }

          // Board 74 §3 (DECISIONS C67 WT4): Pause or Resume, Add, Search, Settings.
          MenuRows {
            id: menuRows
            skin: root.skin
            visible: root.page === "main" && root.running && !root.isFolded("torrents")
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
            onHovered: function(key) { root.moveCursorTo(key) }
            onCursorItem: function(item) { root.reveal(item) }
            onRan: function(id) { root.rowRan(id) }
          }

          // ====================================================== below the rows

          // Board 74 §3 (DECISIONS C67 WT5, WT6): needs you, arriving, landed today.
          Groups {
            id: groups
            skin: root.skin
            visible: root.page === "main" && root.running
            width: parent.width
            status: root.status
            reachable: root.reachable
            landedCount: root.cfg.landedCount
            folds: root.folds
            service: root.service
            cursorKey: root.shownCursorKey
            foreground: root.foreground
            dim: root.dim
            accent: root.accent
            urgent: root.urgent
            blue: root.blue
            green: root.green
            fontFamily: root.fontFamily
            onHovered: function(key) { root.moveCursorTo(key) }
            onCursorItem: function(item) { root.reveal(item) }
            onRan: root.close()
            onFoldToggled: function(id) { root.toggleFold(id) }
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

          PanelSeparator { visible: root.page === "main"; width: parent.width; foreground: root.foreground }

          // ====================================================== foot

          // Board 74 `popup()`, C67 amended 2026-12-08: "keys ?" at the left, the button
          // "quit omaseed" at the right, where ⋯ had it (the widget's settings are the head's
          // gear).
          Foot {
            id: foot
            skin: root.skin
            visible: root.page === "main"
            width: parent.width
            running: root.running
            service: root.service
            keysShown: root.keysShown
            cursorKey: root.shownCursorKey
            foreground: root.foreground
            dim: root.dim
            accent: root.accent
            fontFamily: root.fontFamily
            onQuit: root.close()
            onToggleKeys: root.toggleKeys()
            onHovered: function(key) { root.moveCursorTo(key) }
            onCursorItem: function(item) { root.reveal(item) }
          }

          // ====================================================== keys

          // Folded (the default), nothing of them: no line, no room kept.
          Text {
            visible: root.keysShown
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
}
