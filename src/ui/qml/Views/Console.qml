pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Omaseed
import Omaseed.Kit

// The seed console (docs/22 §4, #24): the main window's second face, in the body's place
// while the hero, the rail and the footer stay. Everything it prints comes from
// `App.console` (core::SeedConsole), which works out each block for the rail's scope; this
// file only lays the blocks out, top to bottom, in one column that scrolls:
//
//   scope line · attention · totals · the tide · the year | keeping alive · ratio ladder ·
//   trackers · earning | holding · on air | lately
//
// Keys (routed by MainView's console area): `[` `]` change the tide's range, `j` `k` scroll,
// `g` `G` top and bottom, `esc` clears the scope. A click on a torrent shows it in the
// library; a click on a tracker scopes the console to it.
Flickable {
    id: root

    required property SeedConsole seed
    /// What the rail selects, in words: "every torrent", "category films", "tracker …".
    property string scopeName: qsTr("every torrent")

    signal showTorrent(string hash)
    signal scopeTracker(string host)
    signal clearScope
    signal attentionRequested(string host)

    readonly property real gutter: Theme.space(22)
    readonly property bool wide: root.width >= Theme.space(900)

    /// DECISIONS C49 LY5 a: the blocks shown, in the layout's order (`console.columns`, column
    /// by column; `console.hidden` left out). Attention stays first (LY4 a, the reader's guard).
    readonly property var blocks: {
        const columns = App.layout ? App.layout.consoleColumns : [];
        const hidden = App.layout ? App.layout.consoleHidden : [];
        const shown = [];
        for (const list of columns)
            for (const name of list)
                if (hidden.indexOf(name) < 0 && root.blockComponents[name] !== undefined && shown.indexOf(name) < 0)
                    shown.push(name);
        return shown;
    }
    /// The half blocks: wide, two of them side by side share a band, each its share of the
    /// width (the shares the console has always given them).
    readonly property var halfWeights: ({
                                            "year": 1.45,
                                            "keepingAlive": 1,
                                            "earning": 1,
                                            "holding": 1,
                                            "onAir": 1.2,
                                            "lately": 1
                                        })
    /// The bands top to bottom, each one block or (wide) two half blocks.
    readonly property var bands: {
        const out = [];
        for (let i = 0; i < root.blocks.length; ++i) {
            const name = root.blocks[i];
            const next = root.blocks[i + 1];
            if (root.wide && root.halfWeights[name] !== undefined && next !== undefined
                    && root.halfWeights[next] !== undefined) {
                out.push([name, next]);
                ++i;
            } else {
                out.push([name]);
            }
        }
        return out;
    }
    readonly property var blockComponents: ({
                                                "attention": attentionBlock,
                                                "totals": totalsBlock,
                                                "tide": tideBlock,
                                                "year": yearBlock,
                                                "keepingAlive": keepingAliveBlock,
                                                "ratioLadder": ratioLadderBlock,
                                                "trackers": trackersBlock,
                                                "earning": earningBlock_,
                                                "holding": holdingBlock_,
                                                "onAir": onAirBlock_,
                                                "lately": latelyBlock_
                                            })

    /// Whether block `name` has anything to show: attention only while there is something.
    function blockShows(name: string): bool {
        return name !== "attention" || root.seed.attention.visible === true;
    }


    boundsBehavior: Flickable.StopAtBounds
    clip: true
    contentHeight: column.implicitHeight + Theme.space(16) + Theme.space(28)
    contentWidth: width

    function scrollBy(dy: real): void {
        root.contentY = Math.max(0, Math.min(root.contentHeight - root.height, root.contentY + dy));
    }

    // Scrolled as the library is (TorrentTable): a wheel notch moves three rows and quick
    // notches add up (Kit/WheelScroll), and the rail's "scrollbar" look shows where the column
    // is while it moves and drags (Kit/ScrollHint). Both sit on the Flickable itself
    // (`parent: root`), not on the content that scrolls.
    WheelScroll {
        anchors.fill: parent
        flickable: root
        objectName: "consoleWheel"
        parent: root
        z: 2
    }

    ScrollHint {
        anchors.fill: parent
        flickable: root
        objectName: "consoleScrollHint"
        parent: root
        revealOnHover: false
        style: "scrollbar"
        z: 3
    }

    Column {
        id: column

        spacing: Theme.space(22)
        width: root.width - 2 * root.gutter
        x: root.gutter
        y: Theme.space(16)

        // --- scope ---------------------------------------------------------------------------
        RowLayout {
            spacing: Theme.space(10)
            width: parent.width

            Label {
                Layout.alignment: Qt.AlignBaseline
                text: qsTr("scope")
                tracked: true
            }

            // #79: the scope line as one label ("scope: the selection, 2 torrents"); the
            // caption and count around it publish nothing themselves.
            Text {
                Accessible.name: qsTr("scope: %1, %2").arg(text).arg(qsTr("%n torrents", "", root.seed.scopeCount))
                Accessible.role: Accessible.StaticText
                Layout.alignment: Qt.AlignBaseline
                color: Theme.brightForeground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.font.body
                font.weight: Font.Medium
                objectName: "consoleScope"
                text: root.seed.selectionScope ? qsTr("the selection") : root.scopeName
            }

            Label {
                Layout.alignment: Qt.AlignBaseline
                text: qsTr("· %n torrents", "", root.seed.scopeCount)
                tracked: true
            }

            Text {
                id: clearScopeLink

                // #77: a "clear scope" button, its key the description; its press is the click.
                Accessible.description: qsTr("shortcut %1").arg("esc")
                Accessible.name: qsTr("clear scope")
                Accessible.role: Accessible.Button
                Accessible.onPressAction: if (clearScopeLink.enabled)
                                              root.clearScope()
                Layout.alignment: Qt.AlignBaseline
                color: clearHover.hovered ? Theme.accent : Theme.dimForeground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.font.caption
                objectName: "consoleClearScope"
                text: qsTr("esc  clear")
                visible: root.seed.scoped

                HoverHandler {
                    id: clearHover

                    cursorShape: Qt.PointingHandCursor
                }

                TapHandler {
                    onTapped: root.clearScope()
                }
            }

            Item {
                Layout.fillWidth: true
            }

            Label {
                Accessible.name: text
                Accessible.role: Accessible.StaticText
                Layout.alignment: Qt.AlignBaseline
                text: root.seed.ledgerSince
                tracked: true
            }
        }

        // DECISIONS C49 LY5 a: the blocks in the layout's order (`console.columns`, read column
        // by column), its hidden ones (`console.hidden`) left out. Wide, two half blocks next to
        // each other share a band, as the console has always drawn them; narrow, one column in
        // the same order. omarchy's order draws today's console exactly (LY4 a: only what
        // omaseed already draws; a three-column console would be a board of its own).
        Repeater {
            model: root.bands

            delegate: GridLayout {
                id: band

                required property var modelData

                columnSpacing: Theme.space(28)
                columns: band.modelData.length
                objectName: "consoleBand"
                rowSpacing: 0
                visible: band.modelData.some(name => root.blockShows(name))
                width: column.width

                Repeater {
                    model: band.modelData

                    delegate: Loader {
                        id: block

                        required property string modelData

                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: true
                        Layout.preferredWidth: root.halfWeights[block.modelData] ?? 1
                        objectName: "consoleBlock_" + block.modelData
                        sourceComponent: root.blockComponents[block.modelData] ?? null
                        visible: root.blockShows(block.modelData)
                    }
                }
            }
        }
    }

    // The blocks (DECISIONS C49 LY5 a, LayoutBlocks::consoleBlocks()), each drawn where the
    // layout puts it by the bands below.
    // --- attention ------------------------------------------------------------------------------
    Component {
        id: attentionBlock

            Rectangle {
                id: attentionBand

                readonly property bool showsThem: (root.seed.attention.errors ?? 0) > 0

                // #77: an alert, its detail the description; with errored torrents to show, a
                // button whose press is the click ("show them").
                Accessible.description: root.seed.attention.detail ?? ""
                Accessible.name: root.seed.attention.title ?? ""
                Accessible.role: attentionBand.showsThem ? Accessible.Button : Accessible.AlertMessage
                Accessible.onPressAction: if (attentionBand.enabled && attentionBand.showsThem)
                                              root.attentionRequested(root.seed.attention.host ?? "")
                // The attention tint, its words lifted against it (docs/DECISIONS.md C30 F5).
                color: Theme.on.attention.fill
                objectName: "consoleAttention"
                implicitHeight: attentionRow.implicitHeight + Theme.space(14)
                visible: root.seed.attention.visible === true
                width: parent.width

                Rectangle {
                    color: Theme.stateError
                    height: parent.height
                    width: Theme.space(2)
                }

                RowLayout {
                    id: attentionRow

                    anchors.left: parent.left
                    anchors.leftMargin: Theme.space(12)
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.space(12)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.space(14)

                    Text {
                        color: Theme.on.attention.stateError
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.font.small
                        font.weight: Font.Medium
                        text: root.seed.attention.title ?? ""
                    }

                    Text {
                        Layout.fillWidth: true
                        color: Theme.on.attention.foreground
                        elide: Text.ElideRight
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.font.small
                        text: root.seed.attention.detail ?? ""
                    }

                    Text {
                        color: Theme.on.attention.dimForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.font.caption
                        text: qsTr("show them")
                        visible: (root.seed.attention.errors ?? 0) > 0
                    }
                }

                HoverHandler {
                    cursorShape: (root.seed.attention.errors ?? 0) > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
                }

                TapHandler {
                    enabled: (root.seed.attention.errors ?? 0) > 0
                    onTapped: root.attentionRequested(root.seed.attention.host ?? "")
                }
            }
    }

    // --- totals ---------------------------------------------------------------------------------
    Component {
        id: totalsBlock

            Column {
                spacing: Theme.space(22)
                width: parent.width

                Item {
                    implicitHeight: totalsRow.implicitHeight
                    width: parent.width

                    Hairline {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                    }

                    Hairline {
                        anchors.bottom: parent.bottom
                        anchors.left: parent.left
                        anchors.right: parent.right
                    }

                    Row {
                        id: totalsRow

                        readonly property real cell: width / 6
                        readonly property var cells: [
                            { caption: qsTr("given"), value: root.seed.totals.givenText, note: root.seed.totals.todayText ? qsTr("%1 today").arg(root.seed.totals.todayText) : "", good: true },
                            { caption: qsTr("taken"), value: root.seed.totals.takenText, note: root.seed.totals.takenNote },
                            { caption: qsTr("ratio"), value: root.seed.totals.ratioText, note: root.seed.totals.ratioNote },
                            { caption: qsTr("buffer"), value: root.seed.totals.bufferText, note: qsTr("given − taken"), bad: root.seed.totals.bufferNegative === true },
                            { caption: qsTr("on offer"), value: root.seed.totals.offerText, note: root.seed.totals.offerNote },
                            { caption: qsTr("streak"), value: (root.seed.totals.streakText ?? "0") + " " + (root.seed.totals.streakUnit ?? qsTr("days")), note: root.seed.totals.streakNote ?? "" }
                        ]
                        width: parent.width

                        // Counted, not handed the cells: a Repeater makes its delegates again for every
                        // new array, and the totals change on nearly every refresh while you seed (#50).
                        // Each cell reads its entry, so a new value only updates its texts. The other
                        // lists below do the same.
                        Repeater {
                            model: totalsRow.cells.length

                            delegate: Item {
                                id: totalCell

                                required property int index
                                readonly property var modelData: totalsRow.cells[totalCell.index]

                                height: total.implicitHeight
                                width: totalsRow.cell

                                Hairline {
                                    anchors.bottom: parent.bottom
                                    anchors.top: parent.top
                                    vertical: true
                                    visible: totalCell.index > 0
                                }

                                ConsoleTotal {
                                    id: total

                                    readonly property var parts: String(totalCell.modelData.value ?? "").split(" ")

                                    anchors.left: parent.left
                                    anchors.leftMargin: totalCell.index === 0 ? -Theme.space(14) : 0
                                    anchors.right: parent.right
                                    caption: totalCell.modelData.caption
                                    note: totalCell.modelData.note ?? ""
                                    noteColor: totalCell.modelData.good ? Theme.stateSeeding : Theme.dimForeground
                                    unit: total.parts.length > 1 ? total.parts.slice(1).join(" ") : ""
                                    value: total.parts[0] ?? ""
                                    valueColor: totalCell.modelData.bad ? Theme.stateError : Theme.brightForeground
                                }
                            }
                        }
                    }
                }

                // C25 K34 (board 47 §K): an engine with no all-time totals (Deluge) counts from when
                // omaseed began watching the server; one dim line under the totals says so.
                Label {
                    dim: true
                    objectName: "consoleSinceLine"
                    size: "small"
                    text: root.seed.totals.sinceLine ?? ""
                    visible: text.length > 0
                    width: parent.width
                    wrapMode: Text.Wrap
                }
            }
    }

    // --- the tide -------------------------------------------------------------------------------
    Component {
        id: tideBlock

            Column {
                spacing: Theme.space(10)
                width: parent.width

                ConsoleHead {
                    summary: root.seed.tide.any ? qsTr("↑ %1 given · ↓ %2 taken in the last %3%4").arg(root.seed.tide.upText).arg(
                                                      root.seed.tide.downText).arg(root.seed.range).arg(
                                                      root.seed.tide.wholeServer ? qsTr(" · whole server: hours are not kept per torrent") : "")
                                                : qsTr("nothing yet in this range")
                    title: qsTr("the tide")
                    width: parent.width

                    Repeater {
                        model: root.seed.ranges

                        delegate: Rectangle {
                            id: rangeChip

                            required property string modelData
                            readonly property bool on: rangeChip.modelData === root.seed.range
                            /// The chip's ground, selected or under the pointer (docs/DECISIONS.md
                            /// C30 F1); its word takes that ground's colour.
                            readonly property ThemeInk ground: Theme.ground(rangeChip.on, false,
                                                                            rangeHover.hovered, false)

                            /// Show this range: a click, or a screen reader's press or toggle.
                            function pick(): void {
                                if (rangeChip.enabled)
                                    root.seed.range = rangeChip.modelData;
                            }

                            // #77: the ranges are radio buttons, the one shown checked.
                            Accessible.checkable: true
                            Accessible.checked: rangeChip.on
                            Accessible.name: rangeChip.modelData
                            Accessible.role: Accessible.RadioButton
                            Accessible.onPressAction: rangeChip.pick()
                            Accessible.onToggleAction: rangeChip.pick()
                            objectName: "rangeChip_" + rangeChip.modelData

                            border.color: rangeChip.on ? "transparent" : rangeHover.hovered ? Theme.fill(Theme.borderHover)
                                                                                            : Theme.fill(Theme.hairlineAlpha)
                            border.width: Theme.hairWidth
                            // Kit Chip's hover fill, so the pointer says it is a choice.
                            color: rangeChip.on || rangeHover.hovered ? rangeChip.ground.fill : "transparent"
                            implicitHeight: chipText.implicitHeight + Theme.space(4)
                            implicitWidth: chipText.implicitWidth + Theme.space(16)

                            Text {
                                id: chipText

                                anchors.centerIn: parent
                                color: rangeChip.on ? rangeChip.ground.brightForeground : rangeChip.ground.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.font.caption
                                text: rangeChip.modelData
                            }

                            HoverHandler {
                                id: rangeHover

                                cursorShape: Qt.PointingHandCursor
                            }

                            TapHandler {
                                onTapped: rangeChip.pick()
                            }
                        }
                    }
                }

                Item {
                    height: Theme.space(190)
                    width: parent.width

                    AreaChart {
                        id: tide

                        anchors.fill: parent
                        // The halo's pulse repaints the whole window every frame: only while the
                        // window is in use, not behind another one or hidden to the tray (#49),
                        // and never when the desktop asks for less motion (docs/22 §6).
                        animate: tide.Window.active && !App.reducedMotion
                        formatValue: v => App.sizeText(v)
                        gapCaption: (first, last) => {
                            const pts = root.seed.tide.points;
                            let bytes = 0;
                            for (let i = first; i <= last; ++i)
                                bytes += (pts[i].up ?? 0) * root.seed.tide.step;
                            const hours = Math.round((last - first + 1) * root.seed.tide.step / 3600);
                            return qsTr("omaseed closed · %1 over %2 h").arg(App.sizeText(bytes)).arg(hours);
                        }
                        labels: root.seed.tide.labels ?? []
                        points: root.seed.tide.points ?? []
                    }

                    Rectangle {
                        readonly property var point: tide.hoveredIndex >= 0 ? (root.seed.tide.points[tide.hoveredIndex] ?? null) : null

                        border.color: Theme.fill(Theme.hairlineAlpha)
                        border.width: Theme.hairWidth
                        color: Theme.background
                        height: readout.implicitHeight + Theme.space(10)
                        visible: point !== null
                        width: readout.implicitWidth + Theme.space(18)
                        x: Math.max(0, Math.min(parent.width - width, tide.xAt(Math.max(0, tide.hoveredIndex)) + Theme.space(12)))
                        y: 0

                        Column {
                            id: readout

                            anchors.centerIn: parent
                            spacing: Theme.space(1)

                            Text {
                                color: Theme.dimForeground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.font.caption
                                text: {
                                    const p = parent.parent.point;
                                    return p ? p.whenText + (p.gap ? qsTr(" · omaseed closed, spread evenly") : "") : "";
                                }
                            }

                            Text {
                                color: Theme.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.font.small
                                text: {
                                    const p = parent.parent.point;
                                    if (!p)
                                        return "";
                                    return p.up === undefined || p.up === null ? qsTr("before the ledger")
                                                                               : qsTr("↑ %1 · ↓ %2").arg(p.upText).arg(p.downText);
                                }
                            }

                            Text {
                                color: Theme.dimForeground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.font.caption
                                text: {
                                    const p = parent.parent.point;
                                    return p && p.volumeText ? qsTr("%1 given in this bucket").arg(p.volumeText) : "";
                                }
                                visible: text.length > 0
                            }
                        }
                    }
                }
            }
    }

    // --- the year -------------------------------------------------------------------------------
    Component {
        id: yearBlock

            Column {
                spacing: Theme.space(10)

                ConsoleHead {
                    summary: root.seed.year.summary ?? ""
                    title: qsTr("the year")
                    width: parent.width
                }

                DayGrid {
                    id: year

                    cellSize: Math.max(Theme.space(7), Math.min(Theme.space(13), (parent.width - Theme.space(30)) / 53 - Theme.space(3)))
                    days: root.seed.year.days ?? []
                }

                Flow {
                    spacing: Theme.space(22)
                    width: parent.width

                    Repeater {
                        model: year.hoveredIndex >= 0 ? [root.seed.year.days[year.hoveredIndex].text] : (root.seed.year.facts ?? [])

                        delegate: Text {
                            required property string modelData
                            /// #79: the fact by its words, without its markup, its caption
                            /// set off by a colon ("quiet days: 7").
                            readonly property string spoken: modelData.replace(/<[^>]*>/g, "").replace(" · ", ": ")

                            Accessible.name: spoken
                            Accessible.role: Accessible.StaticText
                            color: Theme.dimForeground
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.font.small
                            text: modelData.replace(/<b>/g, "<font color='" + Theme.brightForeground + "'>").replace(/<\/b>/g, "</font>")
                            textFormat: Text.StyledText
                        }
                    }
                }
            }
    }

    // --- keeping alive --------------------------------------------------------------------------
    Component {
        id: keepingAliveBlock

            Column {
                id: aliveBlock

                readonly property var buckets: root.seed.alive.buckets ?? []
                readonly property var rows: root.seed.alive.rows ?? []

                spacing: Theme.space(10)

                ConsoleHead {
                    summary: root.seed.alive.summary ?? ""
                    summaryColor: (root.seed.alive.rare ?? 0) > 0 ? Theme.yellow : Theme.dimForeground
                    title: qsTr("keeping alive")
                    width: parent.width
                }

                StackStrip {
                    segments: aliveBlock.buckets.map(b => ({
                                                                     value: b.count,
                                                                     hatched: b.kind === "unknown",
                                                                     color: b.kind === "only" ? Theme.yellow
                                                                          : b.kind === "two" ? Qt.alpha(Theme.yellow, 0.5)
                                                                          : b.kind === "few" ? Qt.alpha(Theme.stateSeeding, 0.45)
                                                                          : b.kind === "some" ? Qt.alpha(Theme.stateSeeding, 0.22)
                                                                          : Theme.fill(Theme.fillHover)
                                                                 }))
                    width: parent.width
                }

                RowLayout {
                    width: parent.width

                    Repeater {
                        model: aliveBlock.buckets.length

                        delegate: Column {
                            id: bucket

                            required property int index
                            // Each block's model is its count, so a delegate past a list that just
                            // shrank reads {} until the Repeater drops it: every typed value below
                            // falls back rather than assign undefined (a warning per value).
                            readonly property var modelData: aliveBlock.buckets[index] ?? ({})

                            // #79: a bucket by its label ("2 seeds"), its count the description.
                            Accessible.description: String(bucket.modelData.count ?? "")
                            Accessible.name: bucket.modelData.label ?? ""
                            Accessible.role: Accessible.StaticText

                            Text {
                                color: bucket.modelData.rare && bucket.modelData.count > 0 ? Theme.yellow : Theme.brightForeground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.font.body
                                font.weight: Font.Medium
                                text: bucket.modelData.count ?? ""
                            }

                            Text {
                                color: bucket.modelData.rare && bucket.modelData.count > 0 ? Theme.yellow : Theme.dimForeground
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.font.caption
                                text: bucket.modelData.label
                            }
                        }
                    }
                }

                Column {
                    width: parent.width

                    Repeater {
                        model: aliveBlock.rows.length

                        delegate: ConsoleRow {
                            required property int index
                            readonly property var modelData: aliveBlock.rows[index] ?? ({})

                            current: index === 0
                            name: modelData.name ?? ""
                            note: modelData.seedsText ?? ""
                            noteColor: modelData.rare ? Theme.yellow : Theme.dimForeground
                            trailing: modelData.waitingText ?? ""
                            width: parent.width

                            onClicked: root.showTorrent(modelData.hash)
                        }
                    }

                    ConsoleRow {
                        clickable: false
                        name: qsTr("Every torrent here has more than five seeds.")
                        visible: aliveBlock.rows.length === 0
                        width: parent.width
                    }
                }
            }
    }

    // --- ratio ladder ---------------------------------------------------------------------------
    Component {
        id: ratioLadderBlock

            Column {
                spacing: Theme.space(10)
                width: parent.width

                ConsoleHead {
                    summary: (root.seed.ladder.summary ?? "") + qsTr(" · dot size is torrent size")
                    title: qsTr("ratio ladder")
                    width: parent.width
                }

                Item {
                    height: Theme.space(150)
                    width: parent.width

                    RatioLadder {
                        id: ladder

                        anchors.fill: parent
                        paidText: qsTr("paid back")
                        points: root.seed.ladderPoints

                        // A dot shows its torrent, as a row does.
                        onActivated: index => {
                            const point = root.seed.ladderPoints[index];
                            if (point && point.hash)
                                root.showTorrent(point.hash);
                        }
                    }

                    Rectangle {
                        readonly property var point: ladder.hoveredIndex >= 0 ? (root.seed.ladderPoints[ladder.hoveredIndex] ?? null) : null

                        border.color: Theme.fill(Theme.hairlineAlpha)
                        border.width: Theme.hairWidth
                        color: Theme.background
                        height: ladderTip.implicitHeight + Theme.space(10)
                        visible: point !== null
                        width: ladderTip.implicitWidth + Theme.space(18)
                        x: Math.min(parent.width - width, Math.max(0, ladder._x(point ? point.ratio : 1) + Theme.space(10)))
                        y: 0

                        Text {
                            id: ladderTip

                            anchors.centerIn: parent
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.font.small
                            text: parent.point ? qsTr("%1 · ratio %2 · %3").arg(parent.point.name).arg(parent.point.ratioText).arg(parent.point.sizeText) : ""
                        }
                    }
                }
            }
    }

    // --- trackers -------------------------------------------------------------------------------
    Component {
        id: trackersBlock

            Column {
                spacing: Theme.space(6)
                width: parent.width

                ConsoleHead {
                    summary: (root.seed.trackers.summary ?? "") + qsTr(" · a click scopes the console")
                    title: qsTr("trackers")
                    width: parent.width
                }

                ConsoleTrackers {
                    rows: root.seed.trackers.rows ?? []
                    width: parent.width

                    onActivated: host => root.scopeTracker(host)
                }
            }
    }

    // --- earning --------------------------------------------------------------------------------
    Component {
        id: earningBlock_

            Column {
                id: earningBlock

                readonly property var rows: root.seed.earning.rows ?? []

                spacing: Theme.space(6)

                ConsoleHead {
                    summary: qsTr("given in 30 days ÷ size")
                    title: qsTr("earning")
                    width: parent.width
                }

                Repeater {
                    model: earningBlock.rows.length

                    delegate: ConsoleRow {
                        required property int index
                        readonly property var modelData: earningBlock.rows[index] ?? ({})

                        fraction: modelData.fraction ?? -1
                        name: modelData.name ?? ""
                        note: modelData.yieldText ?? ""
                        noteColor: Theme.stateSeeding
                        noteWidth: Theme.space(130)
                        width: parent.width

                        onClicked: root.showTorrent(modelData.hash)
                    }
                }

                ConsoleRow {
                    clickable: false
                    name: root.seed.earning.empty ?? ""
                    visible: earningBlock.rows.length === 0
                    width: parent.width
                }
            }
    }

    // --- holding --------------------------------------------------------------------------------
    Component {
        id: holdingBlock_

            Column {
                id: holdingBlock

                readonly property var rows: root.seed.holding.rows ?? []

                spacing: Theme.space(6)

                ConsoleHead {
                    summary: root.seed.holding.summary ?? ""
                    title: qsTr("holding")
                    width: parent.width
                }

                Repeater {
                    model: holdingBlock.rows.length

                    delegate: ConsoleRow {
                        required property int index
                        readonly property var modelData: holdingBlock.rows[index] ?? ({})

                        name: modelData.name ?? ""
                        note: modelData.sizeText ?? ""
                        trailing: modelData.quietText ?? ""
                        width: parent.width

                        onClicked: root.showTorrent(modelData.hash)
                    }
                }
            }
    }

    // --- on air ---------------------------------------------------------------------------------
    Component {
        id: onAirBlock_

            Column {
                id: onAirBlock

                readonly property var rows: root.seed.onAir.rows ?? []

                spacing: Theme.space(6)

                ConsoleHead {
                    summary: onAirBlock.rows.length > 0 ? qsTr("↑ %1 · %2").arg(root.seed.onAir.speedText).arg(root.seed.onAir.summary)
                                                        : qsTr("quiet")
                    summaryColor: onAirBlock.rows.length > 0 ? Theme.stateSeeding : Theme.dimForeground
                    title: qsTr("on air")
                    width: parent.width
                }

                Repeater {
                    model: onAirBlock.rows.length

                    delegate: ConsoleRow {
                        required property int index
                        readonly property var modelData: onAirBlock.rows[index] ?? ({})

                        barWidth: Theme.space(110)
                        fraction: modelData.fraction ?? -1
                        name: modelData.name ?? ""
                        note: modelData.speedText ?? ""
                        noteColor: Theme.stateSeeding
                        trailing: modelData.peersText ?? ""
                        trailingWidth: Theme.space(64)
                        width: parent.width

                        onClicked: root.showTorrent(modelData.hash)
                    }
                }

                ConsoleRow {
                    clickable: false
                    name: qsTr("Nothing is uploading in this scope right now.")
                    visible: onAirBlock.rows.length === 0
                    width: parent.width
                }
            }
    }

    // --- lately ---------------------------------------------------------------------------------
    Component {
        id: latelyBlock_

            Column {
                id: latelyBlock

                readonly property var rows: root.seed.lately

                spacing: Theme.space(6)

                ConsoleHead {
                    summary: qsTr("milestones and finishes")
                    title: qsTr("lately")
                    width: parent.width
                }

                Repeater {
                    model: latelyBlock.rows.length

                    delegate: ConsoleRow {
                        required property int index
                        readonly property var modelData: latelyBlock.rows[index] ?? ({})

                        glyph: modelData.glyph ?? ""
                        glyphColor: modelData.role === "down" ? Theme.stateDownloading : Theme.stateSeeding
                        name: modelData.name + "  ·  " + modelData.what
                        trailing: modelData.when ?? ""
                        trailingWidth: Theme.space(70)
                        width: parent.width

                        onClicked: root.showTorrent(modelData.hash)
                    }
                }

                ConsoleRow {
                    clickable: false
                    name: qsTr("Milestones show up here as they happen.")
                    visible: latelyBlock.rows.length === 0
                    width: parent.width
                }
            }
    }
}
