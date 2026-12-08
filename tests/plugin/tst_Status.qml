import QtQuick
import QtTest
import "../../plugin/Status.js" as Status

// #15. What the widget reads off the status file (plugin/STATUS.md, schema v3): the
// not-running rule (Q12, 30 s), the states, the mark, the options' one cross rule, and what
// Add accepts.
TestCase {
    name: "PluginStatus"

    readonly property int now: 1789346626

    function sample() {
        return {
            v: 3,
            t: now - 2,
            server: { name: "home", url: "127.0.0.1:8081", version: "5.2.3", reachable: true, error: "", retryIn: 0 },
            reachable: "connected",
            speed: { dl: 1237319, up: 2422210 },
            alt: { on: false, dlLimit: 1048576, upLimit: 204800 },
            counts: { all: 142, downloading: 6, seeding: 118, completed: 121, stopped: 12, stalled: 3, checking: 1, errored: 0 },
            disk: { free: 1978765344768 },
            sentence: "1 arriving · giving back 2.31 MB/s",
            needsYou: { count: 0, rows: [] },
            arriving: [{ kind: "download", hash: "x", name: "archlinux-2026.10.01-x86_64.iso", meta: "linux · 1.40 GB", fact: "3 min",
                         caption: "to ready", sentence: "48.9 % of 1.40 GB", progress: 0.489 }],
            landed: [{ hash: "r", name: "ubuntu-26.04.1-desktop-amd64.iso", meta: "linux · 6.56 GB", at: now - 720, path: "/data/u.iso" }],
            ask: { open: false, words: "", since: 0 },
            skin: { name: "omarchy", path: "" },
            categories: [{ name: "linux", savePath: "/data/torrents/linux" }, { name: "movies", savePath: "" }],
            add: { savePath: "/data/torrents", autoTmm: true, category: "linux" },
            downloads: []
        };
    }

    function test_parse_rejects_what_is_not_an_object() {
        compare(Status.parse("not json"), null);
        compare(Status.parse("[1,2]"), null);
        compare(Status.parse(""), null);
        compare(Status.parse('{"v":3}').v, 3);
    }

    function test_not_running_when_missing_stale_or_another_schema() {
        compare(Status.state(null, now), "notRunning");
        var s = sample();
        compare(Status.state(s, now), "moving");
        s.t = now - 31;
        compare(Status.state(s, now), "notRunning");
        s.t = now - 30;
        compare(Status.state(s, now), "moving");
        // Q12: v3 only (C67 WT10); a v2 file from an older omaseed reads as not running.
        s.v = 2;
        compare(Status.state(s, now), "notRunning");
        s.v = 4;
        compare(Status.state(s, now), "notRunning");
    }

    function test_states() {
        var s = sample();
        s.speed = { dl: 0, up: 0 };
        compare(Status.state(s, now), "idle");
        // C67 WT8: needs you, not the count in error, is the state.
        s.counts.errored = 2;
        compare(Status.state(s, now), "idle");
        s.needsYou = { count: 2, rows: [] };
        compare(Status.state(s, now), "needsYou");
        s.server.reachable = false;
        compare(Status.state(s, now), "unreachable");
    }

    function test_mark_lights_each_direction() {
        var s = sample();
        var m = Status.markState(s, now);
        verify(m.down && m.up && !m.dim);
        compare(m.square, "plain");
        s.speed.dl = 0;
        m = Status.markState(s, now);
        verify(!m.down && m.up);
        s.alt.on = true;
        compare(Status.markState(s, now).square, "alt");
        s.needsYou = { count: 1, rows: [] };
        compare(Status.markState(s, now).square, "needsYou");
        s.server.reachable = false;
        m = Status.markState(s, now);
        compare(m.square, "unreachable");
        verify(!m.down && !m.up);
        m = Status.markState(null, now);
        verify(m.dim && !m.down && !m.up);
    }

    // omarchy-console's rail moves a widget to its running zone while consoleAwake. With the
    // defaults (and with no options at all): downloads, what needs you, an agent's ask (C67
    // WT11) and an unreachable server.
    function test_console_reading_wakes_on_downloads_and_an_unreachable_server() {
        var defaults = Status.barOptions({});
        verify(defaults.wakeOnDownload);
        verify(!defaults.wakeOnUpload);
        verify(defaults.wakeOnNeedsYou);
        [undefined, defaults].forEach(function(o) {
            var s = sample();
            var r = Status.consoleReading(s, now, o);
            verify(r.awake);
            compare(r.state, "running");
            compare(r.value, "\u2193 1.2M \u2191 2.3M");
            // Seeding alone is the library's background: idle, still with its value.
            s.speed.dl = 0;
            r = Status.consoleReading(s, now, o);
            verify(!r.awake);
            compare(r.state, "");
            compare(r.value, "\u2193 0 \u2191 2.3M");
            // Torrents in error alone (the count, not needs you) do not wake it.
            s.counts.errored = 5;
            verify(!Status.consoleReading(s, now, o).awake);
            // What needs you does, as a failure in the rail's words.
            s.needsYou = { count: 2, rows: [] };
            r = Status.consoleReading(s, now, o);
            verify(r.awake);
            compare(r.state, "failed");
            compare(r.reason, "2 need you");
            s.needsYou = { count: 0, rows: [] };
            // The server out of reach is a failure, with its reason.
            s.server.reachable = false;
            r = Status.consoleReading(s, now, o);
            verify(r.awake);
            compare(r.state, "failed");
            compare(r.reason, "qBittorrent unreachable");
            // No app: idle and quiet.
            r = Status.consoleReading(null, now, o);
            verify(!r.awake);
            compare(r.value, "");
        });
    }

    // docs/27 D14: each switch on its own.
    function test_console_reading_follows_each_wake_switch() {
        var none = Status.barOptions({ wakeOnDownload: false });
        var s = sample();                       // downloading and uploading
        verify(!Status.consoleReading(s, now, none).awake);

        var up = Status.barOptions({ wakeOnDownload: false, wakeOnUpload: true });
        var r = Status.consoleReading(s, now, up);
        verify(r.awake);
        compare(r.state, "running");
        s.speed.up = 0;                         // downloading only: uploads don't see it
        verify(!Status.consoleReading(s, now, up).awake);
        s.speed = { dl: 0, up: 2048 };          // seeding only
        verify(Status.consoleReading(s, now, up).awake);
        verify(!Status.consoleReading(s, now, Status.barOptions({})).awake);

        var needs = Status.barOptions({ wakeOnDownload: false, wakeOnNeedsYou: true });
        s = sample();
        verify(!Status.consoleReading(s, now, needs).awake);
        s.needsYou = { count: 1, rows: [] };
        r = Status.consoleReading(s, now, needs);
        verify(r.awake);
        compare(r.state, "failed");
        compare(r.reason, "1 needs you");
        compare(r.value, "\u2193 1.2M \u2191 2.3M");
        // Off: nothing needs you as far as the rail goes.
        verify(!Status.consoleReading(s, now, Status.barOptions({ wakeOnDownload: false, wakeOnNeedsYou: false })).awake);
    }

    // D15 a: what needs you and a download at once read as the failure; an agent's ask wins
    // over both (C67 WT11), and the same switch turns both off.
    function test_console_reading_needs_you_and_the_ask_win_over_a_download() {
        var s = sample();
        s.needsYou = { count: 3, rows: [] };
        var r = Status.consoleReading(s, now, Status.barOptions({}));
        compare(r.state, "failed");
        compare(r.reason, "3 need you");
        s.ask = { open: true, words: "Claude asks to move 3 torrents to films", since: now - 42 };
        r = Status.consoleReading(s, now, Status.barOptions({}));
        compare(r.state, "failed");
        compare(r.reason, "an agent asks");
        // Switched off (as `omarchy bar set` may store it): the download wakes it as before.
        r = Status.consoleReading(s, now, Status.barOptions({ wakeOnNeedsYou: "false" }));
        compare(r.state, "running");
    }

    // C67 WT11: a saved `wakeOnError` is read as `wakeOnNeedsYou` until that is saved.
    function test_wake_on_needs_you_reads_a_saved_wake_on_error() {
        verify(Status.barOptions({}).wakeOnNeedsYou);
        verify(!Status.barOptions({ wakeOnError: false }).wakeOnNeedsYou);
        verify(!Status.barOptions({ wakeOnError: "false" }).wakeOnNeedsYou);
        verify(Status.barOptions({ wakeOnError: true }).wakeOnNeedsYou);
        verify(Status.barOptions({ wakeOnError: false, wakeOnNeedsYou: true }).wakeOnNeedsYou);
        verify(!Status.barOptions({ wakeOnError: true, wakeOnNeedsYou: false }).wakeOnNeedsYou);
        verify(!("wakeOnError" in Status.barOptions({ wakeOnError: true })));
    }

    // C67 WT11: `recentCount` is read as `landedCount`; `rareSeeds` is gone.
    function test_landed_count_reads_a_saved_recent_count() {
        compare(Status.barOptions({}).landedCount, 3);
        compare(Status.barOptions({ recentCount: 1 }).landedCount, 1);
        compare(Status.barOptions({ recentCount: "0" }).landedCount, 0);
        compare(Status.barOptions({ recentCount: 1, landedCount: 5 }).landedCount, 5);
        compare(Status.barOptions({ landedCount: 9 }).landedCount, 5);
        verify(!("rareSeeds" in Status.barOptions({ rareSeeds: 3 })));
        verify(!("recentCount" in Status.barOptions({ recentCount: 3 })));
    }

    // An unreachable server wakes it whatever the switches say.
    function test_console_reading_unreachable_always_wakes() {
        var off = Status.barOptions({ wakeOnDownload: false, wakeOnUpload: false, wakeOnNeedsYou: false });
        var s = sample();
        s.server.reachable = false;
        var r = Status.consoleReading(s, now, off);
        verify(r.awake);
        compare(r.state, "failed");
        compare(r.reason, "qBittorrent unreachable");
    }

    // C67 WT11: idle hides it, unless turtle or burst is on, anything needs you or an agent
    // asks; an unreachable server always shows.
    function test_hide_when_idle_keeps_news() {
        var s = sample();
        verify(!Status.hiddenWhenIdle(s, now));
        s.speed = { dl: 0, up: 0 };
        verify(Status.hiddenWhenIdle(s, now));
        s.alt = { on: true, pick: "turtle", kind: "turtle" };
        verify(!Status.hiddenWhenIdle(s, now));
        s.alt = { on: true, pick: "burst", kind: "burst" };
        verify(!Status.hiddenWhenIdle(s, now));
        s.alt = { on: false, pick: "off" };
        verify(Status.hiddenWhenIdle(s, now));
        s.needsYou = { count: 1, rows: [] };
        verify(!Status.hiddenWhenIdle(s, now));
        s.needsYou = { count: 0, rows: [] };
        s.ask = { open: true, words: "", since: 0 };
        verify(!Status.hiddenWhenIdle(s, now));
        s.ask = { open: false };
        s.server.reachable = false;
        verify(!Status.hiddenWhenIdle(s, now));
        verify(Status.hiddenWhenIdle(null, now));
    }

    function test_mark_and_speed_never_both_off() {
        var o = Status.barOptions({});
        verify(o.showMark && !o.showSpeed);
        compare(o.speedMetric, "both");
        compare(o.markColor, "directions");
        compare(o.middleClick, "altSpeed");
        compare(o.rightClick, "openApp");
        compare(o.landedCount, 3);
        verify(o.showBadge);
        o = Status.barOptions({ showMark: false, showSpeed: false });
        verify(o.showMark && !o.showSpeed);
        o = Status.barOptions({ showMark: false, showSpeed: true });
        verify(!o.showMark && o.showSpeed);
        o = Status.barOptions({ landedCount: -2, showBadge: "false", middleClick: "pauseAll" });
        compare(o.landedCount, 0);
        verify(!o.showBadge);
        compare(o.middleClick, "altSpeed");
    }

    // Board 74 §4: the server, the mode and its end, the speeds; the sentence, the ask; the
    // click map last.
    function test_tooltip() {
        var s = sample();
        var lines = Status.tooltip(s, now, Status.barOptions({})).split("\n");
        compare(lines, ["home · ↓ 1.18 MB/s · ↑ 2.31 MB/s", "1 arriving · giving back 2.31 MB/s",
                        "L: popup · M: alt-speed · R: omaseed"]);
        s.alt = { on: true, pick: "turtle", kind: "turtle", until: "07:00", byHand: false };
        s.sentence = "2 need you · 2 arriving · giving back 0.49 MB/s";
        s.ask = { open: true, words: "Claude asks to move 3 torrents to films", since: now - 42 };
        lines = Status.tooltip(s, now, Status.barOptions({})).split("\n");
        compare(lines, ["home · turtle until 07:00, by the schedule · ↓ 1.18 MB/s · ↑ 2.31 MB/s",
                        "2 need you · 2 arriving · giving back 0.49 MB/s",
                        "Claude asks to move 3 torrents to films",
                        "L: popup · M: normal · R: omaseed"]);
        s.ask = { open: false };
        s.alt = { on: true, pick: "burst", kind: "burst", until: "00:40", byHand: true };
        lines = Status.tooltip(s, now, Status.barOptions({ middleClick: "none" })).split("\n");
        compare(lines[0], "home · burst until 00:40, by hand · ↓ 1.18 MB/s · ↑ 2.31 MB/s");
        compare(lines[2], "L: popup · R: omaseed");
        s.server.reachable = false;
        s.server.error = "connection refused";
        s.server.retryIn = 7;
        lines = Status.tooltip(s, now, Status.barOptions({})).split("\n");
        compare(lines[0], "home · burst until 00:40, by hand");
        compare(lines[1], "unreachable · connection refused · retrying in 7 s");
        lines = Status.tooltip(null, now, Status.barOptions({})).split("\n");
        compare(lines, ["omaseed is not running", "L: popup · M: alt-speed · R: omaseed"]);
    }

    // #80: the bar button's accessible description says the state in words that change only
    // when the state does, never the speeds the tooltip carries.
    function test_bar_description_is_coarse() {
        var s = sample();
        compare(Status.barDescription(s, now), "home: downloading, uploading");
        s.speed = { dl: 1, up: 0 };
        compare(Status.barDescription(s, now), "home: downloading");
        s.speed = { dl: 0, up: 0 };
        compare(Status.barDescription(s, now), "home: idle");
        s.alt = { on: true, kind: "burst" };
        compare(Status.barDescription(s, now), "home: idle, burst on");
        s.alt = { on: true };
        compare(Status.barDescription(s, now), "home: idle, alternative speed limits on");
        s.needsYou = { count: 2, rows: [] };
        compare(Status.barDescription(s, now), "home: 2 need you, alternative speed limits on");
        s.ask = { open: true, words: "", since: 0 };
        compare(Status.barDescription(s, now), "home: an agent asks, 2 need you, alternative speed limits on");
        s.server.reachable = false;
        compare(Status.barDescription(s, now), "home: unreachable");
        compare(Status.barDescription(null, now), "not running");
    }

    function test_spoken_lines_have_words_for_arrows() {
        compare(Status.spoken("burst · ↓ ∞ · ↑ ∞ · until 07:00"), "burst, down unlimited, up unlimited, until 07:00");
        compare(Status.spoken("· until 07:00"), "until 07:00");
        compare(Status.spoken("→ /data · automatic management"), "to /data, automatic management");
        compare(Status.spoken(""), "");
    }

    function test_server_words_are_not_capitals() {
        var s = sample();
        compare(Status.serverWords(s), "home · qBittorrent 5.2.3");
        compare(Status.serverLine(s), "HOME · QBITTORRENT 5.2.3");
        compare(Status.serverWords(null), "omaseed");
    }

    // DECISIONS C20 (#127): the version gives way first, then "qBittorrent"; the name stays.
    function test_server_line_gives_way_version_first() {
        var s = sample();
        var forms = Status.serverLineForms(s);
        compare(forms, ["HOME · QBITTORRENT 5.2.3", "HOME · QBITTORRENT", "HOME"]);
        compare(forms[0], Status.serverLine(s));
        // One unit a character, for the sums.
        var widths = forms.map(function(f) { return f.length });
        compare(Status.fittingForm(forms, widths, 40), "HOME · QBITTORRENT 5.2.3");
        compare(Status.fittingForm(forms, widths, 24), "HOME · QBITTORRENT 5.2.3");
        compare(Status.fittingForm(forms, widths, 23), "HOME · QBITTORRENT");
        compare(Status.fittingForm(forms, widths, 18), "HOME · QBITTORRENT");
        compare(Status.fittingForm(forms, widths, 17), "HOME");
        // Not even the name: the name, which the popup elides.
        compare(Status.fittingForm(forms, widths, 2), "HOME");
        // No version known: the name is the only form.
        s.server.version = "";
        compare(Status.serverLineForms(s), ["HOME"]);
        compare(Status.serverLineForms(null), ["OMASEED"]);
        compare(Status.fittingForm(["NOT RUNNING"], [80, 0, 0], 40), "NOT RUNNING");
        compare(Status.fittingForm([], [], 40), "");
    }

    // docs/31 D12 (W1–W3): the widget follows the word the app writes. A file from before
    // alt.kind (or a mixed set, "alt") keeps today's yellow alternative limits.
    function test_alt_follows_the_word() {
        var s = sample();
        s.alt.on = true;
        compare(Status.altKind(s), "alt");
        compare(Status.altLine(s), "alternative limits · ↓ 1 MB/s · ↑ 200 KB/s");
        compare(Status.markState(s, now).square, "alt");

        s.alt = { on: true, dlLimit: 0, upLimit: 0, kind: "burst", until: "07:00", byHand: false };
        compare(Status.altKind(s), "burst");
        compare(Status.altLine(s), "burst · ↓ ∞ · ↑ ∞ · until 07:00");
        compare(Status.altLine(s, false), "burst · ↓ ∞ · ↑ ∞");
        compare(Status.altUntilText(s), "· until 07:00");
        compare(Status.markState(s, now).square, "burst");
        var lines = Status.tooltip(s, now, Status.barOptions({})).split("\n");
        compare(lines[0], "home · burst until 07:00, by hand · ↓ 1.18 MB/s · ↑ 2.31 MB/s");
        // C67 WT3: the click flips the last pick, so under burst it says normal.
        compare(lines[2], "L: popup · M: normal · R: omaseed");
        // Off, the click is still named by what it does.
        s.alt.on = false;
        compare(Status.markState(s, now).square, "plain");
        lines = Status.tooltip(s, now, Status.barOptions({ rightClick: "altSpeed", middleClick: "none" })).split("\n");
        compare(lines[2], "L: popup · R: burst");

        s.alt = { on: true, dlLimit: 10240, upLimit: 10240, kind: "turtle", until: "", byHand: false };
        compare(Status.altLine(s), "turtle · ↓ 10 KB/s · ↑ 10 KB/s");
        compare(Status.altUntilText(s), "");
        compare(Status.markState(s, now).square, "alt");
        // Not running: today's words in the click map.
        lines = Status.tooltip(null, now, Status.barOptions({})).split("\n");
        compare(lines[1], "L: popup · M: alt-speed · R: omaseed");
        // Settings keeps "alt-speed" as the option's name.
        var middle = Status.settingRows().find(function(row) { return row.key === "middleClick" });
        compare(middle.options[0][1], "alt-speed");
    }

    function test_server_line() {
        compare(Status.serverLine(sample()), "HOME · QBITTORRENT 5.2.3");
    }

    function test_addable_keeps_torrent_sources_only() {
        var got = Status.addable("hello\nmagnet:?xt=urn:btih:ABC&dn=Big+Buck\n https://x.org/a.torrent \n"
                                 + "file:///home/me/Downloads/My%20file.torrent\n/home/me/b.torrent\n/home/me/notes.txt");
        compare(got.length, 4);
        compare(got[0], "magnet:?xt=urn:btih:ABC&dn=Big+Buck");
        compare(got[1], "https://x.org/a.torrent");
        compare(got[2], "/home/me/Downloads/My file.torrent");
        compare(got[3], "/home/me/b.torrent");
        compare(Status.sourceKind(got[0]), "magnet");
        compare(Status.sourceKind(got[1]), "link");
        compare(Status.sourceKind(got[2]), "file");
    }

    // #148: a bare info hash from a paste is the magnet it stands for; the clipboard probe
    // (no second argument, or false) leaves it, as a commit id looks the same.
    function test_addable_takes_a_bare_info_hash_from_a_paste_only() {
        var v1 = "aabbccddeeff00112233445566778899aabbccdd"
        var v2 = "0703e91a4e92560200a851c3f8e8283077f2333510bd3723bbaa367577fff0af"
        var text = v1.toUpperCase() + "\n  VK54ZXPO74ABCIRTIRKWM54ITGVLXTG5 \n" + v2
                + "\nmagnet:?xt=urn:btih:ABC&dn=Big+Buck"
        var pasted = Status.addable(text, true)
        compare(pasted.length, 4)
        compare(pasted[0], "magnet:?xt=urn:btih:" + v1)
        // The same hash in base32 (RFC 4648).
        compare(pasted[1], "magnet:?xt=urn:btih:" + v1)
        compare(pasted[2], "magnet:?xt=urn:btmh:1220" + v2)
        compare(pasted[3], "magnet:?xt=urn:btih:ABC&dn=Big+Buck")

        compare(Status.addable(text, false), ["magnet:?xt=urn:btih:ABC&dn=Big+Buck"])
        compare(Status.addable(text), ["magnet:?xt=urn:btih:ABC&dn=Big+Buck"])

        // Standing alone, in the forms the app reads, and nothing else.
        var none = [v1.slice(1), v1 + "a", v2.slice(1), v2 + "a", "commit " + v1, v1 + " " + v1,
                    "https://x.org/" + v1, "vk54zxpo74abcirtirkwm54itgvlxtg5",
                    "Vk54ZXPO74ABCIRTIRKWM54ITGVLXTG5", "VK54ZXPO74ABCIRTIRKWM54ITGVLXTG1",
                    v1.slice(1) + "g"]
        for (var i = 0; i < none.length; i++) {
            compare(Status.infoHashMagnet(none[i]), "", none[i])
            verify(Status.addable(none[i], true).every(function(s) { return !/^magnet:\?xt=urn:bt(ih|mh):[0-9a-f]+$/.test(s) }), none[i])
        }
    }

    // `omarchy bar set` without --json stores text: the widget reads it as meant (docs/21).
    function test_options_read_text_values() {
        var o = Status.barOptions({ showSpeed: "true", showMark: "false", hideWhenIdle: "true",
                                    landedCount: "4", wakeOnNeedsYou: "false" });
        compare(o.showSpeed, true);
        compare(o.showMark, false);
        compare(o.hideWhenIdle, true);
        compare(o.landedCount, 4);
        compare(o.wakeOnNeedsYou, false);
        compare(Status.barOptions({ showMark: "nonsense" }).showMark, true);
    }

    function test_setting_rows_are_the_manifests_twelve() {
        var rows = Status.settingRows();
        var keys = rows.map(function(r) { return r.key });
        compare(keys, ["showMark", "showSpeed", "speedMetric", "markColor", "hideWhenIdle", "showBadge",
                       "middleClick", "rightClick", "landedCount",
                       "wakeOnDownload", "wakeOnUpload", "wakeOnNeedsYou"]);
        // The rail's three are the last group, switches, with a line saying who reads them.
        compare(rows[9].group, "omarchy-console's rail");
        compare(rows[11].group, "omarchy-console's rail");
        compare(rows[10].type, "bool");
        verify(Status.settingGroupNote("omarchy-console's rail").indexOf("unreachable always wakes it") >= 0);
        compare(Status.settingGroupNote("In the bar"), "");
        // A switch flips, and a value stored as text by `omarchy bar set` reads the same.
        compare(Status.settingStep(rows[10], Status.barOptions({}), 1), true);
        compare(Status.settingStep(rows[9], Status.barOptions({}), 1), false);
        compare(Status.settingStep(rows[11], Status.barOptions({}), 1), false);
        verify(Status.barOptions({ wakeOnUpload: "true" }).wakeOnUpload);
    }

    // Every key of the manifest's schema is a row and every row a key there, with the same defaults.
    function test_manifest_and_rows_agree() {
        var xhr = new XMLHttpRequest();
        xhr.open("GET", Qt.resolvedUrl("../../plugin/manifest.json"), false);
        xhr.send();
        var manifest = JSON.parse(xhr.responseText);
        var schemaKeys = manifest.barWidget.schema.map(function(e) { return e.key });
        var rowKeys = Status.settingRows().map(function(r) { return r.key });
        compare(rowKeys.slice().sort(), schemaKeys.slice().sort());
        var defaults = Status.barOptions({});
        for (var k in manifest.barWidget.defaults)
            compare(defaults[k], manifest.barWidget.defaults[k], k);
    }

    function test_the_last_of_mark_and_speed_cannot_be_switched_off() {
        var rows = Status.settingRows();
        var mark = rows[0], speed = rows[1], metric = rows[2];
        var cfg = Status.barOptions({});
        verify(Status.settingLocked(mark, cfg));
        compare(Status.settingStep(mark, cfg, 1), null);
        verify(Status.settingDetail(mark, cfg).indexOf("switch the speed on first") >= 0);
        // The direction means nothing with the speed off.
        verify(Status.settingInactive(metric, cfg));
        compare(Status.settingStep(metric, cfg, 1), null);
        compare(Status.settingDetail(metric, cfg), "with the speed on");

        compare(Status.settingStep(speed, cfg, 1), true);
        cfg = Status.barOptions({ showSpeed: true });
        verify(!Status.settingLocked(mark, cfg));
        compare(Status.settingStep(mark, cfg, 1), false);
        cfg = Status.barOptions({ showSpeed: true, showMark: false });
        verify(Status.settingLocked(speed, cfg));
        compare(Status.settingStep(speed, cfg, 1), null);
    }

    function test_steps_wrap_picks_and_stop_numbers() {
        var rows = Status.settingRows();
        var cfg = Status.barOptions({ showSpeed: true });
        compare(Status.settingStep(rows[2], cfg, 1), "down");   // both → down (wraps)
        compare(Status.settingStep(rows[2], cfg, -1), "up");
        compare(Status.settingStep(rows[5], cfg, 1), false);    // showBadge, on by default
        compare(Status.settingStep(rows[6], cfg, 1), "openApp");
        compare(Status.settingStep(rows[8], cfg, 1), 4);
        compare(Status.settingStep(rows[8], cfg, -1), 2);
        compare(Status.settingStep(rows[8], Status.barOptions({ landedCount: 5 }), 1), null);
        compare(Status.settingStep(rows[8], Status.barOptions({ landedCount: 0 }), -1), null);
    }

    function test_settings_with_keeps_the_rest_of_the_entry() {
        var next = Status.settingsWith({ id: "chaves.omaseed", showSpeed: true, other: 1 }, "markColor", "single");
        compare(next, { showSpeed: true, other: 1, markColor: "single" });
        compare(Status.settingsWith(null, "showSpeed", false), { showSpeed: false });
    }

    // docs/33 §11 (D24, #73): the servers and the shared menu the app writes within v2.
    function menuSample() {
        var status = sample();
        status.servers = [
            { id: "a", name: "public", current: false, state: "ok", count: 0, seen: now - 60, reason: "" },
            { id: "b", name: "private", current: true, state: "ok", count: 4, seen: now, reason: "" },
            { id: "c", name: "seedbox", current: false, state: "refused", count: -1, seen: now - 600, reason: "sign-in refused" }
        ];
        status.menu = [
            { id: "servers", label: "servers", kind: "caption", checked: false, enabled: false, detail: "", urgent: false },
            { id: "server:a", label: "public", kind: "radio", checked: false, enabled: true, detail: "0 torrents", urgent: false },
            { id: "server:b", label: "private", kind: "radio", checked: true, enabled: true, detail: "4 torrents", urgent: false },
            { id: "server:c", label: "seedbox", kind: "radio", checked: false, enabled: true, detail: "sign-in refused", urgent: true },
            { id: "separator:servers", label: "", kind: "separator", checked: false, enabled: false, detail: "", urgent: false },
            { id: "alt-speed", label: "Alternative Speed Limits", kind: "check", checked: false, enabled: true, detail: "", urgent: false },
            // The app writes one of these two at a time (C36 M10); both here give the cursor a
            // disabled row to skip, as pause is while its stop is on its way.
            { id: "pause", label: "Pause Torrents", kind: "action", checked: false, enabled: false, detail: "", urgent: false },
            { id: "resume", label: "Resume Torrents", kind: "action", checked: false, enabled: true, detail: "", urgent: false },
            { id: "separator:actions", label: "", kind: "separator", checked: false, enabled: false, detail: "", urgent: false },
            { id: "add", label: "Add Torrent…", kind: "action", checked: false, enabled: true, detail: "", urgent: false },
            { id: "future", label: "Something New", kind: "action", checked: false, enabled: true, detail: "", urgent: false },
            { id: "odd", label: "?", kind: "slider", checked: false, enabled: true, detail: "", urgent: false },
            { id: "separator:quit", label: "", kind: "separator", checked: false, enabled: false, detail: "", urgent: false },
            { id: "quit", label: "Quit omaseed", kind: "action", checked: false, enabled: true, detail: "", urgent: false }
        ];
        return status;
    }

    function test_an_app_without_the_menu_shows_the_popup_as_before() {
        var status = sample();
        compare(Status.servers(status).length, 0);
        verify(!Status.canSwitch(status));
        compare(Status.menuRows(status).length, 0);
        compare(Status.menuRows(null, "servers").length, 0);
    }

    function test_the_servers_and_the_switch() {
        var status = menuSample();
        compare(Status.servers(status).length, 3);
        verify(Status.canSwitch(status));
        status.servers = [status.servers[1]];
        verify(!Status.canSwitch(status)); // D19: one server never offers to switch
    }

    function test_the_menu_is_drawn_as_written() {
        var rows = Status.menuRows(menuSample());
        var ids = rows.map(function(r) { return r.id; });
        // A row the widget never heard of is drawn; a kind it cannot draw is left out.
        compare(ids, ["servers", "server:a", "server:b", "server:c", "separator:servers", "alt-speed", "pause",
                      "resume", "separator:actions", "add", "future", "separator:quit", "quit"]);
        // The cursor skips captions, separators and disabled rows.
        compare(Status.menuTargets(rows), [1, 2, 3, 5, 7, 9, 10, 12]);
        var servers = Status.menuRows(menuSample(), "servers");
        compare(servers.map(function(r) { return r.id; }), ["server:a", "server:b", "server:c"]);
        verify(servers[1].checked);
        verify(servers[2].urgent);
    }

    function test_separators_never_lead_trail_or_double() {
        var status = menuSample();
        status.menu = [status.menu[4], status.menu[5], status.menu[8], status.menu[12], status.menu[13], status.menu[12]];
        compare(Status.menuRows(status).map(function(r) { return r.kind; }), ["check", "separator", "action"]);
    }

    function test_what_a_pick_does() {
        compare(Status.menuEffect("server:b"), "switch");
        compare(Status.menuServerId("server:b"), "b");
        compare(Status.menuServerId("add"), "");
        compare(Status.menuEffect("alt-speed"), "stay");
        compare(Status.menuEffect("pause"), "stay");
        compare(Status.menuEffect("resume"), "stay");
        // An app before C36 M10 writes these in their place.
        compare(Status.menuEffect("stop-all"), "stay");
        compare(Status.menuEffect("start-all"), "stay");
        compare(Status.menuEffect("add"), "close");
        compare(Status.menuEffect("settings"), "close");
        compare(Status.menuEffect("quit"), "close");
        compare(Status.menuKey("alt-speed"), "A");
        compare(Status.menuKey("add"), "");
        compare(Status.menuKey("quit"), "");
    }

    // C67 WT8: a count at the mark's corner while anything needs you, "?" while an agent
    // asks; the square urgent only for needs you, else the mode's outline.
    function test_the_marks_corner() {
        var s = sample();
        var m = Status.markState(s, now);
        compare(m.badge, "");
        verify(!m.ask);
        s.alt = { on: true, pick: "turtle", kind: "turtle" };
        s.needsYou = { count: 2, rows: [] };
        m = Status.markState(s, now);
        compare(m.badge, "2");
        compare(m.square, "needsYou");
        s.needsYou = { count: 140, rows: [] };
        compare(Status.markState(s, now).badge, "99+");
        s.needsYou = { count: 0, rows: [] };
        s.ask = { open: true, words: "", since: 0 };
        m = Status.markState(s, now);
        compare(m.badge, "?");
        verify(m.ask);
        compare(m.square, "alt");
        s.needsYou = { count: 2, rows: [] };
        compare(Status.markState(s, now).badge, "?");
        compare(Status.markState(null, now).badge, "");
    }

    // C67 WT5: needs you, up to three rows by name, then "and N more in omaseed ›".
    function test_needs_you_rows_and_the_rest() {
        var s = sample();
        compare(Status.needsYouRows(s), []);
        compare(Status.needsYouMoreText(s), "");
        var row = function(h) {
            return { hash: h, name: "n" + h, meta: "films · 2.10 GB", fact: "missing files", caption: "needs you",
                     sentence: "Its files aren't where qBittorrent left them.", fix: "problem:locate", fixWords: "locate…" };
        };
        s.needsYou = { count: 5, rows: [row("a"), row("b"), row("c")] };
        var rows = Status.needsYouRows(s);
        compare(rows.map(function(r) { return r.key; }), ["needs:a", "needs:b", "needs:c"]);
        compare([rows[0].glyph, rows[0].name, rows[0].meta, rows[0].fact, rows[0].caption, rows[0].progress],
                ["!", "na", "films · 2.10 GB", "missing files", "needs you", -1]);
        compare(Status.needsYouMore(s), 2);
        compare(Status.needsYouMoreText(s), "and 2 more in omaseed ›");
        compare(Status.needsYouAside(s), "5 fixes wait");
        s.needsYou = { count: 1, rows: [row("a")] };
        compare(Status.needsYouMoreText(s), "");
        compare(Status.needsYouAside(s), "1 fix waits");
    }

    // C67 WT5: arriving downloads (a cursor stop each) and the app's jobs (none).
    function test_arriving_rows() {
        var s = sample();
        s.arriving = s.arriving.concat([
            { kind: "move", job: "folder", name: "films", meta: "to /data/films-new", fact: "52 %", caption: "moving", sentence: "21 of 34", progress: 0.52 },
            { kind: "recheck", job: "recheck", name: "rechecks", meta: "", fact: "2 left", caption: "checking", sentence: "", progress: -1 }]);
        var rows = Status.arrivingRows(s);
        compare(rows.map(function(r) { return [r.key, r.glyph, r.progress]; }),
                [["arr:x", "↓", 0.489], ["", "→", 0.52], ["", "↻", -1]]);
        compare(rows[0].sentence, "48.9 % of 1.40 GB");
        compare(Status.arrivingRows(null), []);
    }

    // C67 WT5: today's landed, `landedCount` of them, at what time; ↵ opens the folder.
    function test_landed_rows() {
        var s = sample();
        var d = new Date((now - 720) * 1000);
        var hhmm = (d.getHours() < 10 ? "0" : "") + d.getHours() + ":" + (d.getMinutes() < 10 ? "0" : "") + d.getMinutes();
        var rows = Status.landedRows(s, 3);
        compare(rows.length, 1);
        compare([rows[0].key, rows[0].glyph, rows[0].fact, rows[0].caption, rows[0].sentence],
                ["landed:r", "✓", hhmm, "landed", "in linux · ↵ opens its folder"]);
        compare(Status.landedRows(s, 0), []);
        s.landed[0].meta = "6.56 GB";
        compare(Status.landedRows(s, 3)[0].sentence, "↵ opens its folder");
    }

    // C67 WT5: one line while every group is empty.
    function test_the_calm_line() {
        var s = sample();
        s.arriving = [];
        compare(Status.calmLine(s), "nothing arriving · 1 landed today");
        s.landed = [];
        compare(Status.calmLine(s), "nothing arriving · nothing landed today");
        s.paused = { count: 14 };
        compare(Status.calmLine(s), "14 held by Pause Torrents · nothing arriving · nothing landed today");
    }

    // C67 WT7: the ask's words and its wait.
    function test_the_ask() {
        var s = sample();
        verify(!Status.askOpen(s));
        s.ask = { open: true, words: "Claude asks to move 3 torrents to films", since: now - 42 };
        verify(Status.askOpen(s));
        compare(Status.askWords(s), "Claude asks to move 3 torrents to films");
        compare(Status.askWait(s, now), "0:42");
        compare(Status.askWaitLine(s, now), "waiting 0:42 · answered in the ask window");
        compare(Status.askWait(s, now + 3600), "1:00:42");
        s.ask = { open: true, words: "", since: 0 };
        compare(Status.askWords(s), "an agent asks");
        compare(Status.askWaitLine(s, now), "answered in the ask window");
    }
}
