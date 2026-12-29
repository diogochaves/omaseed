pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Omaseed
import Omaseed.Kit

// The add sheet (spec v2 §3 Fig. 5, `.sheet` at 600): everything that can start a torrent
// arrives here — `a` and the hero's `+`, the clipboard, a drop on the window, a `magnet:` or
// `.torrent` handed over by the browser, and `ctrl+o`'s portal file picker. What the user
// gave is parsed locally first (`App.parseAddable`), so the head already confirms the name,
// the size and where it came from instead of asking; the rows below only adjust the add.
// `ctrl+o` or the field's `browse` button opens the chooser.
//
// While the field is empty, "In Downloads" under it lists the newest `.torrent` files in the
// user's Downloads (manual box M7, `App.downloadsTorrents`, scanned on every opening): a row
// fills the field as the chooser's answer would. One already in the library says so and
// still goes through, to Fig. 10's duplicate sheet.
//
// The sheet is `guarded` (manual box M5): a click outside it does nothing, and `esc` goes to
// `cancel` before it closes anything.
//
// A `.torrent` also gets the file picker (docs/11 D1): its tree, read from the metainfo
// (`addFiles`), with a check mark and a priority per file and folder. It is the last row,
// and it takes the height the window has left, scrolling past that. A single file gets a
// one-row list instead (C47 I1): its name, kind and size and a rename, no tick, no toolbar.
//
// Board 64 (C47 I1, I2, I14): one torrent in the field and room for about 1200 px makes two
// columns (`wide`): the form on the left at about 440 px, today's rows in today's order, and
// the torrent on the right, its files at the window's full height, then About this torrent.
// A magnet waits on the right, and its list takes the wait's place without moving the left.
// Appearance › Add window (`App.addWindowLayout`) can say one column; a narrower room
// (`roomWidth`: the screen's work area in the add window, the sheet's own in the main window)
// falls back to one by itself, and the empty sheet and a batch always keep one.
// A magnet, or a link to a `.torrent`, has no file list until qBittorrent fetches its
// metadata: the sheet asks for it as soon as one is in the field (docs/29 D1, `App.addLookup`),
// the Files row says how the wait goes (`AddFetchLine`, F1-F8), and the 200 brings the same
// tree, choices and renames as a `.torrent` (D9 a). `add` takes every file (D4 a), but App
// holds a magnet's add until its lookup answers or reaches F4 (#193: qBittorrent 5.3.0). No
// lookups in a batch (D10 a).
//
// The sheet never talks to the server itself: it emits `addRequested(request)` with the map
// `App.addTorrent` takes, and listens for `App.addFinished` to close, to move on to the next
// queued source, or to show the server's refusal and stay open. `App.addFinished` comes with
// qBittorrent's own OK to the add (DECISIONS C20, #124); what follows it (file names, file
// choices, the start) reports in the footer. One add at a time: while it is out, another
// press does nothing, a hand-off waits in the queue, and after a moment the button says
// "adding…". An infohash the library
// already holds never leaves as an add at all — `duplicateFound(row)` is emitted instead and
// the host opens Fig. 10's duplicate sheet.
//
// Several sources at once (#40, docs/27 B1–B3) make it a batch: browse with several files, a
// paste of several links, a drop of several, ticks in In Downloads, or a hand-off while a
// source the user has not touched is in the field. The field turns into a list of torrents
// over a field for more; Name and Files drop out, since they belong to one torrent; the
// options apply to all of them, and `add N` sends one request (`items`). A torrent already in
// the library, or listed twice, stays in the list dim and is left out. `one by one` turns the
// batch back into the queue, for per-torrent names and files.
//
// Ticks in In Downloads are what `add` adds while the field is empty: the button reads
// `add N`, and a click takes them, waits for their `.torrent`s to be read, and adds them.
//
// docs/33 #72 (D13–D15, D20; DECISIONS C12): with two servers or more the head says where the
// torrent goes, "Add torrent to NAME", the name in a chip (its state's dot, ▾); the chip or
// ctrl+s opens the server palette, and a pick switches the app (one connection, C8) with the
// sheet still open: what was typed stays (category and tags by name), what came from the old
// server is read again after the new one's first sync (the default save path, free space, the
// library check), and one line says what moved. With one server the head is "Add torrent" and
// nothing names the server (D20). A server that is down when the sheet opens, or goes while it
// is up, gets docs/35's band under the head (yellow, N7) and `add when back` holds the
// torrent until it answers or the app switches; an add the server refused or never took gets
// the same band in red, with its words from core/ErrorWords (N3).
//
//     AddSheet { anchors.fill: parent; onAddRequested: request => App.addTorrent(request) }
Sheet {
    id: sheet

    /// `App.parseAddable`'s map for what is in the field, or null while it holds nothing
    /// recognisable. `valid`, `name`, `sizeText`, `infoHashV1/V2`, `kind`, `value`, `token`.
    property var addable: null
    /// What the server can do (App.features, docs/DECISIONS.md C14 E4): a field for what it
    /// can't is not offered. A key it lacks counts as on. A test gives its own.
    property var _can: App.features
    /// The server's engine, as its lines name it (C25 K25–K27); a test gives its own.
    property string engineName: App.serverEngineName || "qBittorrent"
    /// #145 (DECISIONS C26 SR9): the search result the sheet was opened on, App.searchAddable's
    /// `{key, text, downloader, fromLine}`, or null. Its link goes through its plugin
    /// (`downloader`), its line names the plugins and trackers, and the row says "added".
    property var searchFrom: null
    /// Where the current text came from: "clipboard", "magnet", "file", "drop", "handoff" (a
    /// browser or a file manager opened it with omaseed), or "" when it was typed. Only the
    /// head's subtitle reads it.
    property string source: ""
    /// The sources waiting behind this one (`one by one`, or hand-offs while a form the user
    /// has filled is open).
    property var queue: []
    /// #40: the batch, one `{text, map}` per source (`map` is `App.parseAddable`'s, replaced
    /// once a `.torrent` has been read). Two or more make the sheet a batch.
    property var batch: []
    /// docs/27 D10: each batch `.torrent`'s files-on-disk matches, by parse token.
    property var _batchMatches: ({})
    /// #405: the batch's links the server took of an add it took in part (their `value`): a link has
    /// no hash to find it by in the library, so it is left out by this.
    property var _linksIn: []
    /// Test seam: the chooser for several `.torrent` files (App.pickTorrentFiles).
    property var pickTorrents: () => App.pickTorrentFiles()
    /// Test seam: why the last add failed, in words (App.addFailure).
    property var addFailure: () => App.addFailure
    /// Test seam: the clipboard's text, as `Xdg.detectClipboardMagnet()` would read it. Non-empty
    /// wins over the real clipboard, which an offscreen test run has no control over; it goes
    /// through the same probe, so a bare info hash here is not offered either (#147).
    property string clipboardAddable: ""
    /// What the sheet could not do, drawn in the band under the head (docs/35 N7); "" hides it.
    property string errorText: ""
    /// D15 (docs/33 N3): the add the server refused or never took, App.addFailure's words.
    property var failure: ({})
    /// D14 (A2): what a switch from the sheet moved, one line; "" hides it.
    property string movedText: ""
    /// #147: a bare info hash is to be added (the field's, or a batch row's) and the server
    /// has DHT off, which is all such a torrent has to find peers with.
    readonly property bool bareHashWithoutDht: App.serverPrefs.values.dht === false
                                               && (sheet.batchMode ? sheet.batch.some(entry => entry.map.bareHash === true)
                                                                   : sheet.addable !== null && sheet.addable.bareHash === true)
    /// C25 K25 (#147): the server's engine finds torrents by their v1 hash, so a torrent known
    /// only by its v2 one (a 64-character hash, a btmh-only magnet; on Transmission a v2-only
    /// .torrent too) can't be added there: a red line says so and the add is off. In a batch, the rows that are.
    /// So with a .torrent whose padding repeats a name (C62, #408), which Transmission refuses too.
    readonly property var _v2OnlyRefused: {
        // A .torrent goes by itself (#390): Deluge takes a v2-only one, though not its hash (C62).
        const v2Only = map => map !== null && map !== undefined && map.valid === true
                       && (map.kind === "file" ? sheet._can.v2OnlyFile === false && map.v2Only === true
                                                 || sheet._padsRefused(map)
                                               : sheet._can.v2Only === false && (map.infoHashV1 || "").length === 0
                                                 && (map.infoHashV2 || "").length > 0);
        if (sheet.batchMode)
            return sheet.batch.filter(entry => v2Only(entry.map)).map(entry => entry.map);
        return v2Only(sheet.addable) ? [sheet.addable] : [];
    }
    readonly property bool v2OnlyRefused: sheet._v2OnlyRefused.length > 0
    /// Refused for its padding, not for a v2 hash.
    function _padsRefused(map: var): bool {
        return sheet._can.repeatedPadding === false && map.padsRepeat === true;
    }
    /// The red line's two parts: what can't be added, and why, with the way out.
    readonly property string v2OnlyHeadline: {
        const who = qsTr("%1 (%2)").arg(App.serverName).arg(sheet.engineName);
        if (sheet.batchMode && sheet._v2OnlyRefused.some(map => sheet._padsRefused(map)))
            return qsTr("%1 can't add %n of these", "", sheet._v2OnlyRefused.length).arg(who);
        if (sheet.batchMode)
            return qsTr("%1 can't add %n of these: they are known only by their v2 hash", "",
                        sheet._v2OnlyRefused.length).arg(who);
        const one = sheet._v2OnlyRefused.length > 0 ? sheet._v2OnlyRefused[0] : {};
        if (sheet._padsRefused(one))
            return qsTr("%1 can't add a torrent whose padding repeats a name").arg(who);
        if (one.kind === "file")
            return qsTr("%1 can't add a v2-only torrent").arg(who);
        if (one.bareHash === true)
            return qsTr("%1 can't add a v2-only hash").arg(who);
        return qsTr("%1 can't add a magnet link with only a v2 hash").arg(who);
    }
    readonly property string v2OnlyLine: {
        const one = !sheet.batchMode && sheet._v2OnlyRefused.length > 0 ? sheet._v2OnlyRefused[0] : {};
        if (sheet.batchMode && sheet._v2OnlyRefused.some(map => sheet._padsRefused(map)))
            return qsTr("%1 reads no v2-only torrent, nor one whose padding repeats a name. Take them out of the list to add the rest.").arg(
                        sheet.engineName);
        if (sheet.batchMode)
            return qsTr("%1 finds torrents by their v1 hash. Take them out of the list to add the rest.").arg(
                        sheet.engineName);
        if (sheet._padsRefused(one))
            return qsTr("%1 counts a torrent's padding as files, and refuses two with the same name. qBittorrent and Deluge take it.").arg(
                        sheet.engineName);
        if (one.kind === "file")
            return qsTr("%1 finds torrents by their v1 hash, and this .torrent has none: a hybrid torrent's has both.").arg(
                        sheet.engineName);
        return qsTr("%1 finds torrents by their v1 hash. A hybrid torrent's magnet link carries one too: paste the whole link instead.").arg(
                    sheet.engineName);
    }
    /// D15: `add when back` holds `{stopped}` until the server answers.
    property var _held: null
    /// The server the sheet's figures came from, to tell a switch from another server change.
    property string _serverId: ""
    /// A switch whose first sync has not come yet: the moved line waits for it.
    property bool _switchPending: false
    /// docs/25 D1 a: the source was checked against a library that wasn't in yet (a link that
    /// started the app, which is still on its first sync): checked again once it is.
    property bool _duplicateUnknown: false
    /// A test seam: the QML tests run on the demo library, whose server never goes.
    property bool _testServerDown: false
    /// docs/33 D13: there is another server to send it to.
    readonly property bool multiServer: App.serverCount > 1
    /// D15: the app's server is down (or refused the sign-in), not merely syncing.
    readonly property bool serverDown: sheet._testServerDown
                                       || (App.hasServer && !App.demoMode && App.serverLost
                                           && !App.globalState.connected)
    /// Why the field's text is not addable, as `App.parseAddable` put it ("" when it gave no
    /// reason); shown when `enter` is pressed on it (review RUN-8).
    property string _parseError: ""
    /// False once the save path has been typed into: the add then carries `autoTMM: false`.
    property bool autoTMM: true
    /// DECISIONS C47 I9: this torrent downloads to the server's temp folder first. On for each
    /// new torrent; off is sent as `useTemp: false` (the server's setting never changes).
    property bool useTemp: true
    /// The torrent `useTemp` was last set for (its hash, else its parse): a new one puts the
    /// switch back on.
    property string _useTempToken: ""
    /// Names the category/tag palette answered with that the server does not list (yet):
    /// they join the chip rows so the choice is visible in the sheet.
    property var extraCategories: []
    property var extraTags: []

    /// The form, exposed for the host and the tests.
    readonly property alias sourceField: sourceField
    readonly property alias savePathField: savePathField
    readonly property alias upLimitField: upLimitField
    readonly property alias dlLimitField: dlLimitField
    readonly property alias renameField: renameField
    readonly property alias firstLastToggle: firstLastToggle
    readonly property alias filesTree: filesTree
    /// Board 64 (DECISIONS C47 I4, I5, I7): the file pane's head and toolbar.
    readonly property alias filesPaneHead: filesPaneHead
    readonly property alias filesToolbar: filesToolbar
    readonly property alias downloadsList: downloadsList
    readonly property alias batchList: batchList
    readonly property alias categoryChips: categoryChips
    readonly property alias tagChips: tagChips
    readonly property alias layoutChips: layoutChips
    readonly property alias sequentialToggle: sequentialToggle
    readonly property alias skipCheckToggle: skipCheckToggle
    /// Today's line (the room's one stage) and the room around it (C47 I8).
    readonly property alias freeLine: roomLines.todayLine
    readonly property alias roomLines: roomLines
    readonly property alias matchLine: matchLine
    readonly property alias fetchLine: fetchLine
    readonly property alias guessLine: guessLine

    /// DECISIONS C57 AX6–AX8: App.guessCategory's map for the source on show, while its
    /// category is the one picked (empty otherwise); AddGuessLine says it under Category | Tags.
    property var guess: ({})
    /// The person picked a category (a chip, the palette, `clear`): no guess replaces it.
    property bool _categoryTouched: false
    /// `(trackers, hash) => map` in App.guessCategory's place; null asks App (a test's seam).
    property var guessOf: null

    /// The names in `App.categories` / `App.tags`, as plain string lists for the chip rows.
    /// Both models notify on `count` alone, so it is read first to make this re-evaluate
    /// when the server's category or tag list changes.
    readonly property var categoryNames: {
        const known = App.categories.count;
        const base = known > 0 ? App.categories.names() : [];
        return base.concat(sheet.extraCategories.filter(name => base.indexOf(name) < 0));
    }
    readonly property var tagNames: {
        const known = App.tags.count;
        const base = known > 0 ? App.tags.tags() : [];
        return base.concat(sheet.extraTags.filter(name => base.indexOf(name) < 0));
    }

    /// A parsed `.torrent` of more than one file is on show: the picker is drawn and its
    /// choices travel with the add.
    readonly property bool batchMode: sheet.batch.length > 1
    /// The batch as its list draws it: `text`, `map`, `name`, `sizeText`, `flag`, `warn`,
    /// `program` (C57 AX11's "a program inside"), `out`, and `state` ("ok", "reading", "bad", "library", "twice"). Only "ok" is added.
    readonly property var batchRows: {
        const library = App.torrents.count; // a new library row can turn one into "library"
        const seen = [];
        return sheet.batch.map(entry => {
            const map = entry.map;
            const row = {
                "text": entry.text,
                "map": map,
                "name": map.name && map.name.length > 0 ? map.name : entry.text,
                "sizeText": map.sizeText || "",
                "flag": "",
                "warn": false,
                "program": false,
                "out": false,
                "state": "ok",
                "library": library
            };
            if (map.pending === true) {
                row.flag = qsTr("reading…");
                row.state = "reading";
                return row;
            }
            if (map.valid !== true) {
                row.flag = qsTr("not a torrent · left out");
                row.out = true;
                row.state = "bad";
                return row;
            }
            const key = map.infoHashV1 || map.infoHashV2 || map.value;
            if (sheet._duplicateOf(map) || sheet._linksIn.indexOf(map.value) >= 0) {
                row.flag = qsTr("in the library · left out");
                row.out = true;
                row.state = "library";
            } else if (seen.indexOf(key) >= 0) {
                row.flag = qsTr("twice in this list · left out");
                row.out = true;
                row.state = "twice";
            } else if ((sheet._batchMatches[map.token] || []).length > 0) {
                row.flag = qsTr("files on disk");
                row.warn = true;
            } else if (map.kind === "magnet" && !(map.totalSize > 0)) {
                row.flag = qsTr("magnet · size after metadata");
                row.sizeText = "—";
            } else if (map.kind === "url") {
                row.flag = qsTr("link");
                row.sizeText = "—";
            } else if (map.fileCount > 1) {
                row.flag = qsTr("%1 files").arg(map.fileCount);
            }
            // DECISIONS C57 AX11: no chips and no guess in a batch; a torrent the program
            // check speaks for is marked on its row.
            row.program = !row.out && map.programInside === true;
            seen.push(key);
            return row;
        });
    }
    readonly property var _batchOk: sheet.batchRows.filter(row => row.state === "ok")
    /// How many the batch adds.
    readonly property int batchCount: sheet._batchOk.length
    /// What the batch's known sizes add up to, and how many have none yet.
    readonly property real _batchBytes: sheet._batchOk.reduce(
                                            (sum, row) => sum + (row.map.totalSize > 0 ? row.map.totalSize : 0), 0)
    readonly property int _batchUnsized: sheet._batchOk.filter(row => !(row.map.totalSize > 0)).length
    /// docs/27 D10: the first `.torrent` of the batch whose files are already on disk.
    readonly property var batchMatch: {
        for (const row of sheet._batchOk) {
            const matches = sheet._batchMatches[row.map.token] || [];
            if (matches.length > 0)
                return {
                    "name": row.name,
                    "savePath": matches[0].savePath
                };
        }
        return null;
    }

    /// The torrent's files are known (a `.torrent`, or a magnet's list in): the Files list is
    /// on show and its choices travel with the add. One file gets the one-row list (C47 I1).
    readonly property bool showFiles: sheet.addable !== null && sheet.addable.valid === true
                                      && (sheet.addable.kind === "file" || (sheet.addable.token || "").length > 0)
                                      && sheet.addFiles.fileCount > 0
    /// C47 I1: a torrent of one file: no tick, no priority, no toolbar, the chip without a box.
    readonly property bool singleFile: sheet.showFiles && sheet.addFiles.fileCount === 1

    /// #390: this sheet's own files and the choices made on them; the add window's sheet has
    /// `App.windowAddFiles`, as both can be open, each on its torrent.
    property AddFilesModel addFiles: App.addFiles

    /// #390: the parses App keeps for this sheet while it is open: the source's, or every row's.
    readonly property var _heldTokens: {
        if (!sheet.opened)
            return [];
        const maps = sheet.batch.length > 0 ? sheet.batch.map(entry => entry.map) : [sheet.addable];
        return maps.map(map => map ? map.token || "" : "").filter(token => token.length > 0);
    }

    on_HeldTokensChanged: App.holdTorrentFiles(sheet.addFiles, sheet._heldTokens)

    /// C47 I2: the logical width the sheet can grow into. The main window's sheet has its own
    /// room; the add window sets the screen's work area (`AddWindow.screenWidth`).
    property real roomWidth: sheet.width - 2 * Theme.sheetMargin
    /// One torrent is in the field (parsed, being read, or a link waiting for its list): the
    /// empty sheet and a batch are lists of torrents and keep one column.
    readonly property bool _oneTorrent: !sheet.batchMode && sheet.addable !== null
                                        && (sheet.addable.valid === true || sheet.addable.pending === true)
    /// C47 I1, I2, I14: the form on the left, the torrent on the right, when the setting says
    /// two columns, the room holds them (about 1200 px of logical width) and one torrent is in.
    readonly property bool wide: App.addWindowLayout === "two" && sheet.roomWidth >= Theme.space(1200)
                                 && sheet._oneTorrent
    /// C47 I1: the form's column keeps today's rows and order at about 440 px.
    readonly property int formColumnWidth: Theme.space(440)
    /// docs/29: a magnet or a link whose file list is not in yet, which the lookup is for.
    readonly property bool _lookable: sheet.addable !== null && sheet.addable.valid === true
                                      && (sheet.addable.kind === "magnet" || sheet.addable.kind === "url")
                                      && (sheet.addable.token || "").length === 0
    /// The Files row holds the lookup's line instead of a tree (F1, F3-F5, F7, F8).
    readonly property bool _showFetch: !sheet.batchMode && sheet._lookable && !sheet.showFiles && fetchLine.shown
    /// C25 K26 (board 47 §G): an engine that can't fetch a magnet's files before the add
    /// (Transmission) gets one dim line in the Files row instead of C5's waits.
    readonly property bool _showNoFetch: !sheet.batchMode && sheet._lookable && !sheet.showFiles
                                         && sheet._can.fetchMetadata === false && !sheet.v2OnlyRefused
    /// D5 a: "add stopped" before the list stops it once the list arrives, while the server
    /// can fetch one (not for a private tracker's magnet, nor below Web API 2.11.9).
    readonly property bool _untilMetadata: sheet._lookable
                                           && ["waiting", "quiet", "fetching", "slow", "never"].indexOf(App.addLookup.phase) >= 0
    /// Bytes the add writes (docs/25 §4): the ticked files of a picked `.torrent`, the whole
    /// size of one file or of a magnet that says (`xl=`), and -1 while nobody knows.
    readonly property real neededBytes: {
        if (sheet.batchMode)
            return sheet._batchBytes > 0 ? sheet._batchBytes : -1;
        if (!sheet.addable || sheet.addable.valid !== true)
            return -1;
        if (sheet.showFiles)
            return sheet.addFiles.wantedSize;
        return sheet.addable.totalSize !== undefined ? sheet.addable.totalSize : -1;
    }
    /// The "in Downloads" list is on show: nothing in the field yet, and the folder has a
    /// `.torrent` to offer (manual box M7).
    readonly property bool showDownloads: sourceField.text.trim().length === 0 && !sheet.batchMode
                                          && App.downloadsTorrents.length > 0

    /// What the tree may take: the body's room less every other row of its column, so the
    /// sheet fits the window and only the tree scrolls. Siblings' heights never depend on the
    /// tree's, so this binding cannot loop.
    readonly property real _treeRoom: sheet.bodyRoom - sheet._besideTree
    /// The tree's column's rows but the tree, with the gaps between them.
    readonly property real _besideTree: sheet._besideTreeAndAbout
                                        + (aboutBlock.visible ? sheet._aboutHeight : 0)
    /// The tree's floor: its header and four rows; below that the whole body would scroll.
    readonly property real _treeFloor: 5 * Theme.railRowHeight + 2
    /// About this torrent's height with its gap, shown or not.
    readonly property real _aboutHeight: aboutBlock.rows.length > 0
                                         ? aboutBlock.implicitHeight + aboutBlock.Layout.topMargin + filesSection.spacing
                                         : 0
    /// C47 I15: About goes under the files. Two columns give it the right column's room; in
    /// one it shows only while the tree keeps its floor, so a short window still scrolls the
    /// tree alone.
    readonly property bool _aboutFits: sheet.wide || !sheet.showFiles
                                       || sheet.bodyRoom - sheet._besideTreeAndAbout - sheet._treeFloor >= sheet._aboutHeight
    /// The Files section's rows but the tree and About, with their gaps.
    readonly property real _filesBesideTree: filesHead.height + filesSection.spacing
                                             + (filesToolbar.visible ? filesToolbar.height + filesSection.spacing : 0)
                                             + (nothingTickedLine.visible ? nothingTickedLine.height + filesSection.spacing : 0)
                                             + (extrasLine.visible ? extrasLine.height + filesSection.spacing : 0)
    /// The tree's column's rows but the tree and About: the Files section's own, and in one
    /// column every row of the form above it.
    readonly property real _besideTreeAndAbout: {
        let used = sheet._filesBesideTree;
        if (sheet.wide)
            return used;
        const rows = formColumn.children;
        for (let i = 0; i < rows.length; ++i) {
            const row = rows[i];
            if (row !== filesSection && row.visible)
                used += row.height + formColumn.spacing;
        }
        return used;
    }

    /// The panel's height with every row at its own height and the tree showing all its rows:
    /// what a window sized to the sheet takes (the add window, docs/54 W3, which caps it at
    /// 80 % of the screen). It never reads the window's height: the tree's room comes from
    /// that (`_treeRoom`), so it adds the tree's full height to the other rows instead of
    /// the panel's own height, which holds the tree as the room left it. In two columns it is
    /// the taller of the form and the files (C47 I1).
    readonly property real naturalHeight: {
        if (!sheet.showFiles)
            return sheet.panel.implicitHeight;
        const files = sheet._besideTreeAndAbout + sheet._aboutHeight + filesTree.contentHeight;
        if (!sheet.wide)
            return sheet.chromeHeight + files;
        return sheet.chromeHeight + Math.max(formColumn.implicitHeight, files);
    }

    /// A few words in the foot's note for five seconds, as the main window's footer says them
    /// (the add window's one-server note, DECISIONS C35, settled 2026-11-05).
    function flashNote(text: string): void {
        sheet.note = text;
        noteTimer.restart();
    }

    /// The keys every field of the form hands to the sheet instead of typing them.
    readonly property var _fieldShortcuts: sheet.filesMatches.length > 0 && !sheet.savedThere
                                           ? [{
                                                  "key": Qt.Key_S,
                                                  "modifiers": Qt.AltModifier
                                              }] : []
    /// `add` / `add stopped`: the map `App.addTorrent` takes.
    signal addRequested(var request)
    /// This infohash is already on the server: `row` is `App.torrentRow`'s map, `source`
    /// the parse's `trackers` and `isPrivate` (docs/25 §2, the merge). Fig. 10.
    signal duplicateFound(var row, var source)
    /// The `…` chips: the host opens T4.4's palette in its `openForChoice` mode and hands the
    /// answer back through `applyChosenCategory` / `applyChosenTags`.
    signal categoryPaletteRequested
    signal tagPaletteRequested
    /// docs/33 D14: the head's server chip or ctrl+s: the host opens the server palette.
    signal serverPaletteRequested
    /// C24 H16: the empty state's "search your plugins…", or "search plugins for ‘…’" under
    /// typed words that no add takes: the search face, asking for `text` when it isn't empty.
    signal searchRequested(string text)

    /// How many the add hands over: the batch's, or the ticks in In Downloads while it shows,
    /// less those in the library, which the batch they make leaves out.
    readonly property int _addCount: sheet.batchMode ? sheet.batchCount
                                                     : sheet.showDownloads ? App.downloadsTorrents.filter(
                                                                                 t => !t.inLibrary
                                                                                 && downloadsList.ticked.indexOf(t.path) >= 0).length
                                                                           : 0
    /// The ticks in In Downloads on torrents already in the library: the add leaves them out.
    readonly property int _tickedInLibrary: sheet.showDownloads ? App.downloadsTorrents.filter(
                                                                      t => t.inLibrary
                                                                      && downloadsList.ticked.indexOf(t.path) >= 0).length
                                                                : 0
    readonly property string _addText: sheet._addingShown ? qsTr("adding…")
                                                          : sheet.serverDown ? qsTr("add when back")
                                                        : sheet._addCount > 1 ? qsTr("add %1").arg(sheet._addCount)
                                                                              : qsTr("add")
    readonly property string _addStoppedText: sheet._addCount > 1 ? qsTr("add %1 stopped").arg(sheet._addCount)
                                                                  : qsTr("add stopped")

    /// In Downloads' line over its ticks: how many, and what the add takes of them, so it says
    /// what the button counts (#51 D18: "5 ticked" over "add 3").
    function tickedText(ticked: int, inLibrary: int): string {
        if (inLibrary <= 0)
            return qsTr("%1 ticked · add takes them together").arg(ticked);
        if (inLibrary >= ticked)
            return qsTr("%n ticked · all already in the library", "", ticked);
        return qsTr("%1 ticked · %2 already in the library · add takes %3").arg(ticked).arg(inLibrary).arg(
                    ticked - inLibrary);
    }

    /// #43: every file of the `.torrent` unticked. It is still added, stopped, so its files
    /// can be chosen later in the Files tab; the primary button says so.
    readonly property bool _nothingTicked: sheet.showFiles && sheet.addFiles.wantedCount === 0

    /// Fig. 5's three layout values, in the order the figure lists them.
    readonly property var _layoutOptions: [qsTr("Original"), qsTr("Subfolder"), qsTr(
            "No subfolder")]
    readonly property var _layoutValues: ["Original", "Subfolder", "NoSubfolder"]

    /// "from clipboard" and its siblings, the third part of the head's subtitle. A bare info
    /// hash (#147) is named as one wherever it came from: that is what tells it from a magnet.
    readonly property string sourceText: {
        if (sheet.addable && sheet.addable.bareHash === true)
            return qsTr("from an info hash");
        switch (sheet.source) {
        case "search":
            return sheet.searchFrom !== null ? sheet.searchFrom.fromLine : qsTr("from search");
        case "clipboard":
            return qsTr("from clipboard");
        case "magnet":
            return qsTr("from magnet link");
        case "file":
            return qsTr("from file");
        case "drop":
            return qsTr("from drop");
        case "handoff":
            // A browser and a file manager hand over the same way, so name what arrived.
            switch (sheet.addable ? sheet.addable.kind : "") {
            case "magnet":
                return qsTr("from magnet link");
            case "file":
                return qsTr("from file");
            case "url":
                return qsTr("from link");
            }
            return "";
        }
        return "";
    }

    property bool _programmatic: false
    /// docs/25 §3 (#27): the library torrents holding this `.torrent`'s files
    /// (`App.filesMatchFound`), the copy picked, and whether `save there` was pressed, with
    /// what Save to, its automatic management and the layout were before it (for `undo`).
    property var filesMatches: []
    /// #146 (C27 CR8, CR9): App.madeHereFor for the `.torrent` in the field; {} for none.
    property var madeHere: ({})
    /// What the form had before a torrent made here filled it in, and what it set (#390).
    property var _beforeMadeHere: null
    property int matchIndex: 0
    property bool savedThere: false
    property var _beforeSaveThere: null
    property string _matchToken: ""
    /// The field's length before its last change, and whether that change was a keystroke
    /// (a paste, a drop or a hand-off arrives whole): see `_checkDuplicate`.
    property int _typedLength: 0
    property bool _typing: false
    property string _pendingToken: ""
    property bool _awaitingPick: false
    /// `add` asked for while a `.torrent` was still being read: `stopped`, kept until the
    /// read comes back and `submit` runs again; null when nothing waits.
    property var _submitWhenRead: null
    /// #124: an add is out and `App.addFinished` has not answered it yet. A second press
    /// would send the same torrent again (qBittorrent refuses it, 409, and the refusal would
    /// land on the next queued torrent's form), so `_send` waits for the answer.
    property bool _adding: false
    /// #390: the last add sent from here (App.newAddAsk), 0 after a reset: `App.addFinished` says
    /// whose answer it brings, and another's changes nothing here.
    property int _ask: 0
    /// #408: what this sheet last had App look up, as it was asked; null once let go of.
    property var _lookedUp: null
    /// The add has been out long enough to say so: the primary button reads "adding…".
    property bool _addingShown: false
    property bool _savePathEdited: false
    /// The parse whose files the picker holds, so a re-emit of the same map keeps the choices.
    property string _filesToken: ""
    /// #67: where the add would put those files, so a rename in the tree is refused when
    /// something not the torrent's already has that name on disk there (as #64 in the library).
    readonly property var _filesWhere: ({
            "token": sheet._filesToken,
            "savePath": savePathField.text,
            "autoTMM": sheet.autoTMM,
            "category": categoryChips.current,
            "contentLayout": sheet.layoutValue()
        })

    on_FilesWhereChanged: {
        if (sheet._filesToken.length > 0)
            App.setAddFilesWhere(sheet._filesWhere, sheet.addFiles);
    }

    /// What the clipboard offers, or "" — the fake first, so a test can drive it. The fake
    /// goes through the same probe as the real clipboard: never a bare info hash (#147).
    function clipboardText(): string {
        const found = sheet.clipboardAddable.length > 0 ? Xdg.probeClipboardText(sheet.clipboardAddable)
                                                        : Xdg.detectClipboardMagnet();
        return found ? found.value : "";
    }

    /// `a`, the hero's `+`, the tray: an empty sheet, prefilled from the clipboard when it
    /// holds a magnet or a URL (and from `OMASEED_DEMO_ADD` under `--demo`, so Fig. 5 and
    /// Fig. 10 can be screenshot reproducibly).
    function openBlank(): void {
    if (sheet.opened) { // already up (the tray's add while the form is half filled): keep it
        App.scanDownloads(); // but look at Downloads again, as an opening would
        return;
    }
    sheet.reset();
    const demo = App.demoAddText();
    const prefill = demo.length > 0 ? demo : sheet.clipboardText();
    // Only something that really parses goes in: the clipboard usually holds prose, and the
    // sheet must not paste that over the field.
    const parsed = prefill.length > 0 ? App.parseAddable(prefill) : null;
    // docs/25 D1 a turns a duplicate into Fig. 10 at once; a magnet left on the clipboard
    // from an earlier add must not do that to every `a`, so it is simply not offered.
    if (parsed && (parsed.valid || parsed.pending) && (demo.length > 0 || !sheet._duplicateOf(parsed)))
    sheet.loadText(prefill, demo.length > 0 && parsed.kind === "file" ? "file" : "clipboard");
    sheet.open();
    sheet._checkDuplicate(); // only a demo prefill can still be one: Fig. 10 on `--demo`
}

    /// #145 (C26 SR9): add… on a search result: today's sheet on its folded magnet, or its
    /// link fetched through its plugin. esc goes back to the results (the window's face).
    function openFromSearch(item: var): void {
    if (!item || (item.text ?? "").length === 0)
    return;
    if (sheet.opened)
    sheet.dismiss();
    sheet.reset();
    sheet.searchFrom = item;
    sheet.loadText(item.text, "search");
    sheet.open();
    sheet._checkDuplicate();
}

    /// One source, from a known place ("drop", "handoff", …).
    function openWith(text: string, from: string): void {
    sheet.openList([text], from);
}

    /// Several (#40): they open the sheet as a batch. A hand-off that arrives while the sheet
    /// is up never wipes the form the user is in (`_takeMany`).
    function openList(list: var, from: string): void {
    if (!list || list.length === 0)
    return;
    if (sheet.opened) {
        // The sheet may have stayed up behind the widget since before an add: "in library"
        // must not be what it was then.
        App.scanDownloads();
        sheet._takeMany(list, from);
        return;
    }
    sheet.reset();
    if (list.length > 1) {
        sheet.addToBatch(list, from);
        sheet.open();
        return;
    }
    sheet.loadText(list[0], from);
    sheet.open();
    sheet._checkDuplicate();
}

    /// Sources arriving at an open sheet (docs/27 D7 a): an empty field takes one, or starts a
    /// batch with several; a batch takes them all; a source still as it arrived turns into a
    /// batch with them; one the user has chosen files for, renamed or named waits in the queue.
    function _takeMany(list: var, from: string): void {
    // #124: the field's torrent is on its way; what arrives now is the next one, not part of
    // it (a batch made now would close with the add's answer and lose it).
    if (sheet._adding) {
        sheet.queue = sheet.queue.concat(list);
        return;
    }
    if (sheet.batchMode) {
        sheet.addToBatch(list, from);
        return;
    }
    if (sourceField.text.trim().length === 0) {
        if (list.length === 1)
        sheet.loadText(list[0], from);
        else
        sheet.addToBatch(list, from);
        return;
    }
    const touched = renameField.text.trim().length > 0
            || (sheet.showFiles && (sheet.addFiles.customised || sheet.addFiles.renameList().length > 0));
    if (touched || sheet.addable === null) {
        sheet.queue = sheet.queue.concat(list);
        return;
    }
    sheet.addToBatch(list, from);
}

    /// #40: `texts` join the batch; what the field held, when it held something, is its first.
    function addToBatch(texts: var, from: string): void {
    if (!texts || texts.length === 0)
    return;
    let entries = sheet.batch;
    if (entries.length === 0 && sheet.addable !== null)
    entries = [{
                   "text": sourceField.text.trim(),
                   "map": sheet.addable
               }];
    for (const text of texts)
    entries = entries.concat([{
                                  "text": text,
                                  "map": App.parseAddable(text)
                              }]);
    if (sheet.source.length === 0)
    sheet.source = from;
    sheet._programmatic = true;
    sourceField.text = "";
    renameField.text = "";
    sheet._programmatic = false;
    sheet._typedLength = 0;
    sheet._pendingToken = "";
    sheet.addable = null;
    sheet.errorText = "";
    if (entries.length === 1) { // one source after all: the ordinary sheet
        sheet.batch = [];
        sheet.loadText(entries[0].text, from);
        return;
    }
    sheet.batch = entries;
    sheet._askBatchMatches();
}

    /// `✕` or `d`: drop a row; with one left, the sheet is the ordinary one again.
    function removeFromBatch(index: int): void {
    const next = sheet.batch.slice();
    next.splice(index, 1);
    if (next.length === 1) {
        // The one left went in with an earlier add: the sheet is done with it.
        if (sheet._linksIn.indexOf(next[0].map.value) >= 0) {
            sheet.finish(true, "");
            return;
        }
        sheet.batch = [];
        sheet.loadText(next[0].text, sheet.source);
        sheet._checkDuplicate();
        return;
    }
    sheet.batch = next;
}

    /// docs/27 D9: back to today's queue, one sheet each, for per-torrent names and files.
    function oneByOne(): void {
    const texts = sheet.batchRows.filter(row => row.state !== "twice" && sheet._linksIn.indexOf(row.map.value) < 0).map(
                row => row.text);
    sheet.batch = [];
    if (texts.length === 0)
    return;
    sheet.queue = texts.slice(1).concat(sheet.queue);
    sheet.loadText(texts[0], sheet.source);
    sheet.focusFirst();
    sheet._checkDuplicate();
}

    /// docs/27 D10: ask the library about each read `.torrent` of the batch, once.
    function _askBatchMatches(): void {
    for (const entry of sheet.batch) {
        const map = entry.map;
        if (map.kind !== "file" || map.valid !== true || map.pending === true
                || sheet._batchMatches[map.token] !== undefined)
        continue;
        const asked = Object.assign({}, sheet._batchMatches);
        asked[map.token] = [];
        sheet._batchMatches = asked;
        App.findFilesMatch(map.token);
    }
}

    /// The batch's request: its torrents (`items`) and the options, without a name or files.
    function batchRequest(stopped: bool): var {
    return {
        "items": sheet._batchOk.map(row => row.map),
        "category": sheet.chosenCategory(),
        "tags": sheet.chosenTags(),
        "savePath": savePathField.text,
        "autoTMM": sheet.autoTMM,
        "contentLayout": sheet.layoutValue(),
        "upLimitKb": sheet._limitKb(upLimitField.text),
        "dlLimitKb": sheet._limitKb(dlLimitField.text),
        "firstLastPiecePrio": firstLastToggle.checked,
        "sequentialDownload": sequentialToggle.checked,
        "skipChecking": skipCheckToggle.checked,
        "stopped": stopped
    };
}

    /// A row of "in Downloads" (manual box M7): that `.torrent`, as if picked with `ctrl+o`.
    function useDownload(path: string): void {
        // The same as the file chooser's answer (`onAddableParsed`), and the keyboard goes
        // back to the field, where `enter` adds, since the list hides once the field is filled.
        sheet.loadText(path, "file");
        sheet.focusFirst();
    }

    /// `ctrl+o`: the portal's file chooser, several files at once (#40). One fills the field;
    /// several go where a hand-off would (`_takeMany`).
    function browse(): void {
        const paths = sheet.pickTorrents();
        if (!paths || paths.length === 0)
            return;
        sheet._takeMany(paths, "file");
        sheet.focusFirst();
    }

    /// #41 (docs/27 L4, D13 a): Save to's `browse`, through the server's path map like the
    /// set location sheet's. `pickDirectory` is the picker, which a test replaces;
    /// `_savePick` is `App.serverPathForPick()` for the last pick, `{}` once typed over.
    property var pickDirectory: start => App.pickDirectory(start)
    property var _savePick: ({})
    readonly property alias saveBrowsedLine: saveBrowsedLine

    function browseSavePath(): void {
        const picked = sheet.pickDirectory(App.browseStartFor(savePathField.text.trim()));
        if (!picked || picked.length === 0)
            return;
        const answer = App.serverPathForPick(picked);
        savePathField.text = answer.path;
        sheet._savePick = answer;
    }

    /// Put `text` in the field and parse it, without treating it as typing.
    function loadText(text: string, from: string): void {
    sheet._programmatic = true;
    sourceField.text = text;
    sheet._programmatic = false;
    sheet._typing = false;
    sheet.source = from;
    sheet.parseField();
}

    /// Re-read the field. Called on every keystroke, so the head follows a paste live.
    function parseField(): void {
                               const map = App.parseAddable(sourceField.text);
                               // C26 SR9: a search result's link is fetched through its plugin.
                               if (sheet.searchFrom !== null && sourceField.text === sheet.searchFrom.text
                                   && (sheet.searchFrom.downloader ?? "").length > 0)
                               map.downloader = sheet.searchFrom.downloader;
                               sheet._pendingToken = map.token;
                               sheet.addable = (map.valid || map.pending) ? map : null;
                               sheet._parseError = map.error || "";
                               if (sheet.source.length === 0 && map.kind === "magnet")
                               sheet.source = "magnet";
                               else if (sheet.source.length === 0 && map.kind === "file")
                               sheet.source = "file";
                           }

    /// Everything `App.addTorrent` needs: the parse plus the rows.
    function request(stopped: bool): var {
    const map = {};
    for (const key in sheet.addable)
    map[key] = sheet.addable[key];
    map["category"] = sheet.chosenCategory();
    map["tags"] = sheet.chosenTags();
    map["savePath"] = savePathField.text;
    map["autoTMM"] = sheet.autoTMM;
    map["contentLayout"] = sheet.layoutValue();
    map["upLimitKb"] = sheet._limitKb(upLimitField.text);
    map["dlLimitKb"] = sheet._limitKb(dlLimitField.text);
    map["rename"] = renameField.text.trim();
    map["firstLastPiecePrio"] = firstLastToggle.checked;
    map["filePriorities"] = sheet.showFiles && sheet.addFiles.customised
            ? sheet.addFiles.priorityList() : [];
    // M18: the file and folder renames, replayed on the server after the add.
    map["fileRenames"] = sheet.showFiles ? sheet.addFiles.renameList() : [];
    map["renameAnchor"] = sheet.showFiles ? sheet.addFiles.renameAnchor() : ({});
    map["sequentialDownload"] = sequentialToggle.checked;
    map["skipChecking"] = skipCheckToggle.checked;
    map["stopped"] = stopped;
    map["untilMetadata"] = stopped && sheet._untilMetadata;
    // C47 I9: only the switch turned off travels; on sends nothing new.
    if (!sheet.useTemp && roomLines.skipping && roomLines.room.switchable === true)
        map["useTemp"] = false;
    // #146 (C27 CR7–CR9): the site's copy of a torrent made here forgets its record, and
    // replaces the made one in the library when asked.
    const made = sheet.madeHere.kind ?? "";
    if (made === "same" || made === "files")
        map["forgetMade"] = true;
    if (madeLine.replace)
        map["replaceHash"] = sheet.madeHere.madeHash;
    return map;
}

    /// KB/s for a limit field, read as the Limits sheets read theirs: empty is no limit (0),
    /// "1.5" is 2 (the API takes whole KB here), and anything else is NaN, which `submit`
    /// refuses instead of adding the torrent unlimited.
    function _limitKb(text: string): real {
        const typed = text.trim();
        if (typed.length === 0)
            return 0;
        const kb = Number(typed);
        return Number.isFinite(kb) && kb >= 0 ? Math.round(kb) : NaN;
    }

    /// The chip that is on, or "" for no category.
    function chosenCategory(): string {
        return categoryChips.current;
    }

        /// The chips that are on.
        function chosenTags(): var {
                                   return tagChips.selected.slice();
                               }

        /// The category palette's answer (`chosen(name)`): pick it, and keep it as a chip
        /// when the server's own list does not carry it yet.
        function applyChosenCategory(name: string): void {
        sheet._categoryTouched = true;
        sheet.guess = ({});
        sheet._pickCategory(name);
    }

        /// A pick, the person's or a guess's: the chip, and Save to follows it (AX7).
        function _pickCategory(name: string): void {
        if (name.length > 0 && sheet.categoryNames.indexOf(name) < 0)
        sheet.extraCategories = sheet.extraCategories.concat([name]);
        categoryChips.current = name;
        categoryChips.cursorIndex = Math.max(0, sheet.categoryNames.indexOf(name));
        sheet._applyCategorySavePath();
    }

        /// AX7: the guess line's `clear`: no category, and no guess comes back for this add.
        function clearGuess(): void {
        sheet.applyChosenCategory("");
    }

        /// DECISIONS C57 AX6–AX8: guess the category from the library's trackers, when the source
        /// loads and after a server switch, while the person hasn't picked one. A guess no
        /// longer guessed (another source, another server, a batch) is taken back; none in a
        /// batch (AX11).
        function _guessCategory(): void {
        if (sheet._categoryTouched)
            return;
        const parsed = sheet.addable;
        const trackers = parsed ? parsed.trackers || [] : [];
        const hash = parsed ? parsed.infoHashV1 || "" : "";
        const next = !sheet.batchMode && parsed && parsed.valid === true
                ? (sheet.guessOf ? sheet.guessOf(trackers, hash) : App.guessCategory(trackers, hash)) : ({});
        const had = sheet.guess.category ?? "";
        const now = next.category ?? "";
        sheet.guess = now.length > 0 ? next : ({});
        if (now === had)
            return;
        if (had.length > 0 && categoryChips.current === had) {
            sheet.extraCategories = sheet.extraCategories.filter(name => name !== had);
            sheet._pickCategory("");
        }
        if (now.length > 0)
            sheet._pickCategory(now);
    }

        /// The tag palette's answer (`chosen(tags)`).
        function applyChosenTags(tags: var): void {
                                                  const extra = [];
                                                  for (const tag of tags) {
                                                      if (sheet.tagNames.indexOf(tag) < 0)
                                                      extra.push(tag);
                                                  }
                                                  if (extra.length > 0)
                                                  sheet.extraTags = sheet.extraTags.concat(extra);
                                                  tagChips.selected = tags.slice();
                                              }

        /// "Original" | "Subfolder" | "NoSubfolder", whatever the chips are labelled.
        function layoutValue(): string {
            const at = sheet._layoutOptions.indexOf(layoutChips.current);
            return at >= 0 ? sheet._layoutValues[at] : "Original";
        }

        /// `enter` / `shift+enter` and the two buttons. A duplicate never leaves as an add.
        function submit(stopped: bool): void {
        if (sheet._adding)
            return;
        // C25 K25: the red line says why; nothing is sent.
        if (sheet.v2OnlyRefused)
            return;
        sheet._submitWhenRead = null;
        // Ticks in In Downloads: they become the field's source, or a batch, as a click on a
        // row would make them, and this add goes on with them.
        if (sheet.showDownloads && downloadsList.ticked.length > 0) {
            const paths = downloadsList.takeTicked();
            if (paths.length > 1)
                sheet.addToBatch(paths, "file");
            else
                sheet.loadText(paths[0], "file");
        }
        if (sheet.batchMode) {
            if (sheet.batchRows.some(row => row.state === "reading")) {
                sheet._submitWhenRead = stopped;
                return;
            }
            if (sheet.batchCount === 0) {
                sheet.errorText = qsTr("nothing left to add: every torrent is left out");
                return;
            }
            if (Number.isNaN(sheet._limitKb(dlLimitField.text))
                    || Number.isNaN(sheet._limitKb(upLimitField.text))) {
                sheet.errorText = qsTr("a speed limit is not a number");
                return;
            }
            sheet.errorText = "";
            sheet._send(stopped);
            return;
        }
        if (!sheet.addable && sourceField.text.trim().length > 0) {
            sheet.errorText = sheet._parseError.length > 0
                    ? sheet._parseError : qsTr("not a magnet link, URL or .torrent file");
            return;
        }
        if (sheet.addable && sheet.addable.pending === true) {
            sheet._submitWhenRead = stopped;
            return;
        }
        if (sheet.addable && sheet.addable.valid !== true) {
            // A `.torrent` that could not be read or parsed: say why instead of doing nothing.
            sheet.errorText = sheet.addable.error || qsTr("not a magnet link, URL or .torrent file");
            return;
        }
        if (!sheet.addable)
        return;
        // #43: nothing ticked is still an add, stopped (the button already says so).
        if (sheet._nothingTicked)
            stopped = true;
        if (Number.isNaN(sheet._limitKb(dlLimitField.text))
                || Number.isNaN(sheet._limitKb(upLimitField.text))) {
            sheet.errorText = qsTr("a speed limit is not a number");
            return;
        }
        if (sheet._checkDuplicate())
            return;
            sheet.errorText = "";
            sheet._send(stopped);
        }

            /// D15: the add now, or held until the server answers (`add when back`).
            function _send(stopped: bool): void {
            if (sheet._adding)
                return;
            sheet.failure = {};
            if (sheet.serverDown) {
                sheet._held = {
                    "stopped": stopped
                };
                return;
            }
            sheet._held = null;
            sheet._adding = true;
            addingTimer.restart();
            sheet._ask = App.newAddAsk();
            const request = sheet.batchMode ? sheet.batchRequest(stopped) : sheet.request(stopped);
            request.ask = sheet._ask;
            sheet.addRequested(request);
        }

            /// The server answers again (or the app is on another one that does): a held add goes.
            function _releaseHeld(): void {
            if (!sheet.opened || sheet._held === null || sheet.serverDown)
                return;
            const held = sheet._held;
            sheet._held = null;
            sheet._send(held.stopped);
        }

            /// D14: the app moved to another server while the sheet is up. What was typed stays;
            /// the chips keep their names until the new server's lists are in.
            function _serverSwitched(): void {
            sheet._linksIn = []; // the other server's
            // The other server's refusal goes with it; the add this very switch cut off was only
            // just said (C70 SS8, #403).
            if (sheet.failure.kind !== "left")
                sheet.failure = {};
            sheet.movedText = "";
            const category = categoryChips.current;
            if (category.length > 0 && sheet.extraCategories.indexOf(category) < 0)
                sheet.extraCategories = sheet.extraCategories.concat([category]);
            const tags = tagChips.selected.filter(tag => sheet.extraTags.indexOf(tag) < 0);
            if (tags.length > 0)
                sheet.extraTags = sheet.extraTags.concat(tags);
            sheet._switchPending = true;
        }

            /// D14 (A2): the new server's first sync is in: read again what came from the server
            /// and say in one line what moved.
            function _afterSwitch(): void {
            sheet._switchPending = false;
            // AX6: the new server's library guesses again (C12).
            sheet._guessCategory();
            const parts = [];
            if (!sheet._savePathEdited) {
                sheet._applyCategorySavePath();
                parts.push(qsTr("save path back to its default"));
            } else {
                parts.push(qsTr("the save path you typed is checked again there"));
            }
            const names = App.categories.count > 0 ? App.categories.names() : [];
            const category = categoryChips.current;
            if (category.length > 0 && names.indexOf(category) < 0)
                parts.push(qsTr("%1 “%2” is new there and will be created").arg(Keymap.groupWords(sheet._can).catOne).arg(
                               category));
            for (const tag of tagChips.selected) {
                if (!App.tags.contains(tag))
                    parts.push(qsTr("%1 “%2” is new there and will be created")
                               .arg(Keymap.groupWords(sheet._can).one).arg(tag));
            }
            sheet.movedText = qsTr("Moved to %1: %2.").arg(App.serverName).arg(parts.join(", "));
            // The library check and the files match are the new server's now.
            sheet._matchToken = "";
            if (!sheet.batchMode && sheet._checkDuplicate())
                return;
            sheet._findMatches();
            sheet._lookUp();
            if (sheet.batchMode)
                sheet._askBatchMatches();
            sheet._releaseHeld();
        }

            /// A waiting `add` (`_submitWhenRead`) runs once nothing is being read any more.
            function _submitIfRead(): void {
            if (sheet._submitWhenRead === null)
            return;
            if (!sheet.opened) { // the read was a duplicate: Fig. 10 has it now
                sheet._submitWhenRead = null;
                return;
            }
            if (sheet.batchMode ? sheet.batchRows.some(row => row.state === "reading")
                                : sheet.addable !== null && sheet.addable.pending === true)
            return;
            sheet.submit(sheet._submitWhenRead);
        }

            /// #390: `ask` came from the add last sent from here.
            function isOwnAnswer(ask: int): bool {
                return ask > 0 && ask === sheet._ask;
            }

            /// `App.addFinished`: move to the next queued source, close, or stay open in red.
            function finish(ok: bool, message: string): void {
            sheet._adding = false;
            sheet._addingShown = false;
            addingTimer.stop();
            if (!ok) {
                // docs/33 N3: a refusal the API gave comes in ErrorWords' words; anything else
                // (nothing to add, a name already on disk) is the message itself.
                const failure = sheet.addFailure();
                if (failure.sentence !== undefined && failure.sentence === message) {
                    sheet.failure = failure;
                    sheet._linksIn = sheet._linksIn.concat(Array.from(failure.linksIn || []));
                    sheet.errorText = "";
                    return;
                }
                sheet.errorText = message.length > 0 ? message : qsTr(
                                                                     "the server refused this torrent");
                return;
            }
            sheet.failure = {};
            // C26 SR7: the result it came from says "added".
            if (sheet.searchFrom !== null)
                App.searchAdded(sheet.searchFrom.key);
            if (sheet.queue.length > 0) {
                const next = sheet.queue[0];
                sheet.queue = sheet.queue.slice(1);
                // The Name row (docs/11 D1) belongs to the torrent just added; category, tags,
                // path, limits and toggles stay on purpose, as one batch's settings.
                sheet._programmatic = true;
                renameField.text = "";
                sheet._programmatic = false;
                sheet.errorText = "";
                sheet.loadText(next, sheet.source);
                return;
            }
                sheet.dismiss();
            }

                /// `cancel` (or `esc` on it): drop what is queued and give the keyboard back.
                function dismiss(): void {
                                        sheet.queue = [];
                                        sheet.close();
                                    }

                /// Back to Fig. 5's empty state.
                function reset(): void {
                sheet._programmatic = true;
                sourceField.text = "";
                savePathField.text = "";
                upLimitField.text = "";
                dlLimitField.text = "";
                renameField.text = "";
                sheet._programmatic = false;
                sheet.addable = null;
                sheet.source = "";
                sheet.searchFrom = null;
                sheet.queue = [];
                sheet.batch = [];
                sheet._batchMatches = {};
                sheet._linksIn = [];
                downloadsList.ticked = [];
                sheet.errorText = "";
                sheet.failure = {};
                sheet.movedText = "";
                sheet._held = null;
                sheet._switchPending = false;
                sheet._duplicateUnknown = false;
                sheet.autoTMM = true;
                sheet.useTemp = true;
                sheet._useTempToken = "";
                sheet._savePathEdited = false;
                sheet._pendingToken = "";
                sheet._awaitingPick = false;
                sheet._submitWhenRead = null;
                sheet._adding = false;
                sheet._ask = 0;
                sheet._addingShown = false;
                sheet.extraCategories = [];
                sheet.extraTags = [];
                sheet.filesMatches = [];
                sheet.matchIndex = 0;
                sheet.savedThere = false;
                sheet._beforeSaveThere = null;
                sheet._beforeMadeHere = null;
                sheet._matchToken = "";
                categoryChips.current = "";
                categoryChips.cursorIndex = 0;
                sheet.guess = ({});
                sheet._categoryTouched = false;
                tagChips.selected = [];
                tagChips.cursorIndex = 0;
                layoutChips.current = sheet._layoutOptions[0];
                layoutChips.cursorIndex = 0;
                sequentialToggle.checked = false;
                skipCheckToggle.checked = false;
                firstLastToggle.checked = false;
                filesTree.cursorIndex = 0;
            }

                /// The library row a parse's infohash already occupies, or null.
                function _duplicateOf(addable) {
                    if (!addable || addable.valid !== true || addable.pending === true)
                        return null;
                    const duplicate = App.findDuplicate(addable.infoHashV1, addable.infoHashV2);
                    return duplicate && duplicate.hash ? duplicate : null;
                }

                /// docs/25 D1 a: a duplicate turns into Fig. 10 as soon as it is known, instead of
                /// a form to fill for nothing. The sheet moves on to the next queued source, or
                /// closes. True when it was one.
                function _checkDuplicate() {
                    const addable = sheet.addable;
                    const duplicate = sheet._duplicateOf(addable);
                    if (!duplicate) {
                        sheet._duplicateUnknown = App.globalState.syncing;
                        return false;
                    }
                    sheet._duplicateUnknown = false;
                    sheet.duplicateFound(duplicate, {
                                             "trackers": addable.trackers || [],
                                             "isPrivate": addable.isPrivate === true,
                                             // C27 CR9: the site's copy of a torrent made here.
                                             "madeHere": (addable.token || "").length > 0
                                                         && App.madeHereFor(addable.token).kind === "same"
                                         });
                    if (sheet.queue.length > 0) {
                        const next = sheet.queue[0];
                        sheet.queue = sheet.queue.slice(1);
                        sheet._programmatic = true;
                        renameField.text = "";
                        sheet._programmatic = false;
                        sheet.errorText = "";
                        sheet.loadText(next, sheet.source);
                    } else {
                        sheet.dismiss();
                    }
                    return true;
                }

                /// docs/25 §3: ask the library for this `.torrent`'s files, once per parse.
                function _findMatches() {
                    const addable = sheet.addable;
                    // A `.torrent`'s parse, or a magnet's files once its metadata is in (D9 a).
                    const token = addable && addable.valid === true && addable.pending !== true
                            ? (addable.token || "") : "";
                    if (token.length > 0 && sheet._matchToken === token)
                        return;
                    sheet._matchToken = token;
                    sheet.filesMatches = [];
                    sheet.matchIndex = 0;
                    if (sheet.savedThere)
                        sheet.undoSaveThere();
                    sheet._applyMadeHere(token.length > 0 ? App.madeHereFor(token) : ({}));
                    if (token.length > 0)
                        App.findFilesMatch(token);
                }

                /// #146 (C27 CR8): the site's copy of a torrent made here goes where its files are,
                /// in seed mode when the hash is the same, checked when it isn't.
                function _applyMadeHere(made) {
                    sheet._undoMadeHere();
                    sheet.madeHere = made;
                    const kind = made.kind ?? "";
                    if (kind !== "same" && kind !== "files")
                        return;
                    const layout = sheet._layoutOptions[Math.max(0, sheet._layoutValues.indexOf(made.layout))];
                    sheet._beforeMadeHere = {
                        "path": savePathField.text,
                        "autoTMM": sheet.autoTMM,
                        "edited": sheet._savePathEdited,
                        "layout": layoutChips.current,
                        "skipCheck": skipCheckToggle.checked,
                        "set": {
                            "path": made.savePath,
                            "layout": layout,
                            "skipCheck": made.check !== true
                        }
                    };
                    sheet._programmatic = true;
                    savePathField.text = made.savePath;
                    sheet._programmatic = false;
                    sheet.autoTMM = false;
                    sheet._savePathEdited = true;
                    layoutChips.current = layout;
                    skipCheckToggle.checked = made.check !== true;
                }

                /// #390: what it set was for that torrent alone: another source, or a batch, gets
                /// back what was there before. A value changed by hand since stays.
                function _undoMadeHere() {
                    const before = sheet._beforeMadeHere;
                    sheet._beforeMadeHere = null;
                    if (!before)
                        return;
                    if (savePathField.text === before.set.path) {
                        sheet._programmatic = true;
                        savePathField.text = before.path;
                        sheet._programmatic = false;
                        sheet.autoTMM = before.autoTMM;
                        sheet._savePathEdited = before.edited;
                        sheet._applyCategorySavePath();
                    }
                    if (layoutChips.current === before.set.layout)
                        layoutChips.current = before.layout;
                    if (skipCheckToggle.checked === before.set.skipCheck)
                        skipCheckToggle.checked = before.skipCheck;
                }

                /// `save there` (X2): Save to and the layout put the files where the match's are,
                /// automatic management off as a typed path turns it; a category picked later
                /// leaves Save to alone. Hash checking stays as it is (D5 a).
                function saveThere(index) {
                    const match = sheet.filesMatches[index];
                    if (!match)
                        return;
                    if (!sheet.savedThere)
                        sheet._beforeSaveThere = {
                            "path": savePathField.text,
                            "autoTMM": sheet.autoTMM,
                            "edited": sheet._savePathEdited,
                            "layout": layoutChips.current
                        };
                    sheet._programmatic = true;
                    savePathField.text = match.savePath;
                    sheet._programmatic = false;
                    sheet.autoTMM = false;
                    sheet._savePathEdited = true;
                    layoutChips.current = sheet._layoutOptions[Math.max(0, sheet._layoutValues.indexOf(match.layout))];
                    sheet.matchIndex = index;
                    sheet.savedThere = true;
                }

                /// `alt+s` from a field or the sheet. True when it was taken.
                function _onShortcut(key, modifiers) {
                    if (key === Qt.Key_S && (modifiers & Qt.AltModifier)
                            && sheet.filesMatches.length > 0 && !sheet.savedThere) {
                        sheet.saveThere(sheet.matchIndex);
                        return true;
                    }
                    return false;
                }

                /// `undo` (X2): Save to, its management and the layout as they were.
                function undoSaveThere() {
                    const before = sheet._beforeSaveThere;
                    sheet.savedThere = false;
                    sheet._beforeSaveThere = null;
                    if (!before)
                        return;
                    sheet._programmatic = true;
                    savePathField.text = before.path;
                    sheet._programmatic = false;
                    sheet.autoTMM = before.autoTMM;
                    sheet._savePathEdited = before.edited;
                    layoutChips.current = before.layout;
                }

                /// Keep the picker on the parse in the field: load a `.torrent`'s files once it
                /// is read (one file too: C47 I1's one-row list), empty it for anything else.
                function _syncFiles(): void {
                const addable = sheet.addable;
                const token = addable && addable.valid === true
                && (addable.fileCount || 0) > 0 ? (addable.token || "") : "";
                if (token === sheet._filesToken)
                return;
                sheet._filesToken = token;
                App.loadAddFiles(token, sheet.addFiles);
                filesTree.cursorIndex = 0;
            }

                /// docs/29 D1: the magnet or link on show is looked up (once: App keys it by hash),
                /// unless it is a duplicate, which Fig. 10 takes before any lookup; anything else
                /// lets the lookup go (D6 a: qBittorrent goes on by itself). #241: typed one
                /// character at a time, it waits for the field to settle (`lookUpTimer`).
                function _lookUp(): void {
                    sheet._askLookup(sheet._typing);
                }

                function _askLookup(wait: bool): void {
                    lookUpTimer.stop();
                    if (!sheet.opened)
                        return;
                    const addable = sheet.addable;
                    if (sheet.batchMode || !addable || addable.valid !== true || addable.pending === true
                            || (addable.kind !== "magnet" && addable.kind !== "url") || sheet._duplicateOf(addable)) {
                        sheet._stopLookUp();
                        return;
                    }
                    if (wait) {
                        lookUpTimer.restart();
                        return;
                    }
                    if (!addable.token)
                        sheet._lookedUp = addable;
                    App.lookUpMetadata(addable);
                }

                /// Lets go of this sheet's own lookup; the other sheet's goes on.
                function _stopLookUp(): void {
                    if (sheet._lookedUp)
                        App.stopMetadataLookup(sheet._lookedUp);
                    sheet._lookedUp = null;
                }

                /// The category's own save path, so `Save to` follows the chips until it is typed into.
                function _applyCategorySavePath(): void {
                                                       if (sheet._savePathEdited)
                                                       return;
                                                       sheet._programmatic = true;
                                                       // K27: a Deluge label's folder is where
                                                       // it moves torrents when done, not where
                                                       // they download: Save to stays default.
                                                       savePathField.text
                                                       = categoryChips.current.length > 0
                                                       && sheet._can.categoriesAreLabels !== true
                                                       ? App.categories.savePathOf(
                                                             categoryChips.current) : "";
                                                       sheet._programmatic = false;
                                                   }

                actions: sheet._nothingTicked ? [
                                                    {
                                                        "text": qsTr("cancel"),
                                                        "cancel": true
                                                    },
                                                    {
                                                        "text": sheet._addStoppedText,
                                                        "primary": true,
                                                        "disabled": sheet.v2OnlyRefused
                                                    }
                                                ] : [
                                                    {
                                                        "text": qsTr("cancel"),
                                                        "cancel": true
                                                    },
                                                    {
                                                        "text": sheet._addStoppedText,
                                                        "secondary": true,
                                                        "disabled": sheet.v2OnlyRefused
                                                    },
                                                    {
                                                        "text": sheet._addText,
                                                        "primary": true,
                                                        "disabled": sheet.v2OnlyRefused
                                                    }
                                                ]
                // docs/33 D13, D20: the server is named in the head with two servers, nowhere
                // with one; the foot's "server: NAME" is gone.
                glyph: Glyphs.add
                headBand: noticeBand
                titleTrailer: sheet.multiServer ? serverChip : null
                // Manual box M5: a stray click or `esc` must not lose a half-filled add.
                guarded: true
                // C47 I1: about 1120 px for two columns, spec v2's 600 for one.
                sheetWidth: sheet.wide ? Theme.space(1120) : Theme.space(600)
                subtitle: {
                    if (sheet.batchMode) {
                        const parts = [];
                        if (sheet._batchBytes > 0)
                            parts.push(App.sizeText(sheet._batchBytes));
                        if (sheet._batchUnsized > 0)
                            parts.push(qsTr("%n without a size yet", "", sheet._batchUnsized));
                        const out = sheet.batchRows.length - sheet.batchCount;
                        if (out > 0)
                            parts.push(qsTr("%1 left out").arg(out));
                        return parts.join(" · ");
                    }
                    if (!sheet.addable)
                        return qsTr("paste a magnet link, a URL or pick a file");
                    if (sheet.addable.pending === true)
                        return qsTr("reading %1…").arg(sheet.addable.name);
                    const parts = [sheet.addable.name];
                    if (sheet.addable.sizeText.length > 0)
                        parts.push(sheet.addable.sizeText);
                    if (sheet.sourceText.length > 0)
                        parts.push(sheet.sourceText);
                    return parts.join(" · ");
                }
                title: sheet.multiServer ? (sheet.batchMode ? qsTr("Add %n torrents to", "", sheet.batchCount)
                                                            : qsTr("Add torrent to"))
                                         : sheet.batchMode ? qsTr("Add %n torrents", "", sheet.batchCount) : qsTr("Add torrent")
                titleId: "add"

                // AX11: no guess in a batch; one made for the first source is taken back.
                onBatchModeChanged: sheet._guessCategory()
                onAddableChanged: {
                    sheet._syncFiles();
                    // C47 I9: the switch is per torrent; a magnet's list arriving is the same one.
                    const parsed = sheet.addable;
                    const useTempToken = parsed ? (parsed.infoHashV1 || parsed.infoHashV2 || parsed.token
                                                   || parsed.value || "") : "";
                    if (useTempToken !== sheet._useTempToken) {
                        sheet._useTempToken = useTempToken;
                        sheet.useTemp = true;
                    }
                    sheet._guessCategory();
                    // Typed text is checked on `add` instead (`submit`).
                    if (sheet.opened && !sheet._typing && sheet._checkDuplicate())
                        return;
                    sheet._findMatches();
                    sheet._lookUp();
                }
                // docs/25 §3: `alt+s` is `save there` while a files match is offered. A field
                // would type the "s", so the fields hand it on (`_fieldShortcuts`); anything
                // else lets it reach the sheet.
                keyHandler: event => {
                    if (sheet._onShortcut(event.key, event.modifiers)) {
                        event.accepted = true;
                    } else if (event.key === Qt.Key_S && (event.modifiers & Qt.ControlModifier)
                               && sheet.multiServer) {
                        // docs/33 D14: the server palette over the sheet.
                        sheet.serverPaletteRequested();
                        event.accepted = true;
                    }
                }
                // Each opening looks at Downloads again: the browser may have saved one since.
                onOpenedChanged: {
                    if (sheet.opened) {
                        sheet._serverId = App.serverId;
                        App.scanDownloads();
                        sheet._lookUp();
                    } else {
                        // D6 a: closing leaves a lookup that has not answered running on the
                        // server (F4 says so); only the polling stops.
                        lookUpTimer.stop();
                        sheet._stopLookUp();
                        noteTimer.stop();
                        sheet.note = "";
                    }
                }
                onRejected: sheet.dismiss()
                onActionTriggered: text => {
                    if (text === sheet._addText)
                        sheet.submit(false);
                    else if (text === sheet._addStoppedText)
                        sheet.submit(true);
                }

                // #241 (docs/DECISIONS.md C5 D1): a magnet typed key by key is valid from its
                // hash on, before its `&tr=` is typed; qBittorrent keeps the trackers of the
                // first ask for a hash and the API can't end a lookup (D6), so a lookup asked
                // that early never finds its peers. The ask waits until the typing stops.
                Timer {
                    id: lookUpTimer

                    interval: 1000
                    onTriggered: sheet._askLookup(false)
                }

                // `flashNote`'s five seconds.
                Timer {
                    id: noteTimer

                    interval: 5000
                    onTriggered: sheet.note = ""
                }

                // #124: the add has been out this long: the button says it is still going.
                Timer {
                    id: addingTimer

                    interval: 400
                    onTriggered: sheet._addingShown = sheet._adding
                }

                Connections {
                    function onAddFinished(ok: bool, message: string, hash: string, ask: int): void {
                    if (!sheet.isOwnAnswer(ask))
                        return;
                    if (sheet.opened) {
                        sheet.finish(ok, message);
                    } else {
                        // Cancelled while it was out: MainView says how it went, in the footer.
                        sheet._adding = false;
                        sheet._addingShown = false;
                    }
                }

                    // docs/25 §3: the files match for the `.torrent` in the field.
                    function onFilesMatchFound(token: string, matches: var): void {
                    if (sheet._batchMatches[token] !== undefined) {
                        const found = Object.assign({}, sheet._batchMatches);
                        found[token] = matches;
                        sheet._batchMatches = found;
                        return;
                    }
                    if (!sheet.addable || sheet.addable.token !== token)
                    return;
                    sheet.filesMatches = matches;
                    sheet.matchIndex = 0;
                }

                    // docs/29 F2: the magnet's (or link's) metadata is in. The keyboard stays where
                    // it is; the tree, the size and the files match follow from the new map.
                    function onMetadataFetched(result: var): void {
                    if (!sheet.opened || sheet.batchMode || !sheet.addable || sheet.addable.value !== result.value)
                    return;
                    sheet.addable = result;
                }

                    // The second half of a `.torrent` parse, and the whole answer of the file picker.
                    function onAddableParsed(result: var): void {
                    if (!sheet.opened)
                    return;
                    // #40: a batch `.torrent` read: its row gets its name, size and hashes.
                    const at = result.token.length > 0
                             ? sheet.batch.findIndex(entry => entry.map.token === result.token) : -1;
                    if (at >= 0) {
                        const next = sheet.batch.slice();
                        next[at] = {
                            "text": next[at].text,
                            "map": result
                        };
                        sheet.batch = next;
                        sheet._askBatchMatches();
                        sheet._submitIfRead();
                        return;
                    }
                    if (sheet._awaitingPick) {
                        sheet._awaitingPick = false;
                        sheet.loadText(result.value, "file");
                        return;
                    }
                        if (result.token.length > 0 && result.token === sheet._pendingToken) {
                            sheet.addable = result;
                            // Unless the duplicate check moved the sheet on to a queued source.
                            if (sheet.addable && sheet.addable.token === result.token)
                            sheet._submitIfRead();
                        }
                    }

                        target: App
                    }

                    // C47 I1, I2 (board 64 §3): the body in two columns. The form keeps today's
                    // rows and order on the left; in two columns the Files section moves to the
                    // right (`filesSection.parent`), the torrent's files at the window's full
                    // height and About under them. In one column it stays the form's last row.
                    // Head and foot are unchanged (C24 H7, amended by C47).
                    RowLayout {
                        id: columns

                        Layout.fillWidth: true
                        objectName: "addColumns"
                        spacing: Theme.space(16)

                    ColumnLayout {
                        id: formColumn

                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: !sheet.wide
                        Layout.preferredWidth: sheet.wide ? sheet.formColumnWidth : -1
                        Layout.maximumWidth: sheet.wide ? sheet.formColumnWidth : Number.POSITIVE_INFINITY
                        objectName: "addFormColumn"
                        spacing: Theme.sheetRowGap

                    // #147: a bare info hash names no tracker, so only DHT can find its peers.
                    Banner {
                        Layout.fillWidth: true
                        kind: "warning"
                        objectName: "addNoDhtLine"
                        text: qsTr("DHT is off on %1, and an info hash names no tracker: it may never find anyone.").arg(
                                  App.serverName)
                        visible: sheet.bareHashWithoutDht && !sheet.v2OnlyRefused
                    }

                    // C25 K25 (board 47 §G, #147): a v2-only hash on an engine that finds
                    // torrents by their v1 hash: a red line, the add off.
                    ColumnLayout {
                        Layout.fillWidth: true
                        objectName: "addV2OnlyBlock"
                        spacing: Theme.space(2)
                        visible: sheet.v2OnlyRefused

                        Banner {
                            Layout.fillWidth: true
                            kind: "error"
                            objectName: "addV2OnlyLine"
                            text: sheet.v2OnlyHeadline
                        }

                        Label {
                            Accessible.name: text
                            Accessible.role: Accessible.StaticText
                            Layout.fillWidth: true
                            dim: true
                            objectName: "addV2OnlyWhy"
                            size: "caption"
                            text: sheet.v2OnlyLine
                            wrapMode: Text.Wrap
                        }
                    }

                    // docs/33 D14 (A2): what a switch from the sheet moved, in one yellow line.
                    Banner {
                        Layout.fillWidth: true
                        kind: "warning"
                        objectName: "addMovedLine"
                        text: sheet.movedText
                        visible: sheet.movedText.length > 0
                    }

                    // D14, D15: the switch, the server's state and a held add.
                    Connections {
                        function onServerChanged(): void {
                            if (!sheet.opened || App.serverId === sheet._serverId)
                                return;
                            sheet._serverId = App.serverId;
                            sheet._serverSwitched();
                        }

                        target: App
                    }

                    Connections {
                        function onLastSyncTimeChanged(): void {
                            if (!sheet.opened)
                                return;
                            if (sheet._switchPending)
                                sheet._afterSwitch();
                            else
                                sheet._releaseHeld();
                        }

                        // D1 a: the library is in now; a source loaded before it was is
                        // checked again, so a duplicate still turns into Fig. 10 up front.
                        function onSyncingChanged(): void {
                            if (!sheet.opened || App.globalState.syncing || !sheet._duplicateUnknown)
                                return;
                            sheet._duplicateUnknown = false;
                            if (!sheet.batchMode && !sheet._typing)
                                sheet._checkDuplicate();
                        }

                        target: App.globalState
                    }

                    // docs/35 N7: the sheet's notice, under its head, edge to edge.
                    Component {
                        id: noticeBand

                        Notice {
                            readonly property var problem: App.serverProblem(App.globalState.lastError,
                                                                             App.globalState.retryInSeconds,
                                                                             App.globalState.silentSeconds)
                            readonly property bool failed: sheet.failure.headline !== undefined

                            actions: sheet.multiServer && (failed || sheet.serverDown) ? [
                                                                                            {
                                                                                                "label": qsTr("switch server"),
                                                                                                "key": "switch"
                                                                                            }] : []
                            animated: !App.reducedMotion
                            body: failed ? (sheet.failure.line || "")
                                         : sheet.serverDown ? (sheet._held !== null ? qsTr("The torrent is held: it goes as soon as %1 answers.").arg(App.serverName)
                                                                                    : qsTr("“add when back” holds the torrent until it answers."))
                                                            : ""
                            bodyTail: !failed && sheet.serverDown ? (problem.retry || "") : ""
                            bodyTailChars: problem.retryChars || 0
                            details: failed ? (sheet.failure.details || "") : sheet.serverDown ? (problem.details || "") : ""
                            edge: "both"
                            // N3: nothing has failed yet while it is down (yellow); a refused add is red.
                            // docs/44 D11: while down, the server's own colour: red when nothing is there.
                            kind: failed || sheet.errorText.length > 0 || (sheet.serverDown && problem.kind === "unreachable")
                                  ? "error" : "warning"
                            objectName: "addNotice"
                            shown: sheet.opened && (failed || sheet.serverDown || sheet.errorText.length > 0)
                            title: failed ? sheet.failure.headline
                                          : sheet.errorText.length > 0 ? sheet.errorText
                                                                       : problem.kind === "unreachable" ? qsTr("%1 is unreachable").arg(App.serverName)
                                                                                                         : qsTr("%1 isn't answering").arg(App.serverName)

                            onActionTriggered: key => {
                                if (key === "switch")
                                    sheet.serverPaletteRequested();
                            }
                            onCopyRequested: text => App.copyToClipboard(text)
                        }
                    }

                    // docs/33 D13 (A1): the server the torrent goes to, a chip after the title.
                    Component {
                        id: serverChip

                        Rectangle {
                            id: serverChipBox

                            /// docs/DECISIONS.md C30 F1: the chip's words on its hover fill.
                            readonly property Ink ink: Ink {
                                ground: chipMouse.containsMouse ? Theme.on.hover : Theme.on.window
                            }

                            // #77: a "switch server" button, as the hero's server line; the
                            // server is its description. Its press is the click.
                            Accessible.description: App.serverName
                            Accessible.name: qsTr("switch server")
                            Accessible.role: Accessible.Button
                            Accessible.onPressAction: if (serverChipBox.enabled)
                                                          sheet.serverPaletteRequested()
                            border.color: chipMouse.containsMouse ? Theme.fill(Theme.borderHover) : Theme.fill(Theme.borderIdle)
                            border.width: Theme.hairWidth
                            color: chipMouse.containsMouse ? serverChipBox.ink.fill : "transparent"
                            implicitHeight: chipRow.implicitHeight + Theme.space(4)
                            implicitWidth: chipRow.implicitWidth + Theme.space(12)
                            objectName: "addServerChip"
                            radius: Theme.cornerRadius

                            Row {
                                id: chipRow

                                anchors.centerIn: parent
                                spacing: Theme.space(6)

                                // The skin's lamp (Console's square, board 46 `.dot`).
                                Lamp {
                                    anchors.verticalCenter: parent.verticalCenter
                                    // docs/35 N3, docs/44 D11: yellow while it isn't answering, red when nothing
                                    // is there or it needs you.
                                    color: !sheet.serverDown ? serverChipBox.ink.green
                                           : App.serverWaiting ? serverChipBox.ink.yellow
                                                               : serverChipBox.ink.red
                                    size: Theme.space(7)
                                }

                                Label {
                                    bright: true
                                    font.weight: Font.DemiBold
                                    ink: serverChipBox.ink
                                    objectName: "addServerName"
                                    text: App.serverName
                                }

                                Label {
                                    dim: true
                                    ink: serverChipBox.ink
                                    size: "caption"
                                    text: Glyphs.chevronDown
                                }
                            }

                            MouseArea {
                                id: chipMouse

                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                hoverEnabled: true

                                onClicked: sheet.serverPaletteRequested()
                            }
                        }
                    }

                    // `.row` — Magnet, URL or file; in a batch (#40), the list over a field for more
                    FormRow {
                        Layout.fillWidth: true
                        label: sheet.batchMode ? "" : qsTr("Magnet, URL or file")

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space(10)
                            visible: sheet.batchMode

                            Label {
                                Accessible.name: text
                                Accessible.role: Accessible.StaticText
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                objectName: "batchHead"
                                text: qsTr("Torrents · %1").arg(sheet.batchRows.length)
                                tracked: true
                            }

                            // docs/27 D9: back to the queue.
                            Label {
                                id: oneByOneLink

                                // #77: a link back to the queue; its press is the click.
                                Accessible.name: oneByOneLink.text
                                Accessible.role: Accessible.Link
                                Accessible.onPressAction: if (oneByOneLink.enabled)
                                                              sheet.oneByOne()
                                color: oneByOneMouse.containsMouse ? Theme.accent : Theme.foreground
                                objectName: "batchOneByOne"
                                size: "caption"
                                text: qsTr("one by one")

                                MouseArea {
                                    id: oneByOneMouse

                                    anchors.fill: parent
                                    anchors.margins: -Theme.space(4)
                                    cursorShape: Qt.PointingHandCursor
                                    hoverEnabled: true

                                    onClicked: sheet.oneByOne()
                                }
                            }
                        }

                        AddBatchList {
                            id: batchList

                            Layout.fillWidth: true
                            Layout.preferredHeight: implicitHeight
                            rows: sheet.batchRows
                            visible: sheet.batchMode

                            onRemoveRequested: index => sheet.removeFromBatch(index)
                        }

                        // docs/27 D10: a batch saves everything to one place.
                        Banner {
                            Layout.fillWidth: true
                            kind: "warning"
                            objectName: "batchMatchLine"
                            text: sheet.batchMatch
                                  ? qsTr("Files for %1 are already on disk in %2. A batch saves everything to one place: to add it on top of those files, use one by one.").arg(
                                        sheet.batchMatch.name).arg(sheet.batchMatch.savePath)
                                  : ""
                            visible: sheet.batchMode && sheet.batchMatch !== null
                        }

                        Field {
                            id: sourceField

                            Layout.fillWidth: true
                            placeholder: sheet.batchMode ? qsTr("paste more magnets or URLs, one per line")
                                                         : qsTr("magnet:?xt=urn:btih:…")
                            shortcuts: sheet._fieldShortcuts
                            // Manual box M6: a button to click, not only a key to know.
                            trailing: qsTr("browse")
                            trailingClickable: true
                            trailingKey: "ctrl+o"
                            // C24 H10: keys on demand; the `?` sheet and a screen reader have it.
                            trailingKeyShown: false

                            onAccepted: {
                                // In a batch the field is for more: `enter` with text adds it
                                // to the list, `enter` on an empty one adds the batch.
                                if (sheet.batchMode && sourceField.text.trim().length > 0) {
                                    const more = App.splitAddables(sourceField.text);
                                    if (more.length > 0)
                                        sheet.addToBatch(more, "");
                                    else
                                        sheet.errorText = qsTr("not a magnet link, URL or .torrent file");
                                    return;
                                }
                                sheet.triggerPrimary();
                            }
                            onShortcutPressed: (key, modifiers) => sheet._onShortcut(key, modifiers)
                            onTrailingClicked: sheet.browse()
                            onTextChanged: {
                                // More than one character at once is a paste; one at a time is
                                // typing, which must not turn into Fig. 10 halfway through a
                                // hash (docs/25 D1 a applies to what arrives whole).
                                const grew = sourceField.text.length - sheet._typedLength;
                                sheet._typedLength = sourceField.text.length;
                                if (sheet._programmatic)
                                    return;
                                // #40: a paste of several, or anything pasted into a batch,
                                // joins the batch.
                                if (grew > 1) {
                                    const many = App.splitAddables(sourceField.text);
                                    if (many.length > 1 || (sheet.batchMode && many.length > 0)) {
                                        sheet.addToBatch(many, "");
                                        return;
                                    }
                                }
                                if (sheet.batchMode)
                                    return;
                                sheet.source = "";
                                sheet.errorText = "";
                                sheet._typing = grew <= 1;
                                sheet.parseField();
                            }
                            // `ctrl+o` has to be taken inside the field: a TextInput with the caret swallows
                            // it before the sheet's own handler ever runs.
                            Keys.onPressed: event => {
                                if (event.key === Qt.Key_O && (event.modifiers
                                                               & Qt.ControlModifier)) {
                                    sheet.browse();
                                    event.accepted = true;
                                }
                            }
                        }
                    }

                    // #146 (C27 CR8, CR9): a torrent made here, or the site's copy of one.
                    AddMadeLine {
                        id: madeLine

                        Layout.fillWidth: true
                        engineName: App.serverEngineName || "qBittorrent"
                        made: sheet.madeHere
                    }

                    // docs/25 §3 (#27): these files are already on disk under another torrent.
                    AddMatchLine {
                        id: matchLine

                        Layout.fillWidth: true
                        // The made-here line already says where the files are (C27 CR8).
                        visible: matchLine.matches.length > 0 && madeLine.kind !== "same" && madeLine.kind !== "files"
                        engineName: App.serverEngineName || "qBittorrent"
                        index: sheet.matchIndex
                        matches: sheet.filesMatches
                        saved: sheet.savedThere

                        onIndexChanged: sheet.matchIndex = matchLine.index
                        onSaveRequested: index => sheet.saveThere(index)
                        onUndoRequested: sheet.undoSaveThere()
                    }

                    // In Downloads (manual box M7): the newest `.torrent` files there, while the
                    // field above is still empty. A row fills the field as the file chooser does.
                    ColumnLayout {
                        id: downloadsSection

                        Layout.fillWidth: true
                        spacing: Theme.space(4)
                        visible: sheet.showDownloads

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space(10)

                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: qsTr("In Downloads")
                                tracked: true
                            }

                            // #40 (docs/27 B3): what `enter` does with ticks.
                            Label {
                                Accessible.name: text
                                Accessible.role: Accessible.StaticText
                                dim: true
                                objectName: "downloadsTicked"
                                size: "caption"
                                text: sheet.tickedText(downloadsList.ticked.length, sheet._tickedInLibrary)
                                visible: downloadsList.ticked.length > 0
                            }
                        }

                        AddDownloadsList {
                            id: downloadsList

                            Layout.fillWidth: true
                            Layout.preferredHeight: implicitHeight
                            torrents: App.downloadsTorrents

                            onChosen: path => sheet.useDownload(path)
                            onChosenMany: paths => {
                                sheet.addToBatch(paths, "file");
                                sheet.focusFirst();
                            }
                        }
                    }

                    // C24 H16 (#145): the empty state offers search; words no add takes are
                    // offered to the plugins instead (C26 SR14's "search plugins for ‘…’").
                    RowLayout {
                        id: addSearchRow

                        Layout.fillWidth: true
                        objectName: "addSearchRow"
                        spacing: Theme.space(10)
                        visible: App.searchOffered && !sheet.batchMode && sheet.searchFrom === null
                                 && (sourceField.text.trim().length === 0
                                     || (sheet.addable === null && sheet._typing))

                        // #198: long words are elided in the middle, inside their quotes, so the
                        // button ends at the panel's edge: what is left of the row after the hint,
                        // the button's padding and the words around the quote.
                        TextMetrics {
                            id: searchPrefix

                            font: addSearchWords.font
                            text: qsTr("search plugins for “%1”").arg("")
                        }

                        TextMetrics {
                            id: addSearchWords

                            elide: Text.ElideMiddle
                            elideWidth: addSearchRow.width <= 0 ? 100000
                                                                : Math.max(0, addSearchRow.width - searchHint.implicitWidth
                                                                           - addSearchRow.spacing - 2 * addSearchButton.sidePadding
                                                                           - searchPrefix.advanceWidth - Theme.space(2))
                            font.capitalization: Theme.controlUpper ? Font.AllUppercase : Font.MixedCase
                            font.family: Theme.labelFamily
                            font.letterSpacing: addSearchButton.fontSize * Theme.controlTrack
                            font.pixelSize: addSearchButton.fontSize
                            font.weight: Theme.controlWeight
                            text: sourceField.text.trim()
                        }

                        Label {
                            id: searchHint

                            dim: true
                            size: "small"
                            text: sourceField.text.trim().length === 0 ? qsTr("Not a link yet?")
                                                                      : qsTr("Not a magnet, a link or a file.")
                        }

                        Button {
                            id: addSearchButton

                            objectName: "addSearchButton"
                            text: sourceField.text.trim().length === 0 ? qsTr("search your plugins…")
                                                                      : qsTr("search plugins for “%1”").arg(addSearchWords.elidedText)
                            tooltip: qsTr("search · ctrl+f")

                            onClicked: {
                                const words = sourceField.text.trim();
                                sheet.dismiss();
                                sheet.searchRequested(words);
                            }
                        }

                        Item {
                            Layout.fillWidth: true
                        }
                    }

                    // `.row` — Name (docs/11 D1): the torrent's name on the server. Empty keeps the
                    // metainfo's own, which the placeholder shows.
                    FormRow {
                        Layout.fillWidth: true
                        label: qsTr("Name")
                        visible: !sheet.batchMode && sheet._can.addOptions !== false

                        Field {
                            id: renameField

                            Layout.fillWidth: true
                            placeholder: sheet.addable && sheet.addable.name.length > 0
                                         ? sheet.addable.name : qsTr("the torrent's own name")
                            shortcuts: sheet._fieldShortcuts

                            onAccepted: sheet.triggerPrimary()
                            onShortcutPressed: (key, modifiers) => sheet._onShortcut(key, modifiers)
                        }
                    }

                    // `.cols` — Category | Tags
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space(10)

                        FormRow {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            // C25 K13: "Label" on Deluge.
                            label: {
                                const one = Keymap.groupWords(sheet._can).catOne;
                                return one.charAt(0).toUpperCase() + one.slice(1);
                            }
                            visible: sheet._can.categories !== false

                            ChipSelect {
                                id: categoryChips

                                Layout.fillWidth: true
                                more: true
                                options: sheet.categoryNames

                                onChanged: {
                                    // AX7: a pick of the person's own takes the guess away.
                                    sheet._categoryTouched = true;
                                    sheet.guess = ({});
                                    sheet._applyCategorySavePath();
                                }
                                onMoreRequested: sheet.categoryPaletteRequested()
                            }
                        }

                        FormRow {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            // C25 K13: "Labels" on Transmission.
                            label: {
                                const many = Keymap.groupWords(sheet._can).many;
                                return many.charAt(0).toUpperCase() + many.slice(1);
                            }
                            visible: sheet._can.tags !== false

                            ChipSelect {
                                id: tagChips

                                Layout.fillWidth: true
                                more: true
                                multiple: true
                                options: sheet.tagNames

                                onMoreRequested: sheet.tagPaletteRequested()
                            }
                        }
                    }

                    // DECISIONS C57 AX7: why a category is picked, and `clear`.
                    AddGuessLine {
                        id: guessLine

                        Layout.fillWidth: true
                        guess: sheet.guess

                        onClearRequested: sheet.clearGuess()
                    }

                    // `.row` — Save to
                    FormRow {
                        Layout.fillWidth: true
                        label: qsTr("Save to")

                        Field {
                            id: savePathField

                            Layout.fillWidth: true
                            placeholder: sheet.multiServer ? qsTr("%1's default").arg(App.serverName)
                                                           : qsTr("the server's default")
                            shortcuts: sheet._fieldShortcuts
                            // #41: where the path came from, then the button.
                            trailing: sheet.savedThere ? qsTr("from the files match · browse")
                                      : sheet.autoTMM && savePathField.text.length > 0 ? qsTr(
                                                                                           "from category · browse") :
                                                                                       qsTr("browse")
                            trailingClickable: true

                            onAccepted: sheet.triggerPrimary()
                            onShortcutPressed: (key, modifiers) => sheet._onShortcut(key, modifiers)
                            onTrailingClicked: sheet.browseSavePath()
                            onTextChanged: {
                                if (sheet._savePick.path !== undefined && sheet._savePick.path !== savePathField.text)
                                    sheet._savePick = ({});
                                if (sheet._programmatic)
                                    return;
                                // Typing a path of your own is what turns automatic torrent management off.
                                sheet._savePathEdited = true;
                                sheet.autoTMM = false;
                                // … and a path of your own is no longer the files match's.
                                sheet.savedThere = false;
                            }
                        }

                        BrowsedPathLine {
                            id: saveBrowsedLine

                            engineName: App.serverEngineName || "qBittorrent"
                            pick: sheet._savePick
                            serverName: App.serverName
                        }

                        // docs/25 §4 (#29): what the add needs and the room where it goes.
                        // DECISIONS C17 D8–D9 (#120): the save disk's driver, where it
                        // makes every ticked file take its full size at once.
                        AddDriverLine {
                            Layout.fillWidth: true
                            files: sheet.addFiles
                            neededBytes: sheet.neededBytes
                            perFile: !sheet.batchMode
                            savePath: savePathField.text
                            serverDown: sheet.serverDown
                        }

                        // DECISIONS C47 I8–I12: with a temp folder, two stages and the switch.
                        AddRoomLines {
                            id: roomLines

                            Layout.fillWidth: true
                            autoTMM: sheet.autoTMM
                            batch: sheet.batchMode
                            category: categoryChips.current
                            neededBytes: sheet.neededBytes
                            savePath: savePathField.text
                            totalBytes: sheet.batchMode ? sheet.neededBytes
                                                        : sheet.addable && sheet.addable.totalSize !== undefined
                                                          ? sheet.addable.totalSize : -1
                            alreadyThere: sheet.savedThere
                            serverDown: sheet.serverDown
                            useTemp: sheet.useTemp
                            visible: sheet.batchMode ? sheet.batchCount > 0
                                                     : sheet.addable !== null && sheet.addable.valid === true

                            onUseTempRequested: on => sheet.useTemp = on
                        }
                    }

                    // `.cols` — Layout | Upload limit
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space(10)

                        FormRow {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            label: qsTr("Layout")
                            // C25 K27: Deluge takes the add's other options, not this one.
                            visible: sheet._can.addOptions !== false && sheet._can.addContentLayout !== false

                            ChipSelect {
                                id: layoutChips

                                Layout.fillWidth: true
                                current: sheet._layoutOptions[0]
                                options: sheet._layoutOptions
                            }
                        }

                        // The right half holds both limits (docs/11 D1 adds the download one).
                        // Near the 560 px floor the captions would elide, so they go to arrows.
                        RowLayout {
                            id: limitsRow

                            readonly property bool narrow: limitsRow.width < Theme.space(250)

                            Layout.alignment: Qt.AlignTop
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            spacing: Theme.space(10)

                            FormRow {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                label: limitsRow.narrow ? qsTr("↓ limit") : qsTr(
                                                              "Download limit")
                                spokenCaption: false // the field says it (#78)

                                Field {
                                    id: dlLimitField

                                    Layout.fillWidth: true
                                    // #78: named in words; `∞` (and a narrow row's ↓) is no name.
                                    accessibleName: qsTr("Download limit")
                                    implicitWidth: Theme.space(80)
                                    numeric: true
                                    placeholder: qsTr("∞")
                                    shortcuts: sheet._fieldShortcuts
                                    trailing: qsTr("KB/s")

                                    onAccepted: sheet.triggerPrimary()
                                    onShortcutPressed: (key, modifiers) => sheet._onShortcut(key, modifiers)
                                }
                            }

                            FormRow {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                label: limitsRow.narrow ? qsTr("↑ limit") : qsTr(
                                                              "Upload limit")
                                spokenCaption: false // the field says it (#78)

                                Field {
                                    id: upLimitField

                                    Layout.fillWidth: true
                                    // #78: named in words; `∞` (and a narrow row's ↑) is no name.
                                    accessibleName: qsTr("Upload limit")
                                    implicitWidth: Theme.space(80)
                                    numeric: true
                                    placeholder: qsTr("∞")
                                    shortcuts: sheet._fieldShortcuts
                                    trailing: qsTr("KB/s")

                                    onAccepted: sheet.triggerPrimary()
                                    onShortcutPressed: (key, modifiers) => sheet._onShortcut(key, modifiers)
                                }
                            }
                        }
                    }

                    // `.cols` — the toggles, two to a line
                    GridLayout {
                        Layout.fillWidth: true
                        columnSpacing: Theme.space(10)
                        // One to a line once the longest label no longer fits half the width.
                        columns: 2 * Math.max(sequentialToggle.implicitWidth,
                                              firstLastToggle.implicitWidth,
                                              skipCheckToggle.implicitWidth) + columnSpacing
                                 <= width ? 2 : 1
                        rowSpacing: Theme.space(10)

                        // A Kit `Toggle` sizes itself to its label, so each half of the `.cols` grid is an
                        // Item the layout can stretch instead.
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            implicitHeight: sequentialToggle.implicitHeight
                            implicitWidth: sequentialToggle.implicitWidth
                            visible: sheet._can.sequentialDownload !== false

                            Toggle {
                                id: sequentialToggle

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("sequential download")
                            }
                        }

                        Item {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            implicitHeight: firstLastToggle.implicitHeight
                            implicitWidth: firstLastToggle.implicitWidth
                            visible: sheet._can.firstLastPiece !== false

                            Toggle {
                                id: firstLastToggle

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("first and last pieces first")
                            }
                        }

                        Item {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            implicitHeight: skipCheckToggle.implicitHeight
                            implicitWidth: skipCheckToggle.implicitWidth
                            visible: sheet._can.addOptions !== false

                            Toggle {
                                id: skipCheckToggle

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("skip hash check")
                            }
                        }
                    }

                    // Files (docs/11 D1): the `.torrent`'s tree, last so it can take what the
                    // window leaves; past that it scrolls. A magnet's waits here for its list
                    // (docs/29 §4).
                    ColumnLayout {
                        id: filesSection

                        objectName: "addFilesSection"
                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: true
                        parent: sheet.wide ? filesColumn : formColumn
                        spacing: Theme.space(4)
                        // In two columns a magnet's link has About to say while its wait is quiet.
                        visible: sheet.showFiles || sheet._showFetch || sheet._showNoFetch
                                 || (sheet.wide && aboutBlock.rows.length > 0)

                        RowLayout {
                            id: filesHead

                            Layout.fillWidth: true
                            spacing: Theme.space(10)

                            Label {
                                Layout.fillWidth: !sheet.showFiles
                                elide: Text.ElideRight
                                text: qsTr("Files")
                                tracked: true
                            }

                            // Board 64 (C47 I5, I7): the kinds as chips, the count at the right,
                            // on the Files line itself, so the tree keeps its room.
                            FilesPaneHead {
                                id: filesPaneHead

                                Layout.fillWidth: true
                                // C47 I1: one file's chip has nothing to tick.
                                boxes: !sheet.singleFile
                                countText: sheet.addFiles.summaryText
                                files: sheet.addFiles.tree
                                objectName: "addFilesPaneHead"
                                visible: sheet.showFiles

                                onKindTicked: kind => sheet.addFiles.toggleKindWanted(kind)
                            }

                            // The lookup's words; with the files in, the pane's head says the count.
                            Label {
                                Accessible.name: text
                                Accessible.role: Accessible.StaticText
                                color: fetchLine.summaryWarn ? Theme.yellow : Theme.dimForeground
                                objectName: "addFilesSummary"
                                size: "caption"
                                text: fetchLine.summaryText
                                visible: !sheet.showFiles
                            }
                        }

                        // C47 I4, I6: filter, sort, tree · flat, fold all, hide skipped.
                        FilesToolbar {
                            id: filesToolbar

                            Layout.fillWidth: true
                            files: sheet.addFiles.tree
                            objectName: "addFilesToolbar"
                            scope: "add"
                            // C47 I1: one file has nothing to filter, sort or fold.
                            visible: sheet.showFiles && !sheet.singleFile

                            onFilterDone: filesTree.forceActiveFocus()
                        }

                        // DECISIONS C57 AX3–AX4: a program in a video's or an album's torrent,
                        // between the toolbar and the tree. Skip it and undo are the programs
                        // chip's box; the file stays ticked until it is pressed.
                        FilesProgramLine {
                            id: programLine

                            Layout.fillWidth: true
                            check: sheet.addFiles.tree.programCheck
                            objectName: "addProgramLine"
                            visible: sheet.showFiles && programLine.speaks

                            onSkipRequested: sheet.addFiles.toggleKindWanted("programs")
                            onUndoRequested: sheet.addFiles.toggleKindWanted("programs")
                        }

                        // docs/29 F1, F3-F5, F7, F8: the lookup's wait, where the tree will be.
                        AddFetchLine {
                            id: fetchLine

                            Layout.fillWidth: true
                            addWaiting: App.addWaitsForList && sheet._adding
                            engineName: sheet.engineName
                            // C57 AX10 known now: the link's own name (the parse names a
                            // nameless magnet by its hash), its trackers, C5's duplicate check
                            // and AX6's guess.
                            guessText: (sheet.guess.category ?? "").length === 0 ? ""
                                       : (sheet.guess.labelled ? qsTr("label guessed: %1") : qsTr("category guessed: %1")).arg(
                                             sheet.guess.category)
                            inLibrary: sheet._duplicateOf(sheet.addable) !== null
                            kind: sheet.addable ? sheet.addable.kind : "magnet"
                            linkName: {
                                const parsed = sheet.addable;
                                const name = parsed ? parsed.name || "" : "";
                                return name === (parsed?.infoHashV1 ?? "") || name === (parsed?.infoHashV2 ?? "") ? "" : name;
                            }
                            objectName: "addFetchLine"
                            phase: App.addLookup.phase
                            privateHost: App.addLookup.privateHost
                            seconds: App.addLookup.seconds
                            serverName: App.serverName
                            trackerCount: sheet.addable && sheet.addable.trackers ? sheet.addable.trackers.length : 0
                            visible: sheet._showFetch
                        }

                        // C25 K26: "Transmission finds a magnet's files only once it is added
                        // and started: pick them in files then" (a link's .torrent likewise).
                        Label {
                            Accessible.name: text
                            Accessible.role: Accessible.StaticText
                            Layout.fillWidth: true
                            dim: true
                            objectName: "addNoFetchLine"
                            size: "caption"
                            text: (sheet.addable && sheet.addable.kind === "url"
                                   ? qsTr("⋯ %1 reads a link's .torrent only once it is added: pick its files in files then")
                                   : qsTr("⋯ %1 finds a magnet's files only once it is added and started: pick them in files then")).arg(
                                      sheet.engineName)
                            visible: sheet._showNoFetch
                            wrapMode: Text.Wrap
                        }

                        AddFilesTree {
                            id: filesTree

                            Layout.fillWidth: true
                            visible: sheet.showFiles
                            Layout.preferredHeight: implicitHeight
                            // The header and four rows at least: below that the whole body scrolls.
                            maximumHeight: Math.max(sheet._treeFloor, sheet._treeRoom)
                            model: sheet.addFiles
                            single: sheet.singleFile

                            onToolbarKey: action => filesToolbar.run(action)
                        }

                        // #63 (DECISIONS C28): the torrent carries extras (an NFO, a sample, an
                        // advert); said once, dim like the free-space line, and nothing unticked.
                        Label {
                            id: extrasLine

                            Accessible.name: text
                            Accessible.role: Accessible.StaticText
                            Layout.fillWidth: true
                            dim: true
                            objectName: "addExtrasLine"
                            size: "caption"
                            text: sheet.addFiles.extrasText
                            visible: sheet.showFiles && text.length > 0
                            wrapMode: Text.Wrap
                        }

                        // #43: why the button reads "add stopped".
                        Label {
                            id: nothingTickedLine

                            Accessible.name: text
                            Accessible.role: Accessible.StaticText
                            Layout.fillWidth: true
                            dim: true
                            elide: Text.ElideRight
                            objectName: "addNothingTicked"
                            size: "caption"
                            text: qsTr("nothing ticked: added stopped · choose its files later in the Files tab")
                            visible: sheet._nothingTicked
                        }

                        // Board 64 (C47 I15): About this torrent, under the files (in two
                        // columns, the right one's); a magnet's says its link's trackers and
                        // hash until the list arrives.
                        AddAboutBlock {
                            id: aboutBlock

                            Layout.fillWidth: true
                            Layout.topMargin: Theme.space(6)
                            about: sheet.addable && !sheet.batchMode ? sheet.addable.about || null : null
                            objectName: "addAboutBlock"
                            visible: aboutBlock.rows.length > 0 && sheet._aboutFits
                        }
                    }
                    }

                    // The 12 % rule between the columns (C47 I1).
                    Hairline {
                        Layout.fillHeight: true
                        objectName: "addColumnsRule"
                        vertical: true
                        visible: sheet.wide
                    }

                    // The torrent's column: the Files section moves in here when wide.
                    ColumnLayout {
                        id: filesColumn

                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: true
                        objectName: "addFilesColumn"
                        spacing: 0
                        visible: sheet.wide
                    }
                    }
                }
