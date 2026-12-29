pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Omaseed
import Omaseed.Kit

// Settings (spec v2 §5 Fig. 16, opened with `,`, from the tray's `settings…` and from the
// hero's gear). One `Kit/Sheet` in the figure's "modal" form: no icon head, the whole body a
// two-column layout of a left nav and a pane, the pane's own title carrying the `esc` chip.
//
// This is an `Item` rather than a `Sheet` subclass because two more overlays belong with it
// and must sit *over* the modal rather than inside its body: the server sheet of Fig. 9 and
// the confirm dialog that guards a removal. `open()`/`close()` forward to the sheet.
//
// Keyboard (Fig. 16's own footer):
//   j k / 1–7   move the nav
//   tab         as in any form (C32 D10 a): the nav one stop, then every row of the pane, a
//               row's text fields one stop each with the caret in them; shift+tab back
//   h l         hand the keyboard to the nav, or to the pane
//   j k         inside a pane, move the row cursor
//   enter space act on the cursor row (toggle, open the server sheet, copy)
//   a x d e     Servers pane only: add, remove (confirmed), switch to it (docs/33 D11), edit
//               (the server's form straight away, #201 F9)
//   esc         close — or, while the server sheet is up, close that first, because the
//               sheet has the keyboard and traps the key itself.
//
// docs/16: a second group in the nav, "qBittorrent · <server> <version>", holds the server's
// own settings in nine sections (`QbtSettingsSections`, drawn by `QbtSettingsPane`). Its
// panes follow omaseed's seven in `paneIndex` (7–15). There the digits pick a section of that
// group, space flips a switch, enter edits, `d` puts an Advanced row back to its default and
// `s` moves the app to the next server. `openQbt()` (ctrl+shift+,) opens straight on it.
//
// docs/34 (#70): with two servers or more the group's head is a select (`ServerSelect`, D3 a),
// a stop of its own in the nav between About and Speed: enter opens its list, and the list's
// pick moves the app, as `s` does from any of the group's panes (D4 a); after either, the
// footer says the library went too (D5 a). Each Backup pane starts with a line saying what it
// holds (`ScopeLine`, D1 a, D2 a); omaseed's links to the other on `t`. The qBittorrent Backup
// pane names its server in every row and can copy another server's settings in (D6 a).
Item {
    id: root

    /// True between `open()` and `close()`.
    readonly property alias opened: sheet.opened
    readonly property alias sheet: sheet
    readonly property alias serverSheet: serverSheet
    readonly property alias confirm: confirm
    readonly property alias restoreSheet: restoreSheet
    readonly property alias removedSheet: removedSheet

    /// Which pane is on show: 0–6 are omaseed's own (General, Servers, Notifications,
    /// Keybindings, Appearance, Backup, About, the order of `navRows`), 7 on the qBittorrent
    /// group's sections (`qbtSections`).
    property int paneIndex: 0
    /// The row cursor inside the pane, -1 when the pane has no rows.
    property int paneCursor: 0
    /// "nav" or "pane": which half of the modal the keyboard is in.
    property string area: "nav"
    /// Where API keys and passwords sit in plain files when no keychain answered; the
    /// Servers pane names it in one muted warning row (review Q10). Empty otherwise.
    property string plainSecretsPath: App.plainSecretsPath
    /// docs/15 Q3 A: below 700 px (base 14) the nav folds into a row of tabs across the top,
    /// so the rows get the sheet's whole width. The keyboard then lives in the pane, and
    /// `h`/`l` or `[`/`]` move between the sections.
    readonly property bool folded: root.width < Theme.space(600)

    onFoldedChanged: {
        if (root.folded && root.opened)
            root.area = "pane";
    }

    signal closed
    /// The Keybindings pane's `?` was clicked: the help sheet, as `?` opens it outside the
    /// modal. MainView closes the modal and opens it.
    signal helpRequested
    /// Appearance's Table columns row (DECISIONS C49 LY5 a): the columns palette, which sits
    /// under the modal. MainView closes the modal and opens it.
    signal columnsRequested

    /// What the server can do (App.features) and its engine's name; a test gives its own.
    property var features: App.features
    property string engineName: App.serverEngineName

    /// Every setting as a row (docs/DECISIONS.md C42 Z7): the panes' names, omaseed's own
    /// rows (their titles, cursor places, options and what enter does) and the server's
    /// schema. MainView gives the one the palette reads too; alone, the modal has its own.
    property SettingsTable settings: SettingsTable {
        engineName: root.engineName
        features: root.features
    }

    readonly property var navRows: root.settings.panes

    /// docs/16: the qBittorrent group's sections, closed by docs/24 §4's Backup (#32, D1 a),
    /// which is drawn by `qbtBackupPane` rather than from rows.
    /// Only a server whose engine has them (App.features.qbtSettings, docs/36 §4.4). Another
    /// engine whose settings omaseed reads through its session gets its own sections instead
    /// (Settings › Transmission, C14 E6, board 47 §6 E5); one with neither, no group.
    readonly property var qbtSections: root.features.qbtSettings === false
                                       ? (root.features.sessionSettings === true
                                          ? root._sectionsHere(root.engineName.toLowerCase()) : [])
                                       : root.qbtAllSections
    /// docs/57 §3 (DECISIONS C40 X1, X10): the last section of another engine's group, its
    /// torrents' Backup, drawn by `engineBackupPane`. Its id is qBittorrent's, so a switch
    /// between groups lands on its like (K32).
    readonly property var engineBackupSection: ({
            "id": "backup",
            "glyph": Glyphs.backup,
            "name": qsTr("Backup"),
            "shortName": qsTr("Backup"),
            "sub": qsTr("export this server's torrents"),
            "rows": []
        })
    /// qBittorrent's group whole: docs/16's sections, then Search plugins and Backup.
    readonly property var qbtAllSections: root.settings.schema.sections.concat([{
                                                                      // #145 (DECISIONS C26 SR10): the server's
                                                                      // search plugins, drawn by searchPluginsPane.
                                                                      "id": "search",
                                                                      "glyph": Glyphs.viewSearch,
                                                                      "name": qsTr("Search plugins"),
                                                                      "shortName": qsTr("Search"),
                                                                      "sub": qsTr("the plugins search asks, on this server"),
                                                                      "rows": []
                                                                  }, {
                                                                      "id": "backup",
                                                                      "glyph": Glyphs.backup,
                                                                      "name": qsTr("Backup"),
                                                                      "shortName": qsTr("Backup"),
                                                                      "sub": qsTr("export and import this server's settings and torrents"),
                                                                      "rows": []
                                                                  }])
    /// C25 K32: the engine a saved server speaks (servers.json's; none written is qBittorrent).
    function _engineOf(id: string): string {
        const engine = App.serverList.serverMap(id).engine ?? "";
        return engine.length === 0 ? "qbittorrent" : engine;
    }
    /// The engine of the group the server omaseed is on has ("qbittorrent", "transmission");
    /// "" while it has none.
    readonly property string groupEngine: root.qbtSections.length === 0 ? ""
                                          : root.engineGroupIsQbt ? "qbittorrent"
                                                                  : root.engineName.toLowerCase()
    /// An engine's sections in Settings: [] for one it has no settings for. Every group ends
    /// with Backup (C40 X1); Deluge's has Plugins before it (K15, E6).
    function sectionsOf(engine: string): var {
        if (engine === "qbittorrent")
            return root.qbtAllSections;
        const sections = root.settings.sectionsOf(engine);
        return sections.length > 0 ? sections.concat([root.engineBackupSection]) : [];
    }
    /// The sections of the group omaseed is on: its engine's, without Backup while the
    /// server has none (features.torrentsBackup). The engine's own list as it is when
    /// nothing is left out, so the group changes only when its sections do.
    function _sectionsHere(engine: string): var {
        const sections = root.sectionsOf(engine);
        return engine === "qbittorrent" || root.features.torrentsBackup === true || sections.every(section => section.id !== "backup")
                ? sections : sections.filter(section => section.id !== "backup");
    }
    /// An engine's name as its group's head and pane say it.
    function _engineWord(engine: string): string {
        return {
            "qbittorrent": "qBittorrent",
            "transmission": "Transmission",
            "deluge": "Deluge"
        }[engine] ?? engine;
    }
    /// C25 K32: a group stays while a server of its engine is saved. The other engines'
    /// groups, after the one omaseed is on, each on its first saved server (no server is
    /// remembered as the last used of its engine): [{engine, name, serverId, serverName,
    /// sections}]. Their panes say whose settings they are and switch to it.
    readonly property var otherGroups: {
        if (App.serverList.count < 0 || App.serverList.defaultId.length < 0 || App.serverName.length < 0)
            return [];
        const here = root._currentServerId();
        const skip = [root.groupEngine, here.length > 0 && App.serverList.indexOfId(here) >= 0 ? root._engineOf(here) : ""];
        const out = [];
        for (let i = 0; i < App.serverList.count; ++i) {
            const id = App.serverList.idAt(i);
            const engine = root._engineOf(id);
            if (skip.indexOf(engine) >= 0 || out.some(group => group.engine === engine))
                continue;
            const sections = root.sectionsOf(engine);
            if (sections.length === 0)
                continue;
            out.push({
                         "engine": engine,
                         "name": root._engineWord(engine),
                         "serverId": id,
                         "serverName": App.serverList.serverMap(id).name ?? "",
                         "sections": sections
                     });
        }
        // Board 47 §2 J draws the groups in one order: qBittorrent, Transmission, Deluge.
        const order = ["qbittorrent", "transmission", "deluge"];
        return out.sort((a, b) => order.indexOf(a.engine) - order.indexOf(b.engine));
    }
    /// The other groups' sections, one pane each, in nav order.
    readonly property var otherRows: {
        const rows = [];
        root.otherGroups.forEach((group, g) => group.sections.forEach((section, i) => rows.push({
                                                                                              "group": g,
                                                                                              "first": i === 0,
                                                                                              "engine": group.engine,
                                                                                              "engineName": group.name,
                                                                                              "serverId": group.serverId,
                                                                                              "serverName": group.serverName,
                                                                                              "section": section
                                                                                          })));
        return rows;
    }
    /// Where the other groups start in `paneIndex`.
    readonly property int otherStart: root.qbtStart + root.qbtSections.length
    /// The pane on show is another engine's group's.
    readonly property bool inOther: root.paneIndex >= root.otherStart
    readonly property var otherRow: root.inOther ? (root.otherRows[root.paneIndex - root.otherStart] ?? null) : null
    /// Opened from another group: the section to show once its server's group is the one on.
    property string _pendingSection: ""

    /// The qBittorrent group's Backup pane is on show.
    readonly property bool inQbtBackup: root.qbtSection !== null && root.qbtSection.id === "backup"
                                        && root.engineGroupIsQbt
    /// Another engine's Backup pane is on show: its torrents alone (docs/57 §3, C40 X1).
    readonly property bool inEngineBackup: root.qbtSection !== null && root.qbtSection.id === "backup"
                                           && !root.engineGroupIsQbt
    /// C40 X3: whether its .torrent files are read from here is asked each time the pane
    /// shows on a connected server.
    readonly property bool _asksReach: root.inEngineBackup && sheet.opened && App.globalState.connected
    on_AsksReachChanged: {
        if (root._asksReach)
            App.refreshTorrentFilesReach();
    }
    /// The qBittorrent group's Search plugins pane is on show (#145).
    readonly property bool inQbtSearch: root.qbtSection !== null && root.qbtSection.id === "search"
    /// Where the qBittorrent group starts in `paneIndex`.
    readonly property int qbtStart: root.navRows.length
    readonly property int paneCount: root.navRows.length + root.qbtSections.length + root.otherRows.length
    /// The pane on show is one of the qBittorrent group's.
    readonly property bool inQbt: root.paneIndex >= root.qbtStart && root.paneIndex < root.otherStart
    readonly property var qbtSection: root.inQbt ? root.qbtSections[root.paneIndex - root.qbtStart]
                                                 : null
    /// Every nav row in `paneIndex` order, every group.
    readonly property var allRows: root.navRows.concat(root.qbtSections.concat(root.otherRows.map(row => row.section)).map(
                                                           section => ({
                                                                   "glyph": section.glyph,
                                                                   "text": section.name,
                                                                   "shortText": section.shortName,
                                                                   "labelId": section.id === "search" ? "search" : "settings"
                                                               })))
    /// The group of pane `index`: 0 omaseed's, 1 the one omaseed is on, 2 on the other groups.
    function _groupOf(index: int): int {
        if (index < root.qbtStart)
            return 0;
        if (index < root.otherStart)
            return 1;
        const row = root.otherRows[index - root.otherStart];
        return row ? 2 + row.group : 0;
    }
    /// Where group `group` (as _groupOf counts) starts in `paneIndex`, and how many panes it has.
    function _groupStart(group: int): int {
        if (group <= 0)
            return 0;
        if (group === 1)
            return root.qbtStart;
        return root.otherStart + root.otherRows.findIndex(row => row.group === group - 2);
    }
    function _groupCount(group: int): int {
        if (group <= 0)
            return root.navRows.length;
        if (group === 1)
            return root.qbtSections.length;
        return root.otherRows.filter(row => row.group === group - 2).length;
    }
    /// C25 K31–K32: the group is the server's engine's, headed by its name ("qbittorrent",
    /// "transmission").
    readonly property bool engineGroupIsQbt: root.features.qbtSettings !== false
    readonly property string engineGroupName: root.settings.engineGroupName
    /// The qBittorrent group's head: "playground 5.2.3".
    readonly property string qbtServerText: {
        const version = App.globalState.serverVersion.replace(/^v/, "");
        return App.serverName + (version.length > 0 ? " " + version : "");
    }
    /// The Backup pane's head (docs/24 §4): "home · qBittorrent 5.2.3".
    readonly property string qbtServerHead: {
        const version = App.globalState.serverVersion.replace(/^v/, "");
        return version.length > 0 ? qsTr("%1 · %2 %3").arg(App.serverName).arg(root.engineGroupName).arg(version)
                                  : App.serverName;
    }
    /// A line for the pane's head after a change: why the server said no, or what it kept.
    property string qbtNote: ""
    property bool qbtNoteError: false

    /// docs/34 D3 a: the nav's keyboard is on the server select, between About and Speed.
    property bool navOnServer: false
    /// The select is a stop of the nav's: two servers or more, and the nav drawn.
    readonly property bool serverStop: serverSelect.switches && !root.folded
    /// docs/34 D5 a: the footer's note after a switch made here.
    property string switchNote: ""
    /// docs/34 D6 a: the server "copy settings from" reads, picked in its row.
    property string copySourceId: ""

    /// The id of the server omaseed is on (a demo's table key is "demo": its default one).
    function _currentServerId(): string {
        const key = App.tableStateKey();
        return App.serverList.indexOfId(key) >= 0 ? key : App.serverList.defaultId;
    }

    /// The other servers' ids, starting after the one omaseed is on (where `s` would go).
    function _otherServerIds(): var {
        const count = App.serverList.count;
        const here = App.serverList.indexOfId(root._currentServerId());
        const ids = [];
        for (let i = 1; i < count; ++i)
            ids.push(App.serverList.idAt(((here < 0 ? 0 : here) + i) % count));
        return here < 0 ? [] : ids;
    }

    /// The servers copy can read: re-read on a switch (serverName) and when the list changes.
    readonly property var otherServerIds: App.serverName.length >= 0 && App.serverList.count >= 0
                                          && App.serverList.defaultId.length >= 0
                                          ? root._otherServerIds() : []
    /// A saved server speaks qBittorrent (servers.json's engine; none written is qBittorrent).
    function _isQbtServer(id: string): bool {
        const engine = App.serverList.serverMap(id).engine ?? "";
        return engine.length === 0 || engine === "qbittorrent";
    }
    /// C25 K33: the other servers with qBittorrent's settings and torrents, the only ones a
    /// copy can read and the scope line's "has its own".
    readonly property var otherQbtServerIds: root.otherServerIds.filter(id => root._isQbtServer(id))
    /// The one it reads now: the one picked, while it is still another server; else the next.
    readonly property string copySource: root.otherQbtServerIds.indexOf(root.copySourceId) >= 0
                                         ? root.copySourceId : (root.otherQbtServerIds[0] ?? "")
    readonly property string copySourceName: root.copySource.length > 0
                                             ? (App.serverList.serverMap(root.copySource).name ?? "") : ""

    /// How many cursor rows the pane on show has. Keybindings is a read-only list in v1.
    readonly property int paneRowCount: {
        if (root.inQbtBackup)
            return 5; // settings: export, import (#32), copy (#70); torrents: export, import (#33)
        if (root.inEngineBackup)
            return engineBackupPane.cursorCount; // export, the .part switch (C66), import (C40 X9)
        if (root.inQbtSearch)
            return searchPluginsPane.cursorCount;
        if (root.inQbt)
            return qbtPane.cursorCount;
        if (root.inOther)
            return 1; // "switch to NAME"
        switch (root.paneIndex) {
        case 1:
            return App.serverList.count + 1; // the servers, then "+ add a server"
        default:
            // omaseed's own rows are the table's (C42 Z7); Keybindings is a list, with none.
            return root.settings.count(root.navRows[root.paneIndex].id);
        }
    }

    function open(): void {
        if (root.folded)
            root.area = "pane";
        // The bar can change outside omaseed (`omarchy plugin disable`, the shell's own menu).
        App.barWidget.refresh();
        // The skill's links change outside omaseed too (`omaseed skill link|unlink`).
        App.agentSkill.refresh();
        sheet.open();
        if (root.inQbt)
            root._readQbt();
    }

    /// Settings › Servers with server `id`'s sheet open and testing (issue #2: its certificate
    /// was refused, so the sheet shows it to trust).
    function reviewServer(id: string): void {
        const map = App.serverList.serverMap(id);
        if (map.id === undefined)
            return;
        root.showPane(1);
        root.paneCursor = Math.max(0, App.serverList.indexOfId(id));
        root.area = "pane";
        if (!root.opened)
            root.open();
        serverSheet.reviewFor(map);
    }

    /// docs/33 S1: `,` in the server palette: Settings › Servers, its cursor on `id`.
    function showServer(id: string): void {
        root.showPane(1);
        root.paneCursor = Math.max(0, App.serverList.indexOfId(id));
        root.area = "pane";
        if (!root.opened)
            root.open();
    }

    /// docs/33 D9 (N2): the notice's "edit login": server `id`'s sheet, editing, the keyboard
    /// on the password.
    function editServerLogin(id: string): void {
        const map = App.serverList.serverMap(id);
        if (map.id === undefined)
            return;
        root.showServer(id);
        serverSheet.editLogin(map);
    }

    /// docs/63 §6 (DECISIONS C42 Z7): Settings on the pane of the table's row `rowId`, the
    /// cursor on it and the pane scrolled to it; `enter` there is the row's own. False when
    /// the row is not there now (Settings opens all the same, on its pane when it has one).
    function openOn(rowId: string): bool {
        const own = root.settings.own(rowId);
        if (own !== null) {
            const cursor = root.settings.cursorOf(rowId);
            root.showPane(root.navRows.findIndex(pane => pane.id === own.pane));
            root.area = "pane";
            if (cursor >= 0)
                root.paneCursor = cursor;
            if (!root.opened)
                root.open();
            return cursor >= 0;
        }
        // A server's: "server.<section>.<row key>".
        const parts = rowId.split(".");
        const at = parts[0] === "server" && parts.length > 2
                 && root.settings.serverSections.some(section => section.id === parts[1])
                 ? root.qbtSections.findIndex(section => section.id === parts[1]) : -1;
        if (at < 0) {
            if (!root.opened)
                root.open();
            return false;
        }
        root.showPane(root.qbtStart + at);
        root.area = "pane";
        if (!root.opened)
            root.open();
        else
            root._readQbt();
        // The pane's rows follow its section, which showPane just moved.
        const cursor = qbtPane.cursorOfKey(parts.slice(2).join("."));
        if (cursor >= 0)
            root.paneCursor = cursor;
        return cursor >= 0;
    }

    /// #145 (C26 SR13): search's empty state's link: Settings › qBittorrent › Search plugins.
    function openSearchPlugins(): void {
        root.showPane(root.qbtStart + root.qbtSections.length - 2);
        root.open();
    }

    /// DECISIONS C34 D20 a: search's way to its plugins (plugins ▾'s "manage plugins…", the
    /// search rail's "install a plugin…"): Settings › qBittorrent › Search plugins with the
    /// caret in its install field. esc there goes straight back to the search, as it was (the
    /// sheet gives the keys back to what had them).
    function openSearchPluginsInstall(): void {
        root.openSearchPlugins();
        root.area = "pane";
        root.paneCursor = 0;
        root._backToSearch = true;
        searchPluginsPane.field.focusInput();
    }

    /// DECISIONS C34 (the accepted call): a plugin turned off, clicked in search's rail: the
    /// same pane, the cursor on that plugin's row (space turns it on); esc goes back to the
    /// search, as the modal closes on it.
    function openSearchPluginsOn(name: string): void {
        root.openSearchPlugins();
        const plugins = App.searchPlugins;
        let row = -1;
        for (let i = 0; i < plugins.count && row < 0; ++i) {
            if (plugins.data(plugins.index(i, 0), SearchPlugins.NameRole) === name)
                row = i;
        }
        root.area = "pane";
        root.paneCursor = row >= 0 ? row + 2 : 0;
    }

    /// Opened by openSearchPluginsInstall(): the install field's esc closes the modal.
    property bool _backToSearch: false

    /// C32 D8 a: the alternative speeds' choice's "edit the presets…": the engine's Speed,
    /// where its turtle and burst rows are (qBittorrent's, Transmission's).
    function openSpeed(): void {
        root.showPane(root.qbtStart);
        root.open();
    }

        /// ctrl+shift+, (docs/16 §2): Settings, on the qBittorrent group.
    function openQbt(): void {
        if (root.qbtSections.length === 0)
            return;
        if (!root.inQbt)
            root.showPane(root.qbtStart);
        root.open();
    }

    /// The server's settings again, when a qBittorrent pane comes up, and its network
    /// interfaces for Connection.
    function _readQbt(): void {
        if (!App.serverPrefs.loading)
            App.serverPrefs.reload();
        if (root.inQbtBackup)
            App.refreshQbtBackupInfo();
        if (root.inQbtSearch)
            App.refreshSearchPlugins();
        if (root.qbtSection && root.qbtSection.id === "connection")
            App.serverPrefs.loadInterfaces(App.serverPrefs.values.current_network_interface ?? "");
    }

    function _flashQbtNote(text: string, error: bool): void {
        root.qbtNote = text;
        root.qbtNoteError = error;
        qbtNoteTimer.restart();
    }

    /// A change from the qBittorrent group: through the confirm when it can cut you off
    /// (docs/16 §3), straight to the server otherwise.
    function qbtRequest(changes: var, confirmKind: string, what: string): void {
        if (confirmKind.length === 0) {
            // C32 D8 a: the turtle's and burst's keys go through the presets.
            if (App.altPresets.owns(changes))
                App.altPresets.apply(changes);
            else
                App.serverPrefs.apply(changes);
            return;
        }
        const first = Object.keys(changes)[0];
        const value = changes[first];
        let message = "";
        let subtitle = "";
        let confirmText = qsTr("change");
        switch (confirmKind) {
        case "port":
            message = qsTr("Move the listening port to %1?").arg(value);
            subtitle = qsTr("Peers learn the new port at the next announce. Your router has to forward it too, or UPnP has to, or nobody can reach you.");
            break;
        case "anon":
            message = qsTr("Turn on anonymous mode?");
            subtitle = qsTr("It hides which client you use. Most private trackers allow only known clients, and may refuse you while it is on.");
            confirmText = qsTr("turn on");
            break;
        case "iface":
            message = first === "current_network_interface"
                    ? qsTr("Bind qBittorrent to %1?").arg(value ? value : qsTr("every interface"))
                    : qsTr("Use only %1?").arg(value ? value : qsTr("every address"));
            subtitle = qsTr("If that interface goes away (a VPN that drops, say), every transfer stops until it is back.");
            break;
        case "ipfilter":
            message = qsTr("Block the addresses in the filter?");
            subtitle = qsTr("Every address in the file is refused. A wrong file can block every peer, and your trackers too if you asked for that.");
            break;
        case "rotateKey":
            message = qsTr("Make a new API key?");
            subtitle = qsTr("The old key stops working at once, for anything that uses it. omaseed takes the new one if it signs in with a key.");
            confirmText = qsTr("new key");
            break;
        default: // "webui"
            if (changes.use_https === true) {
                // Issue #2: most certificates given to qBittorrent are self-signed.
                message = qsTr("Turn on HTTPS for the Web UI?");
                subtitle = qsTr("omaseed moves its saved server to https://. If the certificate is self-signed, the server sheet shows its fingerprint to trust; until you trust it, omaseed cannot reach the server.");
                confirmText = qsTr("turn on");
                break;
            }
            message = qsTr("Change the Web UI's %1?").arg(what.toLowerCase());
            subtitle = qsTr("omaseed signs in through the Web UI. It follows a new port, HTTPS or login by itself; anything else that shuts it out has to be put back in qBittorrent.");
            break;
        }
        qbtConfirm.pending = changes;
        qbtConfirm.kind = confirmKind;
        qbtConfirm.message = message;
        qbtConfirm.subtitle = subtitle;
        qbtConfirm.confirmText = confirmText;
        qbtConfirm.open();
    }

    /// A row's button: a random port, or a new API key.
    function qbtAction(action: string): void {
        if (action === "testPort") {
            // C25 K31: the engine's own test, for the port it has now.
            App.testPort(Number(App.serverPrefs.values.listen_port ?? 0));
        } else if (action === "randomPort") {
            const port = 1024 + Math.floor(Math.random() * (65535 - 1024));
            root.qbtRequest({
                                "listen_port": port
                            }, "port", qsTr("Listening port"));
        } else if (action === "rotateKey") {
            root.qbtRequest({}, "rotateKey", qsTr("API key"));
        }
    }

    /// The list sheet for a row's `list` (docs/16 §4).
    function qbtOpenList(list: var, what: string, confirmKind: string): void {
        const value = App.serverPrefs.values[list.key];
        const lines = list.dirs ? Object.keys(value ?? {}) : String(value ?? "").split(list.sep).map(
                                      line => line.trim()).filter(line => line.length > 0);
        qbtListSheet.list = list;
        qbtListSheet.confirmKind = confirmKind;
        qbtListSheet.openWith(what, list.what ?? "", lines);
    }

    /// The menu for a row's `pick`, under the row's button.
    function qbtOpenPick(pick: var, anchor: Item, confirmKind: string): void {
        let options = pick.options ?? [];
        if (pick.source === "interfaces")
            options = [["", qsTr("any")]].concat(App.serverPrefs.networkInterfaces.map(entry => [entry.value,
                                                                                                 entry.name]));
        else if (pick.source === "addresses")
            options = [["", qsTr("every address")]].concat(App.serverPrefs.interfaceAddresses.filter(
                                                               address => address.length > 0).map(
                                                               address => [address, address]));
        const current = App.serverPrefs.values[pick.key];
        qbtMenu.pick = pick;
        qbtMenu.options = options;
        qbtMenu.confirmKind = confirmKind;
        qbtMenu.items = options.map((option, index) => ({
                                                            "text": option[1],
                                                            "glyph": option[0] === current ? Glyphs.check : "",
                                                            "action": String(index)
                                                        }));
        const at = anchor.mapToItem(root, 0, anchor.height + Theme.space(4));
        qbtMenu.openAt(Math.round(at.x), Math.round(at.y));
        // On the value the server has now, not the first row.
        qbtMenu.cursorIndex = Math.max(0, options.findIndex(option => option[0] === current));
    }

    /// `s` in the qBittorrent group: the app moves to the next server, and the group with it.
    function qbtNextServer(): void {
        const count = App.serverList.count;
        if (count < 2)
            return;
        const current = App.tableStateKey();
        let at = -1;
        for (let i = 0; i < count; ++i) {
            if (App.serverList.idAt(i) === current)
                at = i;
        }
        // A demo run's table key is "demo", no server's id: go on from the default one.
        if (at < 0)
            at = App.serverList.indexOfId(App.serverList.defaultId);
        root.qbtSwitchTo(App.serverList.idAt((at + 1) % count));
    }

    /// docs/34 D5 a: a switch from Settings is the app's (C8, one connection), and the footer
    /// says so.
    function qbtSwitchTo(id: string): void {
        const name = App.serverList.serverMap(id).name;
        if (name === undefined || !App.setDefaultServer(id))
            return;
        root.switchNote = qsTr("omaseed is on %1 now · the library too").arg(name);
        switchNoteTimer.restart();
    }

    /// C25 K32: another engine's pane's "switch to NAME": omaseed moves there (docs/34 D5 a),
    /// and the same section opens in that server's group once it is the one on.
    function switchToOther(): void {
        const row = root.otherRow;
        if (row === null)
            return;
        root._pendingSection = row.section.id;
        root.qbtSwitchTo(row.serverId);
    }

    /// The group omaseed is on ends with a Backup holding its torrents: qBittorrent's, or
    /// another engine's that exports or imports them (C40 X1).
    readonly property bool hasTorrentsBackup: root.qbtSections.length > 0
                                              && root.qbtSections[root.qbtSections.length - 1].id === "backup"
    /// docs/34 D1 a: `t` (or the scope line's link) in omaseed's Backup: the engine's own, the
    /// cursor on Export torrents (qBittorrent's fourth row, another engine's first).
    function openTorrentsBackup(): void {
        if (!root.hasTorrentsBackup)
            return; // an engine with no Backup of its own
        root.showPane(root.qbtStart + root.qbtSections.length - 1);
        root.paneCursor = root.engineGroupIsQbt ? 3 : 0;
        root.area = "pane";
        bodyItem.forceActiveFocus();
    }

    /// docs/34 D6 a: "copy…", from the server picked in the row.
    function copyQbt(): void {
        if (!App.globalState.connected || App.qbtBackupBusy || root.copySource.length === 0)
            return;
        const error = App.copyQbtSettingsFrom(root.copySource);
        root.backupNote = error.length > 0 ? error : qsTr("reading %1…").arg(root.copySourceName);
        root.backupNoteError = error.length > 0;
    }

    /// The copy row's "private ▾": the other servers, under it.
    function openCopyPick(anchor: Item): void {
        const ids = root.otherQbtServerIds;
        if (ids.length === 0)
            return;
        copyMenu.items = ids.map(id => ({
                                            "text": App.serverList.serverMap(id).name,
                                            "glyph": id === root.copySource ? Glyphs.check : "",
                                            "action": id
                                        }));
        const at = anchor.mapToItem(root, 0, anchor.height + Theme.space(4));
        copyMenu.openAt(Math.round(at.x), Math.round(at.y));
        copyMenu.cursorIndex = Math.max(0, ids.indexOf(root.copySource));
    }

    function close(): void {
        root._pendingSection = "";
        sheet.close();
    }

    /// #385 (DECISIONS C70 SS4): what is open here about the server on show, which is being left:
    /// an import's plan for it, or a change of its settings. Settings itself follows the switch.
    function closeServerSheets(): void {
        const open = [torrentsImportSheet, qbtImportSheet, qbtConfirm, qbtListSheet, qbtMenu].filter(
                       panel => panel.opened);
        for (const panel of open)
            panel.close();
        qbtConfirm.pending = {};
        if (open.length > 0)
            bodyItem.forceActiveFocus();
    }

    /// The pane head's `esc`, clicked: what the key does with nothing over the modal, close
    /// it as rejected.
    function dismiss(): void {
        if (!sheet.opened)
            return;
        sheet.close();
        sheet.rejected();
    }

    /// Go to a pane by index and put the cursor on its first row.
    function showPane(index: int): void {
        if (index < 0 || index >= root.paneCount)
            return;
        root.navOnServer = false;
        root.paneIndex = index;
        root.paneCursor = 0;
    }

    // C25 K32: a switch to a server of another engine changes the group under the select; a
    // pane past its end goes to the group's first, or to General when there is no group.
    onQbtSectionsChanged: {
        // C25 K32: a switch made from another group's pane lands on the same section.
        const pending = root._pendingSection.length > 0
                      ? root.qbtSections.findIndex(section => section.id === root._pendingSection) : -1;
        if (pending >= 0) {
            root._pendingSection = "";
            root.navOnServer = false;
            root.paneIndex = root.navRows.length + pending;
            root.paneCursor = 0;
            Qt.callLater(root._revealNav);
            return;
        }
        // paneCount may not have followed yet: count from the sections themselves.
        if (root.paneIndex >= root.navRows.length + root.qbtSections.length) {
            root.navOnServer = false;
            root.paneIndex = root.qbtSections.length > 0 ? root.qbtStart : 0;
            root.paneCursor = 0;
        }
    }
    // The other groups change with the server list: a pane past their end goes to General.
    onOtherRowsChanged: {
        if (root.paneIndex >= root.paneCount) {
            root.navOnServer = false;
            root.paneIndex = 0;
            root.paneCursor = 0;
        }
    }

    // C25 K31: "test port"'s answer in words, in the pane head's note.
    Connections {
        function onPortTestChanged(): void {
            const test = App.portTest;
            if (test.state === "open" || test.state === "closed" || test.state === "failed")
                root._flashQbtNote(test.text, test.state !== "open");
        }

        target: App
    }

    /// `enter` / `space` on the cursor row of the pane on show. `how` is "enter" or "space":
    /// on a qBittorrent row with a switch and a field, space flips and enter edits.
    function activateRow(how = "enter"): void {
        if (root.inQbtSearch) {
            searchPluginsPane.activate(root.paneCursor, how);
            return;
        }
        if (root.inQbtBackup) {
            if (root.paneCursor === 0)
                root.exportQbt();
            else if (root.paneCursor === 1)
                root.chooseQbtImport();
            else if (root.paneCursor === 2 && how === "space")
                root.openCopyPick(copySourceButton); // docs/34 D6 a: which server to read
            else if (root.paneCursor === 2)
                root.copyQbt();
            else if (root.paneCursor === 3)
                root.exportTorrents();
            else
                root.chooseTorrentsImport();
            return;
        }
        if (root.inEngineBackup) {
            if (root.paneCursor === engineBackupPane.importCursor) {
                root.chooseTorrentsImport();
                return;
            }
            // C66 PB1: enter or space flips "name unfinished files back".
            if (root.paneCursor === engineBackupPane.nameBackCursor) {
                engineBackupPane.toggleNameBack();
                return;
            }
            // C40 X3: with the .torrent files out of sight, enter is "their folder…" and
            // space "export links…", as the copy row's two buttons.
            if (engineBackupPane.unseen && how !== "space")
                root.chooseTorrentFilesFolder();
            else if (engineBackupPane.exporting || engineBackupPane.seen || engineBackupPane.unseen)
                root.exportTorrents(engineBackupPane.exportNamesBack);
            return;
        }
        if (root.inQbt) {
            qbtPane.activate(root.paneCursor, how);
            return;
        }
        if (root.inOther) {
            root.switchToOther();
            return;
        }
        if (root.paneIndex === 1) {
            if (root.paneCursor >= App.serverList.count) {
                serverSheet.openNew();
                return;
            }
            const map = App.serverList.serverMap(root.cursorServerId());
            if (map.id !== undefined)
                serverSheet.openFor(map);
            return;
        }
        root.activateOwn(root.settings.rowAt(root.navRows[root.paneIndex].id, root.paneCursor));
    }

    /// Settings open on own row `id`, then what `enter` does there: the palette's commands for
    /// Backup's actions (C42 Z7, #269), whose notes land in the pane.
    function runOwn(id: string): void {
        root.openOn(id);
        root.activateOwn(id);
    }

    /// `enter` on omaseed's own row `id` (the table's, C42 Z7): the table flips a switch
    /// and moves a choice on; a number is its field here, an action its function.
    function activateOwn(id: string): void {
        const control = root.settings.activate(id);
        if (control === "number") {
            root._ownField(id).focusInput();
        } else if (control === "action") {
            ({
                    "general.handler": () => Xdg.registerAsDefaultHandler(),
                    "general.agents": () => App.agentSkill.linked ? root.openAgentSkillMenu() : App.agentSkill.link(),
                    "appearance.widget": () => root.customizeBarWidget(),
                    "appearance.tableColumns": () => root.columnsRequested(),
                    "appearance.layoutFile": () => App.openLayoutFile(),
                    "backup.backUp": () => root.backUp(),
                    "backup.restore": () => root.chooseRestore(),
                    "about.widgetLine": () => root.copyPluginLine()
                })[id]();
        }
    }

    /// What the last backup or restore said, under the Backup pane's rows.
    property string backupNote: ""
    property bool backupNoteError: false

    /// "back up…": the portal's save dialog, then the file.
    function backUp(): void {
        const path = App.pickBackupSavePath();
        if (path.length === 0)
            return;
        bodyItem.forceActiveFocus(); // back from the file dialog
        const error = App.backUpTo(path);
        root.backupNote = error.length > 0 ? error : qsTr("Backed up to %1.").arg(path);
        root.backupNoteError = error.length > 0;
    }

    /// "restore…": the portal's open dialog, then the sheet of what the file holds.
    function chooseRestore(): void {
        const path = App.pickBackupFile();
        if (path.length === 0)
            return;
        bodyItem.forceActiveFocus(); // back from the file dialog
        const info = App.readBackup(path);
        if (info.ok !== true) {
            root.backupNote = info.error;
            root.backupNoteError = true;
            return;
        }
        root.backupNote = "";
        restoreSheet.openFor(info);
    }

    /// #32, docs/24 §4: "export…" in Settings › qBittorrent › Backup, and the import sheet's
    /// "export current first" (`fromSheet`, whose note line says how it went).
    function exportQbt(fromSheet = false): void {
        if (!App.globalState.connected || App.qbtBackupBusy)
            return;
        const path = App.pickQbtExportPath();
        if (path.length === 0)
            return;
        if (!fromSheet)
            bodyItem.forceActiveFocus(); // back from the file dialog
        root._qbtExportFromSheet = fromSheet;
        root.backupNote = qsTr("exporting…");
        root.backupNoteError = false;
        App.exportQbtSettings(path);
    }
    property bool _qbtExportFromSheet: false

    /// "import…": the portal's open dialog, then the server is read and the sheet opens on
    /// `qbtImportRead`.
    function chooseQbtImport(): void {
        if (!App.globalState.connected || App.qbtBackupBusy)
            return;
        const path = App.pickQbtImportFile();
        if (path.length === 0)
            return;
        bodyItem.forceActiveFocus(); // back from the file dialog
        const error = App.readQbtSettings(path);
        root.backupNote = error.length > 0 ? error : qsTr("reading %1…").arg(App.serverName);
        root.backupNoteError = error.length > 0;
    }

    /// #33, docs/24 §4: "export…" under torrents, or "stop" while an export runs. `nameBack`:
    /// a Transmission's "name unfinished files back" (C66 PB2).
    function exportTorrents(nameBack = false): void {
        if (App.torrentsBackupRunning === "export") {
            App.cancelTorrentsBackup();
            return;
        }
        if (!App.globalState.connected || App.torrentsBackupRunning.length > 0)
            return;
        const path = App.pickTorrentsExportPath();
        if (path.length === 0)
            return;
        bodyItem.forceActiveFocus(); // back from the file dialog
        root.backupNote = "";
        App.exportTorrents(path, nameBack);
    }

    /// "their folder…" (docs/57 §4, C40 X3): the portal's folder chooser for the daemon's
    /// .torrent files as this machine sees them; App checks the pick and remembers it.
    function chooseTorrentFilesFolder(): void {
        if (!App.globalState.connected || App.torrentsBackupRunning.length > 0)
            return;
        root.backupNote = "";
        App.pickTorrentFilesFolder();
        bodyItem.forceActiveFocus(); // back from the file dialog
    }

    /// "import…" under torrents: the portal's open dialog, then the file and the server are
    /// read and the sheet opens on `torrentsImportRead`; "stop" while an import runs.
    function chooseTorrentsImport(): void {
        if (App.torrentsBackupRunning === "import") {
            App.cancelTorrentsBackup();
            return;
        }
        if (!App.globalState.connected || App.torrentsBackupRunning.length > 0)
            return;
        const path = App.pickTorrentsImportFile();
        if (path.length === 0)
            return;
        bodyItem.forceActiveFocus(); // back from the file dialog
        const error = App.readTorrentsImport(path);
        root.backupNote = error;
        root.backupNoteError = error.length > 0;
    }

    /// Board 67 §3's `KINDS` (C50 GT8, GT3): [kind, what it covers, objectName stem].
    readonly property var agentGateLines: [["reads", qsTr("status, errors, log, moves. Off: every word says no."), "agentReads"],
        ["fixes", qsTr("retry, start-here, recheck, reannounce, pause, resume, dismiss, locate, stop, start, the queue's order"), "agentFixes"],
        ["moves", qsTr("move to a folder, move back. Never without asking."), "agentMoves"],
        ["remove", qsTr("a torrent whose files are gone; never its files. Never without asking."), "agentRemove"],
        ["delete", qsTr("a torrent and its files, for good; refused while another torrent uses them. Never without asking."), "agentDelete"],
        ["queueing", qsTr("qBittorrent's queueing on or off and how many at a time; no other setting. Never without asking."), "agentQueueing"]]
    readonly property var agentGateTitles: ({
                                                "reads": qsTr("Reads"),
                                                "fixes": qsTr("Fixes"),
                                                "moves": qsTr("Moves"),
                                                "remove": qsTr("Remove"),
                                                "delete": qsTr("Delete"),
                                                "queueing": qsTr("Queueing")
                                            })
    /// The person's skins as App lists them (`{name, description, reads, reason, dropped}`).
    readonly property var _userSkins: App.userSkins
    /// Board 55 §4: the second line names each skin while there are at most three; past
    /// three, one chip, yours ▾, opens them in a menu.
    readonly property bool _userSkinsFolded: root._userSkins.length > 3
    /// The person's skin the choice names, null for a built-in choice or a folder not listed.
    readonly property var _chosenUserSkin: root._userSkins.find(own => own.name === App.skinChoice) ?? null
    readonly property bool _choiceIsUserSkin: !root.settings.builtInSkins.some(option => option[0] === App.skinChoice)
    /// The skin note's question 1, ruled: no font is bundled, so a choice that can draw
    /// Console names its fonts that aren't installed (none when the desktop asks for the
    /// shell's font, fx.fonts = system). A skin of the person's names its own.
    readonly property var _consoleFontsMissing: App.skinChoice === "omarchy" || Theme.skin.systemFonts
        ? [] : Theme.skin.missingFontsOf(root._choiceIsUserSkin ? App.skinChoice : "console")
    readonly property string _skinFontsLine: root._consoleFontsMissing.length === 0 ? ""
        : root._choiceIsUserSkin
          ? qsTr("Not installed: %1. %2 uses stand-ins for them.").arg(root._consoleFontsMissing.join(", ")).arg(App.skinChoice)
          : qsTr("Not installed: %1. Console uses stand-ins for them.").arg(root._consoleFontsMissing.join(", "))
    /// One drop as the yellow line says it: the token, its value, and why it was left
    /// ("isn't between 0 and 1"; DECISIONS C37 U5).
    /// A ground's recipe is dropped whole, its why naming the part ("its alpha is not …"):
    /// that part is said as the token, `grounds.hover.alpha 1.4`.
    function _dropText(drop: var): string {
        const part = /^its (\w+) is not (.*)$/.exec(drop.why);
        const inRecipe = part !== null && drop.value !== null && typeof drop.value === "object"
            && drop.value[part[1]] !== undefined;
        const token = inRecipe ? drop.token + "." + part[1] : drop.token;
        const value = inRecipe ? drop.value[part[1]] : drop.value;
        const why = inRecipe ? "isn't " + part[2]
            : drop.why.startsWith("not ") ? "isn't " + drop.why.slice(4) : drop.why;
        return token + (value === null || value === undefined ? "" : " " + JSON.stringify(value)) + " " + why;
    }
    /// A drop's token as the yellow line names it (see _dropText).
    function _dropToken(drop: var): string {
        return root._dropText(drop).split(" ")[0];
    }
    /// Why the asked-for skin is drawn as Omarchy's, as the yellow line ends it.
    function _notDrawnWhy(reason: string): string {
        if (reason === "newer")
            return qsTr("version %1 is newer than this omaseed.").arg(Theme.skin.version);
        if (reason === "unparseable")
            return qsTr("its skin.json doesn't parse.");
        if (reason === "no version")
            return qsTr("it has no version.");
        if (reason === "missing")
            return qsTr("its folder is gone.");
        return reason + ".";
    }
    /// Board 55 §4's yellow line, shown only while there is something to say: the drawn skin
    /// left tokens at Omarchy's, or was left whole (C37 U1, U5); the fonts line after it.
    readonly property string _skinDropsLine: {
        const skin = Theme.skin;
        const name = skin.requested;
        if (skin.reason.length > 0)
            return qsTr("%1 isn't drawn: %2").arg(name).arg(root._notDrawnWhy(skin.reason));
        const drops = skin.drops;
        if (drops.length === 1)
            return qsTr("%1: 1 token left at Omarchy's: %2.").arg(name).arg(root._dropText(drops[0]));
        if (drops.length > 1)
            return qsTr("%1: %n token(s) left at Omarchy's: %2 and %3 more. omaseed check %1 names them.", "", drops.length)
                .arg(name).arg(root._dropToken(drops[0])).arg(drops.length - 1);
        return "";
    }
    readonly property string _skinWarning: [root._skinDropsLine, root._skinFontsLine]
        .filter(line => line.length > 0).join(" ")

    /// The person's layouts as App lists them (`{name, description, reads, reason, dropped}`).
    readonly property var _userLayouts: App.userLayouts
    /// As the Skin row's (board 55 §4): past three, one chip, yours ▾.
    readonly property bool _userLayoutsFolded: root._userLayouts.length > 3
    readonly property var _chosenUserLayout: root._userLayouts.find(own => own.name === App.layoutChoice) ?? null
    /// One layout drop as the yellow line says it: the key, its value, and why in brackets
    /// (board 66 §4: `rows.hidden "needsYou" (needs you is always shown)`).
    function _layoutDropText(drop: var): string {
        return drop.key + (drop.value === null || drop.value === undefined ? "" : " " + JSON.stringify(drop.value))
            + " (" + drop.why + ")";
    }
    /// Why the asked-for layout is drawn as omarchy, as the yellow line ends it (C49 LY9 a).
    function _layoutNotDrawnWhy(reason: string): string {
        if (reason === "newer")
            return qsTr("version %1 is newer than this omaseed.").arg(root.settings.layout.version);
        if (reason === "unparseable")
            return qsTr("its layout.json doesn't parse.");
        if (reason === "no version")
            return qsTr("it has no version.");
        if (reason === "missing")
            return qsTr("its folder is gone.");
        if (reason === "unknown layout")
            return qsTr("there is no layout by that name.");
        return reason + ".";
    }
    /// DECISIONS C49 LY3 a, LY9 a: the Layout row's yellow line, shown only while there is
    /// something to say: the layout left whole or keys at omarchy's, a file the rows can't
    /// write, an edit refused.
    readonly property string _layoutWarning: {
        const layout = root.settings.layout;
        const name = layout.requested;
        const lines = [];
        if (layout.reason.length > 0)
            lines.push(qsTr("%1 isn't drawn: %2").arg(name).arg(root._layoutNotDrawnWhy(layout.reason)));
        const drops = layout.drops;
        if (drops.length === 1)
            lines.push(qsTr("%1: 1 key left at omarchy's: %2.").arg(name).arg(root._layoutDropText(drops[0])));
        else if (drops.length > 1)
            lines.push(qsTr("%1: %n key(s) left at omarchy's: %2 and %3 more. omaseed check --layout %1 names them.", "",
                            drops.length).arg(name).arg(drops[0].key).arg(drops.length - 1));
        if (!layout.writable)
            lines.push(qsTr("Fix the file first: the rows below don't write it until then."));
        if (layout.problem.length > 0)
            lines.push(qsTr("Not saved: %1.").arg(layout.problem));
        return lines.join(" ");
    }

    /// The Layout row's yours ▾: the person's layouts in a menu under it, a check on the
    /// chosen one.
    function openUserLayoutPick(anchor: Item): void {
        const names = root._userLayouts.map(own => own.name);
        if (names.length === 0)
            return;
        layoutMenu.items = names.map(name => ({
                                                  "text": name,
                                                  "glyph": name === App.layoutChoice ? Glyphs.check : "",
                                                  "action": name
                                              }));
        const at = anchor.mapToItem(root, 0, anchor.height + Theme.space(4));
        layoutMenu.openAt(Math.round(at.x), Math.round(at.y));
        layoutMenu.cursorIndex = Math.max(0, names.indexOf(App.layoutChoice));
    }

    /// The Skin row's yours ▾: the person's skins in a menu under it, a check on the drawn one.
    function openUserSkinPick(anchor: Item): void {
        const names = root._userSkins.map(own => own.name);
        if (names.length === 0)
            return;
        skinMenu.items = names.map(name => ({
                                                "text": name,
                                                "glyph": name === App.skinChoice ? Glyphs.check : "",
                                                "action": name
                                            }));
        const at = anchor.mapToItem(root, 0, anchor.height + Theme.space(4));
        skinMenu.openAt(Math.round(at.x), Math.round(at.y));
        skinMenu.cursorIndex = Math.max(0, names.indexOf(App.skinChoice));
    }

    /// The Agents row's agents in words: "Claude Code", "Claude Code and Codex", "Claude
    /// Code, Codex and pi" (docs/65 §5).
    function _joinedAgents(names: list<string>): string {
        if (names.length < 2)
            return names.length === 1 ? names[0] : "";
        return qsTr("%1 and %2").arg(names.slice(0, -1).join(", ")).arg(names[names.length - 1]);
    }

    /// The Agents row's ⋯, drawn in that row's delegate (#269), which sets it.
    property Item _agentSkillMore: null

    /// The Agents row's ⋯: unlink, in a menu under the chip, its right edge on the chip's, so
    /// it stays inside the card (docs/65 §5).
    function openAgentSkillMenu(): void {
        const more = root._agentSkillMore;
        if (more === null)
            return;
        const at = more.mapToItem(root, more.width - agentSkillMenu.menuWidth, more.height + Theme.space(4));
        agentSkillMenu.openAt(Math.round(at.x), Math.round(at.y));
    }

    /// The id of the server the Servers pane's cursor is on, or "" on the add row.
    function cursorServerId(): string {
        if (root.paneIndex !== 1 || root.paneCursor < 0
                || root.paneCursor >= App.serverList.count)
            return "";
        return App.serverList.idAt(root.paneCursor);
    }

    /// `x` / `delete` in the Servers pane, through the shell's confirm (spec §3 Fig. 6).
    function removeCursorServer(): void {
        const id = root.cursorServerId();
        if (id.length === 0)
            return;
        const map = App.serverList.serverMap(id);
        confirm.pendingId = id;
        confirm.message = qsTr("Remove the server %1?").arg(map.name);
        // Only a server with a credential has a stored secret to lose (review RUN-14).
        confirm.subtitle = map.authMode === "none"
                ? qsTr("%1 · nothing on the server is touched.").arg(map.url)
                : qsTr("%1 · the stored secret goes with it. Nothing on the server is touched.").arg(map.url);
        confirm.open();
    }

    /// `e`, or the row menu's "edit": the server's form straight away, the keyboard on its
    /// first field (#201 F9); a click or `enter` on the row opens its page.
    function editCursorServer(): void {
        const id = root.cursorServerId();
        const map = id.length > 0 ? App.serverList.serverMap(id) : ({});
        if (map.id !== undefined)
            serverSheet.openEditFor(map);
    }

    /// A right-click on a server row (the cursor already moved there): its menu at `x`, `y`
    /// in the modal's coordinates, the mouse's way to what `enter`, `d` and `x` do (#51 D4).
    function openServerMenu(x: int, y: int): void {
        const id = root.cursorServerId();
        if (id.length === 0)
            return;
        serverMenu.serverId = id;
        serverMenu.isDefault = App.serverList.serverMap(id).isDefault === true;
        serverMenu.openAt(x, y);
    }

    /// A row of the server menu: what its key does on the row.
    function serverMenuAction(action: string): void {
        const id = serverMenu.serverId;
        root.paneCursor = Math.max(0, App.serverList.indexOfId(id));
        if (action === "edit") {
            root.editCursorServer();
        } else if (action === "test") {
            const map = App.serverList.serverMap(id);
            if (map.id !== undefined)
                serverSheet.reviewFor(map);
        } else if (action === "default") {
            App.switchServer(id);
        } else if (action === "remove") {
            root.removeCursorServer();
        }
    }

    /// Board 51 D4 a: the rail's server menu's edit…, test the connection and remove…, as
    /// this pane's own row menu runs them, on server `id`'s row.
    function serverAction(id: string, action: string): void {
        if (App.serverList.indexOfId(id) < 0)
            return;
        root.showServer(id);
        serverMenu.serverId = id;
        root.serverMenuAction(action);
    }

    /// The About pane's copyable `omaseed --install-bar-widget` line.
    function copyPluginLine(): void {
        clipboard.text = App.barWidgetCommand;
        clipboard.selectAll();
        clipboard.copy();
        clipboard.deselect();
    }

    /// The own rows' number fields by row id (#269: each registers itself as its row is
    /// drawn).
    property var _ownFields: ({})

    /// Own row `id`'s field, or null.
    function _ownField(id: string): var {
        return root._ownFields[id] ?? null;
    }

    /// The number fields show a stored value, and nothing (the placeholder: follow, the
    /// shell's value) when there is none, so a value set in an earlier session is visible, and
    /// one App refused does not stay in the field. `Field.text` is an alias on the editor, so
    /// a binding would break at the first keystroke: it is written when the modal opens and
    /// whenever App changes a value. A field with the caret is left alone: another setting
    /// changing must not eat its typing.
    function _syncOwnField(id: string): void {
        const field = root._ownField(id);
        if (field === null || field.editing)
            return;
        const value = root.settings.own(id).read();
        field.text = value > 0 ? String(value) : "";
    }

    function _syncOwnFields(): void {
        for (const id in root._ownFields)
            root._syncOwnField(id);
    }

    /// A number field's value reaches App on `enter` and when the caret leaves the field (a
    /// click elsewhere), as the qBittorrent rows' fields do. What does not parse is the
    /// row's empty value, and the field then shows what App kept.
    function _applyOwnField(id: string): void {
        const row = root.settings.own(id);
        row.write(parseInt(root._ownField(id).text, 10) || row.field.empty);
        root._syncOwnField(id);
    }

    /// A click on own row `id`: the cursor there, then what `enter` does.
    function clickOwn(id: string): void {
        root.paneCursor = root.settings.cursorOf(id);
        root.area = "pane";
        root.activateOwn(id);
    }

    /// docs/21: the widget's own settings live in its popup; this opens it there.
    function customizeBarWidget(): void {
        if (App.barWidget.inBar && !App.barWidget.busy)
            App.barWidget.openSettings();
    }

    /// The tallest pane's own height. Keybindings is left out: it is a list with a scroller of
    /// its own, and takes whatever height the others set.
    readonly property real _tallestPane: Math.max(generalPane.implicitHeight, serversPane.implicitHeight,
                                                  notificationsPane.implicitHeight,
                                                  appearancePane.implicitHeight, backupPane.implicitHeight,
                                                  aboutPane.implicitHeight)
    /// The most the body may take so that the whole modal stays within 85 % of the window:
    /// the sheet adds its padding, the gap and its hint row around the body.
    readonly property real _bodyCap: Math.max(Theme.space(200), Math.floor(root.height * 0.85) - 2
                                              * Theme.space(16) - Theme.space(12) - Theme.space(8) - 1
                                              - Math.ceil(captionMetrics.height))

    /// The pane's scroll bar, once it was needed on the pane on show: its room is kept until
    /// another pane shows. A pane that is shorter at the narrower width the bar leaves would
    /// otherwise put the bar up and take it down again for ever, freezing the window (a
    /// qBittorrent section, when Appearance lost three rows and the modal got shorter).
    property bool _paneBarKept: false

    /// The pane on show, in `navRows` order; every qBittorrent section is the one pane.
    readonly property Item _paneOnShow: root.inQbtBackup ? qbtBackupPane
                                                         : root.inEngineBackup ? engineBackupPane
                                                         : root.inQbtSearch ? searchPluginsPane
                                                         : root.inQbt ? qbtPane
                                                         : root.inOther ? otherPane
                                                                      : [generalPane, serversPane,
                                                                         notificationsPane, keysPane,
                                                                         appearancePane, backupPane,
                                                                         aboutPane][root.paneIndex]

    /// Scrolls the pane just enough to show the row with the cursor, so `j`/`k` never move
    /// it out of sight on a pane taller than the modal.
    function _revealCursor(): void {
        if (root.area !== "pane")
            return;
        const row = root._cursorRowIn(root._paneOnShow);
        if (row === null)
            return;
        const top = row.mapToItem(paneStack.contentItem, 0, 0).y;
        const bottom = top + row.height;
        if (top < paneStack.contentY)
            paneStack.contentY = top;
        else if (bottom > paneStack.contentY + paneStack.height)
            paneStack.contentY = bottom - paneStack.height;
    }

    function _cursorRowIn(item: Item): var {
        for (let i = 0; i < item.children.length; ++i) {
            const child = item.children[i];
            if (child.hasCursor === true)
                return child;
            const inner = root._cursorRowIn(child);
            if (inner !== null)
                return inner;
        }
        return null;
    }

    function _moveNav(delta: int): void {
        // docs/34 D3 a: the server select is a stop between About and Speed; on it, the pane
        // stays the one it was.
        if (root.serverStop && root.area === "nav") {
            if (root.navOnServer) {
                root.showPane(delta > 0 ? root.qbtStart : root.qbtStart - 1);
                return;
            }
            if ((delta > 0 && root.paneIndex === root.qbtStart - 1)
                    || (delta < 0 && root.paneIndex === root.qbtStart)) {
                root.navOnServer = true;
                Qt.callLater(root._revealNav);
                return;
            }
        }
        root.showPane((root.paneIndex + delta + root.paneCount) % root.paneCount);
    }

    /// Scrolls the nav to keep its current row in view (both groups are taller than a short
    /// window).
    function _revealNav(): void {
        const row = root.navOnServer ? serverSelect
                                     : root.paneIndex < root.qbtStart ? navRepeater.itemAt(root.paneIndex)
                                     : root.paneIndex < root.otherStart ? qbtNavRepeater.itemAt(root.paneIndex - root.qbtStart)
                                                                        : otherNavRepeater.itemAt(root.paneIndex - root.otherStart);
        if (!row)
            return;
        const top = row.mapToItem(navColumn, 0, 0).y;
        if (top < navScroller.contentY)
            navScroller.contentY = Math.max(0, top - Theme.space(24));
        else if (top + row.height > navScroller.contentY + navScroller.height)
            navScroller.contentY = top + row.height - navScroller.height;
    }

    function _movePane(delta: int): void {
        if (root.paneRowCount <= 0)
            return;
        root.paneCursor = (root.paneCursor + delta + root.paneRowCount) % root.paneRowCount;
    }

    /// The text fields of the pane's row `cursor`, in order; [] for a row without one (a
    /// switch, a choice, a button) or one that is greyed out.
    function _rowFields(cursor: int): var {
        if (root.inQbtSearch || root.inQbtBackup || root.inEngineBackup)
            return [];
        if (root.inQbt) {
            const item = qbtPane.rowItem(cursor);
            return item && item.enabled && typeof item.fieldItems === "function" ? item.fieldItems() : [];
        }
        if (root.paneIndex >= root.qbtStart)
            return [];
        const field = root._ownField(root.settings.rowAt(root.navRows[root.paneIndex].id, cursor));
        return field ? [field] : [];
    }

    /// The caret into `field`, its text selected, as tab into a form's field does.
    function _tabInto(field: var): void {
        field.focusInput();
        field.selectAll();
    }

    /// docs/DECISIONS.md C32 D10 a: tab walks the modal as any form. The section list is one
    /// stop; then every row of the pane in order, a row of text fields one stop per field with
    /// the caret in it (what a field holds is sent as it loses the caret, as before); after the
    /// last row, the section list again. shift+tab walks back. Folded, there is no list: the
    /// walk wraps within the pane. j/k and enter still move and act on rows.
    function _tabStep(forward: bool): void {
        root.navOnServer = false;
        const step = forward ? 1 : -1;
        if (root.area === "pane") {
            const fields = root._rowFields(root.paneCursor);
            const at = fields.findIndex(field => field.editing);
            if (at >= 0) {
                const next = at + step;
                if (next >= 0 && next < fields.length) {
                    root._tabInto(fields[next]);
                    return;
                }
                bodyItem.forceActiveFocus();
            }
        }
        if (root.paneRowCount <= 0) {
            if (!root.folded)
                root.area = "nav";
            return;
        }
        let cursor;
        if (root.area === "nav") {
            cursor = forward ? 0 : root.paneRowCount - 1;
        } else {
            cursor = root.paneCursor + step;
            if (cursor < 0 || cursor >= root.paneRowCount) {
                if (!root.folded) {
                    root.area = "nav";
                    return;
                }
                cursor = (cursor + root.paneRowCount) % root.paneRowCount;
            }
        }
        root.area = "pane";
        root.paneCursor = cursor;
        const fields = root._rowFields(cursor);
        if (fields.length > 0)
            root._tabInto(fields[forward ? 0 : fields.length - 1]);
    }

    /// Every key the modal owns. `esc` is deliberately left alone — the Sheet closes on it —
    /// and everything else is swallowed, so nothing typed over the modal reaches the window
    /// behind it.
    function _onKey(event: var): void {
        if (event.key === Qt.Key_Escape)
            return;
        // C32 D10 a: before anything else, so tab from a field with the caret walks on too.
        if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
            root._tabStep(event.key === Qt.Key_Tab && !(event.modifiers & Qt.ShiftModifier));
            event.accepted = true;
            return;
        }
        // Folded, there is no nav to hand the keyboard to: the sideways keys move the tabs.
        if (root.folded) {
            switch (event.key) {
            case Qt.Key_H:
            case Qt.Key_Left:
            case Qt.Key_BracketLeft:
                root._moveNav(-1);
                event.accepted = true;
                return;
            case Qt.Key_L:
            case Qt.Key_Right:
            case Qt.Key_BracketRight:
                root._moveNav(1);
                event.accepted = true;
                return;
            default:
                break;
            }
        }
        // The digits pick a section of the group on show: 1–7 in omaseed's, 1–9 and 0 for the
        // last (Backup, #32) in the qBittorrent group's; Search plugins (#145), before it, has
        // no digit of its own.
        if ((event.key >= Qt.Key_1 && event.key <= Qt.Key_9) || event.key === Qt.Key_0) {
            const group = root._groupOf(root.paneIndex);
            const base = root._groupStart(group);
            const count = root._groupCount(group);
            const at = event.key === Qt.Key_0 ? (group > 0 ? count - 1 : 9) : event.key - Qt.Key_1;
            if (at < count)
                root.showPane(base + at);
            event.accepted = true;
            return;
        }
        // docs/34 D4 a: in every qBittorrent pane (Backup's too), and on the select itself.
        if (event.key === Qt.Key_S && (root.inQbt || root.navOnServer)) {
            root.qbtNextServer();
            event.accepted = true;
            return;
        }
        // docs/34 D1 a: omaseed's Backup links to qBittorrent's, where torrents are.
        if (event.key === Qt.Key_T && root.paneIndex === 5) {
            root.openTorrentsBackup();
            event.accepted = true;
            return;
        }
        // The select under the nav's cursor: enter (or l, space) opens its list.
        if (root.navOnServer && root.area === "nav") {
            switch (event.key) {
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Space:
            case Qt.Key_L:
            case Qt.Key_Right:
                serverSelect.openList();
                event.accepted = true;
                return;
            default:
                break;
            }
        }
        // The Servers pane's "add a server" row prints `a` whichever side has the keyboard,
        // so `2 a` from the nav adds one too (servers-walk: it used to need a tab first).
        if (event.key === Qt.Key_A && root.paneIndex === 1) {
            serverSheet.openNew();
            event.accepted = true;
            return;
        }
        if (root.area === "nav") {
            switch (event.key) {
            case Qt.Key_J:
            case Qt.Key_Down:
                root._moveNav(1);
                break;
            case Qt.Key_K:
            case Qt.Key_Up:
                root._moveNav(-1);
                break;
            case Qt.Key_L:
            case Qt.Key_Right:
            case Qt.Key_Return:
            case Qt.Key_Enter:
                root.area = "pane";
                break;
            default:
                break;
            }
            event.accepted = true;
            return;
        }

        switch (event.key) {
        case Qt.Key_J:
        case Qt.Key_Down:
            root._movePane(1);
            break;
        case Qt.Key_K:
        case Qt.Key_Up:
            root._movePane(-1);
            break;
        case Qt.Key_H:
        case Qt.Key_Left:
            root.area = "nav";
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            root.activateRow("enter");
            break;
        case Qt.Key_Space:
            root.activateRow("space");
            break;
        case Qt.Key_A:
            if (root.paneIndex === 1)
                serverSheet.openNew();
            break;
        case Qt.Key_X:
        case Qt.Key_Delete:
            if (root.paneIndex === 1)
                root.removeCursorServer();
            break;
        case Qt.Key_E:
            if (root.paneIndex === 1)
                root.editCursorServer();
            break;
        case Qt.Key_D:
            if (root.paneIndex === 1)
                App.switchServer(root.cursorServerId());
            else if (root.inQbt)
                qbtPane.resetDefaults(root.paneCursor);
            break;
        case Qt.Key_N: // docs/31 D8: Speed's "nights"
            if (root.inQbt)
                qbtPane.preset("n");
            break;
        default:
            break;
        }
        event.accepted = true;
    }

    Connections {
        function onLowDiskThresholdGiBChanged(): void {
            root._syncOwnFields();
        }

        function onSettingsChanged(): void {
            root._syncOwnFields();
        }

        // Another server: its settings, read afresh.
        function onServerChanged(): void {
            if (root.opened && root.inQbt)
                Qt.callLater(root._readQbt);
        }

        // HTTPS turned on that qBittorrent could not start: the app stays where it is.
        function onWebUiNotFollowed(why: string): void {
            root._flashQbtNote(why, true);
        }

        target: App
    }

    Connections {
        function onApplyFailed(keys: var, error: string): void {
            root._flashQbtNote(qsTr("not changed: %1").arg(error), true);
            qbtPane.syncFields();
        }

        function onApplied(keys: var, kept: var): void {
            if (keys.indexOf("current_network_interface") >= 0)
                App.serverPrefs.loadInterfaces(App.serverPrefs.values.current_network_interface ?? "");
            if (kept.length > 0)
                root._flashQbtNote(qsTr("the server kept its own value for %1").arg(kept.join(", ")),
                                   true);
            else
                root._flashQbtNote(qsTr("saved"), false);
        }

        function onApiKeyRotated(key: string): void {
            root._flashQbtNote(qsTr("new API key made"), false);
        }

        function onApiKeyRotateFailed(error: string): void {
            root._flashQbtNote(qsTr("no new key: %1").arg(error), true);
        }

        target: App.serverPrefs
    }

    // General's handler row says what Xdg answered (the table keeps it).
    Connections {
        function onIsDefaultMagnetHandlerResult(isDefault: bool, currentHandler: string): void {
            root.settings.handlerIsDefault = isDefault;
            root.settings.handlerCurrent = currentHandler;
        }

        function onRegistrationFinished(success: bool): void {
            if (success)
                Xdg.isDefaultMagnetHandler();
        }

        target: Xdg

        Component.onCompleted: Xdg.isDefaultMagnetHandler()
    }

    // #269: one row of omaseed's own panes, drawn from the settings table (SettingsTable's
    // `ownRows`), as qbtPane draws a server's rows from its sections: a `SettingsRow` whose
    // control the row's `control` picks; Agents, Skin and About's line are drawn their way.
    // Every own pane is a Repeater of these over `settings.paneRows(pane)`.
    Component {
        id: ownRowDelegate

        Loader {
            id: ownHolder

            required property var modelData
            readonly property var own: ownHolder.modelData

            Layout.fillWidth: true
            sourceComponent: ownHolder.own.look === "form" ? ownFormRow
                                                           : ownHolder.own.look === "agents" ? ownAgentsRow : ownRow
            visible: root.settings.isShown(ownHolder.own.id)

            Component {
                id: ownRow

                SettingsRow {
                    id: settingRow

                    readonly property var own: ownHolder.own

                    description: root.settings.description(settingRow.own.id)
                    glyph: settingRow.own.glyph ? Glyphs[settingRow.own.glyph] : ""
                    hasCursor: root.area === "pane" && root.paneCursor === root.settings.cursorOf(settingRow.own.id)
                    lead: settingRow.own.lead ? settingRow.own.lead() : ""
                    objectName: settingRow.own.objectName ?? ""
                    title: settingRow.own.title
                    warning: settingRow.own.look === "skin" ? root._skinWarning
                                                            : settingRow.own.look === "layout" ? root._layoutWarning
                                                            : settingRow.own.warning ? settingRow.own.warning() : ""

                    onClicked: root.clickOwn(settingRow.own.id)

                    Loader {
                        id: ownControl

                        readonly property var button: settingRow.own.button ?? null

                        sourceComponent: settingRow.own.look === "skin" ? skinControl
                                         : settingRow.own.look === "layout" ? layoutControl
                                         : settingRow.own.control === "switch" ? switchControl
                                         : settingRow.own.control === "choice" ? choiceControl
                                         : settingRow.own.control === "number" ? numberControl
                                         : ownControl.button === null ? null
                                         : ownControl.button.chip === true ? chipButtonControl : buttonControl

                        /// A button's press: the row's action, or the button's own.
                        function press(): void {
                            if (ownControl.button.setsCursor === true)
                                root.paneCursor = root.settings.cursorOf(settingRow.own.id);
                            if (ownControl.button.run)
                                ownControl.button.run();
                            else
                                root.activateOwn(settingRow.own.id);
                        }

                        Component {
                            id: switchControl

                            Toggle {
                                id: ownToggle

                                // #78: named by its row, whose title is a sibling text.
                                Accessible.name: settingRow.title
                                block: settingRow.ground
                                checked: settingRow.own.read()
                                enabled: root.settings.isEnabled(settingRow.own.id)
                                objectName: settingRow.own.toggleName ?? ""
                                opacity: enabled ? 1 : 0.45

                                onToggled: {
                                    settingRow.own.write(ownToggle.checked);
                                    // What was stored says where the switch is: a write that
                                    // failed leaves it where it was.
                                    ownToggle.checked = Qt.binding(() => settingRow.own.read());
                                }
                            }
                        }

                        Component {
                            id: choiceControl

                            RowLayout {
                                spacing: Theme.space(6)

                                // Backup's automatic copies: open folder before the chips.
                                Button {
                                    block: settingRow.ground
                                    text: ownControl.button !== null ? ownControl.button.text : ""
                                    visible: ownControl.button !== null

                                    onClicked: ownControl.press()
                                }

                                Repeater {
                                    model: root.settings.allOptions(settingRow.own.id)

                                    Chip {
                                        id: choiceChip

                                        required property var modelData

                                        block: settingRow.ground
                                        checkable: true
                                        enabled: root.settings.offers(settingRow.own.id, choiceChip.modelData[0])
                                                 && !(settingRow.own.held && settingRow.own.held())
                                        objectName: settingRow.own.chipName ? settingRow.own.chipName + choiceChip.modelData[0] : ""
                                        opacity: enabled ? 1 : 0.45
                                        selected: settingRow.own.read() === choiceChip.modelData[0]
                                        text: choiceChip.modelData[1]

                                        onClicked: settingRow.own.write(choiceChip.modelData[0])
                                    }
                                }
                            }
                        }

                        Component {
                            id: numberControl

                            Field {
                                id: ownField

                                readonly property var spec: settingRow.own.field

                                block: settingRow.ground
                                emptyValue: ownField.spec.emptyValue ? ownField.spec.emptyValue() : NaN
                                implicitWidth: Theme.space(110)
                                maximum: ownField.spec.maximum ?? Number.MAX_SAFE_INTEGER
                                minimum: ownField.spec.minimum ?? 0
                                numeric: true
                                objectName: ownField.spec.objectName
                                placeholder: ownField.spec.placeholder()
                                trailing: ownField.spec.trailing

                                onAccepted: {
                                    root._applyOwnField(settingRow.own.id);
                                    bodyItem.forceActiveFocus();
                                }
                                onCleared: {
                                    settingRow.own.write(ownField.spec.empty);
                                    root._syncOwnField(settingRow.own.id);
                                    bodyItem.forceActiveFocus();
                                }
                                onEditingChanged: {
                                    if (!ownField.editing)
                                        root._applyOwnField(settingRow.own.id);
                                }

                                // Found by its row's id: enter, tab and the syncs reach it.
                                Component.onCompleted: root._ownFields[settingRow.own.id] = ownField
                                Component.onDestruction: delete root._ownFields[settingRow.own.id]
                            }
                        }

                        Component {
                            id: buttonControl

                            Button {
                                block: settingRow.ground
                                bordered: ownControl.button.bordered === true
                                enabled: ownControl.button.enabled ? ownControl.button.enabled() : true
                                objectName: ownControl.button.objectName ?? ""
                                primary: ownControl.button.primary === true
                                text: ownControl.button.text

                                onClicked: ownControl.press()
                            }
                        }

                        Component {
                            id: chipButtonControl

                            Chip {
                                block: settingRow.ground
                                enabled: ownControl.button.enabled ? ownControl.button.enabled() : true
                                objectName: ownControl.button.objectName ?? ""
                                opacity: enabled ? 1 : 0.45
                                text: ownControl.button.text

                                onClicked: ownControl.press()
                            }
                        }

                        // DECISIONS C24 H11 (#171): the skin, first as board 46 draws it.
                        // Follow the desktop switches to the built-in Console while
                        // omarchy-console's skin is on (the skin note, ruled).
                        Component {
                            id: skinControl

                            ColumnLayout {
                                spacing: Theme.space(6)

                                RowLayout {
                                    spacing: Theme.space(6)

                                    Repeater {
                                        model: root.settings.builtInSkins

                                        Chip {
                                            id: skinChip

                                            required property var modelData

                                            block: settingRow.ground
                                            checkable: true
                                            objectName: "skinChip-" + skinChip.modelData[0]
                                            selected: App.skinChoice === skinChip.modelData[0]
                                            text: skinChip.modelData[1]

                                            onClicked: App.skinChoice = skinChip.modelData[0]
                                        }
                                    }
                                }

                                // Board 55 §4: the person's skins (C37 U1), at most three by
                                // name, else yours ▾; then open folder.
                                RowLayout {
                                    objectName: "skinYoursLine"
                                    spacing: Theme.space(6)

                                    Label {
                                        dim: true
                                        ink: settingRow.ink
                                        size: "small"
                                        text: qsTr("yours")
                                    }

                                    Label {
                                        dim: true
                                        ink: settingRow.ink
                                        objectName: "skinNoneYet"
                                        size: "small"
                                        text: qsTr("none yet")
                                        visible: root._userSkins.length === 0
                                    }

                                    Repeater {
                                        model: root._userSkinsFolded ? [] : root._userSkins

                                        Chip {
                                            id: userSkinChip

                                            required property var modelData

                                            block: settingRow.ground
                                            checkable: true
                                            objectName: "skinChip-" + userSkinChip.modelData.name
                                            selected: App.skinChoice === userSkinChip.modelData.name
                                            text: userSkinChip.modelData.name

                                            onClicked: App.skinChoice = userSkinChip.modelData.name
                                        }
                                    }

                                    Chip {
                                        id: skinYoursChip

                                        block: settingRow.ground
                                        checkable: true
                                        objectName: "skinYours"
                                        selected: root._chosenUserSkin !== null
                                        text: (root._chosenUserSkin !== null ? root._chosenUserSkin.name : qsTr("yours"))
                                              + "  " + Glyphs.chevronDown
                                        visible: root._userSkinsFolded

                                        onClicked: {
                                            root.paneCursor = root.settings.cursorOf("appearance.skin");
                                            root.openUserSkinPick(skinYoursChip);
                                        }
                                    }

                                    Button {
                                        block: settingRow.ground
                                        objectName: "skinOpenFolder"
                                        text: qsTr("open folder")

                                        onClicked: App.openSkinsFolder()
                                    }
                                }
                            }
                        }

                        // DECISIONS C49 LY3 a: the layout, the Skin row's twin (C37 U1): the
                        // built-in, the person's layouts (yours ▾ past three), open folder,
                        // and once, after the first edit on omarchy, the layout it saved.
                        Component {
                            id: layoutControl

                            ColumnLayout {
                                spacing: Theme.space(6)

                                RowLayout {
                                    spacing: Theme.space(6)

                                    Repeater {
                                        model: root.settings.builtInLayouts

                                        Chip {
                                            id: layoutChip

                                            required property var modelData

                                            block: settingRow.ground
                                            checkable: true
                                            objectName: "layoutChip-" + layoutChip.modelData[0]
                                            selected: App.layoutChoice === layoutChip.modelData[0]
                                            text: layoutChip.modelData[1]

                                            onClicked: App.layoutChoice = layoutChip.modelData[0]
                                        }
                                    }
                                }

                                RowLayout {
                                    objectName: "layoutYoursLine"
                                    spacing: Theme.space(6)

                                    Label {
                                        dim: true
                                        ink: settingRow.ink
                                        size: "small"
                                        text: qsTr("yours")
                                    }

                                    Label {
                                        dim: true
                                        ink: settingRow.ink
                                        objectName: "layoutNoneYet"
                                        size: "small"
                                        text: qsTr("none yet")
                                        visible: root._userLayouts.length === 0
                                    }

                                    Repeater {
                                        model: root._userLayoutsFolded ? [] : root._userLayouts

                                        Chip {
                                            id: userLayoutChip

                                            required property var modelData

                                            block: settingRow.ground
                                            checkable: true
                                            objectName: "layoutChip-" + userLayoutChip.modelData.name
                                            selected: App.layoutChoice === userLayoutChip.modelData.name
                                            text: userLayoutChip.modelData.name

                                            onClicked: App.layoutChoice = userLayoutChip.modelData.name
                                        }
                                    }

                                    Chip {
                                        id: layoutYoursChip

                                        block: settingRow.ground
                                        checkable: true
                                        objectName: "layoutYours"
                                        selected: root._chosenUserLayout !== null
                                        text: (root._chosenUserLayout !== null ? root._chosenUserLayout.name : qsTr("yours"))
                                              + "  " + Glyphs.chevronDown
                                        visible: root._userLayoutsFolded

                                        onClicked: {
                                            root.paneCursor = root.settings.cursorOf("appearance.layout");
                                            root.openUserLayoutPick(layoutYoursChip);
                                        }
                                    }

                                    Button {
                                        block: settingRow.ground
                                        objectName: "layoutOpenFolder"
                                        text: qsTr("open folder")

                                        onClicked: App.openLayoutsFolder()
                                    }
                                }

                                // LY3 a: said once, under the row, after the first edit on
                                // omarchy saved it as the person's own.
                                Label {
                                    // Read out as the line it is (#79's way), so a screen
                                    // reader, and a walk, hear it once it shows.
                                    Accessible.name: text
                                    Accessible.role: Accessible.StaticText
                                    Layout.fillWidth: true
                                    dim: true
                                    ink: settingRow.ink
                                    objectName: "layoutSavedAs"
                                    size: "small"
                                    text: qsTr("Saved as your layout %1.").arg(root.settings.layout.savedAs)
                                    visible: root.settings.layout.savedAs.length > 0
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }
                }
            }

            // Board 65 §5 (DECISIONS C48 AS8 a): the Agents row. Its Skill line says what
            // `omaseed skill status` says; link the skill runs what `omaseed skill link`
            // does, and ⋯ holds unlink once linked. Under it the gate's lines, each a row of
            // the table (`within` it).
            Component {
                id: ownAgentsRow

                SettingsRow {
                    id: agentsRow

                    readonly property var own: ownHolder.own

                    description: root.settings.description(agentsRow.own.id)
                    glyph: Glyphs[agentsRow.own.glyph]
                    hasCursor: root.area === "pane" && root.paneCursor === root.settings.cursorOf(agentsRow.own.id)
                    objectName: agentsRow.own.objectName
                    title: agentsRow.own.title
                    warning: agentsRow.own.warning()

                    onClicked: root.clickOwn(agentsRow.own.id)

                    below: ColumnLayout {
                        spacing: Theme.space(6)
                        width: parent ? parent.width : 0

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space(12)

                            Label {
                                id: agentSkillLine

                                // A screen reader says the line too (and omabox tree finds it).
                                Accessible.name: agentSkillLine.text
                                Accessible.role: Accessible.StaticText
                                Layout.fillWidth: true
                                ink: agentsRow.ink
                                objectName: "agentSkillLine"
                                size: "small"
                                text: App.agentSkill.linked ? qsTr("Skill · linked for %1. Your agent loads it when you ask about a download or omaseed's look.").arg(
                                                                  root._joinedAgents(App.agentSkill.agents)) : qsTr(
                                                                  "Skill · not linked. Linked, an agent started anywhere finds omaseed's guide.")
                                wrapMode: Text.Wrap
                            }

                            Chip {
                                block: agentsRow.ground
                                enabled: !App.agentSkill.busy
                                objectName: "agentSkillLink"
                                opacity: enabled ? 1 : 0.45
                                text: qsTr("link the skill")
                                visible: !App.agentSkill.linked

                                onClicked: App.agentSkill.link()
                            }

                            Chip {
                                id: agentSkillMore

                                // The glyph alone has no words: a screen reader hears what it holds.
                                Accessible.name: qsTr("unlink")
                                block: agentsRow.ground
                                enabled: !App.agentSkill.busy
                                glyph: Glyphs.more
                                objectName: "agentSkillMore"
                                opacity: enabled ? 1 : 0.45
                                tooltip: qsTr("unlink")
                                visible: App.agentSkill.linked

                                onClicked: root.openAgentSkillMenu()

                                Component.onCompleted: root._agentSkillMore = agentSkillMore
                            }
                        }

                        // C45 V18: what the last act through `do` was; empty until one.
                        // C50 GT6: add back… while anything an agent removed is kept.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space(12)
                            // Not the children's own visible: those read false while
                            // this row is hidden, so it would never show.
                            visible: (App.agentLast.text ?? "").length > 0 || App.removedKept.length > 0

                            Label {
                                id: agentLastLine

                                Accessible.name: agentLastLine.text
                                Accessible.role: Accessible.StaticText
                                Layout.fillWidth: true
                                dim: true
                                ink: agentsRow.ink
                                objectName: "agentLastLine"
                                size: "caption"
                                text: App.agentLast.text ?? ""
                                visible: agentLastLine.text.length > 0
                                wrapMode: Text.Wrap
                            }

                            Item {
                                Layout.fillWidth: true
                                visible: agentLastLine.text.length === 0
                            }

                            Chip {
                                id: agentAddBack

                                block: agentsRow.ground
                                objectName: "agentAddBack"
                                text: qsTr("add back… (%1 kept)").arg(App.removedKept.length)
                                visible: App.removedKept.length > 0

                                onClicked: removedSheet.open()
                            }
                        }

                        Hairline {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.hairWidth
                            Layout.topMargin: Theme.space(2)
                        }

                        // Board 67 §3 (C50 GT8, GT3): Reads, then the three acting
                        // kinds, greyed while Reads is off (their levels kept).
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0

                            Repeater {
                                model: root.agentGateLines

                                AgentGateLine {
                                    id: gateLine

                                    required property var modelData
                                    readonly property string rowId: "general.agents." + gateLine.modelData[0]

                                    Layout.fillWidth: true
                                    block: agentsRow.ground
                                    chipPrefix: gateLine.modelData[2] + "Chip_"
                                    greyed: gateLine.modelData[0] !== "reads" && App.agentReads === "off"
                                    hasCursor: root.area === "pane" && root.paneCursor === root.settings.cursorOf(gateLine.rowId)
                                    ink: agentsRow.ink
                                    objectName: gateLine.modelData[2] + "Line"
                                    offered: value => root.settings.offers(gateLine.rowId, value)
                                    options: root.settings.allOptions(gateLine.rowId)
                                    subtitle: gateLine.modelData[1]
                                    title: root.agentGateTitles[gateLine.modelData[0]]
                                    value: root.settings.own(gateLine.rowId).read()

                                    onChosen: value => root.settings.own(gateLine.rowId).write(value)
                                    onClicked: {
                                        root.paneCursor = root.settings.cursorOf(gateLine.rowId);
                                        root.area = "pane";
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // About's line to copy: a labelled field, not a behaviour row.
            Component {
                id: ownFormRow

                FormRow {
                    id: formRow

                    readonly property var own: ownHolder.own

                    label: formRow.own.title

                    RowLayout {
                        spacing: Theme.space(8)

                        Field {
                            Layout.fillWidth: true
                            accessibleName: qsTr("command that adds the bar widget")
                            hasCursor: root.area === "pane" && root.paneCursor === root.settings.cursorOf(formRow.own.id)
                            text: App.barWidgetCommand
                        }

                        Button {
                            bordered: true
                            text: qsTr("copy")

                            onClicked: root.activateOwn(formRow.own.id)
                        }
                    }
                }
            }
        }
    }

    Timer {
        id: qbtNoteTimer

        interval: 6000

        onTriggered: root.qbtNote = ""
    }

    Timer {
        id: switchNoteTimer

        interval: 8000

        onTriggered: root.switchNote = ""
    }

    onOpenedChanged: {
        if (root.opened) {
            root._syncOwnFields();
        } else {
            root.navOnServer = false;
            root.switchNote = "";
            root._backToSearch = false;
        }
    }
    onPaneIndexChanged: {
        paneStack.contentY = 0;
        // The new pane's own need, which its bindings may have settled before this ran.
        root._paneBarKept = paneBar.needed;
        // A click on a tab sets the tabs' own index, which ends a binding; keep them in step.
        // From paneIndex itself: `inQbt` may not have caught up yet inside this handler.
        const group = root._groupOf(root.paneIndex);
        sectionTabs.currentIndex = root.paneIndex - root._groupStart(group);
        groupTabs.currentIndex = group;
        root.qbtNote = "";
        root.backupNote = "";
        if (root.paneIndex === 5)
            App.refreshBackupInfo();
        Qt.callLater(root._revealNav);
        if (root.opened && group === 1)
            Qt.callLater(root._readQbt);
    }
    onPaneCursorChanged: Qt.callLater(root._revealCursor)
    onAreaChanged: {
        if (root.area === "pane")
            root.navOnServer = false;
        Qt.callLater(root._revealCursor);
    }

    FontMetrics {
        id: captionMetrics

        font.family: Theme.fontFamily
        font.pixelSize: Theme.font.caption
    }

    // Nothing typed while any of the three overlays is up may reach the window behind them:
    // what the sheet, the server sheet and the confirm leave unhandled stops here.
    Keys.onPressed: event => {
        if (event.key !== Qt.Key_Escape
                && (sheet.opened || serverSheet.opened || confirm.opened || qbtConfirm.opened
                    || qbtListSheet.opened || qbtMenu.opened || serverSelect.listOpen
                    || copyMenu.opened || skinMenu.opened || agentSkillMenu.opened))
            event.accepted = true;
    }

    // The clipboard, for the About pane's install line. QML has no clipboard API of its own;
    // an off-screen TextEdit is the standard way to reach it.
    TextEdit {
        id: clipboard

        visible: false
    }

    Sheet {
        id: sheet

        // #79: the dialog is "settings", as the nav's caption says; the panes' titles are
        // headings inside it.
        accessibleName: qsTr("settings")
        anchors.fill: parent
        // The head belongs to the pane in this figure, not to the sheet: no glyph, no title,
        // and no `esc` chip up there either.
        escText: ""
        // docs/34 D5 a: after a switch from here, that the library went with it.
        note: root.switchNote
        sheetWidth: Theme.space(760)
        title: ""

        onRejected: root.closed()

        Item {
            id: bodyItem

            /// The Sheet's focus trap recognises anything with a `focusInput()`; this item is
            /// the one focusable thing in the body, and it owns every key the modal handles.
            function focusInput(): void {
                bodyItem.forceActiveFocus();
            }

            Layout.fillWidth: true
            // Batch-2 J3: one height whatever the pane, so moving through the nav never moves
            // the modal: the tallest pane's, never shorter than Fig. 16's own body, and capped
            // so the modal stays within 85 % of the window. A pane taller than that scrolls.
            implicitHeight: Math.min(root._bodyCap, Math.max(Theme.space(470), paneHead.implicitHeight
                                                             + Theme.space(12) + root._tallestPane))

            Keys.onPressed: event => root._onKey(event)

            // A press anywhere in the body outside the field with the caret takes the caret
            // out of it, so a value typed and clicked away from is applied (the fields apply
            // on editing end): a click on the pane's empty space or a switch would otherwise
            // leave the caret where it was. Over everything, and it lets every press go on
            // to what is under it.
            // a11y-ignore A2: no control: it hears presses and passes every one on (#77)
            MouseArea {
                acceptedButtons: Qt.AllButtons
                anchors.fill: parent
                objectName: "settingsBlur"
                z: 1

                onPressed: mouse => {
                    mouse.accepted = false;
                    const focused = bodyItem.Window.activeFocusItem;
                    const field = focused ? focused.parent : null;
                    if (!field || typeof field.focusInput !== "function" || field.editing !== true)
                        return;
                    const at = mapToItem(field, mouse.x, mouse.y);
                    if (!field.contains(at))
                        bodyItem.forceActiveFocus();
                }
            }

            RowLayout {
                id: bodyRow

                anchors.fill: parent
                spacing: 0

                // ---- the nav (`.settings .nav`) ---------------------------------------
                // Two groups (docs/16 §2): omaseed's own six, then the server's nine under a
                // head that names it. Taller than a short window, so it scrolls.
                Flickable {
                    id: navScroller

                    Layout.fillHeight: true
                    Layout.fillWidth: false
                    Layout.maximumWidth: Theme.space(150)
                    Layout.preferredWidth: Theme.space(150)
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    contentHeight: navColumn.implicitHeight
                    contentWidth: width
                    objectName: "settingsNav"
                    visible: !root.folded

                    // A wheel notch moves three rows and quick notches add up, as in the
                    // library (Kit/WheelScroll), on the Flickable rather than what scrolls.
                    WheelScroll {
                        anchors.fill: parent
                        flickable: navScroller
                        objectName: "settingsNavWheel"
                        parent: navScroller
                        z: 2
                    }

                    ColumnLayout {
                        id: navColumn

                        spacing: 1
                        width: navScroller.width

                        Label {
                            Layout.bottomMargin: Theme.space(8)
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.space(4)
                            text: qsTr("settings")
                            tracked: true
                        }

                        Repeater {
                            id: navRepeater

                            model: root.navRows

                            RailRow {
                                id: navRow

                                required property int index
                                required property var modelData

                                Layout.fillWidth: true
                                objectName: "navRow" + navRow.index
                                glyph: navRow.modelData.glyph
                                hasCursor: root.area === "nav" && !root.navOnServer
                                           && root.paneIndex === navRow.index
                                selected: root.paneIndex === navRow.index
                                text: navRow.modelData.text

                                onClicked: {
                                    root.showPane(navRow.index);
                                    root.area = "nav";
                                    bodyItem.forceActiveFocus();
                                }
                            }
                        }

                        // docs/16 §2: the group's head names the server it edits:
                        // "qbittorrent", then "playground 5.2.3" under it.
                        Label {
                            // #79: the second group's heading, as the pane titles are.
                            Accessible.name: root.engineGroupName
                            Accessible.role: Accessible.Heading
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.space(4)
                            Layout.topMargin: Theme.space(14)
                            objectName: "qbtNavHead"
                            // C25 K31: "transmission" over Settings › Transmission.
                            text: root.engineGroupIsQbt ? qsTr("qbittorrent") : root.engineGroupName.toLowerCase()
                            tracked: true
                            visible: root.qbtSections.length > 0
                        }

                        // docs/34 D3 a: with two servers or more, the panes' pick-one select;
                        // its list moves the app (D5 a). One server: its name, as a label.
                        ServerSelect {
                            id: serverSelect

                            Layout.bottomMargin: Theme.space(8)
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.space(4)
                            Layout.preferredHeight: implicitHeight
                            connected: App.globalState.connected
                            connecting: App.serverConnecting
                            // Re-read on a switch (serverName) and a new default.
                            currentId: App.serverName.length >= 0 && App.serverList.defaultId.length >= 0
                                       ? root._currentServerId() : ""
                            currentName: App.serverName
                            hasCursor: root.area === "nav" && root.navOnServer
                            menuParent: root
                            // C25 K32: only this engine's servers.
                            engine: root.groupEngine
                            objectName: "qbtNavServer"
                            serverList: App.serverList
                            version: App.globalState.serverVersion.replace(/^v/, "")
                            visible: root.qbtServerText.length > 0 && root.qbtSections.length > 0

                            onListOpened: {
                                root.navOnServer = true;
                                root.area = "nav";
                                App.probeOtherServers();
                            }
                            onSwitchRequested: id => root.qbtSwitchTo(id)
                        }

                        Repeater {
                            id: qbtNavRepeater

                            model: root.qbtSections

                            RailRow {
                                id: qbtNavRow

                                required property int index
                                required property var modelData
                                readonly property int pane: root.qbtStart + qbtNavRow.index

                                Layout.fillWidth: true
                                objectName: "qbtNavRow" + qbtNavRow.index
                                glyph: qbtNavRow.modelData.glyph
                                hasCursor: root.area === "nav" && !root.navOnServer
                                           && root.paneIndex === qbtNavRow.pane
                                selected: root.paneIndex === qbtNavRow.pane
                                // The short name: the nav is 150 px, the pane's head has
                                // the whole one.
                                text: qbtNavRow.modelData.shortName

                                onClicked: {
                                    root.showPane(qbtNavRow.pane);
                                    root.area = "nav";
                                    bodyItem.forceActiveFocus();
                                }
                            }
                        }

                        // C25 K32: the other engines' groups, each while a server of its engine
                        // is saved: its head, the server its panes would switch to, its sections.
                        Repeater {
                            id: otherNavRepeater

                            model: root.otherRows

                            ColumnLayout {
                                id: otherNavItem

                                required property int index
                                required property var modelData
                                readonly property int pane: root.otherStart + otherNavItem.index

                                Layout.fillWidth: true
                                spacing: 1

                                Label {
                                    Accessible.name: otherNavItem.modelData.engineName
                                    Accessible.role: Accessible.Heading
                                    Layout.fillWidth: true
                                    Layout.leftMargin: Theme.space(4)
                                    Layout.topMargin: Theme.space(14)
                                    objectName: "otherNavHead" + otherNavItem.modelData.group
                                    text: otherNavItem.modelData.engine
                                    tracked: true
                                    visible: otherNavItem.modelData.first
                                }

                                Label {
                                    Layout.bottomMargin: Theme.space(8)
                                    Layout.fillWidth: true
                                    Layout.leftMargin: Theme.space(4)
                                    dim: true
                                    elide: Text.ElideRight
                                    objectName: "otherNavServer" + otherNavItem.modelData.group
                                    size: "small"
                                    text: otherNavItem.modelData.serverName
                                    visible: otherNavItem.modelData.first
                                }

                                RailRow {
                                    Layout.fillWidth: true
                                    glyph: otherNavItem.modelData.section.glyph
                                    hasCursor: root.area === "nav" && !root.navOnServer
                                               && root.paneIndex === otherNavItem.pane
                                    objectName: "otherNavRow" + otherNavItem.index
                                    selected: root.paneIndex === otherNavItem.pane
                                    text: otherNavItem.modelData.section.shortName

                                    onClicked: {
                                        root.showPane(otherNavItem.pane);
                                        root.area = "nav";
                                        bodyItem.forceActiveFocus();
                                    }
                                }
                            }
                        }
                    }
                }

                Hairline {
                    Layout.fillHeight: true
                    Layout.leftMargin: Theme.space(10)
                    Layout.rightMargin: Theme.space(18)
                    vertical: true
                    visible: !root.folded
                }

                // ---- the pane (`.settings .pane`) --------------------------------------
                ColumnLayout {
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    spacing: Theme.space(12)

                    // docs/16 §2: folded, the tabs start with a two-way switch between the
                    // groups, and the section tabs below it follow the group.
                    Tabs {
                        id: groupTabs

                        Layout.fillWidth: true
                        currentIndex: root._groupOf(root.paneIndex)
                        model: [{
                                "text": qsTr("omaseed")
                            }, {
                                "text": root.engineGroupName
                            }].concat(root.otherGroups.map(group => ({
                                                                  "text": group.name
                                                              })))
                        objectName: "settingsGroupTabs"
                        visible: root.folded

                        onActivated: index => {
                            if (index !== root._groupOf(root.paneIndex))
                                root.showPane(root._groupStart(index));
                            root.area = "pane";
                            bodyItem.forceActiveFocus();
                        }
                    }

                    // docs/15 Q3 A: the nav, folded into tabs across the top of the sheet.
                    Tabs {
                        id: sectionTabs

                        Layout.fillWidth: true
                        clip: true
                        currentIndex: root.paneIndex - root._groupStart(root._groupOf(root.paneIndex))
                        model: {
                            const group = root._groupOf(root.paneIndex);
                            const start = root._groupStart(group);
                            return root.allRows.slice(start, start + root._groupCount(group)).map(row => ({
                                                                                                      "text": row.shortText ?? row.text
                                                                                                  }));
                        }
                        objectName: "settingsTabs"
                        visible: root.folded
                        wheelSteps: true

                        onActivated: index => {
                            root.showPane(index + root._groupStart(root._groupOf(root.paneIndex)));
                            root.area = "pane";
                            bodyItem.forceActiveFocus();
                        }
                    }

                    RowLayout {
                        id: paneHead

                        Layout.fillWidth: true
                        spacing: Theme.space(10)

                        // #79: the pane's title is its heading.
                        Label {
                            Accessible.name: text
                            Accessible.role: Accessible.Heading
                            Layout.fillWidth: true
                            bright: true
                            elide: Text.ElideRight
                            font.weight: Theme.sheetTitleWeight
                            labelId: root.allRows[root.paneIndex].labelId ?? "settings"
                            objectName: "paneTitle"
                            size: "subtitle"
                            text: root.allRows[root.paneIndex].text
                            voice: "title"
                        }

                        // docs/16 §3: which server this is, and that a change is saved as it
                        // is made; after a change, what the server said about it.
                        // #79: which server and how it saves, as text; what the server said
                        // after a change comes on its own, as an alert.
                        Label {
                            Accessible.name: text
                            Accessible.role: root.qbtNote.length > 0 ? Accessible.AlertMessage : Accessible.StaticText
                            Layout.maximumWidth: Theme.space(320)
                            color: root.qbtNote.length > 0 ? (root.qbtNoteError ? Theme.yellow
                                                                                 : Theme.green)
                                                           : Theme.dimForeground
                            elide: Text.ElideRight
                            objectName: "qbtHeadNote"
                            size: "caption"
                            text: root.qbtNote.length > 0 ? root.qbtNote
                                                          : root.paneIndex === 5 ? qsTr("omaseed · on this machine") // docs/34 D1 a
                                                          : root.inOther ? qsTr("%1 · %2").arg(root.otherRow.serverName).arg(root.otherRow.engineName)
                                                          : root.inQbtBackup || root.inQbtSearch || root.inEngineBackup
                                                            || (root.qbtSection && root.qbtSection.id === "plugins")
                                                            ? root.qbtServerHead
                                                                             : qsTr("%1 · saved as you change it").arg(
                                                                                   App.serverName)
                            visible: root.inQbt || root.inOther || root.paneIndex === 5
                        }

                        // A click does what the key does: closes the modal.
                        Label {
                            id: settingsEsc

                            // #77: a "close" button, its key the description; its press is
                            // the click.
                            Accessible.description: qsTr("shortcut %1").arg("esc")
                            Accessible.name: qsTr("close")
                            Accessible.role: Accessible.Button
                            Accessible.onPressAction: if (settingsEsc.enabled)
                                                          root.dismiss()
                            color: escHover.hovered ? Theme.accent : Theme.dimForeground
                            objectName: "settingsEsc"
                            size: "caption"
                            text: qsTr("esc")

                            HoverHandler {
                                id: escHover

                                cursorShape: Qt.PointingHandCursor
                            }

                            TapHandler {
                                onTapped: root.dismiss()
                            }
                        }
                    }

                    // The panes, in what is left under the pane's title. Only one is ever
                    // visible, and it fills the content, which is as tall as the room or the
                    // pane, whichever is more: a pane taller than the room scrolls here under a
                    // bar, as the help sheet does (batch-2 J3). Keybindings always gets exactly
                    // the room, because its list scrolls itself.
                    Flickable {
                        id: paneStack

                        Layout.fillHeight: true
                        Layout.fillWidth: true
                        boundsBehavior: Flickable.StopAtBounds
                        clip: true
                        contentHeight: root.paneIndex === 3 ? height : Math.max(height,
                                                                                root._paneOnShow.implicitHeight)
                        contentWidth: width - (paneBar.needed || root._paneBarKept ? paneBar.width + Theme.space(8)
                                                                                   : 0)
                        objectName: "paneScroller"

                        // The wheel as in the nav. Not over Keybindings, whose list scrolls
                        // itself inside a pane that never does.
                        WheelScroll {
                            anchors.fill: parent
                            enabled: root.paneIndex !== 3
                            flickable: paneStack
                            objectName: "settingsPaneWheel"
                            parent: paneStack
                            z: 2
                        }

                        // On the Flickable, not its content, so it stays put while the pane
                        // scrolls.
                        ScrollBar {
                            id: paneBar

                            anchors.bottom: parent.bottom
                            anchors.right: parent.right
                            anchors.top: parent.top
                            flickable: paneStack
                            objectName: "settingsScrollBar"
                            parent: paneStack
                            vertical: true

                            onNeededChanged: {
                                if (paneBar.needed)
                                    root._paneBarKept = true;
                            }
                        }

                        // ---- General ---------------------------------------------------
                        ColumnLayout {
                            id: generalPane

                            anchors.fill: parent
                            spacing: Theme.space(8)
                            visible: root.paneIndex === 0

                            Repeater {
                                delegate: ownRowDelegate
                                model: root.settings.paneRows("general")
                            }

                            Item {
                                Layout.fillHeight: true
                            }
                        }

                        // ---- Servers (the figure's own pane) ---------------------------
                        ColumnLayout {
                            id: serversPane

                            anchors.fill: parent
                            spacing: Theme.space(6)
                            visible: root.paneIndex === 1

                            Repeater {
                                model: App.serverList

                                SettingsServerRow {
                                    id: serverRow

                                    required property string authModeText
                                    required property int index
                                    required property bool isDefault
                                    required property string lastError
                                    required property string name
                                    required property bool reachable
                                    required property string reachableText
                                    required property int torrentCount
                                    required property string url
                                    required property string engineText
                                    required property int lastCount
                                    required property bool lastFailed
                                    required property string lastReason
                                    required property string lastSeen

                                    Layout.fillWidth: true
                                    objectName: "serverRow" + serverRow.index
                                    description: {
                                        const parts = [serverRow.url, serverRow.authModeText];
                                        // DECISIONS C25 K12: the engine, with the last contact's
                                        // version ("qBittorrent 5.2.3").
                                        if (serverRow.engineText.length > 0)
                                            parts.push(serverRow.engineText);
                                        if (serverRow.torrentCount >= 0)
                                            parts.push(qsTr("%n torrents", "", serverRow.torrentCount));
                                        else if (serverRow.lastError.length > 0)
                                            parts.push(serverRow.lastError);
                                        // docs/33 D11 (D5): what omaseed saw last on it, instead of
                                        // going grey and blank.
                                        else if (serverRow.lastFailed)
                                            parts.push(qsTr("%1 %2").arg(serverRow.lastReason).arg(serverRow.lastSeen));
                                        else if (serverRow.lastCount >= 0)
                                            parts.push(qsTr("%n torrents last time", "", serverRow.lastCount));
                                        return parts.join(" · ");
                                    }
                                    /// The server the app is on (`tableStateKey()` is its id; the
                                    /// serverName read re-runs this on a switch).
                                    readonly property bool current: {
                                        void App.serverName;
                                        return App.hasServer && !App.demoMode
                                                && App.serverList.idAt(serverRow.index) === App.tableStateKey();
                                    }
                                    /// ...and syncing with it: known to answer without a test.
                                    readonly property bool live: serverRow.current && App.globalState.connected

                                    failing: serverRow.reachableText.length > 0
                                             && !serverRow.reachable
                                    untested: serverRow.reachableText.length === 0 && !serverRow.live
                                    hasCursor: root.area === "pane"
                                               && root.paneCursor === serverRow.index
                                    title: serverRow.name
                                    // Only the server being synced is retried; another one that failed
                                    // its test is just unreachable.
                                    // docs/33 D11: the one the app is on is "in use".
                                    status: serverRow.isDefault ? qsTr("in use")
                                                                : !serverRow.failing ? ""
                                                                                     : serverRow.current ? qsTr("retrying")
                                                                                                         : qsTr("unreachable")

                                    onClicked: {
                                        root.paneCursor = serverRow.index;
                                        root.area = "pane";
                                        bodyItem.forceActiveFocus();
                                        root.activateRow();
                                    }
                                    onMenuRequested: (x, y) => {
                                        root.paneCursor = serverRow.index;
                                        root.area = "pane";
                                        bodyItem.forceActiveFocus();
                                        const at = serverRow.mapToItem(root, x, y);
                                        root.openServerMenu(Math.round(at.x), Math.round(at.y));
                                    }
                                }
                            }

                            SettingsServerRow {
                                Layout.fillWidth: true
                                objectName: "serverRowAdd"
                                dashed: true
                                glyph: Glyphs.plus
                                hasCursor: root.area === "pane"
                                           && root.paneCursor === App.serverList.count
                                status: qsTr("a")
                                title: qsTr("add a server")

                                onClicked: {
                                    root.paneCursor = App.serverList.count;
                                    root.area = "pane";
                                    serverSheet.openNew();
                                }
                            }

                            // Review Q10: not a cursor row, only a fact about where the
                            // secrets above live.
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.topMargin: Theme.space(6)
                                objectName: "plainSecretsRow"
                                spacing: Theme.space(8)
                                visible: root.plainSecretsPath.length > 0

                                Label {
                                    Layout.alignment: Qt.AlignTop
                                    color: Theme.yellow
                                    size: "small"
                                    text: "!"
                                }

                                Label {
                                    Accessible.name: text
                                    Accessible.role: Accessible.StaticText
                                    Layout.fillWidth: true
                                    dim: true
                                    objectName: "plainSecretsText"
                                    size: "small"
                                    text: qsTr(
                                              "No keychain answered, so API keys and passwords are kept in plain files, readable only by you, in %1").arg(
                                              root.plainSecretsPath)
                                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                }
                            }

                            Item {
                                Layout.fillHeight: true
                            }
                        }

                        // ---- Notifications ---------------------------------------------
                        ColumnLayout {
                            id: notificationsPane

                            anchors.fill: parent
                            spacing: Theme.space(8)
                            visible: root.paneIndex === 2

                            Repeater {
                                delegate: ownRowDelegate
                                model: root.settings.paneRows("notifications")
                            }

                            Item {
                                Layout.fillHeight: true
                            }
                        }

                        // ---- Keybindings (read-only in v1) -----------------------------
                        Item {
                            id: keysPane

                            anchors.fill: parent
                            visible: root.paneIndex === 3

                            // Batch-2 J4: a Settings page with nothing to change says so, and
                            // where else the same list lives.
                            Row {
                                id: keysNote

                                anchors.left: parent.left
                                anchors.top: parent.top
                                objectName: "keysNote"
                                spacing: Theme.space(6)

                                Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    dim: true
                                    size: "small"
                                    text: qsTr("Rebinding comes later.")
                                }

                                // `?` as a key, in the outline of the sheets' icon squares.
                                // A click opens the help sheet, as the key does elsewhere.
                                Rectangle {
                                    id: keysHelpKey

                                    // #77: a button to the `?` sheet, the key its
                                    // description; its press is the click.
                                    Accessible.description: qsTr("shortcut %1").arg("?")
                                    Accessible.name: qsTr("every shortcut")
                                    Accessible.role: Accessible.Button
                                    Accessible.onPressAction: if (keysHelpKey.enabled)
                                                                  root.helpRequested()
                                    anchors.verticalCenter: parent.verticalCenter
                                    border.color: helpKeyHover.hovered ? Theme.fill(Theme.borderHover)
                                                                       : Theme.fill(Theme.borderIdle)
                                    border.width: Theme.hairWidth
                                    // Its idle fill, the hover fill under the pointer; the
                                    // key on that ground (docs/DECISIONS.md C30 F1).
                                    color: helpKeyHover.hovered ? Theme.on.hover.fill
                                                                : Theme.on.idle.fill
                                    implicitHeight: keyText.implicitHeight + Theme.space(2)
                                    implicitWidth: Math.max(implicitHeight, keyText.implicitWidth
                                                            + Theme.space(10))
                                    objectName: "keysHelpKey"
                                    radius: Theme.cornerRadius

                                    Text {
                                        id: keyText

                                        anchors.centerIn: parent
                                        color: helpKeyHover.hovered ? Theme.on.hover.brightForeground
                                                                    : Theme.on.idle.brightForeground
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.font.small
                                        font.weight: Font.Medium
                                        text: "?"
                                    }

                                    HoverHandler {
                                        id: helpKeyHover

                                        cursorShape: Qt.PointingHandCursor
                                    }

                                    TapHandler {
                                        onTapped: root.helpRequested()
                                    }
                                }

                                Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    dim: true
                                    size: "small"
                                    text: qsTr("shows this anywhere.")
                                }
                            }

                            // The `?` sheet's own body: the same rows, from the same Keymap,
                            // so the two can never drift apart. Its list takes the rest of the
                            // pane and scrolls itself.
                            HelpSheet {
                                id: keysBody

                                altKind: App.altSpeed.kind
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: keysNote.bottom
                                anchors.topMargin: Theme.space(12)
                                height: parent.height - keysNote.height - Theme.space(12)
                                maxListHeight: keysBody.height - keysBody.filterField.height
                                               - Theme.space(14)

                                onCloseRequested: root.close()
                            }
                        }

                        // ---- Appearance -------------------------------------------------
                        ColumnLayout {
                            id: appearancePane

                            anchors.fill: parent
                            spacing: Theme.space(8)
                            visible: root.paneIndex === 4

                            // DECISIONS C49 LY5 a (board 66 §4): three groups, each under its
                            // head; Arrangement's line names the file its rows edit.
                            Repeater {
                                model: root.settings.appearanceGroups

                                ColumnLayout {
                                    id: appearanceGroup

                                    required property var modelData
                                    required property int index

                                    Layout.fillWidth: true
                                    Layout.topMargin: appearanceGroup.index > 0 ? Theme.space(8) : 0
                                    objectName: "appearanceGroup-" + appearanceGroup.modelData.id
                                    spacing: Theme.space(8)

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.leftMargin: Theme.space(4)
                                        spacing: Theme.space(8)

                                        Label {
                                            Layout.alignment: Qt.AlignTop
                                            Accessible.role: Accessible.Heading
                                            objectName: "appearanceGroupHead-" + appearanceGroup.modelData.id
                                            text: appearanceGroup.modelData.text
                                            tracked: true
                                        }

                                        Label {
                                            Layout.alignment: Qt.AlignTop
                                            Layout.fillWidth: true
                                            dim: true
                                            objectName: appearanceGroup.modelData.id === "arrangement" ? "arrangementLine" : ""
                                            size: "caption"
                                            text: root.settings.arrangementLine()
                                            visible: appearanceGroup.modelData.id === "arrangement"
                                            wrapMode: Text.Wrap
                                        }
                                    }

                                    Repeater {
                                        delegate: ownRowDelegate
                                        model: root.settings.groupRows("appearance", appearanceGroup.modelData.id)
                                    }
                                }
                            }

                            Item {
                                Layout.fillHeight: true
                            }
                        }

                        // ---- qBittorrent (docs/16) -------------------------------------
                        QbtSettingsPane {
                            id: qbtPane

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            cursor: root.paneCursor
                            keyboard: root.area === "pane"
                            objectName: "qbtPane"
                            prefs: App.serverPrefs
                            schema: root.settings.schema
                            section: root.qbtSection
                            serverName: App.serverName
                            visible: root.inQbt && !root.inQbtBackup && !root.inQbtSearch && !root.inEngineBackup

                            onActionRequested: action => root.qbtAction(action)
                            onChangeRequested: (changes, confirmKind, what) => root.qbtRequest(changes,
                                                                                               confirmKind,
                                                                                               what)
                            // A field whose change asks first keeps the keyboard in the confirm
                            // it just opened; the confirm hands it back when it closes.
                            onFieldDone: {
                                if (!qbtConfirm.opened)
                                    bodyItem.forceActiveFocus();
                            }
                            onListRequested: (list, what, confirmKind) => root.qbtOpenList(list, what,
                                                                                           confirmKind)
                            onNoteRequested: text => root._flashQbtNote(text, true)
                            onPickRequested: (pick, anchor, confirmKind) => root.qbtOpenPick(pick,
                                                                                             anchor,
                                                                                             confirmKind)
                            onRowClicked: index => {
                                if (index >= 0)
                                    root.paneCursor = index;
                                root.area = "pane";
                            }
                        }

                        // ---- another engine's group (C25 K32) -----------------------------
                        // Its server isn't the one omaseed is on, and omaseed reads a server's
                        // settings through the connection it has: the pane says whose they
                        // are and switches there (docs/34 D5 a), landing on the same section.
                        ColumnLayout {
                            id: otherPane

                            readonly property string serverName: root.otherRow ? root.otherRow.serverName : ""
                            readonly property string engineName: root.otherRow ? root.otherRow.engineName : ""

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            objectName: "otherPane"
                            spacing: Theme.space(8)
                            visible: root.inOther

                            ScopeLine {
                                Layout.fillWidth: true
                                objectName: "otherScopeLine"
                                text: qsTr("%1's own %2 settings, read from and saved on %1 while omaseed is on it.").arg(
                                          otherPane.serverName).arg(otherPane.engineName)
                            }

                            SettingsRow {
                                id: otherSwitchRow

                                Layout.fillWidth: true
                                description: qsTr("omaseed is on %1. The library and the tray follow, and %2 becomes the default.").arg(
                                                 App.serverName).arg(otherPane.serverName)
                                glyph: Glyphs.server
                                hasCursor: root.area === "pane" && root.paneCursor === 0
                                objectName: "otherSwitchRow"
                                title: qsTr("Switch to %1 to change these").arg(otherPane.serverName)

                                onClicked: {
                                    root.paneCursor = 0;
                                    root.area = "pane";
                                    root.switchToOther();
                                }

                                Button {
                                    block: otherSwitchRow.ground
                                    bordered: true
                                    objectName: "otherSwitchButton"
                                    primary: true
                                    text: qsTr("switch to %1").arg(otherPane.serverName)

                                    onClicked: {
                                        root.paneCursor = 0;
                                        root.switchToOther();
                                    }
                                }
                            }
                        }

                        // ---- qBittorrent › Backup (#32, #33, docs/24 §4) --------------------
                        // The server's settings, as a file and back, then its torrents. Every
                        // row needs the server: they dim and say so while it is not connected.
                        // docs/34 D2 a: the server's name in the scope line and every row, and
                        // the copy from another server (D6 a) after the import.
                        ColumnLayout {
                            id: qbtBackupPane

                            readonly property bool ready: App.globalState.connected && !App.qbtBackupBusy
                            readonly property bool torrentsReady: App.globalState.connected
                                                                  && App.torrentsBackupRunning.length === 0
                            readonly property bool copyReady: qbtBackupPane.ready
                                                              && root.otherQbtServerIds.length > 0
                            readonly property string name: App.serverName

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            objectName: "qbtBackupPane"
                            spacing: Theme.space(8)
                            visible: root.inQbtBackup

                            ScopeLine {
                                Layout.fillWidth: true
                                linkKey: root.otherServerIds.length > 0 ? "s" : ""
                                linkText: root.otherServerIds.length > 0 ? qsTr("switch server") : ""
                                objectName: "qbtScopeLine"
                                text: {
                                    // C40 X2: how a library moves, said on every engine.
                                    const own = qsTr("%1's own settings and torrents, read from and sent to %1 only.").arg(
                                              qbtBackupPane.name) + " " + qsTr("To move them to another server, export here and import there.");
                                    // C25 K33, C40: servers of another engine have no settings backup (their torrents
                                    // may export from their own group),
                                    // named before the qBittorrent servers that have their own.
                                    const none = root.otherServerIds.filter(id => !root._isQbtServer(id)).map(id => {
                                        const server = App.serverList.serverMap(id);
                                        return qsTr("%1 (%2)").arg(server.name).arg(server.engineName);
                                    });
                                    const noneText = none.length === 0 ? ""
                                                   : " " + (none.length === 1
                                                            ? qsTr("%1 has no settings backup in omaseed: its settings stay on it.").arg(none[0])
                                                            : qsTr("%1 have no settings backup in omaseed: their settings stay on them.").arg(
                                                                  none.slice(0, -1).join(", ") + " " + qsTr("and") + " " + none[none.length - 1]));
                                    const others = root.otherQbtServerIds;
                                    if (others.length === 0)
                                        return own + noneText;
                                    if (others.length === 1)
                                        return own + noneText + " " + qsTr("%1 has its own:").arg(
                                                    App.serverList.serverMap(others[0]).name);
                                    return own + noneText + " " + (none.length === 0 ? qsTr("The other servers have their own:")
                                                                                     : qsTr("The other qBittorrent servers have their own:"));
                                }

                                onLinkActivated: {
                                    root.qbtNextServer();
                                    bodyItem.forceActiveFocus();
                                }
                            }

                            Label {
                                leftPadding: Theme.space(4)
                                text: qsTr("settings")
                                tracked: true
                            }

                            SettingsRow {
                                id: qbtExportRow

                                Layout.fillWidth: true
                                description: App.globalState.connected ? App.qbtExportSummary
                                                                       : qsTr("Connect to %1 to export.").arg(qbtBackupPane.name)
                                glyph: Glyphs.arrowDown
                                hasCursor: root.area === "pane" && root.paneCursor === 0
                                objectName: "qbtExportRow"
                                opacity: qbtBackupPane.ready ? 1 : 0.55
                                title: qsTr("Export %1's settings").arg(qbtBackupPane.name)

                                onClicked: {
                                    root.paneCursor = 0;
                                    root.area = "pane";
                                    root.exportQbt();
                                }

                                Button {
                                    block: qbtExportRow.ground
                                    bordered: true
                                    enabled: qbtBackupPane.ready
                                    primary: true
                                    text: qsTr("export…")

                                    onClicked: {
                                        root.paneCursor = 0;
                                        root.exportQbt();
                                    }
                                }
                            }

                            SettingsRow {
                                id: qbtImportRow

                                Layout.fillWidth: true
                                description: App.globalState.connected
                                             ? qsTr("From a qBittorrent export or an omaseed backup. Every change is shown first; paths, ports and the Web UI login stay as they are unless you tick them.")
                                             : qsTr("Connect to %1 to import: the changes are read against it.").arg(qbtBackupPane.name)
                                glyph: Glyphs.arrowUp
                                hasCursor: root.area === "pane" && root.paneCursor === 1
                                objectName: "qbtImportRow"
                                opacity: qbtBackupPane.ready ? 1 : 0.55
                                title: qsTr("Import settings into %1").arg(qbtBackupPane.name)

                                onClicked: {
                                    root.paneCursor = 1;
                                    root.area = "pane";
                                    root.chooseQbtImport();
                                }

                                Button {
                                    block: qbtImportRow.ground
                                    bordered: true
                                    enabled: qbtBackupPane.ready
                                    text: qsTr("import…")

                                    onClicked: {
                                        root.paneCursor = 1;
                                        root.chooseQbtImport();
                                    }
                                }
                            }

                            // docs/34 D6 a: another server's settings, read just now through a
                            // client of their own, shown as an import into this one.
                            SettingsRow {
                                id: qbtCopyRow

                                Layout.fillWidth: true
                                description: !App.globalState.connected
                                             ? qsTr("Connect to %1 to copy into it.").arg(qbtBackupPane.name)
                                             : root.otherQbtServerIds.length === 0
                                               ? (root.otherServerIds.length > 0
                                                  // C25 K33: only a qBittorrent's settings can be copied in.
                                                  ? qsTr("Another qBittorrent server's settings, read and shown as an import into %1. Add one in Settings › Servers first.").arg(qbtBackupPane.name)
                                                  : qsTr("Another server's settings, read and shown as an import into %1. Add one in Settings › Servers first.").arg(qbtBackupPane.name))
                                               : qsTr("Read from that server just now, then shown as an import into %1. Nothing changes on the other server.").arg(qbtBackupPane.name)
                                glyph: Glyphs.copyFrom
                                hasCursor: root.area === "pane" && root.paneCursor === 2
                                objectName: "qbtCopyRow"
                                opacity: qbtBackupPane.copyReady ? 1 : 0.55
                                title: qsTr("Copy settings from another server")

                                onClicked: {
                                    root.paneCursor = 2;
                                    root.area = "pane";
                                    root.copyQbt();
                                }

                                RowLayout {
                                    spacing: Theme.space(6)

                                    Button {
                                        id: copySourceButton

                                        // #78: named by what it picks; the server it shows is
                                        // the description, and the ▾ neither.
                                        Accessible.description: root.copySourceName
                                        Accessible.name: qsTr("copy from")
                                        block: qbtCopyRow.ground
                                        bordered: true
                                        objectName: "copySourceButton"
                                        text: root.copySourceName + "  " + Glyphs.chevronDown
                                        visible: root.otherQbtServerIds.length > 0

                                        onClicked: {
                                            root.paneCursor = 2;
                                            root.openCopyPick(copySourceButton);
                                        }
                                    }

                                    Button {
                                        block: qbtCopyRow.ground
                                        bordered: true
                                        enabled: qbtBackupPane.copyReady
                                        objectName: "qbtCopyButton"
                                        text: qsTr("copy…")

                                        onClicked: {
                                            root.paneCursor = 2;
                                            root.copyQbt();
                                        }
                                    }
                                }
                            }

                            // ---- torrents (#33, docs/24 §4) -------------------------------
                            // Every .torrent with what the server keeps about it, and back.
                            // While one runs, its row says how far it got and its button
                            // stops it.
                            Label {
                                Layout.topMargin: Theme.space(6)
                                leftPadding: Theme.space(4)
                                text: qsTr("torrents")
                                tracked: true
                            }

                            SettingsRow {
                                id: torrentsExportRow

                                readonly property bool running: App.torrentsBackupRunning === "export"

                                Layout.fillWidth: true
                                description: running ? App.torrentsBackupProgress
                                                     : App.globalState.connected ? App.torrentsExportSummary
                                                                                 : qsTr("Connect to %1 to export.").arg(qbtBackupPane.name)
                                glyph: Glyphs.arrowDown
                                hasCursor: root.area === "pane" && root.paneCursor === 3
                                objectName: "torrentsExportRow"
                                opacity: running || qbtBackupPane.torrentsReady ? 1 : 0.55
                                title: qsTr("Export %1's torrents").arg(qbtBackupPane.name)

                                onClicked: {
                                    root.paneCursor = 3;
                                    root.area = "pane";
                                    root.exportTorrents();
                                }

                                Button {
                                    block: torrentsExportRow.ground
                                    bordered: true
                                    enabled: torrentsExportRow.running || qbtBackupPane.torrentsReady
                                    objectName: "torrentsExportButton"
                                    primary: !torrentsExportRow.running
                                    text: torrentsExportRow.running ? qsTr("stop") : qsTr("export…")

                                    onClicked: {
                                        root.paneCursor = 3;
                                        root.exportTorrents();
                                    }
                                }
                            }

                            SettingsRow {
                                id: torrentsImportRow

                                readonly property bool running: App.torrentsBackupRunning === "import"
                                                                || App.torrentsBackupRunning === "read"

                                Layout.fillWidth: true
                                description: running ? App.torrentsBackupProgress
                                                     : App.globalState.connected
                                                       ? qsTr("Adds them, lets qBittorrent check the files on disk, then starts the complete ones. Torrents already on %1 are skipped.").arg(qbtBackupPane.name)
                                                       : qsTr("Connect to %1 to import: what is new is read against it.").arg(qbtBackupPane.name)
                                glyph: Glyphs.arrowUp
                                hasCursor: root.area === "pane" && root.paneCursor === 4
                                objectName: "torrentsImportRow"
                                opacity: running || qbtBackupPane.torrentsReady ? 1 : 0.55
                                title: qsTr("Import torrents into %1").arg(qbtBackupPane.name)

                                onClicked: {
                                    root.paneCursor = 4;
                                    root.area = "pane";
                                    root.chooseTorrentsImport();
                                }

                                Button {
                                    block: torrentsImportRow.ground
                                    bordered: true
                                    enabled: App.torrentsBackupRunning === "import" || qbtBackupPane.torrentsReady
                                    objectName: "torrentsImportButton"
                                    text: App.torrentsBackupRunning === "import" ? qsTr("stop") : qsTr("import…")

                                    onClicked: {
                                        root.paneCursor = 4;
                                        root.chooseTorrentsImport();
                                    }
                                }
                            }

                            Label {
                                Accessible.name: text
                                Accessible.role: Accessible.StaticText
                                Layout.fillWidth: true
                                color: root.backupNoteError ? Theme.yellow : Theme.green
                                objectName: "qbtBackupNote"
                                size: "small"
                                text: root.backupNote
                                visible: root.backupNote.length > 0
                                wrapMode: Text.WordWrap
                            }
                        }

                        // ---- ENGINE › Backup (#88, docs/57 §3, DECISIONS C40 X1) ------------
                        // Another engine's torrents, as a file: a Transmission's or a Deluge's export and
                        // import.
                        EngineBackupPane {
                            id: engineBackupPane

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            canImport: root.features.torrentsImport === true
                            connected: App.globalState.connected
                            cursor: root.area === "pane" ? root.paneCursor : -1
                            folder: App.torrentFilesFolder
                            folderNote: App.torrentFilesNote
                            note: root.backupNote
                            noteError: root.backupNoteError
                            objectName: "engineBackupPane"
                            partialCount: App.torrentsPartialCount
                            partialDisksSeen: App.torrentsPartialDisksSeen
                            partialSetting: App.torrentsPartialSetting
                            progress: App.torrentsBackupProgress
                            reach: App.torrentFilesReach
                            running: App.torrentsBackupRunning
                            serverId: App.serverId
                            serverName: App.serverName
                            summary: App.torrentsExportSummary
                            visible: root.inEngineBackup

                            onExportRequested: nameBack => root.exportTorrents(nameBack)
                            // C66: the .part line comes and goes (a count, an export): the
                            // cursor stays on the row it was on.
                            onOffersNameBackChanged: {
                                if (!root.inEngineBackup || root.paneCursor < 1)
                                    return;
                                const moved = engineBackupPane.offersNameBack ? root.paneCursor + 1
                                                                              : Math.max(1, root.paneCursor - 1);
                                root.paneCursor = Math.min(moved, engineBackupPane.cursorCount - 1);
                            }
                            onFolderRequested: root.chooseTorrentFilesFolder()
                            onImportRequested: root.chooseTorrentsImport()
                            onRowClicked: row => {
                                root.paneCursor = row;
                                root.area = "pane";
                            }
                        }

                        // ---- qBittorrent › Search plugins (#145, DECISIONS C26 SR10) ----------
                        SearchPluginsPane {
                            id: searchPluginsPane

                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            cursor: root.paneCursor
                            keyboard: root.area === "pane"
                            otherText: {
                                const others = root.otherServerIds;
                                if (others.length === 0)
                                    return "";
                                return others.length === 1 ? qsTr("%1 has its own.").arg(App.serverList.serverMap(others[0]).name)
                                                           : qsTr("The other servers have their own.");
                            }
                            serverLocal: App.searchServerLocal
                            serverName: App.serverName
                            visible: root.inQbtSearch

                            // C34 D20 a: opened from search, esc goes back to it.
                            onFieldDone: {
                                if (root._backToSearch)
                                    root.dismiss();
                                else
                                    bodyItem.forceActiveFocus();
                            }
                            onNextServerRequested: {
                                root.qbtNextServer();
                                bodyItem.forceActiveFocus();
                            }
                            onRowClicked: index => {
                                root.paneCursor = index;
                                root.area = "pane";
                            }
                        }

                        // ---- Backup (#31, docs/24 §3) --------------------------------------
                        // docs/34 D1 a: what it holds, and where torrents are, first.
                        ColumnLayout {
                            id: backupPane

                            anchors.fill: parent
                            spacing: Theme.space(8)
                            visible: root.paneIndex === 5

                            ScopeLine {
                                Layout.fillWidth: true
                                // C40 X1: every engine's torrents have a Backup of their own,
                                // in its group.
                                linkKey: root.hasTorrentsBackup ? "t" : ""
                                linkText: !root.hasTorrentsBackup ? ""
                                          : root.engineGroupIsQbt ? qsTr("qBittorrent › Backup ›")
                                                                  : qsTr("%1 › Backup ›").arg(root.engineName)
                                objectName: "backupScopeLine"
                                // C25 K33: only a qBittorrent's settings go with it; another
                                // engine's stay on its server. Torrents are in no engine's:
                                // the link leads to where they export and import.
                                text: {
                                    void App.serverName; // a switch, or the list changed
                                    const count = App.serverList.count;
                                    let qbt = 0;
                                    for (let i = 0; i < count; ++i)
                                        qbt += root._isQbtServer(App.serverList.idAt(i)) ? 1 : 0;
                                    if (count === 1)
                                        return qbt === 1
                                               ? qsTr("omaseed's own: its settings, your server (no password) and its seed history, with a copy of its qBittorrent settings. Torrents aren't in it: the server keeps them.")
                                               : qsTr("omaseed's own: its settings, your server (no password) and its seed history. Its torrents and its %1 settings aren't in it: the server keeps them.").arg(
                                                     App.serverList.serverMap(App.serverList.idAt(0)).engineName || qsTr("server"));
                                    if (qbt === count)
                                        return qsTr("omaseed's own: its settings, your %1 servers (no passwords) and their seed history, with a copy of each server's qBittorrent settings. Torrents aren't in it: each server keeps its own.").arg(
                                                   count);
                                    if (qbt === 0)
                                        return qsTr("omaseed's own: its settings, your %1 servers (no passwords) and their seed history. Their torrents and their own settings aren't in it: each server keeps its own.").arg(
                                                   count);
                                    return qsTr("omaseed's own: its settings, your %1 servers (no passwords) and their seed history, with a copy of each qBittorrent server's settings. Torrents and other engines' settings aren't in it: each server keeps its own.").arg(
                                               count);
                                }

                                onLinkActivated: root.openTorrentsBackup()
                            }

                            Repeater {
                                delegate: ownRowDelegate
                                model: root.settings.paneRows("backup")
                            }

                            Label {
                                Accessible.name: text
                                Accessible.role: Accessible.StaticText
                                Layout.fillWidth: true
                                color: root.backupNoteError ? Theme.yellow : Theme.green
                                objectName: "backupNote"
                                size: "small"
                                text: root.backupNote
                                visible: root.backupNote.length > 0
                                wrapMode: Text.WordWrap
                            }

                            Item {
                                Layout.fillHeight: true
                            }
                        }

                        // ---- About -------------------------------------------------------
                        ColumnLayout {
                            id: aboutPane

                            anchors.fill: parent
                            spacing: Theme.space(10)
                            visible: root.paneIndex === 6

                            KeyValue {
                                Layout.fillWidth: true
                                items: [
                                    {
                                        "key": qsTr("Version"),
                                        "value": App.versionText
                                    },
                                    {
                                        "key": qsTr("Qt"),
                                        "value": App.qtVersionText
                                    },
                                    {
                                        "key": qsTr("Licence"),
                                        "value": qsTr("MIT")
                                    },
                                    {
                                        "key": qsTr("Repository"),
                                        "value": App.repoUrl,
                                        "url": App.repoUrl
                                    }
                                ]
                                objectName: "aboutKeyValue"

                                // In the browser, as first run's `open the Web UI` does.
                                onLinkActivated: url => Qt.openUrlExternally(url)
                            }

                            Repeater {
                                delegate: ownRowDelegate
                                model: root.settings.paneRows("about")
                            }

                            Item {
                                Layout.fillHeight: true
                            }
                        }
                    }
                }
            }
        }
    }

    // #31: the restore sheet, over the modal like the server sheet.
    RestoreSheet {
        id: restoreSheet

        anchors.fill: parent
        z: 1

        // The file dialog took the window's focus before the sheet opened, so the sheet has
        // nothing to give it back to: the modal takes it.
        onRestored: (text, ok) => {
            root.backupNote = text;
            root.backupNoteError = !ok;
            bodyItem.forceActiveFocus();
        }
        onRejected: bodyItem.forceActiveFocus()
    }

    // C50 GT6 (#295): what an agent removed, to add back; over the modal like the restore sheet.
    RemovedSheet {
        id: removedSheet

        anchors.fill: parent
        busy: App.torrentsBackupRunning.length > 0
        entries: App.removedKept
        objectName: "removedSheet"
        z: 1

        onAddBackRequested: id => App.addBack([id])
        onAddBackAllRequested: ids => App.addBack(ids)
    }

    // #32, docs/24 §5: the import sheet, over the modal like the restore sheet.
    QbtImportSheet {
        id: qbtImportSheet

        anchors.fill: parent
        objectName: "qbtImportSheet"
        schema: root.settings.schema
        z: 1

        onApplied: {
            root.backupNote = qsTr("importing into %1…").arg(App.serverName);
            root.backupNoteError = false;
            bodyItem.forceActiveFocus();
        }
        onExportRequested: root.exportQbt(true)
        onRejected: bodyItem.forceActiveFocus()
    }

    Connections {
        function onQbtExportFinished(text: string, ok: bool): void {
            if (root._qbtExportFromSheet && qbtImportSheet.opened) {
                qbtImportSheet.note = text;
                qbtImportSheet.noteError = !ok;
                root.backupNote = "";
                return;
            }
            root.backupNote = text;
            root.backupNoteError = !ok;
        }

        function onQbtImportRead(info: var): void {
            if (info.ok !== true) {
                root.backupNote = info.error;
                root.backupNoteError = true;
                return;
            }
            root.backupNote = "";
            qbtImportSheet.openFor(info);
        }

        function onQbtImportFinished(text: string, ok: bool): void {
            root.backupNote = text;
            root.backupNoteError = !ok;
        }

        // #33: the torrents rows' answers.
        function onTorrentsExportFinished(text: string, ok: bool): void {
            root.backupNote = text;
            root.backupNoteError = !ok;
        }

        function onTorrentsImportRead(info: var): void {
            if (info.ok !== true) {
                root.backupNote = info.error;
                root.backupNoteError = true;
                return;
            }
            root.backupNote = "";
            torrentsImportSheet.openFor(info);
        }

        function onTorrentsImportFinished(text: string, ok: bool): void {
            root.backupNote = text;
            root.backupNoteError = !ok;
        }

        target: App
    }

    // #33, docs/24 §5: the torrents import sheet, over the modal like the settings one.
    TorrentsImportSheet {
        id: torrentsImportSheet

        anchors.fill: parent
        objectName: "torrentsImportSheet"
        z: 1

        onApplied: bodyItem.forceActiveFocus()
        onRejected: bodyItem.forceActiveFocus()
    }

    // The server sheet of Fig. 9, over the modal: it takes the keyboard, so `esc` closes it
    // first and the modal stays up behind it.
    ServerSheet {
        id: serverSheet

        anchors.fill: parent
        z: 1

        onRemoveRequested: id => {
            root.paneCursor = Math.max(0, App.serverList.indexOfId(id));
            root.removeCursorServer();
        }
        onSaved: id => {
            root.showPane(1);
            root.paneCursor = Math.max(0, App.serverList.indexOfId(id));
            root.area = "pane";
        }
    }

    // Board 55 §4: the Skin row's yours ▾, the person's skins (C37 U1).
    Menu {
        id: skinMenu

        anchors.fill: parent
        dimmed: false
        heading: qsTr("your skins")
        menuWidth: Theme.space(220)
        objectName: "skinMenu"
        z: 1

        onActivated: action => {
            App.skinChoice = action;
            bodyItem.forceActiveFocus();
        }
        onRejected: bodyItem.forceActiveFocus()
    }

    // DECISIONS C49 LY3 a: the Layout row's yours ▾, the person's layouts.
    Menu {
        id: layoutMenu

        anchors.fill: parent
        dimmed: false
        heading: qsTr("your layouts")
        menuWidth: Theme.space(220)
        objectName: "layoutMenu"
        z: 1

        onActivated: action => {
            App.layoutChoice = action;
            bodyItem.forceActiveFocus();
        }
        onRejected: bodyItem.forceActiveFocus()
    }

    // Board 65 §5: the Agents row's ⋯, the skill's unlink (DECISIONS C48 AS8 a).
    Menu {
        id: agentSkillMenu

        anchors.fill: parent
        dimmed: false
        items: [
            {
                "text": qsTr("unlink"),
                "action": "unlink"
            }
        ]
        menuWidth: Theme.space(180)
        objectName: "agentSkillMenu"
        z: 1

        onActivated: action => {
            agentSkillMenu.close();
            if (action === "unlink")
                App.agentSkill.unlink();
            bodyItem.forceActiveFocus();
        }
        onRejected: bodyItem.forceActiveFocus()
    }

    // docs/34 D6 a: which server "copy settings from" reads.
    Menu {
        id: copyMenu

        anchors.fill: parent
        dimmed: false
        heading: qsTr("copy settings from")
        menuWidth: Theme.space(220)
        objectName: "copyMenu"
        z: 1

        onActivated: action => {
            root.copySourceId = action;
            bodyItem.forceActiveFocus();
        }
        onRejected: bodyItem.forceActiveFocus()
    }

    // docs/16 §3: a change that can cut you off asks first.
    ConfirmDialog {
        id: qbtConfirm

        property var pending: ({})
        property string kind: ""

        anchors.fill: parent
        objectName: "qbtConfirm"
        z: 2

        onAccepted: {
            if (qbtConfirm.kind === "rotateKey")
                App.serverPrefs.rotateApiKey();
            else
                App.serverPrefs.apply(qbtConfirm.pending);
            qbtConfirm.pending = {};
            bodyItem.forceActiveFocus();
        }
        onRejected: {
            qbtConfirm.pending = {};
            // Closing gave the keyboard back to the field the change came from; a field being
            // edited keeps its text, so the keyboard leaves it before the server's value goes in.
            bodyItem.forceActiveFocus();
            qbtPane.syncFields();
        }
    }

    QbtListSheet {
        id: qbtListSheet

        property var list: ({})
        property string confirmKind: ""

        anchors.fill: parent
        objectName: "qbtListSheet"
        z: 1

        onSaved: lines => {
            const list = qbtListSheet.list;
            let value;
            if (list.dirs) {
                // scan_dirs is {path: where to save}; a folder already there keeps its choice,
                // a new one saves to the default path (0).
                const before = App.serverPrefs.values[list.key] ?? {};
                value = {};
                for (const line of lines)
                    value[line] = before[line] !== undefined ? before[line] : 0;
            } else {
                value = lines.join(list.sep);
            }
            root.qbtRequest({
                                [list.key]: value
                            }, qbtListSheet.confirmKind, qbtListSheet.title);
        }
    }

    Menu {
        id: qbtMenu

        property var pick: ({})
        property var options: []
        property string confirmKind: ""

        anchors.fill: parent
        dimmed: false
        objectName: "qbtMenu"
        z: 1

        onActivated: action => {
            const option = qbtMenu.options[parseInt(action, 10)];
            if (!option)
                return;
            const changes = {
                [qbtMenu.pick.key]: option[0]
            };
            // A new interface starts on all of its addresses.
            if (qbtMenu.pick.key === "current_network_interface")
                changes.current_interface_address = "";
            if (option[0] !== App.serverPrefs.values[qbtMenu.pick.key])
                root.qbtRequest(changes, qbtMenu.confirmKind, qbtMenu.pick.key);
            bodyItem.forceActiveFocus();
        }
        onRejected: bodyItem.forceActiveFocus()
    }

    // #51 D4: a right-click on a server row. The keys are the row's own (`enter`, `d`, `x`);
    // `test` opens the sheet and tests, as the lost banner's "review certificate" does.
    Menu {
        id: serverMenu

        property string serverId: ""
        property bool isDefault: false

        anchors.fill: parent
        dimmed: false
        items: [
            {
                "text": qsTr("edit"),
                "key": "e",
                "action": "edit"
            },
            {
                "text": qsTr("test"),
                "action": "test"
            },
            {
                "text": qsTr("switch to it"),
                "key": "d",
                "action": "default",
                "disabled": serverMenu.isDefault
            },
            {
                "separator": true
            },
            {
                "text": qsTr("remove"),
                "key": "x",
                "action": "remove",
                "danger": true
            }
        ]
        menuWidth: Theme.space(220)
        objectName: "serverMenu"
        z: 1

        onActivated: action => root.serverMenuAction(action)
        onRejected: bodyItem.forceActiveFocus()
    }

    ConfirmDialog {
        id: confirm

        property string pendingId: ""

        anchors.fill: parent
        confirmText: qsTr("remove")
        destructive: true
        z: 2

        onAccepted: {
            if (!App.removeServer(confirm.pendingId) && App.serversSaveError().length > 0) {
                // #394: still in the list, and why; the window's footer is behind this one.
                root.switchNote = App.serversSaveError();
                switchNoteTimer.restart();
            }
            confirm.pendingId = "";
            root.paneCursor = Math.min(root.paneCursor, Math.max(0, App.serverList.count));
        }
    }
}
