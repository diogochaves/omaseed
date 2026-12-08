import QtQuick
import QtTest
import "../../plugin"
import "../../plugin/Status.js" as Status

// DECISIONS C67 WT1–WT3, board 74 §2: the popup's speed block from status objects. Each mode
// lit, the end line in the board's words, the burst chips only while a burst runs, nothing
// pickable while the server doesn't answer, and the bus calls a pick makes.
Item {
    id: stage
    width: 400
    height: 400

    QtObject {
        id: bus
        property var calls: []
        function pickAltSpeed(kind) {
            calls = calls.concat([["PickAltSpeed", kind]]);
        }
        function pickAltSpeedFor(kind, minutes) {
            calls = calls.concat([["PickAltSpeedFor", kind, minutes]]);
        }
    }

    Component {
        id: block
        SpeedMode {
            width: 380
            reachable: true
            service: bus
            green: "green"
            yellow: "yellow"
        }
    }

    function alt(extra) {
        var a = {
            on: false,
            dlLimit: 0,
            upLimit: 0,
            kind: "turtle",
            until: "",
            byHand: false,
            pick: "off",
            limits: {
                off: { dl: 20971520, up: 6291456 },
                turtle: { dl: 2097152, up: 512000 },
                burst: { dl: 0, up: 2097152 }
            },
            burstMinutes: 60,
            then: "normal"
        };
        for (var k in extra)
            a[k] = extra[k];
        return { v: 3, t: 0, speed: { dl: 2076180, up: 513802 }, alt: a };
    }

    TestCase {
        name: "PluginSpeedMode"
        when: windowShown

        function init() {
            bus.calls = [];
        }

        function findAll(item, pred) {
            var out = [];
            if (pred(item))
                out.push(item);
            var kids = item.children || [];
            for (var i = 0; i < kids.length; i++)
                out = out.concat(findAll(kids[i], pred));
            return out;
        }

        function buttons(item) {
            return findAll(item, function (it) {
                return it.visible && it.Accessible.role === Accessible.Button;
            });
        }

        function button(item, name) {
            var found = buttons(item).filter(function (it) {
                return it.Accessible.name === name;
            });
            verify(found.length === 1, "one button named " + name + " (" + found.length + ")");
            return found[0];
        }

        function lit(item) {
            return buttons(item).filter(function (it) {
                return it.Accessible.checked;
            }).map(function (it) {
                return it.Accessible.name;
            });
        }

        function test_modes_lit_data() {
            return [
                { tag: "normal", alt: { pick: "off" }, lit: ["Normal"] },
                { tag: "turtle", alt: { pick: "turtle", on: true }, lit: ["Turtle"] },
                { tag: "burst", alt: { pick: "burst", on: true, kind: "burst", until: "00:40" }, lit: ["Burst", "Burst 1 h"] },
                // An app from before alt.pick: its on and kind.
                { tag: "old turtle", alt: { pick: undefined, on: true, kind: "turtle" }, lit: ["Turtle"] },
                { tag: "old burst", alt: { pick: undefined, on: true, kind: "burst", until: "00:40" }, lit: ["Burst", "Burst 1 h"] }
            ];
        }

        function test_modes_lit(data) {
            var b = createTemporaryObject(block, stage, { status: alt(data.alt) });
            compare(lit(b), data.lit);
        }

        function test_segments_carry_the_limits() {
            var b = createTemporaryObject(block, stage, { status: alt({}) });
            compare(Status.presetLimits(b.status, "off"), "↓ 20 MB/s ↑ 6 MB/s");
            compare(Status.presetLimits(b.status, "turtle"), "↓ 2 MB/s ↑ 500 KB/s");
            compare(Status.presetLimits(b.status, "burst"), "↓ ∞ ↑ 2 MB/s");
            compare(button(b, "Turtle").Accessible.description, "down 2 MB/s up 500 KB/s, shortcut 2");
            compare(button(b, "Normal").Accessible.description, "on, down 20 MB/s up 6 MB/s, shortcut 1");
            // An app from before C67 writes no limits: the segments draw none.
            compare(Status.presetLimits({ alt: { on: false } }, "turtle"), "");
        }

        // Amended 2026-12-08: ↓ over ↑ in every segment, and one height for the three, with
        // Burst's ∞ as with long values that would have wrapped one segment and not another.
        function test_segments_are_one_height_data() {
            return [
                { tag: "infinite burst", limits: { off: { dl: 20971520, up: 6291456 }, turtle: { dl: 2097152, up: 512000 }, burst: { dl: 0, up: 30723277 } } },
                { tag: "long values", limits: { off: { dl: 1048471142, up: 1048471142 }, turtle: { dl: 524288, up: 0 }, burst: { dl: 0, up: 0 } } },
                { tag: "no limits", limits: undefined }
            ];
        }

        function test_segments_are_one_height(data) {
            var b = createTemporaryObject(block, stage, { status: alt({ limits: data.limits }) });
            var segs = ["Normal", "Turtle", "Burst"].map(function (n) {
                return button(b, n);
            });
            compare(segs[1].height, segs[0].height);
            compare(segs[2].height, segs[0].height);
            for (var i = 0; i < 3; i++) {
                var lines = Status.presetLimitLines(b.status, Status.SPEED_MODES[i]);
                if (data.limits === undefined) {
                    compare(lines, []);
                    continue;
                }
                compare(lines.length, 2);
                verify(lines[0].indexOf("↓ ") === 0 && lines[1].indexOf("↑ ") === 0, lines.join("|"));
                var drawn = findAll(segs[i], function (it) {
                    return it.text === lines[0] || it.text === lines[1];
                });
                compare(drawn.length, 2);
                verify(drawn[1].y > drawn[0].y);
            }
            compare(Status.presetLimitLines(b.status, "burst")[0], data.limits === undefined ? undefined : "↓ ∞");
        }

        function test_end_line_data() {
            return [
                { tag: "turtle by the schedule", alt: { pick: "turtle", on: true, until: "07:00" }, line: "turtle until 07:00 · by the schedule" },
                { tag: "turtle by hand, scheduled", alt: { pick: "turtle", on: true, until: "07:00", byHand: true }, line: "turtle until 07:00 · by hand" },
                { tag: "turtle by hand, no schedule", alt: { pick: "turtle", on: true }, line: "turtle · by hand · until you pick another" },
                { tag: "burst then turtle", alt: { pick: "burst", on: true, kind: "burst", until: "00:40", byHand: true, then: "turtle" }, line: "burst until 00:40 · by hand · then turtle, as the schedule has it" },
                { tag: "burst then normal", alt: { pick: "burst", on: true, kind: "burst", until: "17:20", byHand: true }, line: "burst until 17:20 · by hand · then normal" },
                { tag: "burst until stopped", alt: { pick: "burst", on: true, kind: "burst", byHand: true }, line: "burst until you stop it · by hand · then normal" },
                { tag: "normal against the schedule", alt: { pick: "off", until: "23:00", byHand: true }, line: "normal until 23:00 · by hand, against the schedule" },
                { tag: "normal by the schedule", alt: { pick: "off", until: "23:00" }, line: "normal · the schedule turns turtle on at 23:00" },
                { tag: "normal, no schedule", alt: { pick: "off" }, line: "normal · no schedule" }
            ];
        }

        function test_end_line(data) {
            compare(Status.endLineText(alt(data.alt)), data.line);
            var b = createTemporaryObject(block, stage, { status: alt(data.alt) });
            var labels = findAll(b, function (it) {
                return it.visible && it.Accessible.role === Accessible.StaticText && it.Accessible.name === data.line;
            });
            compare(labels.length, 1);
        }

        function test_chips_only_while_bursting() {
            var b = createTemporaryObject(block, stage, { status: alt({ pick: "turtle", on: true, until: "07:00" }) });
            compare(b.targets, ["seg:off", "seg:turtle", "seg:burst"]);
            compare(buttons(b).length, 3);
            b.status = alt({ pick: "burst", on: true, kind: "burst", until: "00:40", byHand: true });
            compare(b.targets, ["seg:off", "seg:turtle", "seg:burst", "len:30", "len:60", "len:0"]);
            compare(buttons(b).length, 6);
            // Until stopped: no end, so "until I stop it" is lit.
            b.status = alt({ pick: "burst", on: true, kind: "burst", until: "", byHand: true });
            compare(lit(b), ["Burst", "Burst until I stop it"]);
        }

        function test_segment_clicks_pick() {
            var b = createTemporaryObject(block, stage, { status: alt({ burstMinutes: 30 }) });
            mouseClick(button(b, "Turtle"));
            mouseClick(button(b, "Normal"));
            mouseClick(button(b, "Burst"));
            compare(bus.calls, [["PickAltSpeed", "turtle"], ["PickAltSpeed", "off"], ["PickAltSpeedFor", "burst", 30]]);
        }

        function test_keys_and_presses_pick() {
            var b = createTemporaryObject(block, stage, { status: alt({ burstMinutes: 0 }) });
            verify(b.pick(Status.SPEED_MODES[1]));
            button(b, "Burst").Accessible.pressAction();
            verify(b.activate("seg:off"));
            compare(bus.calls, [["PickAltSpeed", "turtle"], ["PickAltSpeedFor", "burst", 0], ["PickAltSpeed", "off"]]);
        }

        function test_chips_move_the_end() {
            var b = createTemporaryObject(block, stage, { status: alt({ pick: "burst", on: true, kind: "burst", until: "00:40", byHand: true }) });
            mouseClick(button(b, "Burst 30 min"));
            compare(bus.calls, [["PickAltSpeedFor", "burst", 30]]);
            // The file carries the end, not the length: the chip asked for stays lit.
            compare(lit(b), ["Burst", "Burst 30 min"]);
            verify(b.activate("len:0"));
            compare(bus.calls[1], ["PickAltSpeedFor", "burst", 0]);
            // A burst that ends forgets the asked length.
            b.status = alt({ pick: "off" });
            compare(b.askedMinutes, -1);
        }

        function test_unreachable_is_inert() {
            var b = createTemporaryObject(block, stage, { status: alt({ pick: "burst", on: true, kind: "burst", until: "00:40" }), reachable: false });
            compare(b.targets, []);
            verify(b.opacity < 1);
            mouseClick(button(b, "Turtle"));
            button(b, "Normal").Accessible.pressAction();
            verify(!b.pick("off"));
            verify(!b.setLength(30));
            compare(bus.calls, []);
            var dead = findAll(b, function (it) {
                return it.visible && it.Accessible.role === Accessible.StaticText && it.Accessible.name === Status.SPEED_DEAD_LINE;
            });
            compare(dead.length, 1);
        }
    }
}
