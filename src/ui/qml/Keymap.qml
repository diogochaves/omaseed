pragma Singleton
import QtQuick

// The one table of keys (spec v2 §7 Fig. 26, "the same map as v1"). Everything that binds a
// key in omaseed reads it from here: `MainView` routes presses through it, the command
// palette lists it, and `HelpSheet` draws the `?` sheet from it. Nothing
// else may invent a window key. A menu's own row letters (Fig. 11's actions menu, the Files
// tab's menus) are part of that menu's rows and live with it.
//
// Every entry is plain data:
//   area      where the key applies: "global" (anywhere), "table", "rail", "details",
//             "columns" (the columns palette), "search", "addFiles" (the add sheet's
//             file tree), "addDownloads" (its "in Downloads" list), "console" (the seed
//             console's face), "log" (the log face, docs/32 §6). A key event reaches the focused view first (Qt propagates an
//             unaccepted key up the parent chain), so an area entry always wins over the
//             "global" entry for the same key — that is how `a` adds a tracker inside the
//             details pane and a torrent everywhere else.
//   key       the key as the spec writes it: "j", "G", "ctrl+q", "esc", "enter", "space",
//             "1–5", "1–4" (en dashes, like the figure).
//   action    the verb `MainView` switches on.
//   label     the short word the footer hints print after the key.
//   column    the help-sheet section: "navigate", "select", "act", "view", "app" — set
//             only on the entry that leads a sheet row; "" on the rest.
//   rank      the row's place inside its section.
//   helpKeys  the row's key chip ("p P", "C t m L r"); "" when the entry leads no row.
//   help      the row's short gloss ("stop/start · force"); "" when it leads no row.
//   about     on a row's entry only: the sentence the sheet prints beside the keys
//             (docs/08 §4, layout A, after Strata's shape).
//
// The command palette (`:`, docs/30, ruled in docs/DECISIONS.md C1) lists the entries that
// are commands, from `commandRows()`. Those entries carry more fields:
//   title     what `enter` does, as the palette's row prints it ("force start"); the
//             footer's `label` is too short out of context (D6). An entry with no title (or
//             `titles`) is a movement or a gesture, never a palette row.
//   titleOn   the title while `state` is on ("hide details" rather than "show details").
//   titles    for the details pane's shared keys: a title per tab ("files", "trackers",
//             "peers", "webseeds"); the entry is a command in those tabs only. `titlesOn`
//             likewise.
//   state     the context's `states` key the row reads: on/off picks the title; a word
//             ("right") is added to the second line as "now right".
//   needs     what the row needs to run; `whyNot()` is the rule (docs/30 §5): "" always,
//             "torrents" a selection or a cursor row, "cursor" a cursor row, "stopped" /
//             "running" one target to start / stop, "errored" one target in error (to retry,
//             DECISIONS C20), "selection" one torrent selected,
//             "details" the pane on show, and in a details tab "marked" (marked rows or the
//             cursor's), "row" (the cursor's row), "rows" (any row), "file" (a file, not a
//             folder, under the cursor), "lastMove" a finished move that can go back
//             (board 45 D7), "freeable" skipped files that hold space here (#160).
//   via       a menu-only action has no key ("key": ""): the path to it ("enter s", or
//             ":" for the palette's own), printed in the key's place (D3). Key routing, the footer and the `?`
//             sheet never see an entry with no key.
//   sharesKey start and stop have no key of their own: `p` runs one or the other (D5), and
//             the palette prints it on the one it would run now.
QtObject {
    id: root

    // In this order the help sheet splits them into two columns of about equal height:
    // move, select, view | act on torrents, app.
    readonly property var columns: ["navigate", "select", "view", "act", "app"]
    /// Each help-sheet section's heading and one-line description (docs/08 §4, layout A).
    readonly property var columnTitles: ({
                                             "navigate": qsTr("move"),
                                             "select": qsTr("select"),
                                             "act": qsTr("act on torrents"),
                                             "view": qsTr("view"),
                                             "app": qsTr("app")
                                         })
    readonly property var columnAbout: ({
                                            "navigate": qsTr("Get around the window without the mouse."),
                                            "select": qsTr("Most actions apply to the selection, or to the cursor row when nothing is selected."),
                                            "act": qsTr("On the selection, or the cursor row. Open folder and rename take the cursor row."),
                                            "view": qsTr("What the window shows."),
                                            "app": ""
                                        })
    /// DECISIONS C18 D6 (board 45 M2): the `?` sheet's mouse block, after the select keys. Not
    /// keys, so not entries: nothing routes them and the palette doesn't list them.
    readonly property string mouseTitle: qsTr("select with the mouse")
    readonly property string mouseAbout: qsTr("In the table. The keys above do the same.")
    readonly property var mouseRows: [
        {
            "action": "mouse:tick",
            "helpKeys": qsTr("click □"),
            "help": qsTr("add or remove"),
            "about": qsTr("The □ at a row's start, under the pointer: add or remove the row, the others stay")
        },
        {
            "action": "mouse:ctrl",
            "helpKeys": qsTr("ctrl+click"),
            "help": qsTr("add or remove"),
            "about": qsTr("Add or remove the row")
        },
        {
            "action": "mouse:shift",
            "helpKeys": qsTr("shift+click"),
            "help": qsTr("range"),
            "about": qsTr("Select the range from the last row you clicked")
        },
        {
            "action": "mouse:middle",
            "helpKeys": qsTr("middle click"),
            "help": qsTr("add or remove"),
            "about": qsTr("Add or remove the row, as ctrl+click")
        },
        {
            "action": "mouse:right",
            "helpKeys": qsTr("right click"),
            "help": qsTr("actions"),
            "about": qsTr("The row's actions, on the selection when the row is in it")
        }
    ]

    /// DECISIONS C24 H10 (keys on demand): the keys a sheet's foot printed until v0.5.0 (v2's
    /// footer hints, C11 D4's "s next server"), in a block of the `?` sheet after view, and Settings ›
    /// Keybindings. Not entries: each sheet routes its own keys, so the palette doesn't list
    /// them.
    readonly property string sheetTitle: qsTr("in a sheet")
    readonly property string sheetAbout: qsTr("Add, Move, Settings and the other sheets and lists over the window.")
    readonly property var sheetRows: [
        {
            "action": "sheet:enter",
            "helpKeys": qsTr("enter"),
            "help": qsTr("the main button"),
            "about": qsTr("Run the filled button: add, move, save; on a focused button, that one")
        },
        {
            "action": "sheet:shiftEnter",
            "helpKeys": qsTr("shift+enter"),
            "help": qsTr("add stopped"),
            "about": qsTr("The add sheet's second button: add it without starting it")
        },
        {
            "action": "sheet:tab",
            "helpKeys": qsTr("tab"),
            "help": qsTr("next field"),
            "about": qsTr("Through the sheet's fields, lists and buttons, never out of it; shift+tab back")
        },
        {
            "action": "sheet:esc",
            "helpKeys": qsTr("esc"),
            "help": qsTr("close"),
            "about": qsTr("Close the sheet; on the add sheet the first esc goes to cancel")
        },
        {
            "action": "sheet:browse",
            "helpKeys": qsTr("ctrl+o"),
            "help": qsTr("browse"),
            "about": qsTr("The add sheet's file chooser, or the Move sheet's folder chooser")
        },
        {
            "action": "sheet:places",
            "helpKeys": qsTr("↓"),
            "help": qsTr("places"),
            "about": qsTr("In the Move sheet's path: the places list (↑↓ choose, enter fill, esc close it)")
        },
        {
            "action": "sheet:server",
            "helpKeys": qsTr("ctrl+s"),
            "help": qsTr("server"),
            "about": qsTr("In the add sheet with two servers: which one it goes to")
        },
        {
            "action": "sheet:saveThere",
            "helpKeys": qsTr("alt+s"),
            "help": qsTr("save there"),
            "about": qsTr("In the add sheet, while its files are already on disk: add it where they are")
        },
        {
            "action": "sheet:files",
            "helpKeys": qsTr("space · ctrl+a"),
            "help": qsTr("tick files"),
            "about": qsTr("In the add sheet's files: tick a file or a folder, then all or none; + - priority, h l fold, r rename")
        },
        {
            "action": "sheet:lists",
            "helpKeys": qsTr("j k · d"),
            "help": qsTr("its lists"),
            "about": qsTr("In the add sheet's lists (in Downloads, several torrents): move; space ticks, d removes one")
        },
        {
            "action": "sheet:lines",
            "helpKeys": qsTr("ctrl+enter"),
            "help": qsTr("save a list"),
            "about": qsTr("In a sheet of lines (trackers, peers, extensions): enter starts a new line")
        },
        {
            "action": "sheet:settings",
            "helpKeys": qsTr("j k · h l"),
            "help": qsTr("settings"),
            "about": qsTr("In Settings: move through the rows, and between the sections and the pane; space toggles, enter edits or acts, d its default")
        },
        {
            "action": "sheet:settingsTab",
            "helpKeys": qsTr("tab"),
            "help": qsTr("next in settings"),
            "about": qsTr("In Settings, as in any form: the sections, then every field, switch and button in order; shift+tab back")
        },
        {
            "action": "sheet:nextServer",
            "helpKeys": qsTr("s"),
            "help": qsTr("next server"),
            "about": qsTr("In a server's Settings panes, with two servers or more: the next one")
        }
    ]

    /// #145 (DECISIONS C26 SR14): search's own keys, a block of the `?` sheet after app (and
    /// Settings › Keybindings). Not entries: SearchView routes them, so the palette doesn't
    /// list them.
    readonly property string searchTitle: qsTr("in search")
    readonly property string searchAbout: qsTr("The search face: its field, its filters and its results.")
    readonly property var searchRows: [
        {
            "action": "search:ask",
            "helpKeys": qsTr("enter · ↓"),
            "help": qsTr("ask · the results"),
            "about": qsTr("In the field: ask every plugin that is on; then down into the results")
        },
        {
            "action": "search:filters",
            "helpKeys": qsTr("tab"),
            "help": qsTr("the filters"),
            "about": qsTr("plugins, type, hide dead, sort: space opens one; a change of plugins or type asks again")
        },
        {
            "action": "search:add",
            "helpKeys": qsTr("enter · space"),
            "help": qsTr("add… · the result"),
            "about": qsTr("In the results: the add sheet with its magnet or link; space shows the result on the right")
        },
        {
            "action": "search:copy",
            "helpKeys": qsTr("c · o"),
            "help": qsTr("copy magnet · its page"),
            "about": qsTr("Copy the result's magnet (every folded tracker in it); open its page in the browser")
        },
        {
            "action": "search:filter",
            "helpKeys": "/",
            "help": qsTr("filter the results"),
            "about": qsTr("Narrow the results by name without asking again")
        },
        {
            "action": "search:esc",
            "helpKeys": qsTr("esc"),
            "help": qsTr("back out"),
            "about": qsTr("The result on the right, back to the field, then the words and the results together (any plugin still asking stops), then where you were")
        }
    ]

    readonly property var entries: [
        // global: routed by MainView wherever the focus is -------------------------
        // #24 (docs/22): the window's second face.
        {
            "area": "global",
            "key": "`",
            "action": "toggleConsole",
            "title": qsTr("seed console"),
            "titleOn": qsTr("back to the library"),
            "state": "consoleShown",
            "needs": "",
            "label": qsTr("seed console"),
            "column": "view",
            "rank": 0,
            "helpKeys": "`",
            "help": qsTr("seed console"),
            "about": qsTr("Flip between the library and the seed console; with a selection, the console counts only it")
        },
        // docs/32 D9 (#56): the window's third face, qBittorrent's log.
        {
            "area": "global",
            "key": "~",
            "action": "toggleLog",
            "title": qsTr("qBittorrent's log"),
            "titleOn": qsTr("back from the log"),
            "state": "logShown",
            "needs": "",
            "label": qsTr("log"),
            "column": "view",
            "rank": 0,
            "helpKeys": "~",
            "help": qsTr("qBittorrent's log"),
            "about": qsTr("Flip to qBittorrent's log and back; it is read from the server only while it shows")
        },
        // #145 (C24 H16, DECISIONS C26 SR14): the window's fourth face, search, from anywhere.
        {
            "area": "global",
            "key": "ctrl+f",
            "action": "search",
            "title": qsTr("search…"),
            "titleOn": qsTr("search again…"),
            "state": "searchShown",
            "needs": "search",
            "label": qsTr("search"),
            "column": "view",
            "rank": 0,
            "helpKeys": "ctrl+f",
            "help": qsTr("search plugins"),
            "about": qsTr("Search through the server's own search plugins; the field focused, the last words selected")
        },
        // console: MainView routes these while the seed console is on show (#24)
        {
            "area": "console",
            "key": "[",
            "action": "consoleShorter",
            "title": qsTr("shorter range"),
            "needs": "",
            "label": qsTr("range"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": "",
            "about": ""
        },
        {
            "area": "console",
            "key": "]",
            "action": "consoleLonger",
            "title": qsTr("longer range"),
            "needs": "",
            "label": qsTr("range"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": "",
            "about": ""
        },
        {
            "area": "console",
            "key": "j",
            "action": "consoleScroll",
            "label": qsTr("scroll"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": "",
            "about": ""
        },
        {
            "area": "console",
            "key": "esc",
            "action": "consoleEscape",
            "title": qsTr("back to the library"),
            "titleOn": qsTr("clear the scope"),
            "state": "consoleScoped",
            "needs": "",
            "label": qsTr("clear scope"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": "",
            "about": ""
        },
        {
            "area": "global",
            "key": "/",
            "action": "filter",
            "title": qsTr("filter the table"),
            "needs": "",
            "label": qsTr("filter"),
            "column": "navigate",
            "rank": 4,
            "helpKeys": "/",
            "help": qsTr("filter"),
            "about": qsTr("Filter the table by name, category, tag or hash")
        },
        {
            "area": "global",
            "key": "i",
            "action": "toggleDetails",
            "title": qsTr("show details"),
            "titleOn": qsTr("hide details"),
            "state": "detailsShown",
            "needs": "",
            "label": qsTr("details"),
            "column": "view",
            "rank": 1,
            "helpKeys": "i",
            "help": qsTr("details"),
            "about": qsTr("Show or hide the details panel")
        },
        // docs/10 §5 (B1.7): where Details sits, and how big it is.
        {
            "area": "global",
            "key": "I",
            "action": "cycleDetailsPlacement",
            "title": qsTr("place details: right · bottom · auto"),
            "state": "placement",
            "needs": "",
            "label": qsTr("place"),
            "column": "view",
            "rank": 6,
            "helpKeys": "I",
            "help": qsTr("details right · bottom · auto"),
            "about": qsTr("Move the details panel: right, bottom, or by window width")
        },
        {
            "area": "global",
            "key": "<",
            "action": "detailsSmaller",
            "title": qsTr("details smaller"),
            "needs": "details",
            "label": qsTr("smaller"),
            "column": "view",
            "rank": 7,
            "helpKeys": "< >",
            "help": qsTr("details smaller · larger"),
            "about": qsTr("Resize the details panel; its divider also drags")
        },
        {
            "area": "global",
            "key": ">",
            "action": "detailsLarger",
            "title": qsTr("details larger"),
            "needs": "details",
            "label": qsTr("larger"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global",
            "key": "ctrl+k",
            "action": "jump",
            "title": qsTr("jump to a torrent"),
            "needs": "",
            "label": qsTr("jump"),
            "column": "navigate",
            "rank": 6,
            "helpKeys": "ctrl+k",
            "help": qsTr("jump"),
            "about": qsTr("Jump to any torrent, category or tag by name")
        },
        {
            "area": "global",
            "key": "esc",
            "action": "escape",
            "label": qsTr("clear"),
            "column": "select",
            "rank": 4,
            "helpKeys": "esc",
            "help": qsTr("clear, then filter, then close"),
            "about": qsTr("Clear the selection, then the filter, then close")
        },
        {
            "area": "global",
            "key": "a",
            "action": "add",
            "title": qsTr("add a torrent"),
            "needs": "",
            "label": qsTr("add"),
            "column": "act",
            "rank": 1,
            "helpKeys": "a",
            "help": qsTr("add"),
            "about": qsTr("Add a torrent: magnet, file or URL")
        },
        // #146 (C24 H17, DECISIONS C27 CR1): create a torrent from a folder, from anywhere; `:`
        // also offers the folder picked in the rail. Not on a server that can't create.
        {
            "area": "global",
            "key": "ctrl+n",
            "action": "create",
            "title": qsTr("create torrent…"),
            "needs": "create",
            "label": qsTr("create"),
            "column": "act",
            "rank": 1,
            "helpKeys": "ctrl+n",
            "help": qsTr("create a torrent"),
            "about": qsTr("Make a torrent from a folder on the server: it seeds from where it is, or is saved for a private tracker")
        },
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "createFromFolder",
            "title": qsTr("create torrent from the folder…"),
            "needs": "createFolder",
            "label": qsTr("create"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global",
            "key": "s",
            "action": "sort",
            "title": qsTr("sort"),
            "needs": "",
            "label": qsTr("sort"),
            "column": "view",
            "rank": 3,
            "helpKeys": "s",
            "help": qsTr("sort"),
            "about": qsTr("Sort by name, size, progress, speed, ratio, eta or date added; a click on a header sorts by any column")
        },
        {
            // DECISIONS C58 SB1: in space, `b` cycles what the map groups by. The table takes
            // it only while space shows (MainView's _tableAction).
            "area": "table",
            "key": "b",
            "action": "spaceBy",
            "label": qsTr("group by"),
            "column": "view",
            "rank": 3.5,
            "helpKeys": "b",
            "help": qsTr("space: by folder · drive · tracker"),
            "about": qsTr("In space: group the map by folder, by drive or by tracker")
        },
        {
            // DECISIONS C58 SB3: in space, `B` flips the blocks' paint, state · health.
            "area": "table",
            "key": "B",
            "action": "spacePaint",
            "label": qsTr("paint"),
            "column": "view",
            "rank": 3.6,
            "helpKeys": "B",
            "help": qsTr("space: paint state · health"),
            "about": qsTr("In space: paint the blocks by their state or by their swarm's health")
        },
        {
            "area": "global",
            "key": "A",
            "action": "altSpeed",
            "title": qsTr("alt-speed on"),
            "titleOn": qsTr("alt-speed off"),
            "state": "altSpeed",
            "needs": "",
            "label": qsTr("alt-speed"),
            "column": "app",
            "rank": 1,
            "helpKeys": "A",
            "help": qsTr("alt-speed"),
            "about": qsTr("Toggle the alternative speed limits")
        },
        {
            "area": "global",
            "key": ",",
            "action": "settings",
            "title": qsTr("settings"),
            "needs": "",
            "label": qsTr("settings"),
            "column": "app",
            "rank": 2,
            "helpKeys": ", ctrl+,",
            "help": qsTr("settings"),
            "about": qsTr("Settings")
        },
        // docs/33 D2 (DECISIONS C12): the server palette, app-level like ctrl+k. With one
        // server it answers in the footer, and the `?` sheet lists it dim (D19); `needs`
        // "servers" keeps its palette rows away until there are two (D4).
        {
            "area": "global",
            "key": "ctrl+s",
            "action": "switchServer",
            "title": qsTr("switch server…"),
            "needs": "servers",
            "label": qsTr("server"),
            "column": "app",
            "rank": 2.5,
            "helpKeys": "ctrl+s",
            "help": qsTr("switch server"),
            "about": qsTr("Switch to another server; the status line's server and the rail's servers do too"),
            "aboutOne": qsTr("Switch server, with two servers or more")
        },
        // `ctrl+,` is where the rest of the desktop keeps settings (GTK, macOS, VS Code,
        // Strata), so it opens them here too; bare `,` stays the keyboard-first key. Fig. 26
        // gave `ctrl+,` to Columns, which moved to `|` (docs/08 §4, REVIEW §9).
        {
            "area": "global",
            "key": "ctrl+,",
            "action": "settings",
            "label": qsTr("settings"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/16 §2: Settings, straight on the qBittorrent group.
        {
            "area": "global",
            "key": "ctrl+shift+,",
            "action": "qbtSettings",
            "title": qsTr("qBittorrent settings"),
            "needs": "",
            "label": qsTr("qBittorrent settings"),
            "column": "app",
            "rank": 2,
            "helpKeys": "ctrl+shift+,",
            "help": qsTr("qBittorrent settings"),
            "about": qsTr("Settings, open on the server's own: speed, discovery, port, seeding, queue…")
        },
        // DECISIONS C42 Z7 (#269): Settings › Backup's two actions are commands, not settings
        // rows; each opens Settings on its row and runs it there (its note lands in the pane).
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "backUp",
            "title": qsTr("back up omaseed…"),
            "needs": "",
            "label": qsTr("back up"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "restoreBackup",
            "title": qsTr("restore omaseed from a backup…"),
            "needs": "",
            "label": qsTr("restore"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/08 §5: fold the rail to its glyphs or open it (#167 assumed 4; the sidebar key
        // of most editors).
        {
            "area": "global",
            "key": "ctrl+b",
            "action": "toggleRail",
            "title": qsTr("open the rail"),
            "titleOn": qsTr("fold the rail"),
            "state": "railShown",
            "needs": "",
            "label": qsTr("rail"),
            "column": "view",
            "rank": 5,
            "helpKeys": "ctrl+b",
            "help": qsTr("rail"),
            "about": qsTr("Fold the rail to its glyphs, or open it")
        },
        // The window's menu (docs/08 §3), under the rail's mark since the hero's ⋯ went (C24
        // H9); S6 makes it the app menu.
        {
            "area": "global",
            "key": "ctrl+.",
            "action": "appMenu",
            "label": qsTr("omaseed menu"),
            "column": "app",
            "rank": 3,
            "helpKeys": "ctrl+.",
            "help": qsTr("omaseed menu"),
            "about": qsTr("The mark's menu: servers, alternative limits, pause or resume torrents, add, settings, this window's keys, quit")
        },
        {
            "area": "global",
            "key": "|",
            "action": "columns",
            "title": qsTr("columns"),
            "needs": "",
            "label": qsTr("columns"),
            "column": "view",
            "rank": 4,
            "helpKeys": "|",
            "help": qsTr("columns"),
            "about": qsTr("Pick and order the table's columns")
        },
        {
            "area": "global",
            "key": "q",
            "action": "hide",
            "title": qsTr("hide the window"),
            "needs": "",
            "label": qsTr("hide"),
            "column": "app",
            "rank": 4,
            "helpKeys": "q",
            "help": qsTr("hide to tray"),
            "about": qsTr("Hide to the tray")
        },
        {
            "area": "global",
            "key": "ctrl+q",
            "action": "quit",
            "title": qsTr("quit"),
            "needs": "",
            "label": qsTr("quit"),
            "column": "app",
            "rank": 5,
            "helpKeys": "ctrl+q",
            "help": qsTr("quit"),
            "about": qsTr("Quit")
        },
        // Not bound by omaseed: the figure teaches the Hyprland bind that raises it.
        {
            "area": "global",
            "key": "super+t",
            "action": "hyprlandBind",
            "label": qsTr("omaseed"),
            "column": "app",
            "rank": 6,
            "helpKeys": "super+t",
            "help": qsTr("suggested Hyprland bind"),
            "about": qsTr("Bring omaseed forward: a bind for your own Hyprland config")
        },
        // The sheet's own key. Fig. 26 does not list it inside the sheet (it is the footer's
        // pinned hint), so it leads no row.
        {
            "area": "global",
            "key": "?",
            "action": "help",
            "title": qsTr("shortcuts"),
            "needs": "",
            "label": qsTr("help"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // F1 opens the same sheet. `?` is the keyboard-first convention this app is built
        // on and stays the key the footer teaches; F1 is what the desktop at large uses
        // (GTK/GNOME, and Strata next door), and it costs one entry to stop the question
        // being asked. Omarchy itself has no in-app help key to follow: its own binding,
        // SUPER+K, opens a global Hyprland cheat sheet, not an application's.
        {
            "area": "global",
            "key": "f1",
            "action": "help",
            "label": qsTr("help"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/30 D1 a (DECISIONS C1): the command palette. `:` is vim's command line, one
        // symbol key like `/`, `?` and `` ` ``; `ctrl+shift+p` is what editor users try first,
        // and works from a field too. It is no row of itself.
        {
            "area": "global",
            "key": ":",
            "action": "commands",
            "label": qsTr("commands"),
            "column": "app",
            "rank": 0.5,
            "helpKeys": ": ctrl+shift+p",
            "help": qsTr("commands"),
            "about": qsTr("Find any command, torrent or server by name; a command runs as its key would, and its row teaches that key")
        },
        {
            "area": "global",
            "key": "ctrl+shift+p",
            "action": "commands",
            "label": qsTr("commands"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/30 D3: the two limit sheets have no key. The ⋯ menu that held them went with
        // the app menu (DECISIONS C24 H9), so the palette is their one way in.
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "globalLimits",
            "title": qsTr("speed limits…"),
            "needs": "",
            "label": qsTr("speed limits"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // DECISIONS C24 H3–H4: the display tool's three rows; no key (#168 assumed 8).
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "displayRows",
            "title": qsTr("show as rows"),
            "needs": "",
            "label": qsTr("rows"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "displayTable",
            "title": qsTr("show as table"),
            "needs": "",
            "label": qsTr("table"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "displaySpace",
            "title": qsTr("show as space"),
            "needs": "",
            "label": qsTr("space"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global",
            "key": "",
            "via": ":",
            "action": "altLimits",
            "title": qsTr("alt-speed limits…"),
            "needs": "",
            "label": qsTr("alt-speed limits"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // table ---------------------------------------------------------------------
        {
            "area": "table",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "navigate",
            "rank": 1,
            "helpKeys": "j k",
            "help": qsTr("move"),
            "about": qsTr("Move the cursor down and up")
        },
        {
            "area": "table",
            "key": "k",
            "action": "moveUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "g",
            "action": "first",
            "label": qsTr("first"),
            "column": "navigate",
            "rank": 2,
            "helpKeys": "g G",
            "help": qsTr("first · last"),
            "about": qsTr("Jump to the first or the last torrent")
        },
        {
            "area": "table",
            "key": "G",
            "action": "last",
            "label": qsTr("last"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "h",
            "action": "focusRail",
            "label": qsTr("rail"),
            "column": "navigate",
            "rank": 3,
            "helpKeys": "h l",
            "help": qsTr("rail · table · details"),
            "about": qsTr("Move focus between the rail, the table and the details")
        },
        // docs/10 §4: when the chosen columns are wider than the table, it scrolls sideways.
        {
            "area": "table",
            "key": "ctrl+h",
            "action": "scrollLeft",
            "label": qsTr("scroll"),
            "column": "navigate",
            "rank": 7,
            "helpKeys": "ctrl+h ctrl+l",
            "help": qsTr("scroll sideways"),
            "about": qsTr("Scroll the table left and right when its columns don't fit")
        },
        {
            "area": "table",
            "key": "ctrl+l",
            "action": "scrollRight",
            "label": qsTr("scroll"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "l",
            "action": "focusDetails",
            "label": qsTr("details"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "space",
            "action": "toggleSelection",
            "label": qsTr("select"),
            "column": "select",
            "rank": 1,
            "helpKeys": "space",
            "help": qsTr("toggle"),
            "about": qsTr("Add or remove the cursor row")
        },
        {
            "area": "table",
            "key": "v",
            "action": "selectRange",
            "label": qsTr("range"),
            "column": "select",
            "rank": 2,
            "helpKeys": "v",
            "help": qsTr("range"),
            "about": qsTr("Select a range from the last row you marked")
        },
        {
            "area": "table",
            "key": "ctrl+a",
            "action": "selectAll",
            "title": qsTr("select all visible"),
            "needs": "",
            "label": qsTr("all"),
            "column": "select",
            "rank": 3,
            "helpKeys": "ctrl+a",
            "help": qsTr("all visible"),
            "about": qsTr("Select every torrent the filter shows; in the Files tab, every file it shows; in Trackers, Peers and HTTP sources, every row")
        },
        {
            "area": "table",
            "key": "esc",
            "action": "clearSelection",
            "title": qsTr("clear the selection"),
            "needs": "selection",
            "label": qsTr("clear"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "enter",
            "action": "actions",
            "label": qsTr("actions"),
            "column": "act",
            "rank": 2,
            "helpKeys": "enter",
            "help": qsTr("actions"),
            "about": qsTr("Open the actions menu for the selection")
        },
        {
            "area": "table",
            "key": "p",
            "action": "stopStart",
            "label": qsTr("stop/start"),
            "column": "act",
            "rank": 3,
            "helpKeys": "p P e",
            "help": qsTr("stop/start · force · retry"),
            "about": qsTr("Stop or start · force start, skipping the queue · retry an errored torrent (p stops it)")
        },
        // docs/30 D5: start and stop as two commands on the whole selection, as the selection
        // bar's two buttons; `p` runs one of them, the one the first target calls for.
        {
            "area": "table",
            "key": "",
            "sharesKey": "p",
            "action": "start",
            "title": qsTr("start"),
            "needs": "stopped",
            "label": qsTr("start"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "",
            "sharesKey": "p",
            "action": "stop",
            "title": qsTr("stop"),
            "needs": "running",
            "label": qsTr("stop"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/30 D3: the actions menu's option rows (docs/12 G4), whose letters are the menu's
        // own: no window key, the path to them instead. On or off follows the cursor torrent.
        {
            "area": "table",
            "key": "",
            "via": "enter s",
            "action": "sequential",
            "title": qsTr("sequential download on"),
            "titleOn": qsTr("sequential download off"),
            "state": "seqDl",
            "needs": "torrents",
            "label": qsTr("sequential"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "",
            "via": "enter f",
            "action": "firstLast",
            "title": qsTr("first / last pieces first on"),
            "titleOn": qsTr("first / last pieces first off"),
            "state": "firstLast",
            "needs": "torrents",
            "label": qsTr("first / last"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "",
            "via": "enter S",
            "action": "superSeeding",
            "title": qsTr("super seeding on"),
            "titleOn": qsTr("super seeding off"),
            "state": "superSeeding",
            "needs": "torrents",
            "label": qsTr("super seeding"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "",
            "via": "enter a",
            "action": "autoManagement",
            "title": qsTr("automatic management on"),
            "titleOn": qsTr("automatic management off"),
            "state": "autoTmm",
            "needs": "torrents",
            "label": qsTr("automatic management"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // DECISIONS C20 (#107): `p` stops an errored torrent; trying it again is a key of its
        // own, the error block's first action and a row of the actions menu.
        {
            "area": "table",
            "key": "e",
            "action": "retry",
            "title": qsTr("retry"),
            "needs": "errored",
            "label": qsTr("retry"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "P",
            "action": "forceStart",
            "title": qsTr("force start"),
            "needs": "torrents",
            "label": qsTr("force"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "d",
            "action": "delete",
            "title": qsTr("delete"),
            "needs": "torrents",
            "label": qsTr("delete"),
            "column": "act",
            "rank": 4,
            "helpKeys": "d D",
            "help": qsTr("delete · with files"),
            "about": qsTr("Delete · delete with its files")
        },
        {
            "area": "table",
            "key": "D",
            "action": "deleteWithFiles",
            "title": qsTr("delete with files"),
            "needs": "torrents",
            "label": qsTr("delete with files"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "c",
            "action": "recheck",
            "title": qsTr("recheck"),
            "needs": "torrents",
            "label": qsTr("recheck"),
            "column": "act",
            "rank": 5,
            "helpKeys": "c R",
            "help": qsTr("recheck · reannounce"),
            "about": qsTr("Recheck the data · reannounce to every tracker")
        },
        {
            "area": "table",
            "key": "R",
            "action": "reannounce",
            "title": qsTr("reannounce"),
            "needs": "torrents",
            "label": qsTr("reannounce"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "C",
            "action": "category",
            "title": qsTr("set category"),
            "needs": "torrents",
            "label": qsTr("category"),
            "column": "act",
            "rank": 6,
            "helpKeys": "C t m L r",
            "help": qsTr("category · tags · location · limits · rename"),
            "about": qsTr("Set category · tags · location · limits; rename the cursor row")
        },
        {
            "area": "table",
            "key": "t",
            "action": "tags",
            "title": qsTr("set tags"),
            "needs": "torrents",
            "label": qsTr("tags"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "m",
            "action": "location",
            // DECISIONS C16 L2: "move…" now; `:` still finds it by its old name.
            "title": qsTr("move…"),
            "also": qsTr("set location"),
            "needs": "torrents",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // Board 45 B3 (DECISIONS C18 D7): the newest finished move, back. Palette only, listed
        // in the library group while the history keeps a move.
        {
            "area": "table",
            "key": "",
            "via": ":",
            "action": "undoLastMove",
            "title": qsTr("undo last move"),
            "also": qsTr("move back"),
            "needs": "lastMove",
            "label": qsTr("undo last move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // Board 42 F1 (DECISIONS C15 M1): the folder picked in the rail, or the cursor's.
        {
            "area": "table",
            "key": "M",
            "action": "moveFolder",
            "title": qsTr("move folder…"),
            "needs": "folder",
            "label": qsTr("move folder"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "L",
            "action": "limits",
            "title": qsTr("limits"),
            "needs": "torrents",
            "label": qsTr("limits"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "r",
            "action": "rename",
            "title": qsTr("rename"),
            "needs": "cursor",
            "label": qsTr("rename"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "[",
            "action": "queueUp",
            "title": qsTr("queue up"),
            "needs": "torrents",
            "label": qsTr("queue up"),
            "column": "act",
            "rank": 7,
            "helpKeys": "[ ]",
            "help": qsTr("queue"),
            "about": qsTr("Move up or down in the queue")
        },
        {
            "area": "table",
            "key": "]",
            "action": "queueDown",
            "title": qsTr("queue down"),
            "needs": "torrents",
            "label": qsTr("queue down"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "o",
            "action": "openFolder",
            "title": qsTr("open folder"),
            "needs": "cursor",
            "label": qsTr("folder"),
            "column": "act",
            "rank": 8,
            "helpKeys": "o",
            "help": qsTr("open folder"),
            "about": qsTr("Open the cursor row's folder in the file manager")
        },
        // docs/32 D3 (#55): the failure block's `x`, while the pane shows it on the story. A
        // gesture on that block rather than a command: no title, no palette row.
        {
            "area": "table",
            "key": "x",
            "action": "dismissFailure",
            "label": qsTr("dismiss"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "table",
            "key": "y",
            "action": "copyMagnet",
            "title": qsTr("copy magnet"),
            "needs": "torrents",
            "label": qsTr("copy magnet"),
            "column": "act",
            "rank": 9,
            "helpKeys": "y Y n",
            "help": qsTr("copy magnet · hash · name"),
            "about": qsTr("Copy the magnet · hash · name, one line per selected torrent")
        },
        {
            "area": "table",
            "key": "Y",
            "action": "copyHash",
            "title": qsTr("copy hash"),
            "needs": "torrents",
            "label": qsTr("copy hash"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // The third of the copy group. qui offers these as a "Copy…" submenu; `Kit/Menu` is
        // deliberately one flat list with a key per row, so they are three rows instead —
        // which is also the shape a keyboard reaches fastest.
        {
            "area": "table",
            "key": "n",
            "action": "copyName",
            "title": qsTr("copy name"),
            "needs": "torrents",
            "label": qsTr("copy name"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // rail ----------------------------------------------------------------------
        {
            "area": "rail",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "rail",
            "key": "k",
            "action": "moveUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "rail",
            "key": "g",
            "action": "first",
            "label": qsTr("first"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "rail",
            "key": "G",
            "action": "last",
            "label": qsTr("last"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "rail",
            "key": "l",
            "action": "focusTable",
            "label": qsTr("table"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "rail",
            "key": "enter",
            "action": "selectFilter",
            "label": qsTr("select"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "rail",
            "key": "space",
            "action": "selectFilter",
            "label": qsTr("select"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/08 §5: fold or unfold the group the cursor is in.
        {
            "area": "rail",
            "key": "z",
            "action": "fold",
            "label": qsTr("fold"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "global", // handled by the window from the table, rail and details alike
            // DECISIONS C24 H2: the rail's five questions, and 0 the library; 6–9 do nothing.
            // Every state stays in the filter (`is:stalled`) and the palette.
            "key": "1–5",
            "action": "question",
            "label": qsTr("question"),
            "column": "navigate",
            "rank": 5,
            "helpKeys": "1–5 0",
            "help": qsTr("questions · library"),
            "about": qsTr("1 needs you, 2 arriving, 3 landed today, 4 giving back, 5 resting; 0 the library. Type is:stalled in the filter for any other state")
        },

        // details (spec §2 Fig. 2-4 add the file/tracker/peer keys) -------------------
        {
            "area": "details",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "k",
            "action": "moveUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "h",
            "action": "fold",
            "label": qsTr("fold"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "l",
            "action": "unfold",
            "label": qsTr("unfold"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "1–5",
            "action": "detailsTab",
            "label": qsTr("tab"),
            "column": "view",
            "rank": 2,
            "helpKeys": "1–5",
            "help": qsTr("details tab"),
            "about": qsTr("In the details: the story, files, swarm, trackers, facts tab, and 6 for web seeds when the torrent has any; elsewhere 1–5 pick a question")
        },
        {
            "area": "details",
            "key": "+",
            "action": "raisePriority",
            "titles": {"files": qsTr("raise priority")},
            "needs": "marked",
            "label": qsTr("priority"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "-",
            "action": "lowerPriority",
            "titles": {"files": qsTr("lower priority")},
            "needs": "marked",
            "label": qsTr("priority"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "x",
            "action": "skipFile",
            "titles": {"files": qsTr("skip or keep")},
            "needs": "marked",
            "label": qsTr("skip / keep"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "o",
            "action": "revealFile",
            "titles": {"files": qsTr("show in folder")},
            "needs": "row",
            "label": qsTr("folder"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/12 G5/G4: the sheet row for the details pane's `y`, which facts' rows share,
        // and facts' `enter` on an option row (General's until DECISIONS C24 H6).
        {
            "area": "details",
            "key": "y",
            "action": "copy",
            "titles": {"trackers": qsTr("copy tracker URLs"), "peers": qsTr("copy peer addresses"), "webseeds": qsTr("copy URLs")},
            "needs": "marked",
            "label": qsTr("copy"),
            "column": "act",
            "rank": 12,
            "helpKeys": "y enter",
            "help": qsTr("copy value · change option"),
            "about": qsTr("In the details: copy the row under the cursor; in facts, its whole value (the full hash or magnet). enter turns a facts option on or off; a click does either")
        },
        {
            "area": "details",
            "key": "a",
            "action": "addRow",
            "titles": {"trackers": qsTr("add trackers"), "peers": qsTr("add peers"), "webseeds": qsTr("add HTTP sources")},
            "needs": "",
            "label": qsTr("add"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "d",
            "action": "removeRow",
            "titles": {"trackers": qsTr("remove trackers"), "webseeds": qsTr("remove HTTP sources")},
            "needs": "marked",
            "label": qsTr("remove"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "R",
            "action": "trackersReannounce",
            "titles": {"trackers": qsTr("reannounce to every tracker")},
            "needs": "",
            "label": qsTr("reannounce"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "b",
            "action": "ban",
            "titles": {"peers": qsTr("ban peers")},
            "needs": "marked",
            "label": qsTr("ban"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // the columns palette (`|`, N2): pick the columns and put them in order. `j`/`k`
        // are typed text in a palette, so the moves take `alt`. ------------------------
        {
            "area": "columns",
            "key": "space",
            "action": "toggleColumn",
            "label": qsTr("toggle"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "columns",
            "key": "alt+↑",
            "action": "moveColumnUp",
            "label": qsTr("move"),
            "column": "view",
            "rank": 4.5,
            "helpKeys": "alt+↑ alt+↓",
            "help": qsTr("column order"),
            "about": qsTr("In the columns palette: move a column up or down, or drag it; ctrl+r puts back the default order")
        },
        {
            "area": "columns",
            "key": "alt+↓",
            "action": "moveColumnDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "columns",
            "key": "alt+k",
            "action": "moveColumnUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "columns",
            "key": "alt+j",
            "action": "moveColumnDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "columns",
            "key": "ctrl+r",
            "action": "resetColumnOrder",
            "label": qsTr("default order"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // the add sheet's file tree (docs/11 D1): the details Files tab's keys, plus space
        // to check or uncheck a file or a whole folder. The sheet's own hint line reads these.
        {
            "area": "addFiles",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "k",
            "action": "moveUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "space",
            "action": "toggleFile",
            "label": qsTr("tick"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // docs/27 D2: every file ticked, then none (the header row's tick does the same).
        {
            "area": "addFiles",
            "key": "ctrl+a",
            "action": "toggleAllFiles",
            "label": qsTr("all / none"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "+",
            "action": "raisePriority",
            "label": qsTr("priority"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "-",
            "action": "lowerPriority",
            "label": qsTr("priority"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "x",
            "action": "skipFile",
            "label": qsTr("skip"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "h",
            "action": "fold",
            "label": qsTr("fold"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "l",
            "action": "unfold",
            "label": qsTr("unfold"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // Manual box M18: `r` (or F2) renames the row before the add.
        {
            "area": "addFiles",
            "key": "r",
            "action": "rename",
            "label": qsTr("rename"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // Board 64 (DECISIONS C47 I4, I6): the pane's toolbar, from the list.
        {
            "area": "addFiles",
            "key": "/",
            "action": "filterFiles",
            "label": qsTr("filter"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "s",
            "action": "sortFiles",
            "label": qsTr("sort"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "H",
            "action": "collapseAll",
            "label": qsTr("fold all"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "L",
            "action": "expandAll",
            "label": qsTr("unfold all"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "X",
            "action": "hideSkipped",
            "label": qsTr("hide skipped"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addFiles",
            "key": "T",
            "action": "treeFlat",
            "label": qsTr("tree · flat"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // The add sheet's batch (#40, docs/27 B1): its list of torrents. `tab` stays the sheet's.
        {
            "area": "addBatch",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addBatch",
            "key": "d",
            "action": "remove",
            "label": qsTr("remove"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // The add sheet's "in Downloads" list (manual box M7). `tab` stays the sheet's.
        {
            "area": "addDownloads",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addDownloads",
            "key": "k",
            "action": "moveUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addDownloads",
            "key": "enter",
            "action": "use",
            "label": qsTr("use this file"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "addDownloads",
            "key": "space",
            "action": "tick",
            "label": qsTr("tick"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // The Files tab (docs/DECISIONS.md N1): the same verbs as the table where there is one
        // (space, v, enter, r, y, n, g G, s, /), and qBittorrent's content actions.
        {
            "area": "details",
            "key": "g",
            "action": "first",
            "label": qsTr("first"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "G",
            "action": "last",
            "label": qsTr("last"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "space",
            "action": "toggleSelection",
            "label": qsTr("mark"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "v",
            "action": "selectRange",
            "label": qsTr("range"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "ctrl+a",
            "action": "selectAllFiles",
            "titles": {"files": qsTr("mark all")},
            "needs": "rows",
            "label": qsTr("mark all"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "esc",
            "action": "clearSelection",
            "label": qsTr("clear"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "enter",
            "action": "fileMenu",
            "label": qsTr("menu"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "p",
            "action": "priorityMenu",
            "titles": {"files": qsTr("file priority…")},
            "needs": "marked",
            "label": qsTr("priority"),
            "column": "act",
            "rank": 10,
            "helpKeys": "p + - x",
            "help": qsTr("file priority"),
            "about": qsTr("In the Files tab: the priority menu, raise, lower, skip; on the selected files or the cursor row")
        },
        {
            "area": "details",
            "key": "O",
            "action": "openFile",
            "titles": {"files": qsTr("open file")},
            "needs": "file",
            "label": qsTr("open"),
            "column": "act",
            "rank": 11,
            "helpKeys": "O o r",
            "help": qsTr("open · folder · rename"),
            "about": qsTr("In the Files tab: open a file, show it in its folder, rename a file or folder (with several files selected, all of them at once)")
        },
        {
            "area": "details",
            "key": "r",
            "action": "renameFile",
            "titles": {"files": qsTr("rename files")},
            "needs": "marked",
            "label": qsTr("rename"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "Y",
            "action": "copyLocalPath",
            "titles": {"files": qsTr("copy local path")},
            "needs": "row",
            "label": qsTr("copy local path"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "n",
            "action": "copyFileName",
            "titles": {"files": qsTr("copy name")},
            "needs": "row",
            "label": qsTr("copy name"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "s",
            "action": "sortFiles",
            "titles": {"files": qsTr("sort files")},
            "needs": "",
            "label": qsTr("sort"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "/",
            "action": "filterFiles",
            "titles": {"files": qsTr("filter files")},
            "needs": "",
            "label": qsTr("filter"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "H",
            "action": "collapseAll",
            "titles": {"files": qsTr("collapse all")},
            "needs": "rows",
            "label": qsTr("collapse all"),
            "column": "view",
            "rank": 10,
            "helpKeys": "H L",
            "help": qsTr("fold every folder"),
            "about": qsTr("In the Files tab: collapse or open every folder; s sorts the files, / filters them")
        },
        {
            "area": "details",
            "key": "L",
            "action": "expandAll",
            "titles": {"files": qsTr("expand all")},
            "needs": "rows",
            "label": qsTr("expand all"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "details",
            "key": "X",
            "action": "hideSkipped",
            "titles": {"files": qsTr("hide skipped files")},
            "titlesOn": {"files": qsTr("show skipped files")},
            "state": "hideSkipped",
            "needs": "",
            "label": qsTr("hide skipped"),
            "column": "view",
            "rank": 11,
            "helpKeys": "X",
            "help": qsTr("hide skipped files"),
            "about": qsTr("In the Files tab: hide the files set to skip, or show them again")
        },
        // Board 64 (DECISIONS C47 I6): the Files tab's tree · flat (#273).
        {
            "area": "details",
            "key": "T",
            "action": "treeFlat",
            "titles": {"files": qsTr("show the files flat")},
            "titlesOn": {"files": qsTr("show the files as a tree")},
            "state": "filesFlat",
            "needs": "rows",
            "label": qsTr("tree · flat"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // Board 44 F1 (DECISIONS C17 D3, #160): shift+f, the band's "Free the space…". The
        // palette offers it only on a torrent whose skipped files hold space here; C30 F13:
        // when only adding it again frees them, it says so (commandRows' `readdText`).
        {
            "area": "details",
            "key": "F",
            "action": "freeSpace",
            "titles": {"files": qsTr("free the space…")},
            "needs": "freeable",
            "label": qsTr("free the space"),
            "column": "act",
            "rank": 11.5,
            "helpKeys": "F",
            "help": qsTr("free the space, or add it again"),
            "about": qsTr("In the files tab: free the space, or add it again. Deletes the skipped files that still hold space on this machine's disk, when omaseed can see it; on a hybrid or v2 torrent whose skipped files hold downloaded pieces, only adding it again frees them")
        },

        // the log face (docs/32 §6, D10–D13): LogView takes these while it is on show. The
        // levels have one key each for the palette, and one row for the footer and the sheet.
        {
            "area": "log",
            "key": "1–4",
            "action": "logLevels",
            "label": qsTr("levels"),
            "column": "view",
            "rank": 12,
            "helpKeys": "1–4 / w f t",
            "help": qsTr("in the log"),
            "about": qsTr("In the log: levels on and off, filter (every word must match), the next warning, follow new lines, only the cursor line's torrent; enter shows that torrent in the library")
        },
        {
            "area": "log",
            "key": "1",
            "action": "logNormal",
            "title": qsTr("show normal lines"),
            "titleOn": qsTr("hide normal lines"),
            "state": "logNormal",
            "needs": "",
            "label": qsTr("normal"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "2",
            "action": "logInfo",
            "title": qsTr("show info lines"),
            "titleOn": qsTr("hide info lines"),
            "state": "logInfo",
            "needs": "",
            "label": qsTr("info"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "3",
            "action": "logWarning",
            "title": qsTr("show warnings"),
            "titleOn": qsTr("hide warnings"),
            "state": "logWarning",
            "needs": "",
            "label": qsTr("warning"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "4",
            "action": "logCritical",
            "title": qsTr("show critical lines"),
            "titleOn": qsTr("hide critical lines"),
            "state": "logCritical",
            "needs": "",
            "label": qsTr("critical"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "/",
            "action": "logFilter",
            "title": qsTr("filter the log"),
            "needs": "",
            "label": qsTr("filter"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "j",
            "action": "moveDown",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "k",
            "action": "moveUp",
            "label": qsTr("move"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "g",
            "action": "first",
            "label": qsTr("oldest"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "G",
            "action": "logNewest",
            "title": qsTr("newest line, and follow"),
            "needs": "",
            "label": qsTr("newest"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "w",
            "action": "logNextProblem",
            "title": qsTr("next warning"),
            "needs": "",
            "label": qsTr("next warning"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "W",
            "action": "logPreviousProblem",
            "title": qsTr("previous warning"),
            "needs": "",
            "label": qsTr("previous warning"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "f",
            "action": "logFollow",
            "title": qsTr("follow new lines"),
            "titleOn": qsTr("stop following"),
            "state": "logFollowing",
            "needs": "",
            "label": qsTr("follow"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "space",
            "action": "toggleSelection",
            "label": qsTr("mark"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "v",
            "action": "selectRange",
            "label": qsTr("range"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "ctrl+a",
            "action": "logMarkAll",
            "title": qsTr("mark every line shown"),
            "needs": "rows",
            "label": qsTr("mark all"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "y",
            "action": "logCopy",
            "title": qsTr("copy lines"),
            "needs": "marked",
            "label": qsTr("copy"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "enter",
            "action": "logShowTorrent",
            "title": qsTr("show the line's torrent"),
            "needs": "row",
            "label": qsTr("show torrent"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "t",
            "action": "logTorrent",
            "title": qsTr("only this torrent's lines"),
            "needs": "row",
            "label": qsTr("its torrent"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "log",
            "key": "esc",
            "action": "logEscape",
            "title": qsTr("clear, then back"),
            "needs": "",
            "label": qsTr("clear"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        // Board 51 D5 a: the title bar's "export log…", which has no key.
        {
            "area": "log",
            "key": "",
            "via": ":",
            "action": "logExport",
            "title": qsTr("export log…"),
            "needs": "",
            "label": qsTr("export"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },

        // search field ---------------------------------------------------------------
        {
            "area": "search",
            "key": "enter",
            "action": "apply",
            "label": qsTr("apply"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        },
        {
            "area": "search",
            "key": "esc",
            "action": "clear",
            "label": qsTr("clear"),
            "column": "",
            "rank": 0,
            "helpKeys": "",
            "help": ""
        }
    ]

    readonly property var areas: ["global", "table", "rail", "details", "columns", "search", "addFiles", "addBatch",
        "addDownloads", "console", "log"]

    /// Every entry of one area, in declaration order.
    function forArea(area) {
        return root.entries.filter(entry => entry.area === area);
    }

    /// The entry for `key` in `area`, or null. Keys are unique inside an area. An entry with
    /// no key (a menu-only action, docs/30 D3) is never found by its key.
    function find(area, key) {
        if (key.length === 0)
            return null;
        const hit = root.entries.find(entry => entry.area === area && entry.key === key);
        return hit === undefined ? null : hit;
    }

    // ---- the command palette (docs/30, DECISIONS C1) -------------------------------------
    // Plain data in, plain data out, so the omaseed site's demo can keep a copy of the table
    // and of `commandRows()` and run its own switch on the same action ids.

    /// The palette's rows in the `?` sheet's order (docs/30 §5): torrents, selection,
    /// library, view, speed, app, 44 in all (45 while a target is in error). A group with an `area` is the focused area's own
    /// (D2): listed only when the palette was opened from that tab or face, and first.
    readonly property var commandGroups: [
        {
            "group": "torrents",
            "word": qsTr("torrents"),
            "actions": ["start", "stop", "retry", "forceStart", "recheck", "reannounce", "delete",
                "deleteWithFiles", "category", "tags", "location", "moveFolder", "limits", "rename", "openFolder",
                "queueUp", "queueDown", "copyMagnet", "copyHash", "copyName", "sequential", "firstLast",
                "superSeeding", "autoManagement"]
        },
        {
            "group": "selection",
            "word": qsTr("selection"),
            "actions": ["selectAll", "clearSelection"]
        },
        {
            "group": "library",
            "word": qsTr("library"),
            "actions": ["add", "create", "createFromFolder", "filter", "jump", "sort", "undoLastMove"]
        },
        {
            "group": "view",
            "word": qsTr("view"),
            "actions": ["displayRows", "displayTable", "displaySpace", "columns", "toggleDetails",
                "cycleDetailsPlacement", "toggleRail",
                "toggleConsole", "toggleLog", "search", "detailsSmaller", "detailsLarger"]
        },
        {
            "group": "speed",
            "word": qsTr("speed"),
            "actions": ["altSpeed", "globalLimits", "altLimits"]
        },
        {
            "group": "app",
            "word": qsTr("app"),
            "actions": ["switchServer", "settings", "qbtSettings", "backUp", "restoreBackup", "help", "hide", "quit"]
        },
        {
            "group": "files",
            "area": "files",
            "word": qsTr("files"),
            "actions": ["priorityMenu", "raisePriority", "lowerPriority", "skipFile", "openFile",
                "revealFile", "renameFile", "copyLocalPath", "copyFileName", "sortFiles", "filterFiles",
                "selectAllFiles", "collapseAll", "expandAll", "hideSkipped", "treeFlat", "freeSpace"]
        },
        {
            "group": "trackers",
            "area": "trackers",
            "word": qsTr("trackers"),
            "actions": ["addRow", "removeRow", "trackersReannounce", "copy"]
        },
        {
            "group": "peers",
            "area": "peers",
            "word": qsTr("swarm"),
            "actions": ["addRow", "ban", "copy"]
        },
        {
            "group": "webseeds",
            "area": "webseeds",
            "word": qsTr("web seeds"),
            "actions": ["addRow", "removeRow", "copy"]
        },
        {
            "group": "console",
            "area": "console",
            "word": qsTr("console"),
            "actions": ["consoleShorter", "consoleLonger", "consoleEscape"]
        },
        {
            "group": "log",
            "area": "log",
            "word": qsTr("log"),
            "actions": ["logFilter", "logNormal", "logInfo", "logWarning", "logCritical", "logNewest",
                "logNextProblem", "logPreviousProblem", "logFollow", "logMarkAll", "logCopy",
                "logShowTorrent", "logTorrent", "logEscape", "logExport"]
        }
    ]

    /// Fig. 23's read-only guard: all that runs while the server is lost (docs/30 P6), and
    /// the palette itself, which shows the rest dim. docs/33 D4: switching away is exactly
    /// what the guard should let through, so the server palette and its "switch to NAME" rows
    /// run too (`isOffline()`).
    readonly property var offlineActions: ["settings", "help", "hide", "quit", "commands", "switchServer"]

    /// C26 SR14: the palette's second no-match row, "search plugins for ‘…’", its action
    /// "searchFor:<text>".
    readonly property string searchForPrefix: "searchFor:"

    /// docs/33 D4: one "switch to NAME" row per other server, its action "switchTo:<id>".
    readonly property string switchToPrefix: "switchTo:"
    /// DECISIONS C24 H2: one "show STATE…" row per state the rail no longer lists, its action
    /// "showState:<word>"; the window types `is:<word>` into the filter.
    readonly property string showStatePrefix: "showState:"
    /// The words `is:` takes (TorrentFilterModel::isWords()).
    readonly property var stateWords: ["downloading", "seeding", "completed", "stopped", "active",
        "stalled", "checking", "errored"]
    /// DECISIONS C58 SB7: one "show HEALTH swarms…" row per swarm health, after the states', its
    /// action "showSeeds:<word>"; the window types `seeds:<word>` into the filter.
    readonly property string showSeedsPrefix: "showSeeds:"
    /// The words `seeds:` takes (TorrentFilterModel::seedsWords()).
    readonly property var seedsWords: ["well", "thin", "alone", "nocount", "unknown", "incomplete"]

    // ---- what the server can do (docs/36 §4.3, DECISIONS C14 E4) -------------------------
    // An action whose engine feature is off is hidden wherever it would be offered: the
    // actions menu, the palette, the `?` sheet, and its key does nothing. `features` is
    // `App.features` (EngineFeatures as a map); a key it lacks counts as on, so a table copy
    // without one (the site's demo) offers everything.

    /// The feature each engine-dependent action needs, by action id.
    readonly property var actionFeatures: ({
                                               "forceStart": "forceStart",
                                               "category": "categories",
                                               "tags": "tags",
                                               "queueUp": "queue",
                                               "queueDown": "queue",
                                               "sequential": "sequentialDownload",
                                               "firstLast": "firstLastPiece",
                                               "superSeeding": "superSeeding",
                                               "autoManagement": "autoManagement",
                                               "toggleLog": "engineLog",
                                               "qbtSettings": "qbtSettings",
                                               // C25 K20: no turtle where there is none (Deluge).
                                               "altSpeed": "altSpeeds",
                                               "altLimits": "altSpeeds",
                                               // C25 K30, I: qBittorrent's search and creator.
                                               "search": "search",
                                               "create": "createTorrent",
                                               "createFromFolder": "createTorrent"
                                           })
    /// The details tabs' shared keys, per tab: the same `a` adds trackers everywhere, but
    /// peers and HTTP sources only where the engine takes them.
    readonly property var tabFeatures: ({
                                            // Board 47 H: Deluge adds a peer but bans none.
                                            "peers": {
                                                "addRow": "peerControl",
                                                "ban": "peerBan"
                                            },
                                            "webseeds": {
                                                "addRow": "editWebSeeds",
                                                "removeRow": "editWebSeeds"
                                            }
                                        })

    /// C25 K30 (board 47 §I): what a server lacks, as "SERVER (ENGINE) has no X" says it.
    readonly property var missingWords: ({
                                             "categories": qsTr("categories"),
                                             "tags": qsTr("tags"),
                                             "queue": qsTr("queue"),
                                             "forceStart": qsTr("force start"),
                                             "sequentialDownload": qsTr("sequential download"),
                                             "firstLastPiece": qsTr("first and last pieces first"),
                                             "superSeeding": qsTr("super seeding"),
                                             "autoManagement": qsTr("automatic management"),
                                             "engineLog": qsTr("log"),
                                             "qbtSettings": qsTr("settings omaseed can change"),
                                             "altSpeeds": qsTr("turtle"),
                                             "search": qsTr("search"),
                                             "createTorrent": qsTr("torrent creator"),
                                             "peerControl": qsTr("adding or banning peers"),
                                             "peerBan": qsTr("banning peers"),
                                             "editWebSeeds": qsTr("editing web seeds")
                                         })
    /// K15: Deluge's labels are gone while its Label plugin is off; the note says why and
    /// where it is said in full (Settings › Deluge › Plugins, E6).
    readonly property string labelPluginOffWords: qsTr("labels: its Label plugin is off, see Settings › Deluge › Plugins")
    /// The ? sheet's foot line (K30): what the server lacks, in board 47's order and words.
    readonly property var missingFoot: [["engineLog", qsTr("the log")], ["search", qsTr("search")],
        ["createTorrent", qsTr("creating a torrent")], ["rss", qsTr("RSS")], ["categories", qsTr(
                "categories")], ["tags", qsTr("tags")], ["altSpeeds", qsTr("turtle and its schedule")],
        ["firstLastPiece", qsTr("first and last pieces first")], ["superSeeding", qsTr("super seeding")],
        ["autoManagement", qsTr("automatic management")], ["peerControl", qsTr(
                "adding and banning peers")], ["peerBan", qsTr("banning peers"), "peerControl"],
        ["webSeeds", qsTr("web seeds")], ["editWebSeeds", qsTr("editing web seeds"), "webSeeds"], ["qbtSettings",
            qsTr("settings export and import")], ["torrentsBackup", qsTr("the torrents backup")], ["torrentsImport",
            qsTr("importing torrents"), "torrentsBackup"]]

    /// The feature `action` needs that a server with `features` lacks, or "" when it has it
    /// (or the action needs none).
    function missingFeature(action, features, tab) {
        if (root.offered(action, features, tab))
            return "";
        let feature = root.actionFeatures[action];
        if (tab === "log")
            feature = "engineLog";
        else if (tab === "search" || String(action).startsWith("search:"))
            feature = "search";
        else if (tab && root.tabFeatures[tab] !== undefined)
            feature = root.tabFeatures[tab][action] || feature;
        return feature || "";
    }

    /// K30: the status line's note for a key whose action the server lacks, "seedbox
    /// (Transmission) has no super seeding", or "" when it has it.
    function missingNote(action, features, tab, serverName, engineName) {
        const feature = root.missingFeature(action, features, tab);
        if (feature.length === 0)
            return "";
        const can = features || {};
        const what = feature === "categories" && can.categoriesAreLabels === true ? root.labelPluginOffWords
                                                                                  : root.missingWords[feature]
                                                                                    ?? feature;
        return engineName.length > 0 ? qsTr("%1 (%2) has no %3").arg(serverName).arg(engineName).arg(what)
                                     : qsTr("%1 has no %2").arg(serverName).arg(what);
    }

    /// The key that runs `action` in the window or the table ("C", "~"), or "".
    function keyOf(action) {
        const hit = root.entries.find(entry => entry.action === action && (entry.area === "table"
                                                                             || entry.area === "global")
                                      && entry.key.length > 0);
        return hit === undefined ? "" : hit.key;
    }

    /// K30: the ? sheet's foot line, "Not on seedbox (Transmission 4.1.3): the log, search, …",
    /// or "" when the server lacks none of them.
    function missingLine(features, serverName, engineName, version) {
        const can = features || {};
        // A third item names the feature the row needs on to be said (Deluge bans no peer but
        // adds one; it has no web seeds at all, so "editing" them goes unsaid). Deluge's labels
        // with its Label plugin off are said as labels (K15).
        const missing = root.missingFoot.filter(pair => can[pair[0]] === false && (pair.length < 3 || can[pair[2]]
                                                                                   !== false)).map(
                          pair => pair[0] === "categories" && can.categoriesAreLabels === true
                          ? qsTr("labels (its Label plugin is off: Settings › Deluge › Plugins)") : pair[1]);
        if (missing.length === 0)
            return "";
        const engine = version.length > 0 ? engineName + " " + version : engineName;
        const who = engine.length > 0 ? qsTr("%1 (%2)").arg(serverName).arg(engine) : serverName;
        return qsTr("Not on %1: %2.").arg(who).arg(missing.join(", "));
    }

    /// Whether `action` (in details tab `tab`, or the log face's when `tab` is "log") is
    /// offered by a server that can do `features`.
    function offered(action, features, tab) {
        const can = features || {};
        // #237: the server's own settings, on every engine omaseed has a group for (C25 K31).
        if (action === "qbtSettings")
            return can.qbtSettings !== false || can.sessionSettings === true;
        let feature = root.actionFeatures[action];
        if (tab === "log")
            feature = "engineLog";
        else if (tab === "search" || String(action).startsWith("search:"))
            feature = "search";
        else if (tab && root.tabFeatures[tab] !== undefined)
            feature = root.tabFeatures[tab][action] || feature;
        return feature === undefined || can[feature] !== false;
    }

    /// Whether `action` runs while the server is lost.
    function isOffline(action: string): bool {
        return root.offlineActions.indexOf(action) >= 0 || action.startsWith(root.switchToPrefix);
    }

    /// The entry that is command `action` of `group`, or null: a details tab's from the pane's
    /// shared keys (`titles`), the console's from its face, the rest from the window and table.
    function commandEntry(group: string, action: string): var {
        const tab = ["files", "trackers", "peers", "webseeds"].indexOf(group) >= 0;
        const hit = root.entries.find(entry => {
            if (entry.action !== action)
                return false;
            if (tab)
                return entry.area === "details" && entry.titles !== undefined
                        && entry.titles[group] !== undefined;
            if (group === "console" || group === "log")
                return entry.area === group && entry.title !== undefined;
            return (entry.area === "global" || entry.area === "table") && entry.title !== undefined;
        });
        return hit === undefined ? null : hit;
    }

    /// The `needs` rule (docs/30 §5): why `entry` can't run in `context`, or "" when it can.
    /// It follows what the actions menu and `torrentAction()` do: act on the selection, or on
    /// the cursor row when nothing is selected. `context` is `commandRows()`'s.
    function whyNot(entry: var, context: var): string {
        const ctx = context || {};
        const states = ctx.states || {};
        if (ctx.serverLost === true && !root.isOffline(entry.action))
            return qsTr("read-only until the server is back");
        const selected = ctx.selected || 0;
        const cursor = ctx.cursor || "";
        const targets = selected > 0 ? selected : cursor.length > 0 ? 1 : 0;
        const already = word => targets === 1 ? qsTr("already %1").arg(word) : targets === 2
                                                ? qsTr("both already %1").arg(word)
                                                : qsTr("all %1 already %2").arg(targets).arg(word);
        switch (entry.needs) {
        case "torrents":
        case "stopped":
        case "running":
        case "errored":
            if (targets === 0)
                return qsTr("nothing selected, no torrent under the cursor");
            if (entry.needs === "stopped" && (ctx.stopped || 0) === 0)
                return already(qsTr("running"));
            if (entry.needs === "running" && (ctx.running || 0) === 0)
                return already(qsTr("stopped"));
            if (entry.needs === "errored" && (ctx.errored || 0) === 0)
                return targets === 1 ? qsTr("not in error") : qsTr("none in error");
            return "";
        case "cursor":
            return cursor.length > 0 ? "" : qsTr("no torrent under the cursor");
        case "folder":
            return (ctx.folder || "").length > 0 || cursor.length > 0 ? "" : qsTr(
                                                                             "pick a folder in the rail");
        case "selection":
            return selected > 0 ? "" : qsTr("nothing selected");
        case "lastMove":
            // C18 D7: the newest finished move only.
            if ((ctx.lastMove?.id ?? "").length === 0)
                return qsTr("no move to undo");
            return ctx.lastMove.canBack === true ? "" : qsTr("moved again since: nothing to move back");
        case "details":
            return states.detailsShown === true ? "" : qsTr("details hidden · i shows them");
        case "freeable":
            return ctx.freeable === true ? "" : qsTr("no skipped file holds space here");
        case "marked":
        case "row":
        case "rows":
        case "file":
            if ((ctx.row || "").length === 0)
                return qsTr("nothing under the cursor");
            if (entry.needs === "file" && ctx.rowIsFolder === true)
                return qsTr("a folder · o shows it");
            return "";
        default:
            return "";
        }
    }

    /// What a row acts on, for its second line: "2 selected", the cursor torrent's name,
    /// "3 marked" or the cursor's row; "" for a command that takes nothing.
    function _commandTarget(needs: string, ctx: var): string {
        switch (needs) {
        case "torrents":
        case "stopped":
        case "running":
        case "errored":
            return (ctx.selected || 0) > 0 ? qsTr("%n selected", "", ctx.selected) : (ctx.cursor || "");
        case "cursor":
            return ctx.cursor || "";
        case "folder":
            return ctx.folder || "";
        case "selection":
            return qsTr("%n selected", "", ctx.selected || 0);
        case "lastMove":
            return (ctx.lastMove?.id ?? "").length > 0 ? qsTr("%1 · %2 · %3").arg(ctx.lastMove.title).arg(
                                                             ctx.lastMove.when).arg(ctx.lastMove.where) : "";
        case "servers":
            return qsTr("%n servers", "", (ctx.servers || []).length);
        case "marked":
            return (ctx.marked || 0) > 0 ? qsTr("%n marked", "", ctx.marked) : (ctx.row || "");
        case "row":
        case "file":
            return ctx.row || "";
        default:
            return "";
        }
    }

    /// One palette row for `entry` of `group`: `{action, key, title, meta, via, detail,
    /// disabled, group, word, recent}`.
    function _commandRow(entry: var, group: var, ctx: var): var {
        const states = ctx.states || {};
        const state = entry.state !== undefined ? states[entry.state] : undefined;
        const title = entry.titles !== undefined ? entry.titles[group.group] : entry.title;
        const titleOn = entry.titlesOn !== undefined ? entry.titlesOn[group.group] : entry.titleOn;
        const reason = root.whyNot(entry, ctx);
        let meta = entry.key;
        // D5: `p` shows on the one of start and stop that it would run now.
        if (entry.sharesKey !== undefined)
            meta = (entry.needs === "stopped") === (ctx.firstStopped === true) ? entry.sharesKey : "";
        const parts = [group.word];
        if (reason.length > 0) {
            parts.push(reason);
        } else {
            parts.push(root._commandTarget(entry.needs, ctx));
            if (typeof state === "string" && state.length > 0)
                parts.push(qsTr("now %1").arg(state));
            else if (typeof state === "boolean" && entry.needs === "torrents") // an option row
                parts.push((ctx.selected || 0) > 0 && (ctx.cursor || "").length > 0
                           ? qsTr("now %1 on %2").arg(state ? qsTr("on") : qsTr("off")).arg(ctx.cursor)
                           : qsTr("now %1").arg(state ? qsTr("on") : qsTr("off")));
        }
        return {
            "action": entry.action,
            "key": entry.action,
            "title": state === true && titleOn !== undefined ? titleOn : title,
            "meta": meta,
            "via": entry.via !== undefined ? entry.via : "",
            "detail": parts.filter(part => part.length > 0).join(" · "),
            "disabled": reason.length > 0,
            "group": group.group,
            "word": group.word,
            "also": entry.also ?? "",
            "recent": (ctx.recent || []).indexOf(entry.action)
        };
    }

    /// The command palette's rows for `context` (docs/30 §5), with nothing typed, in order:
    /// the focused area's own commands when it is not the table (P5), the last ones run
    /// (D7), the rest in the `?` sheet's order, then every row that can't run (D4).
    ///
    /// `context` is plain data: `{area: "table" | "rail" | "story" | "files" | "peers" |
    /// "trackers" | "facts" | "webseeds" | "console" | "log", selected: 2, cursor: "<the cursor torrent's name>",
    /// stopped: 0, running: 2, errored: 0 (of the targets), firstStopped: false (`p` starts),
    /// marked: 3, row: "<the focused tab's cursor row>", rowIsFolder: false,
    /// serverLost: false, recent: ["stop", …], altKind: "burst" (docs/31, A's words),
    /// states: {detailsShown, railShown,
    /// consoleShown, consoleScoped, logShown, logFollowing, logNormal, logInfo, logWarning,
    /// logCritical, altSpeed, placement, hideSkipped, seqDl, firstLast, superSeeding,
    /// autoTmm}}`. On the log face `area` is "log", `marked` its marked lines and `row` the
    /// cursor's line.
    function commandRows(context: var): var {
        const ctx = context || {};
        const own = [];
        const recent = [];
        const rest = [];
        const off = [];
        for (const group of root.commandGroups) {
            if (group.area !== undefined && group.area !== ctx.area)
                continue;
            for (const action of group.actions) {
                const found = root.commandEntry(group.group, action);
                if (found === null)
                    continue;
                // C14 E4: what the server can't do is not offered at all.
                if (!root.offered(action, ctx.features, group.area))
                    continue;
                // D19: with one server nothing offers to switch.
                if (found.needs === "servers" && (ctx.servers || []).length < 2)
                    continue;
                // Board 45 B3 (C18 D7): with no finished move kept, nothing offers to undo one.
                if (found.needs === "lastMove" && (ctx.lastMove?.id ?? "").length === 0)
                    continue;
                // DECISIONS C20: "retry" only while a target is in error.
                if (found.needs === "errored" && (ctx.errored || 0) === 0)
                    continue;
                // C25 K30: no search where it can't be offered.
                if (found.needs === "search" && ctx.searchOffered === false)
                    continue;
                // #146 (C27): no create where the server can't, and "create torrent from NAME…"
                // only while a folder is picked in the rail.
                if ((found.needs === "create" || found.needs === "createFolder") && ctx.createOffered === false)
                    continue;
                if (found.needs === "createFolder" && (ctx.createFolder || "").length === 0)
                    continue;
                // #160 (C17 D3): "free the space…" only while skipped files hold space here.
                if (found.needs === "freeable" && ctx.freeable !== true)
                    continue;
                let entry = root.worded(found, ctx.altKind, ctx.features);
                if (found.action === "createFromFolder")
                    entry = Object.assign({}, entry, {
                                              "title": qsTr("create torrent from %1…").arg(ctx.createFolder.replace(/\/+$/, "").split("/").pop())
                                          });
                // DECISIONS C30 F13: only adding it again frees this torrent's skipped files.
                if (found.action === "freeSpace" && (ctx.readdText || "").length > 0)
                    entry = Object.assign({}, entry, {
                                              "titles": {
                                                  "files": qsTr("add it again to free %1…").arg(ctx.readdText)
                                              }
                                          });
                const row = root._commandRow(entry, group, ctx);
                // D4: the per-server rows follow "switch server…"; C24 H2: the states' rows
                // follow "filter", while it can run.
                const servers = found.action === "switchServer" ? root.serverRows(ctx, group) :
                                found.action === "filter" && !row.disabled ? root.stateRows(ctx, group) : [];
                if (row.disabled)
                    off.push(row);
                else if (group.area !== undefined)
                    own.push(row);
                else if (row.recent >= 0)
                    recent.push(row);
                else
                    rest.push(row);
                for (const server of servers) {
                    if (server.recent >= 0)
                        recent.push(server);
                    else
                        rest.push(server);
                }
            }
        }
        recent.sort((a, b) => a.recent - b.recent);
        return own.concat(recent, rest, off);
    }

    /// docs/33 D4: "switch server…" (opens the server palette) and one "switch to NAME" per
    /// other server, which goes straight there; both run while the server is lost.
    /// `ctx.servers` is `[{id, name, current, last}]` (`last`: "4 torrents" or "sign-in
    /// refused"), in Settings' order. Returns the per-server rows; "switch server…" itself is
    /// the Keymap entry's ordinary row.
    function serverRows(context: var, group: var): var {
        const ctx = context || {};
        const rows = [];
        for (const server of ctx.servers || []) {
            if (server.current === true)
                continue;
            const action = root.switchToPrefix + server.id;
            rows.push({
                          "action": action,
                          "key": action,
                          "title": qsTr("switch to %1").arg(server.name),
                          "meta": "",
                          "via": "",
                          "detail": [group.word, (server.last || "").length > 0 ? qsTr("%1 last time").arg(server.last) : ""].filter(part => part.length > 0).join(" · "),
                          "disabled": false,
                          "group": group.group,
                          "word": group.word,
                          "recent": (ctx.recent || []).indexOf(action)
                      });
        }
        return rows;
    }

    /// A `seeds:` word as the legend names its health (C58 SB5), for its palette row.
    function seedsWhat(word: string): string {
        switch (word) {
        case "well":
            return qsTr("well seeded");
        case "thin":
            return qsTr("thin");
        case "alone":
            return qsTr("alone");
        case "nocount":
            return qsTr("no count");
        case "unknown":
            return qsTr("unknown");
        default:
            return qsTr("incomplete");
        }
    }

    /// DECISIONS C24 H2: "show stalled…" and the like, one per `is:` word, after "filter"; then
    /// C58 SB7's "show alone swarms…", one per `seeds:` word.
    function stateRows(context: var, group: var): var {
        const ctx = context || {};
        const seeds = root.seedsWords.map(word => ({
                                                       "action": root.showSeedsPrefix + word,
                                                       "key": root.showSeedsPrefix + word,
                                                       "title": qsTr("show %1 swarms…").arg(root.seedsWhat(word)),
                                                       "meta": "",
                                                       "via": "",
                                                       "detail": [group.word, "seeds:" + word].join(" · "),
                                                       "disabled": false,
                                                       "group": group.group,
                                                       "word": group.word,
                                                       "recent": (ctx.recent || []).indexOf(root.showSeedsPrefix + word)
                                                   }));
        return root.stateWords.map(word => ({
                                                "action": root.showStatePrefix + word,
                                                "key": root.showStatePrefix + word,
                                                "title": qsTr("show %1…").arg(word),
                                                "meta": "",
                                                "via": "",
                                                "detail": [group.word, "is:" + word].join(" · "),
                                                "disabled": false,
                                                "group": group.group,
                                                "word": group.word,
                                                "recent": (ctx.recent || []).indexOf(root.showStatePrefix + word)
                                            })).concat(seeds);
    }

    /// `label` of (area, key), falling back to the global entry and then to the key itself,
    /// so a caller never has to repeat a word the map already holds.
    function labelOf(area, key) {
        const own = root.find(area, key);
        if (own)
            return own.label;
        const global = root.find("global", key);
        return global ? global.label : key;
    }

    /// The rows of one help-sheet column, in Fig. 26's order. `altKind` ("burst", "turtle",
    /// "alt") words A's row for the way the alternative set goes (docs/31 S1). A row whose
    /// action the server can't do (`features`, C14 E4) is left out; its groups take the
    /// engine's words (C25 K13), and the act row led by C is led by t without categories.
    /// `railSide` (the layout's `rail.side`, DECISIONS C59 PL3 a) words h l's row in the
    /// order drawn.
    function helpRows(column, altKind, features, railSide) {
        const shown = entry => root.offered(entry.action, features, entry.area === "log" ? "log" : "");
        return root.entries.filter(entry => entry.column === column).map(entry => root.sided(root.worded(entry,
                                                                                                        altKind,
                                                                                                        features),
                                                                                             railSide)).filter(
                    shown).sort((a, b) => a.rank - b.rank);
    }

    /// C59 PL3 a: h and l follow the screen, so their row names the blocks in the order drawn,
    /// the rail last when it sits on the right.
    function sided(entry, railSide) {
        if (entry.action !== "focusRail" || railSide !== "right")
            return entry;
        return Object.assign({}, entry, {
                                 "help": qsTr("table · details · rail")
                             });
    }

    /// C25 K13: the groups as the server's engine names them, from `features` (App.features):
    /// `one` and `many` for the many-per-torrent group ("tag", "tags"; Transmission's "label",
    /// "labels"), whether the one-per-torrent categories are there at all, and theirs:
    /// `catOne`, `catMany`, `catNone` ("category", "categories", "no category"; Deluge's
    /// "label", "labels", "no label"), and whether the tags are there.
    function groupWords(features) {
        const can = features || {};
        return {
            "one": can.tagWord ?? qsTr("tag"),
            "many": can.tagsWord ?? qsTr("tags"),
            "categories": can.categories !== false,
            "tags": can.tags !== false,
            "catOne": can.categoryWord ?? qsTr("category"),
            "catMany": can.categoriesWord ?? qsTr("categories"),
            "catNone": can.uncategorizedWord ?? qsTr("no category"),
            "catLabels": can.categoriesAreLabels === true
        };
    }

    /// #237: ctrl+shift+,'s words for a server of `engine` ("Transmission settings").
    function settingsWords(engine) {
        const title = qsTr("%1 settings").arg(engine);
        return {
            "title": title,
            "label": title,
            "help": title
        };
    }

    /// docs/31 (DECISIONS.md C4): the alternative limits' entries say "burst" or "turtle"
    /// when the set goes one way; mixed, the same or not known keep today's words. The `?`
    /// sheet's line still says "alternative", so a search for "alt" finds it either way.
    function altWords(altKind) {
        if (altKind === "burst")
            return {
                "help": qsTr("burst"),
                "about": qsTr("Burst: switch to your alternative limits, the faster ones"),
                "title": qsTr("burst on"),
                "titleOn": qsTr("burst off"),
                "limitsTitle": qsTr("burst limits…")
            };
        if (altKind === "turtle")
            return {
                "help": qsTr("turtle"),
                "about": qsTr("Turtle: switch to your alternative limits, the slower ones"),
                "title": qsTr("turtle on"),
                "titleOn": qsTr("turtle off"),
                "limitsTitle": qsTr("turtle limits…")
            };
        return null;
    }

    /// `entry` with its words for `altKind`: A's row and the alternative limits' row; and
    /// for `features` (optional), the groups in the engine's words (C25 K13).
    function worded(entry, altKind, features) {
        const grouped = features === undefined ? entry : root._groupWorded(entry, features);
        const words = root.altWords(altKind);
        if (words === null)
            return grouped;
        entry = grouped;
        if (entry.action === "altSpeed")
            return Object.assign({}, entry, {
                                     "help": words.help,
                                     "about": words.about,
                                     "title": words.title,
                                     "titleOn": words.titleOn
                                 });
        if (entry.action === "altLimits")
            return Object.assign({}, entry, {
                                     "title": words.limitsTitle
                                 });
        return entry;
    }

    /// The entries that name the groups, in `features`' words. Without categories the act
    /// row (C t m L r) is led by `t`, so the `?` sheet keeps it.
    function _groupWorded(entry, features) {
        const w = root.groupWords(features);
        // #237: the settings command named for the server's engine ("Deluge settings").
        if (entry.action === "qbtSettings" && (features || {}).engineName)
            return Object.assign({}, entry, root.settingsWords(features.engineName));
        // C14 E4: adding it again is qBittorrent's (EngineFeatures::addAgain); elsewhere the
        // row only frees the space.
        if (entry.action === "freeSpace" && (features || {}).addAgain === false)
            return Object.assign({}, entry, {
                                     "help": qsTr("free the space"),
                                     "about": qsTr("In the files tab: free the space. Deletes the skipped files that still hold space on this machine's disk, when omaseed can see it")
                                 });
        // Deluge: its labels are the categories' (catOne), and it has no tags.
        if (entry.action === "filter" && w.catLabels)
            return Object.assign({}, entry, {
                                     "about": w.categories ? qsTr("Filter the table by name, %1 or hash").arg(w.catOne)
                                                           : qsTr("Filter the table by name or hash")
                                 });
        if (entry.action === "jump" && w.catLabels)
            return Object.assign({}, entry, {
                                     "about": w.categories ? qsTr("Jump to any torrent or %1 by name").arg(w.catOne)
                                                           : qsTr("Jump to any torrent by name")
                                 });
        if (entry.action === "filter")
            return Object.assign({}, entry, {
                                     "about": w.categories ? qsTr("Filter the table by name, category, %1 or hash").arg(w.one)
                                                           : qsTr("Filter the table by name, %1 or hash").arg(w.one)
                                 });
        if (entry.action === "jump")
            return Object.assign({}, entry, {
                                     "about": w.categories ? qsTr("Jump to any torrent, category or %1 by name").arg(w.one)
                                                           : qsTr("Jump to any torrent or %1 by name").arg(w.one)
                                 });
        // C25 K13: Deluge's C sets its label; its act row has no t (no tags), and with the
        // Label plugin off it is led by m.
        if (entry.action === "category" && w.catLabels) {
            if (!w.categories && entry.column === "act")
                return Object.assign({}, entry, {
                                         "action": "location",
                                         "key": "m",
                                         "title": qsTr("move…"),
                                         "label": qsTr("move"),
                                         "helpKeys": "m L r",
                                         "help": qsTr("location · limits · rename"),
                                         "about": qsTr("Set location · limits; rename the cursor row")
                                     });
            const labelled = {
                "title": qsTr("set %1").arg(w.catOne),
                "label": w.catOne
            };
            if (entry.column === "act")
                Object.assign(labelled, {
                                  "helpKeys": w.tags ? "C t m L r" : "C m L r",
                                  "help": w.tags ? qsTr("%1 · %2 · location · limits · rename").arg(w.catOne).arg(w.many)
                                                 : qsTr("%1 · location · limits · rename").arg(w.catOne),
                                  "about": w.tags ? qsTr("Set %1 · %2 · location · limits; rename the cursor row").arg(
                                                        w.catOne).arg(w.many) : qsTr(
                                                        "Set %1 · location · limits; rename the cursor row").arg(w.catOne)
                              });
            return Object.assign({}, entry, labelled);
        }
        if (entry.action === "tags")
            return Object.assign({}, entry, {
                                     "title": qsTr("set %1").arg(w.many),
                                     "label": w.many
                                 });
        if (entry.action === "category" && entry.column === "act") {
            if (w.categories)
                return Object.assign({}, entry, {
                                         "help": qsTr("category · %1 · location · limits · rename").arg(w.many),
                                         "about": qsTr("Set category · %1 · location · limits; rename the cursor row").arg(w.many)
                                     });
            // The row is t's now: it runs and is offered as t.
            return Object.assign({}, entry, {
                                     "action": "tags",
                                     "key": "t",
                                     "title": qsTr("set %1").arg(w.many),
                                     "label": w.many,
                                     "helpKeys": "t m L r",
                                     "help": qsTr("%1 · location · limits · rename").arg(w.many),
                                     "about": qsTr("Set %1 · location · limits; rename the cursor row").arg(w.many)
                                 });
        }
        return entry;
    }
}
