import QtQuick
import QtTest
import Omaseed.Kit
import Omaseed.Views

// The busy drive's card (board 71 `.pop`, DECISIONS C60 BZ5, BZ6): the folder and how busy,
// what competes counted in the engine's words, the queue's state, the way out, two links and
// the figures in a dim line.
TestCase {
    id: testCase

    height: 600
    name: "DriveCard"
    visible: true
    when: windowShown
    width: 700

    Component {
        id: cardComponent

        DriveCard {
            busy: 98
            checking: 1
            checkingSize: "412 GB"
            downloading: 312
            engine: "qBittorrent"
            figures: "214 writes/s · 3.40 MB/s"
            folder: "/data/archive"
            queueWords: "queueing is off: every torrent downloads at once"
            sentence: "/data/archive is 98 % busy: 312 downloading at once, 1 rechecking (412 GB); queueing is off."
            showCount: 312
            uploading: 41
            wayOut: "Turn queueing on with a few active: 15 at a time keeps a hard drive writing in long runs."
            width: implicitWidth
            height: implicitHeight
        }
    }

    Component {
        id: spyComponent

        SignalSpy {}
    }

    function make(props) {
        return createTemporaryObject(cardComponent, testCase, props || {});
    }

    function spy(target, signalName) {
        return createTemporaryObject(spyComponent, testCase, {
                                         "target": target,
                                         "signalName": signalName
                                     });
    }

    function texts(card, name) {
        const out = [];
        const walk = item => {
            for (const child of item.children) {
                if (child.objectName === name && child.visible)
                    out.push(child.text);
                walk(child);
            }
        };
        walk(card);
        return out;
    }

    // BZ5: the folder, how busy, then what competes counted, the queue, the way out, the dim
    // figures; the head and the queue line in the warning's yellow.
    function test_the_card_says_the_reason_in_board_71s_order() {
        const card = make();
        compare(findChild(card, "driveCardHead").text, "/data/archive is 98 % busy");
        compare(findChild(card, "driveCardHead").color, Theme.yellow);
        compare(findChild(card, "driveCardMeter").value, 0.98);
        compare(texts(card, "driveCardCount"), ["312 downloading at once", "1 rechecking", "41 uploading"]);
        compare(card.rows[1][1], "412 GB to read");
        compare(card.rows[0][1], "on this drive");
        compare(card.rows[2][1], "seeding");
        const queue = findChild(card, "driveCardQueue");
        compare(queue.text, "queueing is off: every torrent downloads at once");
        compare(queue.color, Theme.yellow);
        compare(findChild(card, "driveCardWay").text,
                "Turn queueing on with a few active: 15 at a time keeps a hard drive writing in long runs.");
        compare(findChild(card, "driveCardFigures").text, "214 writes/s · 3.40 MB/s · read every 5 s");
        compare(findChild(card, "driveCardFigures").color, Theme.dimForeground);
        const y = name => findChild(card, name).mapToItem(card, 0, 0).y;
        verify(y("driveCardHead") < y("driveCardMeter"));
        verify(y("driveCardMeter") < y("driveCardQueue"));
        verify(y("driveCardQueue") < y("driveCardWay"));
        verify(y("driveCardWay") < y("driveCardQueueSettings"));
        verify(y("driveCardQueueSettings") < y("driveCardFigures"));
        compare(card.Accessible.name, "/data/archive is 98 % busy");
        verify(card.Accessible.description.indexOf("queueing is off") >= 0);
    }

    // A few at once read without "at once" (C54 QD5's 15); a check is the engine's word (C25).
    function test_counts_in_the_engines_words() {
        const card = make({
                              "downloading": 3,
                              "uploading": 0,
                              "moving": 2,
                              "engine": "Transmission"
                          });
        compare(texts(card, "driveCardCount"), ["3 downloading", "1 verifying", "2 moving to or from it"]);
        card.engine = "Deluge";
        compare(card.rows[1][0], "1 checking");
        card.checkingSize = "";
        compare(card.rows[1][1], "");
        card.downloading = 16;
        compare(card.rows[0][0], "16 downloading at once");
        card.downloading = 15;
        compare(card.rows[0][0], "15 downloading");
    }

    // BZ6: the two links are its signals; "show the N" only with torrents to show.
    function test_the_two_links() {
        const card = make();
        const settings = spy(card, "queueSettingsClicked");
        const shows = spy(card, "showClicked");
        verify(card.queueLink.visible);
        compare(card.queueLink.text, "queue settings " + Glyphs.chevronRight);
        compare(card.showLink.text, "show the 312 " + Glyphs.chevronRight);
        compare(card.showLink.Accessible.role, Accessible.Link);
        mouseClick(card.queueLink);
        compare(settings.count, 1);
        mouseClick(card.showLink);
        compare(shows.count, 1);
        card.showLink.Accessible.pressAction();
        compare(shows.count, 2);
        card.showCount = 0;
        verify(!card.showLink.visible);
    }

    // BZ5: when something else on this machine is the load, the queue is no way out.
    function test_something_else_offers_no_queue() {
        const card = make({
                              "downloading": 3,
                              "checking": 0,
                              "showCount": 3,
                              "somethingElse": true,
                              "queueWords": "queueing is on, 5 downloads at once",
                              "wayOut": "omaseed's torrents use little of it; something else on this machine is busy there (a copy, a backup, an indexer)."
                          });
        verify(!card.queueLink.visible);
        verify(card.showLink.visible);
        compare(card.showLink.text, "show the 3 " + Glyphs.chevronRight);
        verify(findChild(card, "driveCardWay").text.indexOf("something else") >= 0);
    }

    // Theme roles only: the card follows a theme change (no colour of its own).
    function test_the_card_draws_theme_roles() {
        const card = make();
        compare(findChild(card, "driveCardWay").color, Theme.foreground);
        compare(findChild(card, "driveCardPlate").rule, Theme.yellow);
        verify(card.implicitWidth <= Theme.space(470));
    }
}
