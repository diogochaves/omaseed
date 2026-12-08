import QtQuick
import QtTest
import Omaseed.Kit
import Omaseed.Views

// The status line (board 46 `statusLine()`, DECISIONS C24 H15): the server lane, ↓ ↑, alt
// speeds and the network's warning, the facts, the note slot and "? keys", in that order, its
// form from `Theme.statusLine*` tokens.
TestCase {
    id: testCase

    height: 200
    name: "StatusLine"
    visible: true
    when: windowShown
    width: 1500

    Component {
        id: lineComponent

        // Wide enough for step 0 at base 12.
        StatusLine {
            downSpeed: "4.21 MB/s"
            downSpeedShort: "4.21M"
            facts: [
                {
                    "value": "16",
                    "label": "torrents"
                },
                {
                    "value": "1.80 TB",
                    "label": "free"
                },
                {
                    "value": "",
                    "label": "synced now"
                }
            ]
            serverShortText: "home"
            serverText: "home · qBittorrent 5.2.3"
            upSpeed: "812 KB/s"
            upSpeedShort: "812K"
            width: 1400
        }
    }

    Component {
        id: spyComponent

        SignalSpy {}
    }

    function make(props) {
        const line = createTemporaryObject(lineComponent, testCase, props || {});
        waitForItemPolished(findChild(line, "statusRow"));
        return line;
    }

    function spy(target, signalName) {
        return createTemporaryObject(spyComponent, testCase, {
                                         "target": target,
                                         "signalName": signalName
                                     });
    }

    // Board 46's order, left to right: lane, ↓, ↑, alt, facts, then "? keys" at the right edge.
    function test_the_parts_sit_in_the_boards_order() {
        const line = make();
        compare(line.height, Theme.statusLineHeight);
        const xOf = name => findChild(line, name).mapToItem(line, 0, 0).x;
        compare(xOf("statusServer"), Theme.statusLineInsetStart);
        verify(xOf("statusServer") < xOf("statusDown"));
        verify(xOf("statusDown") < xOf("statusUp"));
        verify(xOf("statusUp") < xOf("statusAlt"));
        verify(xOf("statusAlt") < xOf("statusFacts"));
        const keys = findChild(line, "statusKeys");
        compare(Math.round(xOf("statusKeys") + keys.width), line.width - Theme.statusLineInsetEnd);
        compare(keys.text, "? keys");
        compare(findChild(line, "statusDown").text, "↓ 4.21 MB/s");
        compare(findChild(line, "statusUp").text, "↑ 812 KB/s");
        compare(findChild(line, "statusDown").color, Theme.stateDownloading);
        compare(findChild(line, "statusUp").color, Theme.stateSeeding);
        compare(findChild(line, "statusServerName").font.weight, Theme.statusLineNameWeight);
    }

    // DECISIONS C24 H15, docs/33 D19: one server is named, with no ▾ and no click.
    function test_one_server_is_named_with_no_switch() {
        const line = make();
        const clicks = spy(line, "serverClicked");
        compare(findChild(line, "statusServerName").text, "home · qBittorrent 5.2.3");
        verify(!findChild(line, "statusServerChevron").visible);
        compare(line.serverLane.Accessible.role, Accessible.StaticText);
        compare(line.serverLane.Accessible.name, "home · qBittorrent 5.2.3");
        mouseClick(line.serverLane);
        line.serverLane.Accessible.pressAction();
        compare(clicks.count, 0);
        compare(line.serverTipText, "home · qBittorrent 5.2.3");
    }

    // docs/33 D3: two servers, the lane is a "switch server" button with a ▾; its click and a
    // screen reader's press ask for the palette, once each; disabled, neither.
    function test_two_servers_switch_from_the_lane() {
        const line = make({
                              "serverSwitchable": true
                          });
        const clicks = spy(line, "serverClicked");
        verify(findChild(line, "statusServerChevron").visible);
        compare(line.serverLane.Accessible.role, Accessible.Button);
        compare(line.serverLane.Accessible.name, "switch server");
        compare(line.serverLane.Accessible.description, "home · qBittorrent 5.2.3");
        compare(line.serverTipText, "home · qBittorrent 5.2.3\nswitch server · ctrl+s");
        mouseClick(line.serverLane);
        compare(clicks.count, 1);
        line.serverLane.Accessible.pressAction();
        compare(clicks.count, 2);
        line.enabled = false;
        line.serverLane.Accessible.pressAction();
        compare(clicks.count, 2, "a disabled line's lane ran");
    }

    // The lane's tooltip: the whole line, opened above the lane (the line is the window's
    // foot, KIT-8).
    function test_the_lane_tip_opens_above_it() {
        const line = make({
                              "serverSwitchable": true
                          });
        mouseMove(line.serverLane, 4, line.serverLane.height / 2);
        tryVerify(() => line.tip.shown, 2000, "the tip never opened");
        compare(line.tip.text, "home · qBittorrent 5.2.3\nswitch server · ctrl+s");
        mouseMove(testCase, testCase.width - 1, 0);
        tryVerify(() => !line.tip.shown);
    }

    // T5.4, docs/35 N3: the dot follows the server: none dim, first sync yellow, lost red,
    // retried yellow, live green.
    function test_the_dot_follows_the_server() {
        const line = make();
        const dot = findChild(line, "statusDot");
        compare(dot.color, Theme.green);
        line.connected = false;
        compare(dot.color, Theme.red);
        line.retrying = true;
        compare(dot.color, Theme.yellow);
        line.syncing = true;
        compare(dot.color, Theme.yellow);
        line.serverConfigured = false;
        compare(dot.color, Theme.dimForeground);
        line.connected = true;
        line.syncing = false;
        compare(dot.color, Theme.dimForeground, "no server still drew a live dot");
    }

    // #201 F4: on the way to a server, after a switch's reset (qBittorrent's network reads
    // "disconnected" then), the dot is neutral and no warning is read; red only on a loss.
    function test_a_switch_under_way_is_neutral() {
        const line = make();
        const dot = findChild(line, "statusDot");
        line.connectionStatus = "disconnected";
        line.connecting = true;
        // Faint, raised to 3:1 on the lane where the faint alpha falls short (#200).
        verify(Qt.colorEqual(dot.color, Theme.markAt(Theme.foreground, Theme.faintAlpha,
                                                     Theme.on.window.ground, Theme.on.window.ground)),
               "a switch drew " + dot.color);
        compare(line.networkWarning, "");
        line.connecting = false;
        compare(dot.color, Theme.red);
        line.connectionStatus = "connected";
        compare(dot.color, Theme.green);
    }

    // docs/08 §3, docs/16 §5 (#167 assumed 5): silent while connected; firewalled and
    // disconnected are named after the speeds in colour, anonymous mode too, with the advice
    // as a screen reader's description; never while the API itself is down.
    function test_the_network_warning_follows_the_speeds() {
        const line = make();
        verify(!line.networkLabel.visible);
        line.connectionStatus = "firewalled";
        verify(line.networkLabel.visible);
        compare(line.networkLabel.text, "firewalled");
        compare(line.networkLabel.color, Theme.yellow);
        compare(findChild(line, "statusDot").color, Theme.yellow);
        line.listenPort = 26999;
        compare(line.networkLabel.text, "port 26999 not reachable");
        compare(line.networkLabel.Accessible.role, Accessible.AlertMessage);
        verify(line.networkLabel.Accessible.description.indexOf("UPnP") >= 0);
        waitForItemPolished(findChild(line, "statusRow"));
        verify(line.networkLabel.mapToItem(line, 0, 0).x > findChild(line, "statusAlt").mapToItem(line, 0, 0).x);
        line.anonymousWarning = true;
        compare(line.networkText, "port 26999 not reachable · anonymous mode");
        verify(line.networkAdvice.indexOf("private trackers") >= 0);
        verify(line.serverTipText.indexOf("home · qBittorrent 5.2.3 · port 26999 not reachable") === 0);
        line.connectionStatus = "disconnected";
        compare(line.networkLabel.color, Theme.red);
        compare(findChild(line, "statusDot").color, Theme.red);
        line.connected = false;
        compare(line.networkText, "");
        line.connected = true;
        line.syncing = true;
        compare(line.networkWarning, "");
    }

    // docs/31, manual box M14, #78 (#167 assumed 5): off, the glyph alone, named by its set
    // with its tooltip as the description; on, a chip tinted 18 % in the set's colour (C32
    // D6 a); a click opens the presets (D8 a).
    function test_the_alt_speed_chip_moved_here() {
        const line = make({});
        const chip = line.altChip;
        const clicks = spy(line, "altSpeedClicked");
        compare(chip.text, "");
        compare(chip.tooltip, "alt-speed · A");
        compare(chip.Accessible.name, "alt-speed");
        compare(chip.Accessible.description, "alt-speed · A");
        verify(!chip.warn);
        verify(!findChild(chip, "statusAltTint").visible);
        line.altSpeedActive = true;
        compare(chip.text, "alt-speed");
        compare(chip.tooltip, "alt-speed on · A");
        compare(findChild(chip, "statusAltText").color, Theme.on.turtle.yellow);
        const tint = findChild(chip, "statusAltTint");
        verify(tint.visible);
        compare(tint.color, Theme.on.turtle.fill);
        mouseClick(chip);
        compare(clicks.count, 1);
        chip.Accessible.pressAction();
        compare(clicks.count, 2);
    }

    // docs/31 H1: burst names itself and its end in green; from step 2 the word, from 3 the
    // glyph. H2: turtle keeps the yellow with its word. Mixed keeps the limits.
    function test_burst_turtle_and_mixed_sets() {
        const line = make({
                              "altKind": "burst",
                              "altUntil": "07:00",
                              "altSpeedActive": true,
                              "altTooltip": "burst until 07:00, by the schedule · A"
                          });
        const chip = line.altChip;
        compare(chip.glyph, Glyphs.burst);
        compare(chip.text, "burst");
        compare(chip.suffix, "until 07:00");
        compare(chip.tooltip, "burst until 07:00, by the schedule · A");
        compare(chip.Accessible.name, "burst");
        compare(findChild(chip, "statusAltText").color, Theme.on.burst.green);
        compare(findChild(chip, "statusAltTint").color, Theme.on.burst.fill);
        compare(line.altText(2), "burst");
        compare(line.altSuffix(2), "until 07:00");
        compare(line.altText(3), "");
        compare(line.altSuffix(3), "");
        line.altKind = "turtle";
        compare(chip.glyph, Glyphs.altSpeed);
        compare(chip.text, "turtle");
        compare(findChild(chip, "statusAltText").color, Theme.on.turtle.yellow);
        compare(findChild(chip, "statusAltTint").color, Theme.on.turtle.fill);
        line.altKind = "alt";
        compare(chip.text, "alt-speed");
        compare(chip.suffix, "until 07:00");
    }

    // C32 D6 a: while the alternative limits hold them, each speed reads against its cap in
    // the set's colour; off, or with no cap, the speed alone. D2 a: the title bar can take them.
    function test_speeds_against_their_caps() {
        const line = make({
                              "downSpeed": "290 KB/s",
                              "upSpeed": "48 KB/s",
                              "downParts": {
                                  "value": "290",
                                  "cap": "300",
                                  "unit": "KB/s"
                              },
                              "upParts": {
                                  "value": "48",
                                  "cap": "",
                                  "unit": "KB/s"
                              }
                          });
        const down = findChild(line, "statusDown");
        compare(down.text, "↓ 290 KB/s");
        line.altSpeedActive = true;
        line.altKind = "turtle";
        compare(down.text, "↓ 290 <font color=\"" + Theme.yellow + "\">/ 300</font> KB/s");
        compare(findChild(line, "statusUp").text, "↑ 48 KB/s");
        line.altKind = "burst";
        compare(down.text, "↓ 290 <font color=\"" + Theme.green + "\">/ 300</font> KB/s");
        line.speedsShown = false;
        verify(!down.visible);
        verify(!findChild(line, "statusUp").visible);
    }

    // The steps (Theme.statusLineSteps): the lane keeps the name alone from 1, the speeds go
    // short and "? keys" is "?" from 3, and nothing leaves the line.
    function test_the_steps_follow_the_width() {
        const line = make({
                              "altSpeedActive": true
                          });
        const steps = Theme.statusLineSteps;
        for (let i = 0; i < steps.length; ++i) {
            line.width = steps[i];
            compare(line.level, i, "at " + steps[i]);
            line.width = steps[i] - 1;
            compare(line.level, i + 1, "just under " + steps[i]);
        }
        line.width = steps[0];
        compare(findChild(line, "statusServerName").text, "home · qBittorrent 5.2.3");
        line.width = steps[1];
        compare(findChild(line, "statusServerName").text, "home");
        compare(line.altChip.text, "alt-speed");
        compare(findChild(line, "statusDown").text, "↓ 4.21 MB/s");
        line.width = steps[3];
        compare(findChild(line, "statusDown").text, "↓4.21M");
        compare(findChild(line, "statusUp").text, "↑812K");
        compare(findChild(line, "statusKeys").text, "?");
        compare(line.altChip.text, "");
        // A lost server keeps its words at every step: the caller leaves the short form empty.
        line.serverShortText = "";
        line.serverText = "home · isn't answering";
        compare(findChild(line, "statusServerName").text, "home · isn't answering");
    }

    // Narrow, with a long note, the keys stay on the line: the lane and the note elide first.
    function test_nothing_leaves_a_narrow_line() {
        const line = make({
                              "serverSwitchable": true,
                              "noteText": "Field Recordings wasn't moved: qBittorrent can't create or write the folder",
                              "noteMark": "✕",
                              "noteHasDetails": true
                          });
        // Down to the window's floor with the rail open (560 px at base 14, 280 at base 12).
        for (const w of [1400, 1000, 800, 600, 400, 280]) {
            line.width = Theme.space(w);
            waitForItemPolished(findChild(line, "statusRow"));
            const keys = findChild(line, "statusKeys");
            const right = keys.mapToItem(line, 0, 0).x + keys.width;
            verify(right <= line.width - Theme.statusLineInsetEnd + 0.5, "at " + w + " the keys end at "
                   + right + " of " + line.width);
            verify(findChild(line, "statusDot").visible);
        }
    }

    // #79: the figures by their words; #77: ↑ is the seed console's button while it opens it.
    function test_a_screen_reader_hears_the_figures() {
        const line = make({
                              "upNote": "18.4 GB today"
                          });
        const down = findChild(line, "statusDown");
        compare(down.Accessible.role, Accessible.StaticText);
        compare(down.Accessible.name, "download");
        compare(down.Accessible.description, "4.21 MB/s");
        const up = findChild(line, "statusUp");
        compare(up.Accessible.role, Accessible.StaticText);
        compare(up.Accessible.name, "upload");
        compare(up.Accessible.description, "812 KB/s · 18.4 GB today");
        const ups = spy(line, "upClicked");
        up.Accessible.pressAction();
        compare(ups.count, 0);
        line.upOpensSeed = true;
        compare(up.Accessible.role, Accessible.Button);
        compare(up.Accessible.name, "seed console");
        up.Accessible.pressAction();
        compare(ups.count, 1);
        mouseClick(up);
        compare(ups.count, 2);
    }

    // The note slot (M16, docs/35 N8, docs/31 F1, docs/32 N1): the mark's colour, the note's
    // own (accent, sticky foreground, a logged failure yellow), "details" and "· i details".
    function test_the_note_slot() {
        const line = make();
        const note = findChild(line, "footerNote");
        const mark = findChild(line, "footerNoteMark");
        const details = findChild(line, "footerFailureDetails");
        const hint = findChild(line, "footerNoteHint");
        verify(!note.visible);
        line.noteText = "copied";
        verify(note.visible);
        verify(!mark.visible);
        compare(note.color, Theme.accent);
        compare(note.Accessible.role, Accessible.AlertMessage);
        compare(note.Accessible.name, "copied");
        waitForItemPolished(findChild(line, "statusRow"));
        verify(note.mapToItem(line, 0, 0).x > findChild(line, "statusFacts").mapToItem(line, 0, 0).x);
        // With room to spare the note is whole, not elided, whatever fraction of a pixel its
        // words end on.
        verify(!note.truncated);
        for (const words of ["copied", "copied name", "reannounced", "nothing to copy"]) {
            line.noteText = words;
            waitForItemPolished(findChild(line, "statusRow"));
            verify(!note.truncated, words + " elided at " + note.width + " of " + note.implicitWidth);
        }
        line.noteText = "copied";
        line.noteSticky = true;
        line.noteMark = "▲";
        verify(mark.visible);
        compare(mark.color, Theme.green);
        compare(note.color, Theme.foreground);
        line.noteMark = "✕";
        compare(mark.color, Theme.red);
        line.noteHasDetails = true;
        verify(details.visible);
        const toggles = spy(line, "detailsToggled");
        mouseClick(details);
        compare(toggles.count, 1);
        line.noteDetailsOpen = true;
        compare(details.text, "details " + Glyphs.chevronDown);
        line.noteWarn = true;
        compare(note.color, Theme.yellow);
        line.noteHintShown = true;
        verify(hint.visible);
        compare(hint.Accessible.name, "show details");
        const hints = spy(line, "noteHintClicked");
        hint.Accessible.pressAction();
        compare(hints.count, 1);
        line.noteText = "";
        verify(!note.visible && !details.visible && !hint.visible);
    }

    // "? keys" (C24 H10): a button to the `?` sheet, its key in the description.
    function test_keys_open_the_help() {
        const line = make();
        const keys = findChild(line, "statusKeys");
        compare(keys.Accessible.role, Accessible.Button);
        compare(keys.Accessible.name, "keys");
        compare(keys.Accessible.description, "shortcut ?");
        const clicks = spy(line, "keysClicked");
        mouseClick(keys);
        compare(clicks.count, 1);
    }

    // docs/32 D12: the log's face says whether it follows, before "? keys".
    function test_the_log_follow_state() {
        const line = make();
        const follow = findChild(line, "logFollowState");
        verify(!follow.visible);
        line.logFollowShown = true;
        verify(follow.visible);
        compare(follow.text, "● following");
        compare(follow.color, Theme.green);
        line.logFollowing = false;
        compare(follow.text, "○ paused");
        compare(follow.Accessible.name, "paused");
    }

    // The facts: value in the foreground, label dim, each after a `·`; one label for a screen
    // reader.
    function test_the_facts_are_one_label() {
        const line = make({
                              "factsSpoken": "16 torrents, 1.80 TB free, synced now"
                          });
        const facts = findChild(line, "statusFacts");
        compare(facts.Accessible.role, Accessible.StaticText);
        compare(facts.Accessible.name, "16 torrents, 1.80 TB free, synced now");
        line.facts = [];
        verify(!facts.visible);
    }

    // DECISIONS C24 H10: alt held, the server lane shows ctrl+s, with two servers only (D19).
    function test_alt_badges_the_server_lane_with_two_servers() {
        const line = make({
                              "serverSwitchable": false,
                              "keysShown": true
                          });
        const badge = findChild(line, "statusServerKey");
        verify(!badge.visible);
        const width = line.serverLane.width;
        line.serverSwitchable = true;
        verify(badge.visible);
        compare(badge.key, "ctrl+s");
        line.keysShown = false;
        verify(!badge.visible);
        line.keysShown = true;
        waitForItemPolished(line);
        verify(line.serverLane.width >= width);
    }

    // Board 71's saturated case (DECISIONS C60): App.slowDrive's shape.
    function slowDrive() {
        return {
            "folder": "/data/archive",
            "busy": 98,
            "sentence": "/data/archive is 98 % busy: 312 downloading at once, 1 rechecking (412 GB); queueing is off.",
            "queueWords": "queueing is off: every torrent downloads at once",
            "wayOut": "Turn queueing on with a few active: 15 at a time keeps a hard drive writing in long runs.",
            "figures": "214 writes/s · 3.40 MB/s",
            "somethingElse": false,
            "downloading": 312,
            "checking": 1,
            "checkingBytes": 412000000000,
            "moving": 0,
            "uploading": 41,
            "hashes": ["a", "b", "c"]
        };
    }

    // C60 BZ3: the yellow word after the network's warning, with the drive's glyph: "FOLDER
    // 98 % busy", "disk 98 %" from step 2, the glyph alone at step 4; gone when it clears.
    function test_a_saturated_drive_says_so_after_the_network() {
        const line = make({
                              "connectionStatus": "firewalled",
                              "listenPort": 26999
                          });
        const word = line.driveWord;
        verify(!word.visible);
        line.slowDrive = slowDrive();
        waitForItemPolished(findChild(line, "statusRow"));
        verify(word.visible);
        compare(findChild(word, "statusDriveText").text, "/data/archive 98 % busy");
        compare(findChild(word, "statusDriveText").color, Theme.on.warning.yellow);
        compare(findChild(word, "statusDriveGlyph").text, Glyphs.driveBusy);
        compare(findChild(word, "statusDriveTint").color, Theme.on.warning.fill);
        verify(word.mapToItem(line, 0, 0).x > line.networkLabel.mapToItem(line, 0, 0).x);
        verify(word.mapToItem(line, 0, 0).x < findChild(line, "statusFacts").mapToItem(line, 0, 0).x);
        compare(word.Accessible.role, Accessible.Button);
        compare(word.Accessible.name, "/data/archive 98 % busy");
        verify(word.Accessible.description.indexOf("queueing is off") >= 0);

        const steps = Theme.statusLineSteps;
        line.width = steps[1];
        compare(line.driveText, "/data/archive 98 % busy");
        line.width = steps[2];
        compare(line.driveText, "disk 98 %");
        line.width = steps[3];
        compare(line.driveText, "disk 98 %");
        line.width = steps[3] - 1;
        compare(line.level, 4);
        compare(line.driveText, "");
        verify(!findChild(word, "statusDriveText").visible);
        verify(findChild(word, "statusDriveGlyph").visible);
        compare(word.Accessible.name, "/data/archive 98 % busy");

        line.slowDrive = {};
        verify(!word.visible);
        compare(line.driveSlowedText, "");
    }

    // BZ3: the ↓ speed takes a small yellow mark and a tooltip line wherever it is drawn.
    function test_the_down_speed_is_marked_slowed() {
        const line = make();
        const mark = findChild(line, "statusDownSlow");
        verify(!mark.visible);
        line.slowDrive = slowDrive();
        verify(mark.visible);
        compare(mark.color, Theme.yellow);
        compare(line.driveSlowedText, "slowed by /data/archive, 98 % busy");
        compare(findChild(line, "statusDown").Accessible.description, "4.21 MB/s · slowed by /data/archive, 98 % busy");
        waitForItemPolished(findChild(line, "statusRow"));
        const down = findChild(line, "statusDown");
        mouseMove(down, 4, down.height / 2);
        tryVerify(() => line.tip.shown, 2000, "the tip never opened");
        compare(line.tip.text, "4.21 MB/s\nslowed by /data/archive, 98 % busy");
        mouseMove(testCase, testCase.width - 1, 0);
        tryVerify(() => !line.tip.shown);
        line.speedsShown = false;
        verify(!mark.visible);
    }

    // BZ3, BZ6: a click holds the card open above the word, a second lets it go; hovering
    // opens it too; its links are the line's signals and close it.
    function test_the_word_opens_the_card() {
        const line = make({
                              "y": 150,
                              "engineName": "qBittorrent",
                              "driveCheckingSize": "412 GB"
                          });
        line.slowDrive = slowDrive();
        waitForItemPolished(findChild(line, "statusRow"));
        const word = line.driveWord;
        const card = line.driveCard;
        verify(!card.visible);
        // Hover: on over the word, gone a moment after the pointer leaves.
        mouseMove(word, 4, word.height / 2);
        tryVerify(() => card.visible, 1000, "hovering the word opens the card");
        verify(!line.driveCardPinned);
        mouseMove(testCase, testCase.width - 1, 0);
        tryVerify(() => !card.visible, 2000, "the card stays after the pointer left");

        // A click holds it, a second lets it go.
        mouseClick(word);
        verify(line.driveCardPinned);
        verify(card.visible);
        compare(findChild(word, "statusDriveTint").color, Theme.on.turtle.fill);
        verify(card.y + card.height <= 0, "the card sits above the line");
        compare(Math.round(card.x), Math.round(word.mapToItem(line, 0, 0).x));
        compare(card.folder, "/data/archive");
        compare(card.busy, 98);
        compare(card.downloading, 312);
        compare(card.checkingSize, "412 GB");
        compare(card.showCount, 3);
        // Opened from hidden, both links are there (a row hidden by its links' own visibility
        // would never come back).
        verify(card.queueLink.visible);
        verify(card.showLink.visible);
        mouseClick(word);
        verify(!line.driveCardPinned);
        line._driveHoverOpen = false;
        verify(!card.visible);

        // The links: the line's signals, and the card closes.
        const settings = spy(line, "driveQueueSettingsClicked");
        const shows = spy(line, "driveShowClicked");
        word.Accessible.pressAction();
        verify(card.visible);
        card.queueLink.clicked();
        compare(settings.count, 1);
        verify(!card.visible);
        word.Accessible.pressAction();
        card.showLink.clicked();
        compare(shows.count, 1);
        verify(!card.visible);

        // Pinned, a drive that clears takes it away and lets it go.
        word.Accessible.pressAction();
        line.slowDrive = {};
        verify(!card.visible);
        verify(!line.driveCardPinned);
    }

    // DECISIONS C59 PL5 a, PL6 a: on top, the line lies on the idle fill with its hairline
    // under it, and what it opens opens downward: the tips and the drive card. Its parts and
    // its steps are the same.
    function test_menusOpenDown() {
        const foot = make({
                              "y": 150
                          });
        verify(!findChild(foot, "statusLineFill").visible);
        compare(findChild(foot, "statusLineHairline").y, 0);
        verify(foot.tipsAbove);

        const line = make({
                              "atTop": true,
                              "serverSwitchable": true,
                              "engineName": "qBittorrent"
                          });
        const fill = findChild(line, "statusLineFill");
        verify(fill.visible);
        compare(fill.color, Theme.on.idle.fill);
        const hairline = findChild(line, "statusLineHairline");
        compare(hairline.y + hairline.height, line.height);
        verify(!line.tipsAbove);
        compare(line.level, foot.level);

        mouseMove(line.serverLane, 4, line.serverLane.height / 2);
        tryVerify(() => line.tip.shown, 2000, "the tip never opened");
        const lane = line.serverLane.mapToItem(line.tip, 0, 0);
        verify(line.tip.panelItem.y >= lane.y + line.serverLane.height, "the tip opens under the lane");
        mouseMove(testCase, testCase.width - 1, testCase.height - 1);
        tryVerify(() => !line.tip.shown);

        line.slowDrive = slowDrive();
        waitForItemPolished(findChild(line, "statusRow"));
        mouseClick(line.driveWord);
        verify(line.driveCard.visible);
        verify(line.driveCard.y >= line.height, "the card sits under the line");
        mouseClick(line.driveWord);
    }

    // The word gives way on a narrow line: the keys stay on it.
    function test_the_drive_word_never_pushes_the_keys_out() {
        const line = make({
                              "serverSwitchable": true
                          });
        const drive = slowDrive();
        drive.folder = "/run/media/someone/a-very-long-volume-label-for-an-archive-disk";
        line.slowDrive = drive;
        for (const w of [1400, 1000, 800, 600, 400, 280]) {
            line.width = Theme.space(w);
            waitForItemPolished(findChild(line, "statusRow"));
            const keys = findChild(line, "statusKeys");
            const right = keys.mapToItem(line, 0, 0).x + keys.width;
            verify(right <= line.width - Theme.statusLineInsetEnd + 0.5, "at " + w + " the keys end at "
                   + right + " of " + line.width);
            verify(line.driveWord.visible);
        }
    }
}
