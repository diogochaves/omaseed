import QtQuick
import QtTest
import Omaseed.Kit

// DECISIONS C58 SB3, SB5 (board 69 `.hs`): a group's health strip, a piece per health that
// holds bytes, as wide as its bytes, in the six healths' order and colours.
TestCase {
    id: testCase

    height: 100
    name: "HealthStrip"
    visible: true
    when: windowShown
    width: 400

    Component {
        id: stripComponent

        HealthStrip {}
    }

    function split(bytes: var): var {
        const out = {};
        for (const word of ["wellSeeded", "thin", "alone", "notCounted", "unknown", "incomplete"])
            out[word] = {
                "count": bytes[word] !== undefined ? 1 : 0,
                "bytes": bytes[word] ?? 0
            };
        return out;
    }

    function test_pieces_are_as_wide_as_their_bytes() {
        const gap = Theme.spaceHealthGap;
        const strip = createTemporaryObject(stripComponent, testCase, {
                                                "width": 300 + 2 * gap,
                                                "health": testCase.split({
                                                                             "wellSeeded": 600,
                                                                             "alone": 300,
                                                                             "incomplete": 100
                                                                         })
                                            });
        compare(strip.implicitHeight, Theme.spaceHealthHeight);
        compare(strip.pieces.map(piece => piece.word), ["wellSeeded", "alone", "incomplete"]);
        waitForRendering(strip);
        const well = findChild(strip, "healthPiece_wellSeeded");
        const alone = findChild(strip, "healthPiece_alone");
        const incomplete = findChild(strip, "healthPiece_incomplete");
        fuzzyCompare(well.width, 180, 0.01);
        fuzzyCompare(alone.width, 90, 0.01);
        fuzzyCompare(incomplete.width, 30, 0.01);
        verify(findChild(strip, "healthPiece_thin") === null, "no bytes, no piece");
        verify(strip.Accessible.name.indexOf("well seeded 60 %") === 0);
    }

    // SB5: well seeded green, thin yellow, alone red, no count red under stripes, unknown the
    // plain fill, incomplete the downloading blue.
    function test_six_healths_six_looks() {
        const strip = createTemporaryObject(stripComponent, testCase, {
                                                "width": 300,
                                                "health": testCase.split({
                                                                             "wellSeeded": 1,
                                                                             "thin": 1,
                                                                             "alone": 1,
                                                                             "notCounted": 1,
                                                                             "unknown": 1,
                                                                             "incomplete": 1
                                                                         })
                                            });
        waitForRendering(strip);
        verify(Qt.colorEqual(findChild(strip, "healthPiece_wellSeeded").color, Theme.green));
        verify(Qt.colorEqual(findChild(strip, "healthPiece_thin").color, Theme.yellow));
        verify(Qt.colorEqual(findChild(strip, "healthPiece_alone").color, Theme.red));
        verify(Qt.colorEqual(findChild(strip, "healthPiece_unknown").color, Theme.fill(
                                 Theme.fillHover)));
        verify(Qt.colorEqual(findChild(strip, "healthPiece_incomplete").color,
                             Theme.stateDownloading));
        const noCount = findChild(strip, "healthPiece_notCounted");
        verify(Qt.colorEqual(noCount.color, Qt.alpha(Theme.red, Theme.fillSelected)));
        verify(findChild(noCount, "healthStripes").visible);
        verify(!findChild(findChild(strip, "healthPiece_alone"), "healthStripes").visible);
        compare(strip.wordOf("notCounted"), "no count");
        compare(strip.wordOf("wellSeeded"), "well seeded");
    }

    function test_nothing_to_show_draws_nothing() {
        const strip = createTemporaryObject(stripComponent, testCase, {
                                                "width": 300
                                            });
        compare(strip.pieces.length, 0);
        compare(strip.total, 0);
        strip.health = testCase.split({});
        compare(strip.pieces.length, 0);
    }
}
