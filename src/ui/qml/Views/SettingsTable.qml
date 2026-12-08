import QtQuick
import Omaseed
import Omaseed.Kit

// Every setting as a row of one table (docs/63 §6, docs/DECISIONS.md C42 Z7): omaseed's own,
// listed here, and the settings of the server on show, read from `QbtSettingsSections`
// through the same tests its pane draws with. The Settings modal counts, names and runs its
// own rows from it, and the everything palette lists `rows()`; nothing here draws.
//
// An own row is {id, pane, title, control, read, write, options, offered, shown, enabled}:
//   control   "switch" | "choice" | "number" | "action": what the pane's row holds
//   read      () => its value now; write: value => stores it (none on an action)
//   options   [[value, text], …] for a choice, in the pane's order (or () => them, for
//             options that change: the rows themselves never do, so the panes drawn from
//             them are not built again)
//   offered   value => whether that option can be had now (none: every one)
//   shown     () => whether the pane has the row now (none: always); the pane's cursor
//             counts the shown ones, in this order, which is the markup's
//   enabled   () => whether `enter` does anything on it (none: always)
//
// and how the Settings modal draws it, one `SettingsRow` each (#269):
//   glyph     its `Glyphs` name (the skin picks the glyph; a name keeps these rows the
//             same whatever the skin, so the panes are not built again on a switch)
//   description (a string, or () => it), lead, warning (() => them; none: "")
//   objectName  the row's; toggleName, chipName: its switch's, its chips' stem (+ value)
//   held      () => whether its chips wait (a choice that is busy elsewhere)
//   field     a number's field: {minimum, maximum, emptyValue (), placeholder (), trailing,
//             empty: what a blank or unreadable entry stores}
//   button    an action's (or a choice's leading) button: {text, primary, bordered, chip
//             (drawn as a chip), enabled (), objectName, setsCursor, run (); none: the row's
//             action}
//   look      a row drawn its own way: "skin", "layout" (its twin, C49), "agents" (its lines
//             under it), "form" (a labelled field, About's)
//   group     Appearance's group: "look", "arrangement" (the rows that edit the layout in
//             force, DECISIONS C49 LY5 a), "desktop"; a group's rows are next to each other
//   within    the row whose lines it is drawn among (the gate's lines in Agents): a cursor
//             stop of its own, drawn by that row
//
// `rows()` gives own and server rows in one shape:
//   {id, pane, title, kind: "switch" | "choice" | "go", value, valueText, options, enabled,
//    set(value), paneText, server, control, readOnly}
// "go" is every row the palette only leads to: a number, a path, a list, an action, a row
// the pane asks about first, a dimmed one.
QtObject {
    id: root

    /// The magnet handler as Xdg last answered: the modal's check fills these in.
    property bool handlerIsDefault: false
    property string handlerCurrent: ""

    /// What the server can do and its engine's name (App's; a test gives its own).
    property var features: App.features
    property string engineName: App.serverEngineName
    /// The server's settings and the alternative speeds' presets (C32 D8 a).
    property var prefs: App.serverPrefs
    property var presets: App.altPresets
    property bool connected: App.globalState.connected
    /// The server's name, said on a server row's second line while two or more are saved.
    property string serverName: App.serverName
    property int serverCount: App.serverList.count

    /// The acting lines' levels (C50 GT3), in the board's order; moves and remove strike allow.
    readonly property var agentLevels: [["off", qsTr("off")], ["ask", qsTr("ask")], ["allow", qsTr("allow")]]

    /// The servers' settings as data, and what a row of them means.
    readonly property QbtSettingsSections schema: QbtSettingsSections {}

    /// omaseed's own panes, in the nav's order.
    readonly property var panes: [
        {
            "id": "general",
            "glyph": Glyphs.settings,
            "text": qsTr("General")
        },
        {
            "id": "servers",
            "glyph": Glyphs.server,
            "text": qsTr("Servers")
        },
        {
            "id": "notifications",
            "glyph": Glyphs.notifications,
            "text": qsTr("Notifications")
        },
        {
            "id": "keybindings",
            "glyph": Glyphs.keyboard,
            "text": qsTr("Keybindings"),
            // The folded tabs' word (docs/15 Q3 A): six whole names are wider than the sheet
            // at the 560 px floor, and this one is the longest.
            "shortText": qsTr("Keys")
        },
        {
            "id": "appearance",
            "glyph": Glyphs.appearance,
            "text": qsTr("Appearance"),
            // Its own kana word (board 46 `.shh h4 .kn`); every other pane's is settings'.
            "labelId": "appearance"
        },
        {
            // #31, docs/24 §3: omaseed's own backup, after Appearance.
            "id": "backup",
            "glyph": Glyphs.backup,
            "text": qsTr("Backup")
        },
        {
            "id": "about",
            "glyph": Glyphs.about,
            "text": qsTr("About")
        }
    ]

    /// docs/33 D25 (DECISIONS C13): the tray icon and the bar widget as one choice. The ones
    /// the widget needs are skipped while it cannot be had.
    function _widgetCanBeHad(value: string): bool {
        return (value !== "widget" && value !== "both") || App.barWidget.available || App.barWidget.inBar;
    }

    function _notification(key: string, title: string, glyph: string, description: string): var {
        return {
            "id": "notifications." + key,
            "pane": "notifications",
            "title": title,
            "glyph": glyph,
            "description": description,
            "objectName": "notifyRow-" + key,
            "control": "switch",
            "read": () => App.notificationsEnabled[key] === true,
            "write": on => App.setNotificationEnabled(key, on)
        };
    }

    /// The built-in skins as `[[choice, chip text], …]`, board 46's order (C24 H11): the
    /// Skin row's first line; the person's skins follow them in `appearance.skin`.
    readonly property var builtInSkins: [["omarchy", qsTr("Omarchy")], ["console", qsTr("Console")],
        ["desktop", qsTr("follow the desktop")]]

    /// The layout in force (App.layout: `name`, `requested`, `reason`, `drops`, `description`,
    /// `writable`, `pinned`, `savedAs`, `problem` and the keys); a test gives its own.
    property var layout: App.layout

    /// DECISIONS C49 LY2 a: the one built-in layout, as `[[choice, chip text]]`: the Layout
    /// row's first line; the person's layouts follow it in `appearance.layout`.
    readonly property var builtInLayouts: [["omarchy", qsTr("Omarchy")]]

    /// Appearance's groups in order (DECISIONS C49 LY5 a, board 66 §4), each `{id, text}`.
    readonly property var appearanceGroups: [{
            "id": "look",
            "text": qsTr("look")
        }, {
            "id": "arrangement",
            "text": qsTr("arrangement")
        }, {
            "id": "desktop",
            "text": qsTr("in the desktop")
        }]

    /// omaseed's own settings, pane by pane, each pane's in its rows' order.
    readonly property var ownRows: [
        {
            "id": "general.pathMap",
            "pane": "general",
            "title": qsTr("Open folder through path mapping"),
            "glyph": "home",
            "description": qsTr("Rewrites remote paths to local mounts before asking the file manager."),
            "control": "switch",
            "read": () => App.pathMapEnabled,
            "write": on => App.pathMapEnabled = on
        },
        {
            "id": "general.deleteFiles",
            "pane": "general",
            "title": qsTr("Delete files by default"),
            // T4.8: the delete confirm's remembered default (Fig. 8's "also delete the files").
            "glyph": "statusErrored",
            "description": qsTr("The delete confirm opens with \"also delete the files\" already on."),
            "objectName": "deleteFilesRow",
            "control": "switch",
            "read": () => App.deleteFilesDefault,
            "write": on => App.deleteFilesDefault = on
        },
        {
            "id": "general.handler",
            "pane": "general",
            "title": qsTr("Register as the magnet and .torrent handler"),
            "glyph": "add",
            "description": () => root.handlerIsDefault ? qsTr("omaseed already opens magnet links and .torrent files.")
                                                       : root.handlerCurrent.length > 0 ? qsTr("Currently %1.").arg(root.handlerCurrent)
                                                                                        : qsTr("Makes omaseed open magnet links and .torrent files."),
            "button": {
                "text": qsTr("register"),
                "enabled": () => !root.handlerIsDefault
            },
            "control": "action"
        },
        {
            // Start at login (charter §2, opt-in): no entry, in the tray (`--hidden`), or
            // the window.
            "id": "general.startAtLogin",
            "pane": "general",
            "title": qsTr("Start at login"),
            // The XDG autostart entry is the setting (integration/Autostart), so the chips show
            // what the next login will do.
            "glyph": "start",
            "description": () => App.startAtLogin === "tray" ? qsTr("omaseed starts in the tray, without its window, and keeps the seed history going. Launch it to open the window.")
                                                             : App.startAtLogin === "window" ? qsTr("omaseed opens its window when you log in.")
                                                                                             : qsTr("The seed history only grows while omaseed runs. Start it at login, in the tray or with its window."),
            "objectName": "startAtLoginRow",
            "control": "choice",
            "options": [["off", qsTr("off")], ["tray", qsTr("in the tray")], ["window", qsTr("window")]],
            "read": () => App.startAtLogin,
            "write": value => App.startAtLogin = value
        },
        {
            // DECISIONS C48 AS8 a (docs/65 §5): the Agents row, its Skill line for now; #163's
            // gate (C45 V16) joins this row. enter links the skill, or opens ⋯ once linked.
            "id": "general.agents",
            "pane": "general",
            "title": qsTr("Agents"),
            "glyph": "agents",
            // Board 67 §3 (C50 GT8): what the lines below allow, in one sentence.
            "description": () => App.agentReads === "off" ? qsTr("Agents get nothing from omaseed's commands. That's omaseed's side only: your agent's own settings are the wall (omaseed help agents).")
                                                          : App.agentFixes === "off" && App.agentMoves === "off" && App.agentRemove === "off"
                                                            && App.agentDelete === "off" && App.agentQueueing === "off"
                                                            ? qsTr("Agents can read your library through omaseed's commands. They can't change anything.")
                                                            : qsTr("Agents can read your library and do what the lines below allow. Renaming and settings stay yours."),
            "warning": () => App.agentSkill.message,
            "objectName": "agentsRow",
            "look": "agents",
            "control": "action"
        },
        // DECISIONS C50 GT8, GT3 (board 67 §3): the gate's four lines under the Agents row,
        // each a cursor stop of its own. With Reads off the acting lines grey out and keep
        // their levels (enter does nothing on them); moves and remove are never allow (GT1).
        {
            "id": "general.agents.reads",
            "pane": "general",
            "title": qsTr("Agents · Reads"),
            "within": "general.agents",
            "control": "choice",
            "options": [["on", qsTr("on")], ["off", qsTr("off")]],
            "read": () => App.agentReads,
            "write": value => App.agentReads = value
        },
        {
            "id": "general.agents.fixes",
            "pane": "general",
            "title": qsTr("Agents · Fixes"),
            "within": "general.agents",
            "control": "choice",
            "options": root.agentLevels,
            "enabled": () => App.agentReads !== "off",
            "read": () => App.agentFixes,
            "write": value => App.agentFixes = value
        },
        {
            "id": "general.agents.moves",
            "pane": "general",
            "title": qsTr("Agents · Moves"),
            "within": "general.agents",
            "control": "choice",
            "options": root.agentLevels,
            "offered": value => value !== "allow",
            "enabled": () => App.agentReads !== "off",
            "read": () => App.agentMoves,
            "write": value => App.agentMoves = value
        },
        {
            "id": "general.agents.remove",
            "pane": "general",
            "title": qsTr("Agents · Remove"),
            "within": "general.agents",
            "control": "choice",
            "options": root.agentLevels,
            "offered": value => value !== "allow",
            "enabled": () => App.agentReads !== "off",
            "read": () => App.agentRemove,
            "write": value => App.agentRemove = value
        },
        {
            "id": "general.agents.delete",
            "pane": "general",
            "title": qsTr("Agents · Delete with files"),
            "within": "general.agents",
            "control": "choice",
            "options": root.agentLevels,
            "offered": value => value !== "allow",
            "enabled": () => App.agentReads !== "off",
            "read": () => App.agentDelete,
            "write": value => App.agentDelete = value
        },
        {
            "id": "general.agents.queueing",
            "pane": "general",
            "title": qsTr("Agents · Queueing"),
            "within": "general.agents",
            "control": "choice",
            "options": root.agentLevels,
            "offered": value => value !== "allow",
            "enabled": () => App.agentReads !== "off",
            "read": () => App.agentQueueing,
            "write": value => App.agentQueueing = value
        },
        root._notification("completed", qsTr("Torrent completed"), "check",
                           qsTr("One notice per finished torrent, with open folder and show.")),
        root._notification("added", qsTr("Torrent added"), "add",
                           qsTr("One notice when the server takes an add made in the add window, with show.")),
        root._notification("errored", qsTr("Torrent errored"), "statusErrored",
                           qsTr("One notice each time a torrent stops with an error, with the reason from the server's log.")),
        root._notification("serverLost", qsTr("Server lost and back"), "trayDisconnected",
                           qsTr("One notice when the server stops answering, one when it returns.")),
        root._notification("diskFull", qsTr("Disk almost full"), "folder",
                           qsTr("From the server's own free-space figure for its default save path. Other disks and per-category paths are not watched.")),
        {
            "id": "notifications.lowDiskThreshold",
            "pane": "notifications",
            "title": qsTr("Low-disk threshold"),
            // Q16: the line the disk notice fires at, a setting rather than T4.7's fixed 2 GiB.
            "glyph": "altSpeed",
            "description": qsTr("The notice fires once when the free space drops below this."),
            "objectName": "lowDiskThresholdRow",
            "field": {
                "objectName": "lowDiskThresholdField",
                "minimum": 1,
                "placeholder": () => qsTr("2"),
                "trailing": qsTr("GiB"),
                "empty": 2
            },
            "control": "number",
            "read": () => App.lowDiskThresholdGiB,
            "write": value => App.lowDiskThresholdGiB = value
        },
        // #24 T8 (docs/22 §6, DECISIONS C6): one notice on Sunday evening, off by default;
        // its button opens the seed console on 7d.
        root._notification("weekly", qsTr("Weekly recap"), "statusSeeding",
                           qsTr("On Sunday evening: what the week gave, its best day, the rare torrents you kept alive. It opens the seed console on the week.")),
        {
            // DECISIONS C24 H11 (#171): the skins, board 46's three choices in its order,
            // then the person's own by folder name (C37 U1), so enter, the everything
            // palette and space reach them too.
            "id": "appearance.skin",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Skin"),
            "glyph": "appearance",
            "description": () => root.skinDescription(),
            "objectName": "skinRow",
            "chipName": "skinChip-",
            "look": "skin",
            "control": "choice",
            "options": () => root.builtInSkins.concat(App.userSkins.map(own => [own.name, own.name])),
            "read": () => App.skinChoice,
            "write": value => App.skinChoice = value
        },
        {
            "id": "appearance.followTheme",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Follow the Omarchy theme"),
            "glyph": "appearance",
            "description": qsTr("Off keeps the bundled Tokyo Night whatever the desktop does."),
            "control": "switch",
            "read": () => App.followOmarchyTheme,
            "write": on => App.followOmarchyTheme = on
        },
        {
            // 0 is no override: the shell's size.
            "id": "appearance.baseSize",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Base size"),
            "glyph": "mark",
            "description": qsTr("Everything scales from it. Empty follows shell.toml."),
            "field": {
                "objectName": "baseSizeField",
                "minimum": 8,
                "maximum": 32,
                "emptyValue": () => Theme.font.baseSize,
                "placeholder": () => qsTr("follow"),
                "trailing": qsTr("px"),
                "empty": 0
            },
            "control": "number",
            "read": () => App.baseSizeOverride,
            "write": value => App.baseSizeOverride = value
        },
        {
            // The window's ground (C24 H13).
            "id": "appearance.window",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Window"),
            // Opaque by default, like every Omarchy 4.5 app; translucent takes the launcher's
            // alpha (Q1), or the transparency the next row sets.
            "glyph": "appearance",
            "description": qsTr("Opaque like the other apps, or translucent: the launcher's wallpaper alpha."),
            "objectName": "windowGroundRow",
            "chipName": "groundChip-",
            "control": "choice",
            "options": [["opaque", qsTr("opaque")], ["translucent", qsTr("translucent")]],
            "read": () => App.windowGround,
            "write": value => App.windowGround = value
        },
        {
            // C24 H13: a row only while the ground is translucent; 0 is the shell's value.
            "id": "appearance.windowAlpha",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Window transparency"),
            "glyph": "altSpeed",
            "description": qsTr("How much wallpaper shows through the window, 50–100. Empty follows shell.toml."),
            "objectName": "windowAlphaRow",
            "field": {
                "objectName": "windowAlphaField",
                "minimum": 50,
                "maximum": 100,
                "placeholder": () => String(Math.round(Theme.defaultWindowAlpha * 100)),
                "trailing": qsTr("%"),
                "empty": 0
            },
            "control": "number",
            "shown": () => App.windowGround === "translucent",
            "read": () => App.windowAlphaOverride,
            "write": value => App.windowAlphaOverride = value
        },
        {
            // C32 D16 a: the rail's tint, in percent.
            "id": "appearance.surfaceTint",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Surface tint"),
            "glyph": "sidebar",
            "description": qsTr("a light fill behind the rail."),
            "objectName": "surfaceTintRow",
            "chipName": "tintChip-",
            "control": "choice",
            "options": [[0, qsTr("off")], [4, qsTr("4 %")], [8, qsTr("8 %")]],
            "read": () => App.surfaceTint,
            "write": value => App.surfaceTint = value
        },
        {
            // docs/08 §5: the three scroll-hint looks. Rail's first, and since N3 every
            // palette's too; the stored key keeps its `railScrollHint` name.
            "id": "appearance.scrollHint",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Scroll hint"),
            "glyph": "scrollHint",
            "description": qsTr("how lists say there is more above or below: the rail and every palette."),
            "control": "choice",
            "options": [["chevrons", qsTr("counted")], ["fade", qsTr("fade")], ["scrollbar", qsTr("scrollbar")]],
            "read": () => App.railScrollHint,
            "write": value => App.railScrollHint = value
        },
        {
            // #24 T5.
            "id": "appearance.pulseRows",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Pulse sending rows"),
            // Off by default (docs/22 §6, DECISIONS C7).
            "glyph": "statusSeeding",
            "description": qsTr("a green tick at the left of each row that is uploading, breathing faster the more it sends. Still when the desktop asks for less motion."),
            "objectName": "pulseRowsRow",
            "control": "switch",
            "read": () => App.pulseRows,
            "write": on => App.pulseRows = on
        },
        {
            // docs/08 §5.
            "id": "appearance.trackerHosts",
            "pane": "appearance",
            "group": "look",
            "title": qsTr("Tracker hosts"),
            "glyph": "host",
            "description": qsTr("how a long tracker host fits the rail."),
            "control": "choice",
            "options": [["prefix", qsTr("drop prefix")], ["left", qsTr("cut start")], ["right", qsTr("cut end")]],
            "read": () => App.trackerHostStyle,
            "write": value => App.trackerHostStyle = value
        },
        {
            // DECISIONS C49 LY3 a, LY5 a: the layout in force, the Skin row's twin (C37 U1):
            // omarchy, then the person's layouts by folder name, so enter, the everything
            // palette and space reach them too.
            "id": "appearance.layout",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Layout"),
            "glyph": "displayTable",
            "description": () => root.layoutDescription(),
            "objectName": "layoutRow",
            "chipName": "layoutChip-",
            "look": "layout",
            "control": "choice",
            "options": () => root.builtInLayouts.concat(App.userLayouts.map(own => [own.name, own.name])),
            "read": () => App.layoutChoice,
            "write": value => App.layoutChoice = value
        },
        {
            // DECISIONS C47 I14: the add window's layout, two columns by default.
            "id": "appearance.addWindow",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Add window"),
            "glyph": "add",
            "description": qsTr("two columns puts the torrent's files and About beside its options when the screen has the room; one column keeps them under."),
            "objectName": "addWindowRow",
            "chipName": "addWindowChip-",
            "control": "choice",
            "options": [["two", qsTr("two columns")], ["one", qsTr("one column")]],
            "offered": () => root.layout.writable,
            "enabled": () => root.layout.writable,
            "read": () => App.addWindowLayout,
            "write": value => App.addWindowLayout = value
        },
        {
            // DECISIONS C59 PL9 a: the layout's `rail.side`, above Details panel (the two read
            // together, PL2); on omarchy the first edit clones it to mine (C49 LY3 a).
            "id": "appearance.railSide",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Rail"),
            "glyph": "railSide",
            "description": qsTr("Which side of the window the rail sits on."),
            "objectName": "railSideRow",
            "chipName": "railSideChip-",
            "control": "choice",
            "options": [["left", qsTr("left")], ["right", qsTr("right")]],
            "offered": () => root.layout.writable,
            "enabled": () => root.layout.writable,
            "read": () => root.layout.railSide,
            "write": value => root.layout.edit("rail.side", value)
        },
        {
            // docs/10 §5: where Details sits.
            "id": "appearance.detailsPlacement",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Details panel"),
            "glyph": "sidebar",
            "description": qsTr("auto puts it right when the window is 16:10 or wider, else at the bottom. I cycles it."),
            "control": "choice",
            "options": [["auto", qsTr("auto")], ["right", qsTr("right")], ["bottom", qsTr("bottom")]],
            "offered": () => root.layout.writable,
            "enabled": () => root.layout.writable,
            "read": () => App.detailsPlacement,
            "write": value => App.detailsPlacement = value
        },
        {
            // DECISIONS C59 PL9 a: the layout's `statusLine`, above Speeds (PL7).
            "id": "appearance.statusLine",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Status line"),
            "glyph": "statusLinePlace",
            "description": qsTr("The server, the room and the sync: at the foot, or under the title bar."),
            "objectName": "statusLineRow",
            "chipName": "statusLineChip-",
            "control": "choice",
            "options": [["bottom", qsTr("bottom")], ["top", qsTr("top")]],
            "offered": () => root.layout.writable,
            "enabled": () => root.layout.writable,
            "read": () => root.layout.statusLine,
            "write": value => root.layout.edit("statusLine", value)
        },
        {
            // C32 D2 a: where ↓ and ↑ are drawn.
            "id": "appearance.speedsPlace",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Speeds"),
            // The title bar by default, a line under each; the status line keeps the count, the
            // free space and the sync either way.
            "glyph": "arrowDown",
            "description": qsTr("where ↓ and ↑ are shown. The title bar draws the last minute under each."),
            "objectName": "speedsPlaceRow",
            "chipName": "speedsChip-",
            "control": "choice",
            "options": [["title", qsTr("title bar")], ["status", qsTr("status line")]],
            "offered": () => root.layout.writable,
            "enabled": () => root.layout.writable,
            "read": () => App.speedsPlace,
            "write": value => App.speedsPlace = value
        },
        {
            "id": "appearance.serversGroup",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Show the Servers group in the rail"),
            // Batch-2 J8: plain words, and true to Rail.qml, which draws the group only from two
            // servers and never while this is off.
            "glyph": "mark",
            "description": qsTr("It appears once you add a second server. Off keeps it hidden even then."),
            "objectName": "serversGroupRow",
            "control": "switch",
            "enabled": () => root.layout.writable,
            "read": () => App.showServersGroup,
            "write": on => App.showServersGroup = on
        },
        {
            // DECISIONS C49 LY5 a: the table's columns are the layout's; the palette edits them.
            "id": "appearance.tableColumns",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("Table columns"),
            "glyph": "columns",
            "description": () => qsTr("%n shown. The columns palette and the grips edit them too.", "",
                                      root.layout.tableOrder.filter(key => root.layout.tableHidden.indexOf(key) < 0).length),
            "objectName": "tableColumnsRow",
            "button": {
                "text": qsTr("columns…"),
                "chip": true,
                "objectName": "tableColumnsButton",
                "enabled": () => root.layout.writable
            },
            "control": "action",
            "enabled": () => root.layout.writable
        },
        {
            // DECISIONS C49 LY5 a: the lists with no control here are the file's.
            "id": "appearance.layoutFile",
            "pane": "appearance",
            "group": "arrangement",
            "title": qsTr("The rest is in the file"),
            "glyph": "rename",
            "description": qsTr("The rail's groups, the rows' groups, the details tabs, the console's blocks: ask your agent, or edit it."),
            "objectName": "layoutFileRow",
            "button": {
                "text": qsTr("open file"),
                "chip": true,
                "objectName": "layoutOpenFile"
            },
            "control": "action"
        },
        {
            "id": "appearance.inTheBar",
            "pane": "appearance",
            "group": "desktop",
            "title": qsTr("In the bar"),
            // docs/33 D25 (W3): one choice, since both carry the same menu (D24).
            "glyph": "mark",
            "description": () => root._inTheBarText(),
            "objectName": "inTheBarRow",
            "chipName": "inTheBar_",
            "held": () => App.barWidget.busy,
            "control": "choice",
            "options": [["widget", qsTr("widget")], ["tray", qsTr("tray icon")], ["both", qsTr("both")],
                ["none", qsTr("none")]],
            "offered": value => root._widgetCanBeHad(value),
            "read": () => App.inTheBar,
            "write": value => App.inTheBar = value
        },
        {
            // docs/21: the widget's own settings live in its popup (#17).
            "id": "appearance.widget",
            "pane": "appearance",
            "group": "desktop",
            "title": qsTr("Widget"),
            "glyph": "settings",
            "description": () => App.barWidget.inBar ? qsTr("what it shows and what its clicks do: the gear in its popup.")
                                                     : qsTr("in the bar with widget or both."),
            "objectName": "barWidgetRow",
            "button": {
                "text": qsTr("customize"),
                "chip": true,
                "objectName": "barWidgetCustomize",
                "enabled": () => App.barWidget.inBar && !App.barWidget.busy
            },
            "control": "action",
            "enabled": () => App.barWidget.inBar && !App.barWidget.busy
        },
        {
            // C36 M12.
            "id": "appearance.omarchyMenu",
            "pane": "appearance",
            "group": "desktop",
            "title": qsTr("In the Omarchy menu"),
            // Board 53 §6 (C36 M12–M15): off until asked; dimmed, saying why, where omaseed
            // can't write its block.
            "glyph": "omarchyMenu",
            "description": () => root._omarchyMenuText(),
            "lead": () => App.omarchyMenuOffered && App.omarchyMenuReason.length > 0 ? App.omarchyMenuReason + ". " : "",
            "objectName": "omarchyMenuRow",
            "toggleName": "omarchyMenuToggle",
            "control": "switch",
            "enabled": () => App.omarchyMenuOffered,
            "read": () => App.inOmarchyMenu,
            "write": on => App.inOmarchyMenu = on
        },
        {
            "id": "backup.backUp",
            "pane": "backup",
            "title": qsTr("Back up omaseed"),
            "glyph": "arrowDown",
            "description": () => App.backupSummary,
            "objectName": "backupRow",
            "button": {
                "text": qsTr("back up…"),
                "primary": true,
                "bordered": true,
                "setsCursor": true
            },
            "control": "action"
        },
        {
            "id": "backup.restore",
            "pane": "backup",
            "title": qsTr("Restore"),
            "glyph": "arrowUp",
            "description": qsTr("From an omaseed backup. You pick the parts; what is here now is copied aside first."),
            "objectName": "restoreRow",
            "button": {
                "text": qsTr("restore…"),
                "bordered": true,
                "setsCursor": true
            },
            "control": "action"
        },
        {
            // #31: the automatic copies.
            "id": "backup.auto",
            "pane": "backup",
            "title": qsTr("Automatic copies"),
            "glyph": "recheck",
            // D3 a (#32): each server's qBittorrent settings go with them, which the scope line
            // says now (docs/34 D1 a).
            "description": () => {
                const where = qsTr("Into %1, the last 4 kept.").arg(App.backupsDirText);
                if (App.autoBackupMode === "off")
                    return qsTr("Off: backups are made by hand only. On, they go into %1, the last 4 kept.").arg(App.backupsDirText);
                return App.lastBackupText.length > 0 ? where + " " + qsTr("Last one: %1.").arg(App.lastBackupText)
                                                     : where + " " + qsTr("The first one is made within the hour.");
            },
            "objectName": "autoBackupRow",
            "button": {
                "text": qsTr("open folder"),
                "run": () => App.openBackupsFolder()
            },
            "control": "choice",
            "options": [["off", qsTr("off")], ["weekly", qsTr("weekly")], ["daily", qsTr("daily")]],
            "read": () => App.autoBackupMode,
            "write": value => App.autoBackupMode = value
        },
        {
            // The copyable `omaseed --install-bar-widget` line.
            "id": "about.widgetLine",
            "pane": "about",
            "title": qsTr("Companion bar widget"),
            "look": "form",
            "control": "action"
        }
    ]

    readonly property var _ownById: {
        const map = {};
        for (const row of root.ownRows)
            map[row.id] = row;
        return map;
    }

    /// The own row `id`, or null.
    function own(id: string): var {
        return root._ownById[id] ?? null;
    }

    /// The rows own pane `pane` draws, in order: every row of it but those drawn inside
    /// another (`within`), shown or not (a row hides while it isn't).
    function paneRows(pane: string): var {
        return root.ownRows.filter(row => row.pane === pane && row.within === undefined);
    }

    /// The rows of own pane `pane` in group `group`, in order (as paneRows).
    function groupRows(pane: string, group: string): var {
        return root.paneRows(pane).filter(row => row.group === group);
    }

    /// Whether own row `id` is in its pane now.
    function isShown(id: string): bool {
        const row = root.own(id);
        return row !== null && root._shown(row);
    }

    /// Whether `enter` and its control do anything on own row `id` now.
    function isEnabled(id: string): bool {
        const row = root.own(id);
        return row !== null && root._enabled(row);
    }

    /// Own row `id`'s words under its title, as they read now.
    function description(id: string): string {
        const row = root.own(id);
        if (row === null || row.description === undefined)
            return "";
        return typeof row.description === "function" ? row.description() : row.description;
    }

    /// Board 46's line under each skin; following the desktop also says what it draws now.
    /// A skin of the person's says its own description, else its folder's name (C37 U1).
    function skinDescription(): string {
        const choice = App.skinChoice;
        if (choice === "console")
            return qsTr("BASELINE's plates, labels and lamps, in any theme.");
        if (choice === "desktop") {
            // The drawn skin's title, looked up (the skin lint forbids comparing its name).
            const titles = {};
            for (const option of root.builtInSkins)
                titles[option[0]] = option[1];
            return qsTr("The console when omarchy-console's skin is on, Omarchy otherwise. Now: %1.")
                .arg(titles[Theme.skin.name] ?? Theme.skin.name);
        }
        if (!root.builtInSkins.some(option => option[0] === choice)) {
            const mine = App.userSkins.find(own => own.name === choice);
            return mine && mine.description.length > 0 ? mine.description : choice;
        }
        return qsTr("Quiet and monospace, in any theme. The default.");
    }

    /// The Layout row's caption: the layout's own description, else omarchy's words, or the
    /// folder's name (DECISIONS C49, as C37 U1 for skins).
    function layoutDescription(): string {
        const layout = root.layout;
        if (layout.reason.length === 0 && layout.description.length > 0)
            return layout.description;
        if (root.builtInLayouts.some(option => option[0] === layout.requested))
            return qsTr("Today's window: the rows display, details auto, speeds in the title bar. The default.");
        return layout.requested;
    }

    /// The Arrangement group's line: which file its rows edit (board 66 §4).
    function arrangementLine(): string {
        const layout = root.layout;
        if (layout.pinned)
            return qsTr("OMASEED_LAYOUT pins %1 for this run: changes last until omaseed quits.").arg(layout.requested);
        if (root.builtInLayouts.some(option => option[0] === layout.requested) || layout.reason === "missing"
                || layout.reason === "unknown layout")
            return qsTr("these rows edit the layout in force; the first change saves it as your own layout.");
        return qsTr("these rows edit layouts/%1/layout.json").arg(layout.requested);
    }

    /// docs/33 D25: In the bar's words, or what the widget is doing now.
    function _inTheBarText(): string {
        if (App.barWidget.busy)
            return App.barWidget.inBar ? qsTr("taking the widget out of the bar…") : qsTr("putting the widget in the bar…");
        if (App.barWidget.message.length > 0 && !App.barWidget.lastOk)
            return App.barWidget.message;
        const words = qsTr("widget: the tray icon hides while the widget runs. Both carry the same menu: servers, alternative limits, pause or resume torrents, settings, quit.");
        if (!App.barWidget.available && !App.barWidget.inBar)
            return words + "\n" + qsTr("The widget needs the Omarchy shell and omaseed's installed widget.");
        return words;
    }

    /// Board 53 §6 (C36 M12–M15): In the Omarchy menu's words. Where the switch can move, what
    /// the block holds; where it can't (a row of the user's, no safe place for a comma, no
    /// Omarchy menu), why, and the row is dimmed.
    function _omarchyMenuText(): string {
        const file = App.omarchyMenuFile;
        const reason = App.omarchyMenuReason;
        switch (App.omarchyMenuState) {
        case "usersRow":
            {
                const line = reason.match(/^line (\d+) uses (\S+)$/);
                return line ? qsTr("another row in %1 uses %2, on line %3.").arg(file).arg(line[2]).arg(line[1]) : qsTr("another row in %1 uses trigger.torrents.").arg(file);
            }
        case "noSafePlace":
            return qsTr("couldn't add the block to %1: %2.").arg(file).arg(reason);
        case "noMenu":
            return qsTr("needs Omarchy's menu.");
        default:
            return qsTr("Trigger › Torrents: add, search, speeds, pause and resume, servers. Type torr in the menu, or bind omarchy menu summon torrents.");
        }
    }

    function _shown(row: var): bool {
        return row.shown === undefined || row.shown();
    }

    function _enabled(row: var): bool {
        return row.enabled === undefined || row.enabled();
    }

    /// How many cursor rows own pane `pane` has now.
    function count(pane: string): int {
        return root.ownRows.filter(row => row.pane === pane && root._shown(row)).length;
    }

    /// Where own row `id` is in its pane's cursor, or -1 while the pane does not have it.
    function cursorOf(id: string): int {
        const target = root.own(id);
        if (target === null || !root._shown(target))
            return -1;
        let at = 0;
        for (const row of root.ownRows) {
            if (row === target)
                return at;
            if (row.pane === target.pane && root._shown(row))
                ++at;
        }
        return -1;
    }

    /// The id of the row at `cursor` in own pane `pane`, or "".
    function rowAt(pane: string, cursor: int): string {
        const rows = root.ownRows.filter(row => row.pane === pane && root._shown(row));
        return cursor >= 0 && cursor < rows.length ? rows[cursor].id : "";
    }

    /// Every option of own choice `id`, as `[[value, text], …]`, offered or not.
    function allOptions(id: string): var {
        const row = root.own(id);
        if (row === null || !row.options)
            return [];
        return typeof row.options === "function" ? row.options() : row.options;
    }

    /// Own choice `id` can take `value` now.
    function offers(id: string, value: var): bool {
        const row = root.own(id);
        return row !== null && (row.offered === undefined || row.offered(value));
    }

    /// The options of own choice `id` that can be had now.
    function options(id: string): var {
        return root.allOptions(id).filter(option => root.offers(id, option[0]));
    }

    /// The option after the one own choice `id` holds, wrapping round and skipping those
    /// that can't be had; what it holds when there is no other.
    function nextOption(id: string): var {
        const row = root.own(id);
        const all = root.allOptions(id);
        const current = row.read();
        let at = all.findIndex(option => option[0] === current);
        for (let step = 0; step < all.length; ++step) {
            at = (at + 1) % all.length;
            if (root.offers(id, all[at][0]))
                return all[at][0];
        }
        return current;
    }

    /// `enter` on own row `id`: a switch flips, a choice takes its next option. A number and
    /// an action are the pane's to run (its field, its function). Returns the row's control,
    /// "" for no such row.
    function activate(id: string): string {
        const row = root.own(id);
        if (row === null)
            return "";
        if (root._enabled(row)) {
            if (row.control === "switch")
                row.write(!row.read());
            else if (row.control === "choice")
                row.write(root.nextOption(id));
        }
        return row.control;
    }

    // ---- the server on show ---------------------------------------------------------------

    /// The engine whose settings the server on show has: "qbittorrent", "transmission",
    /// "deluge"; "" for one omaseed has no settings for (App.features.qbtSettings, docs/36
    /// §4.4; another engine's are read through its session, C14 E6).
    readonly property string serverEngine: root.features.qbtSettings !== false ? "qbittorrent"
                                           : root.features.sessionSettings === true ? root.engineName.toLowerCase()
                                                                                    : ""
    /// C25 K31–K32: the group's name as its head and pane say it.
    readonly property string engineGroupName: root.features.qbtSettings !== false ? qsTr("qBittorrent")
                                                                                  : (root.engineName || qsTr("server"))

    /// An engine's sections that hold settings rows, in the nav's order; [] for an engine
    /// with none. (Search plugins and Backup are the modal's own panes, with no rows here.)
    function sectionsOf(engine: string): var {
        if (engine === "qbittorrent")
            return root.schema.sections;
        if (engine === "transmission")
            return root.schema.transmissionSections;
        if (engine === "deluge")
            return root.schema.delugeSections;
        return [];
    }
    /// Those of the server on show.
    readonly property var serverSections: root.sectionsOf(root.serverEngine)

    function _applyServer(changes: var): void {
        // C32 D8 a: the turtle's and burst's keys go through the presets.
        if (root.presets && root.presets.owns(changes))
            root.presets.apply(changes);
        else
            root.prefs.apply(changes);
    }

    function _serverRow(section: var, spec: var, index: int): var {
        const schema = root.schema;
        const values = (spec.presets ? root.presets : root.prefs).values;
        const key = schema.rowKey(spec) || "row" + index;
        const confirm = schema.confirmOf(spec, section);
        const enabled = schema.depOk(spec, values);
        // Deluge's plugins are read only (K15, board 47 §J).
        const readOnly = spec.plugin !== undefined || spec.others !== undefined;
        const choice = spec.choice ?? (spec.pick && spec.pick.options ? spec.pick : undefined);
        let kind = "go";
        let value = undefined;
        let valueText = "";
        let options = [];
        if (spec.toggle) {
            value = !!values[spec.toggle];
            valueText = value ? qsTr("on") : qsTr("off");
            // A switch the pane would refuse, dim or ask about is the pane's.
            if (confirm.length === 0 && enabled && schema.flipRefusal(spec, values, !value).length === 0)
                kind = "switch";
        } else if (choice !== undefined) {
            options = choice.options;
            value = values[choice.key];
            const held = options.find(option => option[0] === value);
            valueText = held !== undefined ? held[1] : "";
            if (confirm.length === 0 && enabled)
                kind = "choice";
        } else if (spec.fields && spec.fields.length === 1 && spec.fields[0].kind !== "password") {
            const field = spec.fields[0];
            const text = schema.fieldText(field, values);
            valueText = text.length === 0 ? (field.noneText ?? "") : field.unit ? text + " " + field.unit : text;
        }
        const row = {
            "id": "server." + section.id + "." + key,
            "pane": "server." + section.id,
            "title": (spec.titleFor ? spec.titleFor[App.altSpeed.kind] : undefined) ?? spec.title,
            "kind": kind,
            "control": kind === "go" ? "action" : kind,
            "value": value,
            "valueText": valueText,
            "options": options,
            "enabled": enabled,
            "server": true,
            "readOnly": readOnly,
            "key": key,
            "set": wanted => {
                if (kind === "switch")
                    root._applyServer(schema.flipChanges(spec, values, wanted === true));
                else if (kind === "choice")
                    root._applyServer({
                                          [choice.key]: wanted
                                      });
            }
        };
        row.paneText = root.paneText(row);
        return row;
    }

    /// The settings of the server on show, section by section, each as its pane has it (a
    /// row whose key the server lacks is left out, C14 E4); none until it has answered.
    function serverRows(): var {
        if (!root.connected || !root.prefs || !root.prefs.loaded)
            return [];
        const rows = [];
        for (const section of root.serverSections) {
            root.schema.offered(section, root.prefs, root.presets).forEach((spec, index) => {
                if (spec.title !== undefined)
                    rows.push(root._serverRow(section, spec, index));
            });
        }
        return rows;
    }

    function _ownRow(own: var): var {
        const control = own.control;
        const kind = control === "switch" || control === "choice" ? control : "go";
        const value = own.read ? own.read() : undefined;
        const options = control === "choice" ? root.options(own.id) : [];
        let valueText = "";
        if (control === "switch") {
            valueText = value ? qsTr("on") : qsTr("off");
        } else if (control === "choice") {
            const held = root.allOptions(own.id).find(option => option[0] === value);
            valueText = held !== undefined ? held[1] : "";
        } else if (control === "number") {
            valueText = value > 0 ? String(value) : "";
        }
        const row = {
            "id": own.id,
            "pane": own.pane,
            "title": own.title,
            "kind": kind,
            "control": control,
            "value": value,
            "valueText": valueText,
            "options": options,
            "enabled": root._enabled(own),
            "server": false,
            "readOnly": false,
            "set": wanted => {
                if (own.write && root._enabled(own))
                    own.write(wanted);
            }
        };
        row.paneText = root.paneText(row);
        return row;
    }

    /// Every setting there is now: omaseed's own, pane by pane, then the server's.
    function rows(): var {
        return root.ownRows.filter(row => root._shown(row)).map(row => root._ownRow(row)).concat(root.serverRows());
    }

    /// The row `id` as `rows()` gives it, or null when there is none now.
    function row(id: string): var {
        const own = root.own(id);
        if (own !== null)
            return root._shown(own) ? root._ownRow(own) : null;
        return root.serverRows().find(row => row.id === id) ?? null;
    }

    /// Where a row is, as the modal's nav says it: "Settings › Appearance"; a server's,
    /// "Settings › qBittorrent › Speed", and its name while two servers or more are saved
    /// (when the modal shows its server select). `row` needs only its `pane`.
    function paneText(row: var): string {
        const pane = String(row.pane);
        if (pane.indexOf("server.") !== 0) {
            const own = root.panes.find(candidate => candidate.id === pane);
            return qsTr("Settings › %1").arg(own !== undefined ? own.text : "");
        }
        const section = root.serverSections.find(candidate => "server." + candidate.id === pane);
        const text = qsTr("Settings › %1 › %2").arg(root.engineGroupName).arg(section !== undefined ? section.name : "");
        return root.serverCount >= 2 ? qsTr("%1 · %2").arg(text).arg(root.serverName) : text;
    }
}
