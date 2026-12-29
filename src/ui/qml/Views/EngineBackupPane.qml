pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Omaseed.Kit

// Settings › ENGINE › Backup for an engine other than qBittorrent (docs/57 §3, §4;
// docs/DECISIONS.md C40 X1, X2, X3; #88): the last section of its group, the torrents' rows of
// qBittorrent's Backup and nothing of its settings: "Export NAME's torrents" and, where the
// engine takes a file (`canImport`; C40 X9: an engine may learn the two one release apart),
// "Import torrents into NAME". A Transmission's and a Deluge's.
//
// The engine keeps its .torrent files on its own disk, so the row says before it starts
// whether this machine reads them (`reach`): "readable", plain, with the folder they are read
// from; "unreadable", the warning lead, what a link costs, and two buttons, "their folder…"
// and "export links…"; anything else (asked, not asked yet), the plain words and a button
// that waits. A Deluge that doesn't tell where its files are is "unreadable" at once, with no
// folder. While an export runs the row says how far it got and its button stops it, as
// qBittorrent's.
//
// The import row is qBittorrent's: "import…" opens the file chooser and then the import sheet;
// while the file and the server are read, or an import runs, it says how far it got, and
// "stop" ends an import.
//
// A Transmission's torrents short of 100 % may leave with their unfinished files named
// NAME.part, which qBittorrent and Deluge never look for (docs/DECISIONS.md C66 PB1): with
// `partialCount` above 0, a yellow line under the export row says so, as the import sheet's
// .part line (C64 PN1), with a switch "name unfinished files back", on by default. On, the
// line says what it costs, and the export asks for the checks first (PB2).
//
// The cursor rows: export 0, the switch 1 while its line shows, then import.
//
// The pane draws; the modal owns the cursor and the keys, and App the state.
ColumnLayout {
    id: root

    /// The server omaseed is on, as its rows name it.
    property string serverName: ""
    /// Which one it is: another starts with the switch on, a new name doesn't (C85 RC5).
    property string serverId: ""
    property bool connected: false
    /// App.torrentsBackupRunning and its progress line.
    property string running: ""
    property string progress: ""
    /// App.torrentFilesReach: "asking", "readable", "unreadable" or "".
    property string reach: ""
    /// Where the .torrent files are read from, the home folder as `~`.
    property string folder: ""
    /// What goes in the file: "214 torrents with their folders, labels, limits and renames,
    /// in one private file."
    property string summary: ""
    /// After a folder that wasn't theirs: "That folder doesn't hold NAME's .torrent files."
    property string folderNote: ""
    /// The last export's result, and whether it failed.
    property string note: ""
    property bool noteError: false
    /// The engine takes a torrents file: the second row is there (features.torrentsImport).
    property bool canImport: true
    /// The modal's cursor: 0 the export row, then `nameBackCursor` and `importCursor`; -1
    /// none.
    property int cursor: -1
    /// C66 PB1: App.torrentsPartialCount, the torrents that would leave with .part names, and
    /// whether that count is of .part files found on disk (App.torrentsPartialDisksSeen).
    property int partialCount: 0
    property bool partialDisksSeen: false
    /// The daemon's "Add .part to unfinished files" (App.torrentsPartialSetting).
    property bool partialSetting: true
    /// The switch: on by default, and again for another server.
    property bool nameBack: true

    readonly property bool exporting: root.running === "export"
    /// An import runs, or its file and the server are being read.
    readonly property bool importing: root.running === "import" || root.running === "read"
    readonly property bool ready: root.connected && root.running.length === 0
    /// The files can't be read from here: the row offers their folder, or links.
    readonly property bool unseen: root.connected && !root.exporting && root.reach === "unreadable"
    readonly property bool seen: root.reach === "readable"
    /// C66 PB1: the .part line and its switch show.
    readonly property bool offersNameBack: root.connected && !root.exporting && root.partialCount
                                           > 0
    readonly property int nameBackCursor: root.offersNameBack ? 1 : -1
    readonly property int importCursor: root.offersNameBack ? 2 : 1
    /// The modal's cursor rows.
    readonly property int cursorCount: 1 + (root.offersNameBack ? 1 : 0) + (root.canImport ? 1 : 0)
    /// What the export asks for: the switch's choice, while its line shows.
    readonly property bool exportNamesBack: root.offersNameBack && root.nameBack

    /// "export…", "export links…" or "stop" was pressed; `nameBack` the switch's choice
    /// (exportNamesBack).
    signal exportRequested(nameBack: bool)
    /// "their folder…" was pressed.
    signal folderRequested
    /// "import…" or its "stop" was pressed.
    signal importRequested
    /// Row `row` was clicked: the cursor goes to it.
    signal rowClicked(row: int)

    /// The switch flipped, by its click or the modal's space.
    function toggleNameBack(): void {
        root.nameBack = !root.nameBack;
    }

    spacing: Theme.space(8)

    onServerIdChanged: root.nameBack = true

    ScopeLine {
        Layout.fillWidth: true
        objectName: "engineBackupScopeLine"
        // C40 X2.
        text: qsTr(
                  "%1's own torrents, %2 %1 only. To move them to another server, export here and import there.").arg(
                  root.serverName).arg(root.canImport ? qsTr("read from and sent to") : qsTr(
                                                            "read from"))
    }

    Label {
        Layout.topMargin: Theme.space(6)
        leftPadding: Theme.space(4)
        text: qsTr("torrents")
        tracked: true
    }

    SettingsRow {
        id: exportRow

        Layout.fillWidth: true
        description: {
            if (root.exporting)
                return root.progress;
            if (!root.connected)
                return qsTr("Connect to %1 to export.").arg(root.serverName);
            if (root.unseen)
                return " " + qsTr(
                            "(they are on its own disk). Give their folder as this machine sees it, or export links: the other server then needs peers to fetch each torrent's details before it can check.");
            return root.seen && root.folder.length > 0 ? root.summary + " " + qsTr("Its .torrent files are read from %1.").arg(
                                                             root.folder) : root.summary;
        }
        glyph: Glyphs.arrowDown
        hasCursor: root.cursor === 0
        lead: root.unseen ? qsTr("omaseed can't see %1's .torrent files").arg(root.serverName) : ""
        objectName: "engineExportRow"
        opacity: root.exporting || root.ready ? 1 : 0.55
        title: qsTr("Export %1's torrents").arg(root.serverName)
        warning: root.unseen ? root.folderNote : ""

        onClicked: {
            root.rowClicked(0);
            if (root.unseen)
                root.folderRequested();
            else if (root.exporting || root.seen)
                root.exportRequested(root.exportNamesBack);
        }

        ColumnLayout {
            spacing: Theme.space(6)

            Button {
                Layout.alignment: Qt.AlignRight
                block: exportRow.ground
                bordered: true
                objectName: "engineFolderButton"
                primary: true
                text: qsTr("their folder…")
                visible: root.unseen

                onClicked: {
                    root.rowClicked(0);
                    root.folderRequested();
                }
            }

            Button {
                Layout.alignment: Qt.AlignRight
                block: exportRow.ground
                bordered: true
                // Not asked yet, or being asked: the row can't say yet what the file will hold.
                enabled: root.exporting || (root.ready && (root.seen || root.unseen))
                objectName: "engineExportButton"
                primary: !root.exporting && !root.unseen
                text: root.exporting ? qsTr("stop") : root.unseen ? qsTr("export links…") : qsTr(
                                                                        "export…")

                onClicked: {
                    root.rowClicked(0);
                    root.exportRequested(root.exportNamesBack);
                }
            }
        }
    }

    // C66 PB1: as the import sheet's .part line (C64 PN1), its switch at the end.
    RowLayout {
        id: nameBackLine

        Layout.fillWidth: true
        Layout.leftMargin: Theme.space(4)
        objectName: "engineNameBackLine"
        spacing: Theme.space(8)
        visible: root.offersNameBack

        Label {
            Layout.alignment: Qt.AlignTop
            color: Theme.yellow
            objectName: "engineNameBackMark"
            size: "small"
            text: "!"
        }

        Label {
            Accessible.name: text
            Accessible.role: Accessible.StaticText
            Layout.fillWidth: true
            dim: true
            objectName: "engineNameBackText"
            size: "small"
            text: {
                const n = root.partialCount;
                const line = root.partialDisksSeen ? qsTr(
                                                         "%n have unfinished files named .part: qBittorrent or Deluge would not find them.",
                                                         "", n) : qsTr(
                                                         "%n are short of 100 %: Transmission may have named their unfinished files .part, and qBittorrent or Deluge would not find them.",
                                                         "", n);
                return root.nameBack ? line + " " + qsTr(
                                           "omaseed checks those %n first; they pause while they are checked, and Transmission names the files back.",
                                           "", n) : line;
            }
            wrapMode: Text.WordWrap
        }

        Toggle {
            id: nameBackSwitch

            Accessible.description: root.partialSetting ? qsTr(
                                                              "turn Transmission's Add .part to unfinished files off while those are checked, then back on") :
                                                          qsTr("check those first, so Transmission names their files back")
            Layout.alignment: Qt.AlignTop
            checked: root.nameBack
            hasCursor: root.cursor === root.nameBackCursor
            objectName: "engineNameBackSwitch"
            text: qsTr("name unfinished files back")

            onToggled: {
                // The pane says what the switch shows: keep it bound to `nameBack`.
                nameBackSwitch.checked = Qt.binding(() => root.nameBack);
                root.rowClicked(root.nameBackCursor);
                root.toggleNameBack();
            }
        }
    }

    // docs/57 §3 (C40 X1): a file from any engine, into this one.
    SettingsRow {
        id: importRow

        Layout.fillWidth: true
        description: root.importing ? root.progress : root.connected ? qsTr(
                                                                           "From a file exported by omaseed, on any engine. Added stopped and checked against the files on disk; nothing is moved.") :
                                                                       qsTr("Connect to %1 to import: what is new is read against it.").arg(
                                                                           root.serverName)
        glyph: Glyphs.arrowUp
        hasCursor: root.cursor === root.importCursor
        objectName: "engineImportRow"
        opacity: root.importing || root.ready ? 1 : 0.55
        title: qsTr("Import torrents into %1").arg(root.serverName)
        visible: root.canImport

        onClicked: {
            root.rowClicked(root.importCursor);
            root.importRequested();
        }

        Button {
            block: importRow.ground
            bordered: true
            enabled: root.running === "import" || root.ready
            objectName: "engineImportButton"
            text: root.running === "import" ? qsTr("stop") : qsTr("import…")

            onClicked: {
                root.rowClicked(root.importCursor);
                root.importRequested();
            }
        }
    }

    Label {
        Accessible.name: text
        Accessible.role: Accessible.StaticText
        Layout.fillWidth: true
        color: root.noteError ? Theme.yellow : Theme.green
        objectName: "engineBackupNote"
        size: "small"
        text: root.note
        visible: root.note.length > 0
        wrapMode: Text.WordWrap
    }
}
