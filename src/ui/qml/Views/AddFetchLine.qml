pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Omaseed.Kit

// The add sheet's Files row while a magnet's file list is not in yet (docs/29 §4, #44): one
// box where the tree will be, in the Kit Banner's language without its rule: a glyph, a
// headline, dim lines under it. It draws the lookup's phases (`App.addLookup.phase`):
//   waiting   F7  the server is not signed in yet; the lookup starts once it is
//   fetching  F1  from 0.5 s (D2 a); F8 for a link to a .torrent
//   slow      F3  from 10 s: names the two ways out
//   never     F4  from 60 s, yellow: and that closing leaves the lookup on the server (D6 a)
//   private   F5  the library's private tracker: nothing asked, use the site's .torrent (D7 a)
// While an add waits for the list (#193, `addWaiting`), fetching and slow say so instead.
// Anything else draws nothing (`shown` false): "quiet" so a quick answer just shows the tree,
// "done" because the tree is there, "unsupported" and "failed" because the sheet is today's
// (D11 a). `summaryText` is what the Files head prints on its right, with the seconds, which
// turn yellow at a minute (`summaryWarn`).
//
// DECISIONS C57 AX10: under the headline, three short groups. **Known now**: the link's name
// (or none in it), its trackers and whether the library has it (C5's duplicate check), and
// the guessed category pointing left (AX6). **Coming with the list**: one dim line, the size,
// the files and kinds, the program check. **Meanwhile**: the phase's words above, led by
// "Fill in the left" while the list may still come. A private magnet (F5) has no "coming"
// (its list never comes before the add); a link to a .torrent knows nothing yet (D8), so it
// has no "known now".
//
// Hand-formatted (qmlformat rewrites typed function bodies).
//
//     AddFetchLine { phase: App.addLookup.phase; seconds: App.addLookup.seconds; kind: "magnet" }
Rectangle {
    id: root

    /// The lookup's phase by name (MetadataLookup::phaseName).
    property string phase: ""
    /// Whole seconds since the lookup started.
    property int seconds: 0
    /// "magnet" or "url": a link's wait is qBittorrent downloading its .torrent (F8).
    property string kind: "magnet"
    /// F5: the tracker host the magnet shares with the library's private torrents.
    property string privateHost: ""
    /// F7: the server it waits for.
    property string serverName: ""
    /// #193: an add was pressed and waits for the list (App.addWaitsForList).
    property bool addWaiting: false
    /// The engine asked (board 47 G, K26): Deluge looks a magnet up too, by repeated calls
    /// that stop once the sheet lets go.
    property string engineName: "qBittorrent"
    readonly property bool _qbt: root.engineName === "qBittorrent"
    /// AX10 known now: the magnet's `dn=`, "" when the link has none.
    property string linkName: ""
    /// AX10 known now: the magnet's `tr=` count.
    property int trackerCount: 0
    /// AX10 known now: the duplicate check found it in the library (C5).
    property bool inLibrary: false
    /// AX10 known now: AX6's guess in a few words ("category guessed: films"), "" for none.
    property string guessText: ""

    readonly property bool shown: ["waiting", "fetching", "slow", "never", "private"].indexOf(root.phase) >= 0
    readonly property bool isLink: root.kind === "url"
    /// F4's summary is yellow: the likely cause is now the magnet, not the network. The
    /// seconds turn yellow at a minute in any phase that counts them (AX10).
    readonly property bool summaryWarn: root.phase === "never"
                                        || (root.seconds >= 60 && ["fetching", "slow"].indexOf(root.phase) >= 0)

    /// AX10's groups: a link's .torrent is not in yet, so nothing is known of it.
    readonly property bool showKnown: root.shown && !root.isLink
    /// F5's list never comes before the add.
    readonly property bool showComing: root.shown && root.phase !== "private"

    /// "3 s", "24 s", "1 min 12 s".
    function durationText(total: int): string {
        if (total < 60)
            return qsTr("%1 s").arg(total);
        const minutes = Math.floor(total / 60);
        const rest = total % 60;
        return rest === 0 ? qsTr("%1 min").arg(minutes) : qsTr("%1 min %2 s").arg(minutes).arg(rest);
    }

    /// A key or a name inside a dim line, in the foreground colour (a binding: it repaints).
    function keyText(text: string): string {
        return "<font color=\"" + root.ink.foreground + "\">" + text + "</font>";
    }

    /// AX10 known now, each `{ text, note }` (plain words; the note is drawn dim after a dot).
    readonly property var knownItems: {
        if (!root.showKnown)
            return [];
        const items = [];
        items.push(root.linkName.length > 0 ? { "text": root.linkName, "note": qsTr("the link's name") }
                                            : { "text": qsTr("no name in the link"), "note": "" });
        const trackers = root.trackerCount > 0 ? qsTr("%n tracker(s)", "", root.trackerCount)
                                               : qsTr("no trackers in the link");
        const library = root.inLibrary ? qsTr("already in your library") : qsTr("not in your library");
        items.push({ "text": trackers + " · " + library, "note": qsTr("About, below") });
        if (root.guessText.length > 0)
            items.push({ "text": root.guessText, "note": qsTr("from its tracker, on the left") });
        return items;
    }

    /// AX10 coming with the list: one dim line.
    readonly property var comingItem: ({
            "text": qsTr("its size, then the free line checks the room"),
            "note": qsTr("its files and kinds · the program check")
        })

    /// AX10 meanwhile's lead, while what is picked on the left can still meet the list: not
    /// once the add is out (#193), nor when the list may never come (F4) or can't (F5).
    readonly property string meanwhileLead: !root.addWaiting && ["waiting", "fetching", "slow"].indexOf(root.phase) >= 0
                                            ? qsTr("Fill in the left: what you pick there stays when the list comes.")
                                            : ""

    /// AX10 meanwhile: the phase's lines, the lead before the first.
    readonly property var meanwhile: {
        const lines = root.lines.slice();
        if (root.meanwhileLead.length > 0 && lines.length > 0)
            lines[0] = root.meanwhileLead + " " + lines[0];
        return lines;
    }

    readonly property string summaryText: {
        const time = root.durationText(root.seconds);
        switch (root.phase) {
        case "waiting":
            return qsTr("waiting for %1").arg(root.serverName);
        case "fetching":
            return root.isLink ? qsTr("downloading the .torrent · %1").arg(time)
                               : qsTr("fetching · %1").arg(time);
        case "slow":
            return root.isLink ? qsTr("no answer yet · %1").arg(time)
                               : qsTr("still looking · %1").arg(time);
        case "never":
            return root.isLink ? qsTr("no answer after %1").arg(time)
                               : qsTr("no list after %1").arg(time);
        case "private":
            return qsTr("private tracker");
        }
        return "";
    }

    readonly property string glyph: root.phase === "slow" ? Glyphs.lookupSlow
                                  : root.phase === "never" ? Glyphs.lookupNever
                                  : root.phase === "private" ? Glyphs.privateTracker
                                  : Glyphs.lookup
    /// docs/DECISIONS.md C30 F1: the line's words on its own 4 % fill.
    readonly property Ink ink: Ink {
        animated: false
        ground: Theme.on.idle
    }
    readonly property color glyphColor: root.phase === "slow" || root.phase === "never"
                                        ? root.ink.yellow
                                        : root.phase === "private" ? root.ink.magenta
                                        : root.ink.dimForeground

    readonly property string headline: {
        switch (root.phase) {
        case "waiting":
            return qsTr("Connecting to %1").arg(root.serverName);
        case "fetching":
            return root.isLink ? qsTr("%1 is downloading the .torrent from the link").arg(root.engineName)
                               : qsTr("Asking %1 for the file list").arg(root.engineName);
        case "slow":
            return root.isLink ? qsTr("The link hasn't answered") : qsTr("No peer has sent the file list yet");
        case "never":
            return root.isLink ? qsTr("The link hasn't answered") : qsTr("The file list may never come");
        case "private":
            return qsTr("A private tracker's magnet: no file list before adding");
        }
        return "";
    }

    /// The dim lines under the headline, each rich text.
    readonly property var lines: {
        const enter = root.keyText(qsTr("enter"));
        const shiftEnter = root.keyText(qsTr("shift+enter"));
        const add = root.keyText(qsTr("add"));
        const leftRunning = root._qbt ? qsTr("qBittorrent goes on looking until it restarts, even after you close this sheet.")
                                      : qsTr("%1 stops looking soon after you close this sheet.").arg(root.engineName);
        // #392 (DECISIONS C72): Deluge can't stop a magnet when its list comes, so it goes in
        // paused, and a paused one never gets its list.
        const stopped = qsTr("%1 adds it stopped, and %2 gets its list only once you start it.").arg(shiftEnter).arg(root.engineName);
        const noReport = qsTr("%1 doesn't report a failed download here.").arg(root.engineName);
        // #193: qBittorrent 5.3 can crash when a magnet is added while it is still fetching
        // that magnet's list, so the add waits for it, up to F4's minute. On Deluge it waits too,
        // to go in with its list (DECISIONS C72 ST3); nothing crashes there (#405).
        if (root.addWaiting && !root.isLink && ["fetching", "slow"].indexOf(root.phase) >= 0)
            return [!root._qbt ? qsTr("Your %1 goes out as soon as the list is in, or after a minute without one.").arg(add)
                               : qsTr("Your %1 goes out as soon as the list is in, or after a minute without one: adding a magnet while qBittorrent is still fetching its list can crash qBittorrent 5.3.").arg(add)];
        switch (root.phase) {
        case "waiting":
            return [qsTr("The file list is asked for as soon as it answers. %1 works now: it goes out once the server is up.").arg(add)];
        case "fetching":
            return root.isLink
                    ? [qsTr("Its files show here when it has it. If it's already in your library, the duplicate sheet opens instead.")]
                    : [qsTr("The tree shows here once it has it, usually in a few seconds. %1 takes every file meanwhile, as it does now.").arg(add)];
        case "slow":
            return root.isLink
                    ? [noReport + " " + qsTr("%1 adds it with every file. %2 adds it and stops it as soon as its list arrives.").arg(enter).arg(shiftEnter)]
                    : !root._qbt
                    ? [qsTr("Some magnets take minutes. %1 adds it with every file.").arg(enter) + " " + stopped]
                    : [qsTr("Some magnets take minutes. %1 adds it with every file. %2 adds it and stops it as soon as its list arrives, so you choose in the Files tab before anything downloads.").arg(enter).arg(shiftEnter)];
        case "never":
            return [(root.isLink ? noReport : qsTr("A magnet nobody seeds never gets one.")) + " "
                    + (root._qbt ? qsTr("The ways out are the same: %1 adds every file, %2 adds it stopped until its list arrives.").arg(enter).arg(shiftEnter)
                                 : qsTr("The ways out are the same: %1 adds every file.").arg(enter) + " " + stopped),
                    leftRunning];
        case "private":
            return [qsTr("Your library's torrents from %1 are private, and %3 can't fetch a private torrent's list from a magnet, so omaseed doesn't ask. To choose files first, add the site's %2 instead.").arg(root.keyText(root.privateHost)).arg(root.keyText(qsTr(".torrent"))).arg(root.engineName),
                    qsTr("Added from this magnet, it may stay at \"metadata\" for good.")];
        }
        return [];
    }

    border.color: Theme.fill(Theme.hairlineAlpha)
    border.width: Theme.hairWidth
    color: root.ink.fill
    implicitHeight: content.implicitHeight + 2 * Theme.space(9)
    visible: root.shown

    RowLayout {
        id: content

        anchors.left: parent.left
        anchors.leftMargin: Theme.space(12)
        anchors.right: parent.right
        anchors.rightMargin: Theme.space(12)
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.space(10)

        Label {
            Layout.alignment: Qt.AlignTop
            Layout.preferredWidth: Theme.space(16)
            color: root.glyphColor
            objectName: "addFetchGlyph"
            size: "small"
            text: root.glyph
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.space(4)

            Label {
                Accessible.name: text
                Accessible.role: Accessible.StaticText
                Layout.fillWidth: true
                bright: true
                ink: root.ink
                objectName: "addFetchHeadline"
                size: "small"
                text: root.headline
                wrapMode: Text.Wrap
            }

            // AX10 known now.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.space(4)
                objectName: "addFetchKnown"
                spacing: Theme.space(2)
                visible: root.showKnown

                Label {
                    Accessible.name: text
                    Accessible.role: Accessible.StaticText
                    ink: root.ink
                    text: qsTr("Known now")
                    tracked: true
                }

                Repeater {
                    model: root.knownItems

                    AddFetchItem {
                        required property var modelData

                        Layout.fillWidth: true
                        ink: root.ink
                        mark: Glyphs.check
                        markColor: root.ink.green
                        note: modelData.note
                        objectName: "addFetchKnownItem"
                        text: modelData.text
                    }
                }
            }

            // AX10 coming with the list.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.space(4)
                objectName: "addFetchComing"
                spacing: Theme.space(2)
                visible: root.showComing

                Label {
                    Accessible.name: text
                    Accessible.role: Accessible.StaticText
                    ink: root.ink
                    text: qsTr("Coming with the list")
                    tracked: true
                }

                AddFetchItem {
                    Layout.fillWidth: true
                    dim: true
                    ink: root.ink
                    mark: Glyphs.lookup
                    markColor: root.ink.dimForeground
                    note: root.comingItem.note
                    objectName: "addFetchComingItem"
                    text: root.comingItem.text
                }
            }

            // AX10 meanwhile: the phase's words (C5 F1-F8).
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.space(4)
                objectName: "addFetchMeanwhile"
                spacing: Theme.space(4)

                Label {
                    Accessible.name: text
                    Accessible.role: Accessible.StaticText
                    ink: root.ink
                    text: qsTr("Meanwhile")
                    tracked: true
                }

                Repeater {
                    model: root.meanwhile

                    Label {
                        id: lineLabel

                        required property string modelData
                        /// #79: the line's words for a screen reader, without its markup.
                        readonly property string spoken: lineLabel.modelData.replace(/<[^>]*>/g, "")

                        Accessible.name: lineLabel.spoken
                        Accessible.role: Accessible.StaticText
                        Layout.fillWidth: true
                        dim: true
                        ink: root.ink
                        lineHeight: 1.1
                        objectName: "addFetchLine"
                        size: "caption"
                        text: lineLabel.modelData
                        textFormat: Text.StyledText
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
