import QtQuick
import QtTest
import Omaseed
import Omaseed.Kit
import Omaseed.Views

// Board 68 §6 (DECISIONS C57 AX7–AX8): the guessed category's line. It says App.guessCategory's
// words, dim, with "clear" at their end; it wraps to at most two lines in the 440 px form
// column, and is gone with no guess.
TestCase {
    id: testCase

    height: 300
    name: "AddGuessLine"
    visible: true
    when: windowShown
    width: 600

    readonly property var films: ({
            "category": "films",
            "matching": 3,
            "total": 4,
            "host": "tracker.films.example",
            "labelled": false,
            "text": "guessed: 3 of your 4 torrents from tracker.films.example are in films"
        })

    Component {
        id: lineComponent

        AddGuessLine {
            width: 440
        }
    }

    Component {
        id: clearSpy

        SignalSpy {
            signalName: "clearRequested"
        }
    }

    function test_says_the_guess_with_clear_at_its_end() {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "guess": testCase.films
                                           });
        verify(line.visible);
        verify(line.text.indexOf("guessed: 3 of your 4 torrents from tracker.films.example are in films") === 0,
               line.text);
        verify(line.text.indexOf("clear") > 0, line.text);
        compare(line.color, Theme.dimForeground);
        compare(line.Accessible.name, testCase.films.text);
        compare(findChild(line, "addGuessClear").Accessible.name, "clear");
    }

    // AX7: wrapped in the 440 px column, never more than two lines.
    function test_wraps_to_two_lines_at_most() {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "guess": testCase.films
                                           });
        tryVerify(() => line.lineCount >= 1);
        verify(line.lineCount <= 2, line.lineCount);
        compare(line.maximumLineCount, 2);
        compare(line.elide, Text.ElideNone);
        const long = Object.assign({}, testCase.films);
        long.host = "a-very-long-tracker-hostname-that-goes-on.example.net";
        long.text = "guessed: 3 of your 4 torrents from " + long.host + " are in films";
        line.guess = long;
        tryVerify(() => line.lineCount === 2);
    }

    function test_clear_asks_once() {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "guess": testCase.films
                                           });
        const spy = createTemporaryObject(clearSpy, testCase, {
                                              "target": line
                                          });
        line.activateLink();
        compare(spy.count, 1);
        // The link sits at the end of the words, where a click lands on it.
        const link = findChild(line, "addGuessClear");
        tryVerify(() => link.width > 0 && link.height > 0);
        mouseClick(link, link.width / 2, link.height / 2);
        compare(spy.count, 2);
    }

    // AX8: Deluge's words come from App; the line draws them as they are.
    function test_draws_a_labels_words() {
        const labelled = Object.assign({}, testCase.films);
        labelled.labelled = true;
        labelled.text = "guessed: 3 of your 4 torrents from tracker.films.example are labelled films";
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "guess": labelled
                                           });
        verify(line.text.indexOf("are labelled films") > 0, line.text);
    }

    function test_no_guess_no_line() {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "guess": ({})
                                           });
        verify(!line.visible);
        compare(line.text, "");
        const spy = createTemporaryObject(clearSpy, testCase, {
                                              "target": line
                                          });
        line.activateLink();
        compare(spy.count, 0);
    }
}
