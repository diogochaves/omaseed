import QtQuick
import QtTest
import Omaseed.Views

// `Views/SharedDataLine.qml` in a move: the torrents that share the files, staying or picked to move
// too (#426).
TestCase {
    id: testCase

    height: 300
    name: "SharedDataLine"
    visible: true
    when: windowShown
    width: 600

    Component {
        id: lineComponent

        SharedDataLine {
            mode: "move"
            width: 500
        }
    }

    function shared(count) {
        const sharers = [];
        for (let i = 0; i < count; ++i)
            sharers.push({ "hash": "b" + i, "name": "Film", "tracker": "tracker.example", "stateText": "seeding", "ratioText": "1.0" });
        return { "sharing": [{ "hash": "a", "name": "Film", "sharers": sharers }], "outside": sharers.map(sharer => sharer.hash) };
    }

    function test_the_line_follows_the_pick_data() {
        return [
            { "tag": "one stays", "selected": 1, "count": 1, "moving": false, "says": "1 torrent that isn't moving." },
            { "tag": "one moves", "selected": 1, "count": 1, "moving": true, "says": "Its files are also seeded by 1 torrent, which moves too." },
            { "tag": "two move", "selected": 1, "count": 2, "moving": true, "says": "2 torrents, which move too." },
            { "tag": "a selection's stay", "selected": 3, "count": 2, "moving": false, "says": "2 torrents that aren't moving." },
            { "tag": "a selection's move", "selected": 3, "count": 1, "moving": true, "says": "1 torrent that moves too." }
        ];
    }

    function test_the_line_follows_the_pick(data) {
        const line = createTemporaryObject(lineComponent, testCase, {
                                               "shared": shared(data.count),
                                               "selectionCount": data.selected,
                                               "moving": data.moving
                                           });
        verify(line.text.indexOf(data.says) >= 0, line.text);
    }
}
