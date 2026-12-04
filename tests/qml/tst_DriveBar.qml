import QtQuick
import QtTest
import Omaseed.Kit

// DECISIONS C58 SB8 (board 69 `.db .bar`): a drive's bar, its torrents then what no torrent
// owns from the left, each as wide as its share of the drive; the rest is the free ground.
TestCase {
    id: testCase

    height: 100
    name: "DriveBar"
    visible: true
    when: windowShown
    width: 400

    Component {
        id: barComponent

        DriveBar {
            width: 200
        }
    }

    function test_shares_of_the_drive() {
        const bar = createTemporaryObject(barComponent, testCase, {
                                              "total": 8000,
                                              "torrents": 5600,
                                              "notTorrents": 1000
                                          });
        compare(bar.implicitHeight, Theme.spaceDriveBarHeight);
        waitForRendering(bar);
        const torrents = findChild(bar, "driveBarTorrents");
        const other = findChild(bar, "driveBarNotTorrents");
        fuzzyCompare(torrents.width, 140, 0.01);
        fuzzyCompare(other.x, 140, 0.01);
        fuzzyCompare(other.width, 25, 0.01);
        compare(findChild(bar, "driveBarFree").width, 200);
        verify(Qt.colorEqual(torrents.color, Theme.brightForeground));
        verify(Qt.colorEqual(other.color, Theme.dimForeground));
    }

    function test_never_past_the_bar() {
        const bar = createTemporaryObject(barComponent, testCase, {
                                              "total": 100,
                                              "torrents": 90,
                                              "notTorrents": 50
                                          });
        fuzzyCompare(bar.torrentsShare + bar.notTorrentsShare, 1, 0.0001);
        const empty = createTemporaryObject(barComponent, testCase, {
                                                "total": 0,
                                                "torrents": 5
                                            });
        compare(empty.torrentsShare, 0);
        compare(empty.notTorrentsShare, 0);
    }
}
