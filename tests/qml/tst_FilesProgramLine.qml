import QtQuick
import QtTest
import Omaseed.Kit
import Omaseed.Views

// Board 68 §5 (DECISIONS C57 AX3–AX5): `Views/FilesProgramLine.qml`, the program check's one
// line, fed ProgramCheck's map as TorrentFilesModel::programCheck gives it.
TestCase {
    id: testCase

    height: 300
    name: "FilesProgramLine"
    visible: true
    when: windowShown
    width: 800

    readonly property var speaking: ({
            "speaks": true,
            "content": "video",
            "programs": [{
                    "index": 1,
                    "path": "Codec/codec_pack.exe",
                    "size": 1400000
                }],
            "bytes": 1400000,
            "headline": "A video with a program inside: Codec/codec_pack.exe, 1.4 MB.",
            "detail": "A video plays without one. A program in a video's torrent is how most torrent malware arrives.",
            "action": "skip it",
            "skipped": false,
            "skippedLine": "",
            "skippedDetail": "",
            "undo": ""
        })
    readonly property var skippedCheck: ({
            "speaks": true,
            "content": "video",
            "programs": [{
                    "index": 1,
                    "path": "Codec/codec_pack.exe",
                    "size": 1400000
                }],
            "bytes": 1400000,
            "headline": "",
            "detail": "",
            "action": "",
            "skipped": true,
            "skippedLine": "Skipped codec_pack.exe.",
            "skippedDetail": "It won't download, so this torrent won't seed whole.",
            "undo": "undo"
        })

    Component {
        id: lineComponent

        FilesProgramLine {
            width: 600
        }
    }

    Component {
        id: spyComponent

        SignalSpy {}
    }

    function make(check) {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "check": check
                                           });
        waitForRendering(line);
        return line;
    }

    function spy(target, signal) {
        return createTemporaryObject(spyComponent, testCase, {
                                         "target": target,
                                         "signalName": signal
                                     });
    }

    function test_silent_draws_nothing() {
        const line = testCase.make({
                                       "speaks": false,
                                       "programs": []
                                   });
        verify(!line.visible);
        compare(line.lineText, "");
        const empty = testCase.make({});
        verify(!empty.visible, "no map, no line");
    }

    function test_the_line_says_the_program_and_skip_it() {
        const line = testCase.make(testCase.speaking);
        verify(line.visible);
        verify(!line.skipped);
        compare(line.lineText, "A video with a program inside: Codec/codec_pack.exe, 1.4 MB.");
        compare(line.linkText, "skip it");
        const headline = findChild(line, "filesProgramHeadline");
        verify(headline.text.indexOf("skip&nbsp;it") > 0, "the link kept whole");
        verify(Qt.colorEqual(headline.color, Theme.on.warning.yellow), "the line is yellow");
        compare(findChild(line, "filesProgramDetail").text, testCase.speaking.detail);
        verify(Qt.colorEqual(line.color, Theme.on.warning.fill), "on the warning tint");
    }

    function test_skip_it_asks_the_owner_and_changes_nothing() {
        const line = testCase.make(testCase.speaking);
        const skip = testCase.spy(line, "skipRequested");
        const undo = testCase.spy(line, "undoRequested");
        line.activateLink();
        compare(skip.count, 1);
        compare(undo.count, 0);
        verify(!line.skipped, "the line moves only when the model does (AX4)");
    }

    function test_skipped_reads_undo() {
        const line = testCase.make(testCase.skippedCheck);
        verify(line.visible);
        verify(line.skipped);
        compare(line.lineText, "Skipped codec_pack.exe.");
        compare(line.linkText, "undo");
        compare(findChild(line, "filesProgramDetail").text,
                "It won't download, so this torrent won't seed whole.");
        verify(Qt.colorEqual(findChild(line, "filesProgramHeadline").color, Theme.green));
        const skip = testCase.spy(line, "skipRequested");
        const undo = testCase.spy(line, "undoRequested");
        line.activateLink();
        compare(undo.count, 1);
        compare(skip.count, 0);
    }

    function test_a_path_is_text_not_markup() {
        const check = Object.assign({}, testCase.speaking);
        check.headline = "A video with a program inside: <b>x</b>.exe, 1 MB.";
        const line = testCase.make(check);
        verify(findChild(line, "filesProgramHeadline").text.indexOf("&lt;b&gt;") >= 0);
    }

    function test_a_click_on_the_link_skips() {
        const line = testCase.make(testCase.speaking);
        const skip = testCase.spy(line, "skipRequested");
        const headline = findChild(line, "filesProgramHeadline");
        const link = findChild(line, "filesProgramLink");
        // The link sits after the words, at the end of the text's last line.
        verify(link.width > 0 && link.height > 0);
        verify(link.x > headline.width / 4, "at the words' end: " + link.x);
        verify(link.x + link.width <= headline.width + 1);
        // A click on the words is not a skip.
        mouseClick(headline, 4, 4);
        compare(skip.count, 0);
        mouseClick(link);
        compare(skip.count, 1);
    }

    // In a narrow pane the words wrap, and the link stays at the end of the last line.
    function test_the_link_follows_a_wrapped_line() {
        const line = testCase.make(testCase.speaking);
        line.width = 220;
        waitForRendering(line);
        const headline = findChild(line, "filesProgramHeadline");
        const link = findChild(line, "filesProgramLink");
        verify(headline.lineCount > 1);
        verify(link.y > 0, "on the last line");
        const skip = testCase.spy(line, "skipRequested");
        mouseClick(link);
        compare(skip.count, 1);
    }
}
