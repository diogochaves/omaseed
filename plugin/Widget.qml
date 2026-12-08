import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Format.js" as Format
import "IpcOwner.js" as IpcOwner
import "Status.js" as Status

// omaseed in the bar (docs/20 §2).
//
// The exchange mark is the activity readout: its lower arrow lights while something
// downloads, its upper arrow while something uploads, and its square carries the link
// (an outline in the mode's colour under turtle or burst, urgent while anything needs you,
// an urgent outline while the server is unreachable, everything at 45 % when the app is not
// running). A count at its corner says how many need you, "?" while an agent asks
// (DECISIONS C67 WT8, option `showBadge`). The speeds are a second, independent switch: beside the mark in a
// horizontal bar, stacked under it in a vertical one. Every slot is measured once in the
// bar's font, so the widget never changes width.
//
// Left click opens the popup (Popup.qml, built on its first open), middle and right are
// options, scroll does nothing. Everything comes from omaseed's status file through Service.qml; the widget
// never talks to qBittorrent.
BarWidget {
  id: root
  moduleName: "chaves.omaseed"

  readonly property var cfg: Status.barOptions(settings)

  Service { id: service }
  readonly property alias service: service

  readonly property var status: service.status
  readonly property var mark: service.markState
  // The console convention (omarchy-console DESIGN.md §6), read in place by its rail: awake
  // for what the "omarchy-console's rail" settings choose ("2 need you", "an agent asks",
  // C67 WT11), and while the server is unreachable (Status.consoleReading).
  readonly property var consoleReading: Status.consoleReading(root.status, service.now, root.cfg)
  readonly property bool consoleAwake: consoleReading.awake
  readonly property string consoleState: consoleReading.state
  readonly property string consoleReason: consoleReading.reason
  readonly property string consoleValue: consoleReading.value
  readonly property bool running: service.running

  readonly property color foreground: bar ? bar.barForeground : Commons.Color.foreground
  readonly property color urgent: bar ? bar.urgent : Commons.Color.urgent
  readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family
  readonly property color offInk: Qt.rgba(foreground.r, foreground.g, foreground.b, 0.3)

  // A lit arrow: the theme's blue in and green out, or the accent for both.
  readonly property color downInk: cfg.markColor === "single" ? Commons.Color.accent : service.blue
  readonly property color upInk: cfg.markColor === "single" ? Commons.Color.accent : service.green
  // docs/31 W2: a burst holds nothing back, so the speeds keep their usual ink.
  readonly property color speedInk: service.altSlows ? service.yellow : foreground

  readonly property bool showDown: cfg.showSpeed && cfg.speedMetric !== "up"
  readonly property bool showUp: cfg.showSpeed && cfg.speedMetric !== "down"
  // With nothing to report (unreachable, not running) there is no value at all.
  readonly property bool hasSpeeds: service.reachable
  readonly property var speed: status && status.speed ? status.speed : ({ dl: 0, up: 0 })

  visible: !(cfg.hideWhenIdle && Status.hiddenWhenIdle(status, service.now))
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  // The bar's open-popup line: as long as the painted content.
  readonly property real openPanelIndicatorWidth: root.vertical ? 0 : content.implicitWidth
  readonly property real openPanelIndicatorHeight: root.vertical ? content.implicitHeight : 0

  // ------------------------------------------------------------- popup

  function injectPanel() {
    var target = panelLoader.item
    if (!target) return
    if ("bar" in target) target.bar = root.bar
    if ("settings" in target) target.settings = root.settings
    if ("anchorItem" in target) target.anchorItem = button
    if ("hostWidget" in target) target.hostWidget = root
    if ("host" in target) target.host = root
  }

  // The popup is built on its first open (#114), as Omarchy 4.5's own popups build theirs
  // (bar/indicators/Dnd.qml): a bar per monitor no longer carries 1,700 lines of QML it may
  // never show. Everything that runs without it stays here: the Service (the status file,
  // the heartbeat, the theme's colours) and the IPC handler below, whose open, toggle and
  // settings build it, while close and the shell's popout switch leave an unbuilt one be.
  function ensurePanel() {
    if (!panelLoader.item) {
      panelLoader.setSource(Qt.resolvedUrl("Popup.qml"))
      injectPanel()
    }
    return panelLoader.item
  }

  // The shape the shell's summon/hide/toggle routing expects on a bar widget's root.
  readonly property bool opened: panelLoader.item ? panelLoader.item.opened === true : false
  readonly property bool popoutSwitchClosing: panelLoader.item ? panelLoader.item.popoutSwitchClosing === true : false

  function open() { var p = ensurePanel(); if (p) p.openPanel() }
  // The popup straight on its settings page (omaseed's Settings › Appearance › customize).
  function openSettings() {
    var p = ensurePanel()
    if (!p) return
    if (!p.opened) p.openPanel()
    p.openSettingsPage()
  }
  function close() { if (panelLoader.item) panelLoader.item.close() }
  function toggle() { var p = ensurePanel(); if (p) p.toggle() }
  function closeForPopoutSwitch() { if (panelLoader.item) panelLoader.item.closeForPopoutSwitch() }

  onBarChanged: injectPanel()
  onSettingsChanged: injectPanel()

  // Empty until ensurePanel() gives it Popup.qml; synchronous, so the popup opens on the click
  // that built it.
  Loader {
    id: panelLoader
    visible: false
    onLoaded: {
      root.injectPanel()
      Qt.callLater(root.injectPanel)
    }
  }

  // `omarchy-shell chaves.omaseed open|close|toggle|settings`, for a key binding and the
  // app's "customize". Quickshell keeps one handler per target, and the widget may have an
  // instance per monitor and one a container widget hosts: IpcOwner.js hands the target to
  // the first live instance, and to the next when that one goes.
  property bool ipcOwner: false

  function ipcElected(first) {
    if (!first) {
      ipcOwner = false
      return
    }
    // After the leaving instance's handler is gone, or Quickshell ignores this one for good.
    Qt.callLater(function() { if (IpcOwner.first() === root) root.ipcOwner = true })
  }

  Component.onCompleted: IpcOwner.join(root)
  Component.onDestruction: {
    ipc.enabled = false
    IpcOwner.leave(root)
  }

  // Omarchy 4.5 answers `omarchy-shell` over its own socket (~5 ms, not a qs ipc client's
  // ~45 ms) for the handlers in its IpcRegistry, which answers only an enabled one: every
  // instance registers, the owner is the one that answers (#111). 4.0.x has no registry, and
  // the ReferenceError is caught, so there it is qs ipc as before.
  IpcHandler {
    id: ipc
    target: root.moduleName
    enabled: root.ipcOwner
    Component.onCompleted: { try { IpcRegistry.register(ipc) } catch (e) {} }
    Component.onDestruction: { try { IpcRegistry.unregister(ipc) } catch (e) {} }
    function open(): void { root.open() }
    function close(): void { root.close() }
    function toggle(): void { root.toggle() }
    function altSpeed(): void { service.toggleAltSpeed() }
    function settings(): void { root.openSettings() }
  }

  // ------------------------------------------------------------- settings

  // The settings page saves here (docs/21). The shell's scoped call rewrites this widget's
  // own shell.json entry with typed values and the bar redraws; it replaces the entry, so
  // it gets the whole of it. A bar without that call (a third-party one) gets
  // `omarchy bar set … --json`, which ends in the same place.
  function saveSetting(key, value) {
    var shell = bar ? bar.shell : null
    if (shell && typeof shell.updateEntryInline === "function") {
      shell.updateEntryInline(moduleName, Status.settingsWith(settings, key, value))
      return
    }
    service.barSet(moduleName, key, value)
  }

  function act(kind) {
    if (kind === "altSpeed") { if (service.reachable) service.toggleAltSpeed() }
    else if (kind === "openApp") service.openApp()
  }

  // ------------------------------------------------------------- the readout

  FontMetrics { id: valueMetrics; font.family: root.fontFamily; font.pixelSize: Style.font.body; font.features: { "tnum": 1 } }
  FontMetrics { id: arrowMetrics; font.family: root.fontFamily; font.pixelSize: root.vertical ? Style.font.caption : Style.font.body }

  // The widest value a slot can ever hold, measured once in the bar's font with tabular
  // digits: four characters (Format.barValue), whose dot and unit letters may still be
  // proportional.
  readonly property int valueSlot: {
    var texts = ["888M", "8.8M", "999K", "1.0G", "0"]
    var w = 0
    for (var i = 0; i < texts.length; i++) w = Math.max(w, valueMetrics.advanceWidth(texts[i]))
    return Math.ceil(w)
  }
  readonly property int arrowSlot: Math.ceil(Math.max(arrowMetrics.advanceWidth("↓"), arrowMetrics.advanceWidth("↑")))
  // As big as the glyphs beside it. Omarchy 4.5 paints every bar icon at Style.bar.iconSize
  // (12 at the default size) inside its canvas, and the mark inks all of its box, so it takes
  // that (#111). 4.0.x has no such token: there it is the shell's icon canvas (16 at the
  // default size) less an icon font's margin, as a glyph inks about 20 of its 24 units (13-14
  // px where the canvas is 17).
  readonly property int markSize: Style.bar.iconSize !== undefined ? Style.bar.iconSize
    : Math.round(Style.bar.iconCanvas * 20 / 24)
  // 4.5's bar labels centre their figures, not their line box (WidgetButton's
  // `centerFigures`), so the speeds do the same where the kit does; 4.0.x's centre the line.
  readonly property bool centerFigures: "centerFigures" in button
  // 4.5 stills the shell's motion with Hyprland's animations off (Style.reduceMotion); 4.0.x
  // has no such switch, and the speeds' fade follows only the bar's.
  readonly property bool animate: (!root.bar || root.bar.foregroundAnimationEnabled) && Style.reduceMotion !== true

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "omaseed"
    labelVisible: false
    hasVisualContent: true
    tooltipText: Status.tooltip(root.status, service.now, root.cfg)
    fixedWidth: root.vertical ? -1 : content.implicitWidth + button.scaledHorizontalMargin * 2
    fixedHeight: root.vertical ? content.implicitHeight + button.scaledVerticalPadding * 2 : -1
    onPressed: function(buttonCode) {
      if (buttonCode === Qt.LeftButton) root.toggle()
      else if (buttonCode === Qt.MiddleButton) root.act(root.cfg.middleClick)
      else if (buttonCode === Qt.RightButton) root.act(root.cfg.rightClick)
    }

    // A screen reader (#80). Named "omaseed", not by the tooltip, which carries the speeds
    // and would be read again as they change: the description is the coarse state. Not
    // `accessibleName`, which an Omarchy without PR #13212 lacks (the widget would fail to
    // load); where the kit has it, the kit presses, so this steps aside (one press, not two).
    Accessible.role: Accessible.Button
    Accessible.name: "omaseed"
    Accessible.description: Status.barDescription(root.status, service.now)
    Accessible.onPressAction: if (!("accessibleName" in button)) button.pressed(Qt.LeftButton)

    Grid {
      id: content
      anchors.centerIn: parent
      columns: root.vertical ? 1 : 3
      rowSpacing: Style.space(1)
      columnSpacing: Style.space(5)
      horizontalItemAlignment: Grid.AlignHCenter
      verticalItemAlignment: Grid.AlignVCenter

      Mark {
        visible: root.cfg.showMark
        size: root.markSize
        width: root.markSize
        height: root.markSize
        opacity: root.mark.dim ? 0.45 : 1
        downLit: root.mark.down
        upLit: root.mark.up
        downColor: root.downInk
        upColor: root.upInk
        offColor: root.mark.dim ? root.foreground : root.offInk
        squareOutline: root.mark.square === "alt" || root.mark.square === "burst" || root.mark.square === "unreachable"
        squareColor: root.mark.square === "alt" ? service.yellow : root.mark.square === "burst" ? service.green
          : (root.mark.square === "needsYou" || root.mark.square === "unreachable" ? root.urgent : root.foreground)
        // C67 WT8: the corner's count (urgent), "?" in the accent while an agent asks.
        badge: root.cfg.showBadge ? root.mark.badge : ""
        badgeColor: root.mark.ask ? Commons.Color.accent : root.urgent
        badgeInk: Commons.Color.background
        fontFamily: root.fontFamily
      }

      SpeedField {
        visible: root.showDown
        vertical: root.vertical
        arrow: "↓"
        value: root.hasSpeeds ? Format.barValue(root.speed.dl) : ""
        ink: root.speedInk
        fontFamily: root.fontFamily
        valueSlot: root.valueSlot
        arrowSlot: root.arrowSlot
        animate: root.animate
        centerFigures: root.centerFigures
      }

      SpeedField {
        visible: root.showUp
        vertical: root.vertical
        arrow: "↑"
        value: root.hasSpeeds ? Format.barValue(root.speed.up) : ""
        ink: root.speedInk
        fontFamily: root.fontFamily
        valueSlot: root.valueSlot
        arrowSlot: root.arrowSlot
        animate: root.animate
        centerFigures: root.centerFigures
      }
    }
  }
}
