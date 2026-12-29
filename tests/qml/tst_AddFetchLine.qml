import QtQuick
import QtTest
import Omaseed.Kit
import Omaseed.Views

// #44. `Views/AddFetchLine.qml`: the add sheet's Files row while a magnet's list is not in yet
// (docs/29 §4, F1, F3-F5, F7, F8), one phase at a time.
TestCase {
    id: testCase

    name: "AddFetchLine"
    visible: true
    when: windowShown

    Component {
        id: lineComponent

        AddFetchLine {
            serverName: "box"
            width: 560
        }
    }

    function make(phase, seconds, kind) {
        return createTemporaryObject(lineComponent, testCase, {
                                         "phase": phase,
                                         "seconds": seconds || 0,
                                         "kind": kind || "magnet"
                                     });
    }

    // D2 a and D11 a: a quick answer, the tree, an old server, a refused source: nothing.
    function test_only_the_waits_show() {
        for (const phase of ["", "idle", "quiet", "done", "unsupported", "failed"]) {
            const line = testCase.make(phase);
            compare(line.shown, false, phase);
            compare(line.visible, false, phase);
            compare(line.summaryText, "", phase);
        }
        for (const phase of ["waiting", "fetching", "slow", "never", "private"]) {
            const line = testCase.make(phase);
            compare(line.shown, true, phase);
            compare(line.visible, true, phase);
            verify(line.headline.length > 0, phase);
            verify(line.lines.length > 0, phase);
            verify(line.height > 0, phase);
        }
    }

    function test_the_seconds_read_as_the_board_writes_them() {
        const line = testCase.make("fetching");
        compare(line.durationText(0), "0 s");
        compare(line.durationText(3), "3 s");
        compare(line.durationText(59), "59 s");
        compare(line.durationText(60), "1 min");
        compare(line.durationText(72), "1 min 12 s");
        compare(line.durationText(185), "3 min 5 s");
    }

    // F1: one line where the tree will be, the seconds in the head.
    function test_fetching() {
        const line = testCase.make("fetching", 3);
        compare(line.summaryText, "fetching · 3 s");
        compare(line.summaryWarn, false);
        compare(line.glyph, Glyphs.lookup);
        // On the line's 4 % block: the dim role as it reads there (DECISIONS C30 F1).
        compare(line.glyphColor, Theme.on.idle.dimForeground);
        compare(line.headline, "Asking qBittorrent for the file list");
        compare(line.lines.length, 1);
        verify(line.lines[0].indexOf("usually in a few seconds") > 0);
    }

    // Board 47 G (C25 K26): Deluge looks a magnet up too, and the line names it; it stops
    // looking once the sheet lets go, unlike qBittorrent.
    function test_the_line_names_the_engine_asked() {
        const line = testCase.make("fetching", 3);
        line.engineName = "Deluge";
        compare(line.headline, "Asking Deluge for the file list");
        const never = testCase.make("never", 70);
        never.engineName = "Deluge";
        compare(never.lines[1], "Deluge stops looking soon after you close this sheet.");
    }

    // #392: "add stopped" is a paused add on Deluge, which gets no list until it is started.
    function test_add_stopped_on_deluge_waits_for_a_start() {
        for (const phase of ["slow", "never"]) {
            const line = testCase.make(phase, 70);
            verify(line.lines[0].indexOf("until its list arrives") > 0 || line.lines[0].indexOf("as soon as its list arrives") > 0, phase);
            line.engineName = "Deluge";
            verify(line.lines[0].indexOf("list arrives") < 0, phase);
            verify(line.lines[0].indexOf("adds it stopped, and Deluge gets its list only once you start it.") > 0, phase);
        }
    }

    // #193: an add pressed before the list waits for it, and the line says why; at F4 it
    // has gone, and a link never waits.
    function test_an_add_waiting_for_the_list() {
        for (const phase of ["fetching", "slow"]) {
            const line = testCase.make(phase, 4);
            line.addWaiting = true;
            compare(line.lines.length, 1, phase);
            verify(line.lines[0].indexOf("goes out as soon as the list is in") > 0, phase);
            verify(line.lines[0].indexOf("qBittorrent 5.3") > 0, phase);
            // #405: the crash is qBittorrent's; on Deluge the add only waits.
            line.engineName = "Deluge";
            compare(line.lines.length, 1, phase);
            verify(line.lines[0].indexOf("goes out as soon as the list is in, or after a minute without one.") > 0, phase);
            verify(line.lines[0].indexOf("qBittorrent") < 0, phase);
        }
        const never = testCase.make("never", 61);
        never.addWaiting = true;
        verify(never.lines[0].indexOf("goes out as soon as") < 0);
        const link = testCase.make("fetching", 2, "url");
        link.addWaiting = true;
        verify(link.lines[0].indexOf("goes out as soon as") < 0);
    }

    // F3: from 10 s, the two ways out.
    function test_still_looking() {
        const line = testCase.make("slow", 24);
        compare(line.summaryText, "still looking · 24 s");
        compare(line.glyph, Glyphs.lookupSlow);
        compare(line.glyphColor, Theme.yellow);
        compare(line.headline, "No peer has sent the file list yet");
        verify(line.lines[0].indexOf("Some magnets take minutes.") === 0);
        verify(line.lines[0].indexOf("enter") > 0);
        verify(line.lines[0].indexOf("shift+enter") > 0);
    }

    // F4: from 60 s, yellow, and what closing leaves behind (D6 a).
    function test_may_never_come() {
        const line = testCase.make("never", 72);
        compare(line.summaryText, "no list after 1 min 12 s");
        compare(line.summaryWarn, true);
        compare(line.glyph, Glyphs.lookupNever);
        compare(line.glyphColor, Theme.yellow);
        compare(line.headline, "The file list may never come");
        compare(line.lines.length, 2);
        verify(line.lines[0].indexOf("A magnet nobody seeds never gets one.") === 0);
        compare(line.lines[1], "qBittorrent goes on looking until it restarts, even after you close this sheet.");
    }

    // F5: the host, and the .torrent to use instead.
    function test_a_private_tracker() {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "phase": "private",
                                               "privateHost": "tracker.privatesite.example"
                                           });
        compare(line.summaryText, "private tracker");
        compare(line.glyph, Glyphs.privateTracker);
        compare(line.glyphColor, Theme.magenta);
        compare(line.headline, "A private tracker's magnet: no file list before adding");
        verify(line.lines[0].indexOf("tracker.privatesite.example") > 0);
        verify(line.lines[0].indexOf(".torrent") > 0);
        compare(line.lines[1], "Added from this magnet, it may stay at \"metadata\" for good.");
    }

    // F7: handed over before the server answered.
    function test_waiting_for_the_server() {
        const line = testCase.make("waiting");
        compare(line.summaryText, "waiting for box");
        compare(line.headline, "Connecting to box");
        verify(line.lines[0].indexOf("it goes out once the server is up") > 0);
    }

    function group(line, name) {
        return findChild(line, name);
    }

    // DECISIONS C57 AX10: the three groups in every wait the list may still end.
    function test_each_wait_has_its_groups() {
        for (const phase of ["waiting", "fetching", "slow", "never"]) {
            const line = testCase.make(phase, 12);
            line.linkName = "Night Train (1959)";
            line.trackerCount = 2;
            compare(line.showKnown, true, phase);
            compare(line.showComing, true, phase);
            verify(testCase.group(line, "addFetchKnown").visible, phase);
            verify(testCase.group(line, "addFetchComing").visible, phase);
            verify(testCase.group(line, "addFetchMeanwhile").visible, phase);
            compare(line.knownItems.length, 2, phase);
            compare(line.knownItems[0].text, "Night Train (1959)", phase);
            compare(line.knownItems[0].note, "the link's name", phase);
            compare(line.knownItems[1].text, "2 trackers · not in your library", phase);
            compare(line.knownItems[1].note, "About, below", phase);
            compare(line.comingItem.text, "its size, then the free line checks the room", phase);
            compare(line.comingItem.note, "its files and kinds · the program check", phase);
            // C5's words stand, inside meanwhile.
            compare(line.meanwhile.length, line.lines.length, phase);
            verify(line.meanwhile[0].endsWith(line.lines[0]), phase);
        }
    }

    // Meanwhile is led by "Fill in the left" while what is picked there can still meet the list.
    function test_meanwhile_leads_with_the_left_while_the_list_may_come() {
        const lead = "Fill in the left: what you pick there stays when the list comes.";
        for (const phase of ["waiting", "fetching", "slow"]) {
            const line = testCase.make(phase, 5);
            compare(line.meanwhileLead, lead, phase);
            verify(line.meanwhile[0].indexOf(lead + " ") === 0, phase);
        }
        // F4: it may never come; #193: the add is already out.
        compare(testCase.make("never", 70).meanwhileLead, "");
        const waiting = testCase.make("fetching", 4);
        waiting.addWaiting = true;
        compare(waiting.meanwhileLead, "");
        verify(waiting.meanwhile[0].indexOf("goes out as soon as the list is in") > 0);
    }

    function test_no_name_in_the_link() {
        const line = testCase.make("fetching", 2);
        compare(line.knownItems[0].text, "no name in the link");
        compare(line.knownItems[0].note, "");
        compare(line.knownItems[1].text, "no trackers in the link · not in your library");
        line.trackerCount = 1;
        line.inLibrary = true;
        compare(line.knownItems[1].text, "1 tracker · already in your library");
    }

    // AX6's guess, pointing left; none, no line.
    function test_a_guess_points_left() {
        const line = testCase.make("slow", 20);
        compare(line.knownItems.length, 2);
        line.guessText = "category guessed: films";
        compare(line.knownItems.length, 3);
        compare(line.knownItems[2].text, "category guessed: films");
        compare(line.knownItems[2].note, "from its tracker, on the left");
        const items = Array.from(findChild(line, "addFetchKnown").children).filter(child => child.objectName === "addFetchKnownItem");
        compare(items.length, 3);
        verify(items[2].spoken.indexOf("on the left") > 0);
    }

    // F5: the list never comes before the add, so nothing is coming with it.
    function test_a_private_magnet_has_no_coming_group() {
        const line = testCase.make("private");
        line.linkName = "Night Train (1959)";
        compare(line.showKnown, true);
        compare(line.showComing, false);
        verify(testCase.group(line, "addFetchKnown").visible);
        verify(!testCase.group(line, "addFetchComing").visible);
        verify(testCase.group(line, "addFetchMeanwhile").visible);
        compare(line.meanwhileLead, "");
        compare(line.meanwhile, line.lines);
    }

    // A link's .torrent is not in yet: nothing is known of it (D8).
    function test_a_link_knows_nothing_yet() {
        const line = testCase.make("fetching", 2, "url");
        compare(line.showKnown, false);
        compare(line.knownItems.length, 0);
        verify(!testCase.group(line, "addFetchKnown").visible);
        verify(testCase.group(line, "addFetchComing").visible);
    }

    // The seconds turn yellow at a minute.
    function test_the_seconds_turn_yellow_at_a_minute() {
        for (const phase of ["fetching", "slow"]) {
            compare(testCase.make(phase, 59).summaryWarn, false, phase);
            compare(testCase.make(phase, 60).summaryWarn, true, phase);
        }
        compare(testCase.make("never", 60).summaryWarn, true);
        compare(testCase.make("waiting", 90).summaryWarn, false);
        compare(testCase.make("private", 90).summaryWarn, false);
    }

    // F8: a link to a .torrent, which qBittorrent downloads; a dead one never says so.
    function test_a_link() {
        const fetching = testCase.make("fetching", 2, "url");
        compare(fetching.summaryText, "downloading the .torrent · 2 s");
        compare(fetching.headline, "qBittorrent is downloading the .torrent from the link");
        const slow = testCase.make("slow", 30, "url");
        compare(slow.headline, "The link hasn't answered");
        verify(slow.lines[0].indexOf("qBittorrent doesn't report a failed download here.") === 0);
        const never = testCase.make("never", 90, "url");
        compare(never.summaryText, "no answer after 1 min 30 s");
        compare(never.headline, "The link hasn't answered");
        compare(never.lines.length, 2);
    }
}
