#include "core/ActionOutcome.hpp"

#include <QSignalSpy>
#include <QTest>

using omaseed::core::ActionOutcome;
using omaseed::core::ActionOutcomes;

namespace {

ActionOutcome outcome(const QString &action,
                      const QStringList &hashes,
                      const QStringList &failed = {},
                      const QString &target = {})
{
    ActionOutcome o;
    o.action = action;
    o.hashes = hashes;
    o.failedHashes = failed;
    o.target = target;
    if (hashes.size() == 1)
        o.name = QStringLiteral("Arcade Set 01");
    if (!failed.isEmpty())
        o.failedName = QStringLiteral("Short Film 02");
    o.cause = failed.isEmpty() ? QString() : QStringLiteral("no room on /tmp");
    return o;
}

} // namespace

// Board 45 §2 (DECISIONS C18 D1–D3): the strip's words and the rows' marks.
class TestActionOutcome : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // O1: one torrent, by name; the row's mark names the folder's last part.
    void aQuickMoveLanded()
    {
        const QVariantMap w = outcome(QStringLiteral("move"),
                                      {QStringLiteral("a")},
                                      {},
                                      QStringLiteral("/srv/library/archive"))
                                  .words();
        QCOMPARE(w.value(QStringLiteral("kind")).toString(), QStringLiteral("done"));
        QCOMPARE(w.value(QStringLiteral("mark")).toString(), QStringLiteral("✓"));
        QCOMPARE(w.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Arcade Set 01 moved to /srv/library/archive"));
        QCOMPARE(w.value(QStringLiteral("line")).toString(), QString());
        QCOMPARE(w.value(QStringLiteral("doneRow")).toString(), QStringLiteral("moved · archive"));
    }

    // O2: a failure names the torrent, and the line says why.
    void aMoveThatFailed()
    {
        ActionOutcome o = outcome(QStringLiteral("move"),
                                  {QStringLiteral("a")},
                                  {QStringLiteral("a")},
                                  QStringLiteral("/tmp/locked/dest"));
        o.failedName = QStringLiteral("Short Film 07");
        o.cause = QStringLiteral("qBittorrent can't write to /tmp/locked/dest");
        const QVariantMap w = o.words();
        QCOMPARE(w.value(QStringLiteral("kind")).toString(), QStringLiteral("failed"));
        QCOMPARE(w.value(QStringLiteral("mark")).toString(), QStringLiteral("✕"));
        QCOMPARE(w.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Short Film 07 didn't move"));
        QCOMPARE(w.value(QStringLiteral("line")).toString(),
                 QStringLiteral("qBittorrent can't write to /tmp/locked/dest"));
        QCOMPARE(w.value(QStringLiteral("failedRow")).toString(), QStringLiteral("didn't move"));
        QCOMPARE(w.value(QStringLiteral("startHere")).toBool(), false);
        // C25 K24: the engine stopped it (Transmission): the strip offers "start it here".
        o.startHere = true;
        QCOMPARE(o.words().value(QStringLiteral("startHere")).toBool(), true);
        QCOMPARE(ActionOutcome::fromMap({{QStringLiteral("startHere"), true}}).startHere, true);
        // Deluge paused it: the strip offers "recheck" first.
        QCOMPARE(w.value(QStringLiteral("recheckFirst")).toBool(), false);
        o.startHere = false;
        o.recheckFirst = true;
        QCOMPARE(o.words().value(QStringLiteral("recheckFirst")).toBool(), true);
        QCOMPARE(ActionOutcome::fromMap({{QStringLiteral("recheckFirst"), true}}).recheckFirst,
                 true);
    }

    // O3: counts, never a list; the line names the first that failed.
    void aMoveOfNothingWithACauseFailed()
    {
        // #403: a queued move dropped, or one whose torrents are gone, is about no torrent; its
        // cause says it failed. It read "0 moved to", with a tick.
        ActionOutcome outcome;
        outcome.action = QStringLiteral("move");
        outcome.name = QStringLiteral("games");
        outcome.failedName = QStringLiteral("games");
        outcome.cause = QStringLiteral("nothing in it can move any more");
        QCOMPARE(outcome.kind(), ActionOutcome::Kind::Failed);
        const QVariantMap words = outcome.words();
        QCOMPARE(words.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("games didn't move"));
        QCOMPARE(words.value(QStringLiteral("mark")).toString(), QStringLiteral("✕"));
        QCOMPARE(words.value(QStringLiteral("line")).toString(), outcome.cause);
    }

    void severalAsCounts()
    {
        const QVariantMap w =
            outcome(QStringLiteral("move"),
                    {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")},
                    {QStringLiteral("c")},
                    QStringLiteral("/tmp/fast/keep"))
                .words();
        QCOMPARE(w.value(QStringLiteral("kind")).toString(), QStringLiteral("mixed"));
        QCOMPARE(w.value(QStringLiteral("mark")).toString(), QStringLiteral("!"));
        QCOMPARE(w.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("2 moved to /tmp/fast/keep, 1 didn't"));
        QCOMPARE(w.value(QStringLiteral("line")).toString(),
                 QStringLiteral("Short Film 02: no room on /tmp"));
        QCOMPARE(w.value(QStringLiteral("doneHashes")).toStringList(),
                 QStringList({QStringLiteral("a"), QStringLiteral("b")}));
    }

    void allFailedAsACount()
    {
        const QVariantMap w =
            outcome(QStringLiteral("stop"),
                    {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")},
                    {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")})
                .words();
        QCOMPARE(w.value(QStringLiteral("kind")).toString(), QStringLiteral("failed"));
        QCOMPARE(w.value(QStringLiteral("headline")).toString(), QStringLiteral("3 didn't stop"));
        QCOMPARE(w.value(QStringLiteral("line")).toString(), QStringLiteral("no room on /tmp"));
    }

    // C45 V18: an agent's act says so beside the headline, whatever came of it; the headline
    // itself stays the window's words.
    void byAnAgent_data()
    {
        QTest::addColumn<QStringList>("failed");
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("headline");

        QTest::newRow("done") << QStringList() << QStringLiteral("done")
                              << QStringLiteral("2 sent to recheck");
        QTest::newRow("failed") << QStringList({QStringLiteral("a"), QStringLiteral("b")})
                                << QStringLiteral("failed") << QStringLiteral("2 didn't recheck");
        QTest::newRow("mixed") << QStringList({QStringLiteral("b")}) << QStringLiteral("mixed")
                               << QStringLiteral("1 sent to recheck, 1 didn't");
    }

    void byAnAgent()
    {
        QFETCH(QStringList, failed);
        QFETCH(QString, kind);
        QFETCH(QString, headline);
        ActionOutcome o =
            outcome(QStringLiteral("recheck"), {QStringLiteral("a"), QStringLiteral("b")}, failed);
        QCOMPARE(o.words().value(QStringLiteral("agent")).toString(), QString());
        o.byAgent = true;
        const QVariantMap w = o.words();
        QCOMPARE(w.value(QStringLiteral("kind")).toString(), kind);
        QCOMPARE(w.value(QStringLiteral("headline")).toString(), headline);
        QCOMPARE(w.value(QStringLiteral("agent")).toString(), QStringLiteral("by an agent"));
        QVERIFY(ActionOutcome::fromMap({{QStringLiteral("byAgent"), true}}).byAgent);
    }

    // C50 GT1, GT6 (#295): an agent's remove says kept, and carries what it kept for add back.
    void aRemoveKeepsItsWayBack()
    {
        ActionOutcome o =
            outcome(QStringLiteral("remove"), {QStringLiteral("a"), QStringLiteral("b")}, {});
        o.keptIds = {QStringLiteral("20261121-aaaaaaaa"), QStringLiteral("20261121-bbbbbbbb")};
        const QVariantMap w = o.words();
        QCOMPARE(w.value(QStringLiteral("headline")).toString(),
                 QStringLiteral("2 removed · kept 30 days"));
        QCOMPARE(w.value(QStringLiteral("doneRow")).toString(), QString());
        QCOMPARE(w.value(QStringLiteral("keptIds")).toStringList(), o.keptIds);
        QCOMPARE(ActionOutcome::fromMap(w).keptIds, o.keptIds);
        QVERIFY(outcome(QStringLiteral("remove"), {QStringLiteral("a")}, {})
                    .words()
                    .value(QStringLiteral("keptIds"))
                    .toStringList()
                    .isEmpty());
    }

    // D2: every action on torrents from the table has its words.
    void everyTableAction_data()
    {
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("target");
        QTest::addColumn<QString>("one");
        QTest::addColumn<QString>("many");
        QTest::addColumn<QString>("row");

        QTest::newRow("start") << QStringLiteral("start") << QStringLiteral("")
                               << QStringLiteral("Arcade Set 01 started")
                               << QStringLiteral("3 started") << QStringLiteral("started");
        QTest::newRow("stop") << QStringLiteral("stop") << QStringLiteral("")
                              << QStringLiteral("Arcade Set 01 stopped")
                              << QStringLiteral("3 stopped") << QStringLiteral("stopped");
        QTest::newRow("recheck") << QStringLiteral("recheck") << QStringLiteral("")
                                 << QStringLiteral("Arcade Set 01 sent to recheck")
                                 << QStringLiteral("3 sent to recheck")
                                 << QStringLiteral("rechecking");
        QTest::newRow("reannounce")
            << QStringLiteral("reannounce") << QStringLiteral("")
            << QStringLiteral("Arcade Set 01 reannounced") << QStringLiteral("3 reannounced")
            << QStringLiteral("reannounced");
        QTest::newRow("category") << QStringLiteral("category") << QStringLiteral("games")
                                  << QStringLiteral("Arcade Set 01 put in games")
                                  << QStringLiteral("3 put in games")
                                  << QStringLiteral("category · games");
        QTest::newRow("no category")
            << QStringLiteral("category") << QStringLiteral("")
            << QStringLiteral("Arcade Set 01 taken out of its category")
            << QStringLiteral("3 taken out of its category") << QStringLiteral("no category");
        QTest::newRow("tags") << QStringLiteral("addTags") << QStringLiteral("keep")
                              << QStringLiteral("Arcade Set 01 tagged keep")
                              << QStringLiteral("3 tagged keep") << QStringLiteral("tagged · keep");
        // C25 K14: Transmission's labels.
        QTest::newRow("labels") << QStringLiteral("addLabels") << QStringLiteral("keep")
                                << QStringLiteral("Arcade Set 01 labelled keep")
                                << QStringLiteral("3 labelled keep")
                                << QStringLiteral("labelled · keep");
        // C25 K13–K15: Deluge's labels, one per torrent.
        QTest::newRow("label") << QStringLiteral("label") << QStringLiteral("games")
                               << QStringLiteral("Arcade Set 01 labelled games")
                               << QStringLiteral("3 labelled games")
                               << QStringLiteral("label · games");
        QTest::newRow("no label") << QStringLiteral("label") << QString()
                                  << QStringLiteral("Arcade Set 01 taken out of its label")
                                  << QStringLiteral("3 taken out of its label")
                                  << QStringLiteral("no label");
        QTest::newRow("unlabel") << QStringLiteral("removeLabels") << QStringLiteral("keep")
                                 << QStringLiteral("Arcade Set 01 unlabelled keep")
                                 << QStringLiteral("3 unlabelled keep")
                                 << QStringLiteral("unlabelled");
        QTest::newRow("rename") << QStringLiteral("rename") << QStringLiteral("Arcade 1")
                                << QStringLiteral("Arcade Set 01 renamed to Arcade 1")
                                << QStringLiteral("3 renamed to Arcade 1")
                                << QStringLiteral("renamed");
        QTest::newRow("back") << QStringLiteral("moveBack") << QStringLiteral("")
                              << QStringLiteral("Arcade Set 01 moved back")
                              << QStringLiteral("3 moved back") << QStringLiteral("moved back");
        // #292: an agent's dismiss through `do`.
        QTest::newRow("dismiss") << QStringLiteral("dismiss") << QStringLiteral("")
                                 << QStringLiteral("Arcade Set 01 cleared")
                                 << QStringLiteral("3 cleared") << QStringLiteral("cleared");
        QTest::newRow("delete") << QStringLiteral("delete") << QStringLiteral("")
                                << QStringLiteral("Arcade Set 01 deleted")
                                << QStringLiteral("3 deleted") << QStringLiteral("");
        QTest::newRow("sequential")
            << QStringLiteral("sequential") << QStringLiteral("on")
            << QStringLiteral("Arcade Set 01 set to download in order")
            << QStringLiteral("3 set to download in order") << QStringLiteral("in order");
    }

    void everyTableAction()
    {
        QFETCH(QString, action);
        QFETCH(QString, target);
        QFETCH(QString, one);
        QFETCH(QString, many);
        QFETCH(QString, row);
        QCOMPARE(outcome(action, {QStringLiteral("a")}, {}, target)
                     .words()
                     .value(QStringLiteral("headline"))
                     .toString(),
                 one);
        const QVariantMap w =
            outcome(
                action, {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}, {}, target)
                .words();
        QCOMPARE(w.value(QStringLiteral("headline")).toString(), many);
        QCOMPARE(w.value(QStringLiteral("doneRow")).toString(), row);
    }

    // D1, D3: the strip, and each row's mark while it lasts.
    void marksTheRows()
    {
        ActionOutcomes outcomes;
        QSignalSpy current(&outcomes, &ActionOutcomes::currentChanged);
        outcomes.report(outcome(QStringLiteral("move"),
                                {QStringLiteral("a"), QStringLiteral("b")},
                                {QStringLiteral("b")},
                                QStringLiteral("/srv/keep")));
        QCOMPARE(current.count(), 1);
        QCOMPARE(outcomes.current().value(QStringLiteral("kind")).toString(),
                 QStringLiteral("mixed"));
        QCOMPARE(outcomes.rowMark(QStringLiteral("a")).value(QStringLiteral("text")).toString(),
                 QStringLiteral("moved · keep"));
        QCOMPARE(outcomes.rowMark(QStringLiteral("a")).value(QStringLiteral("kind")).toString(),
                 QStringLiteral("done"));
        QCOMPARE(outcomes.rowMark(QStringLiteral("b")).value(QStringLiteral("text")).toString(),
                 QStringLiteral("didn't move"));
        QCOMPARE(outcomes.rowMark(QStringLiteral("b")).value(QStringLiteral("kind")).toString(),
                 QStringLiteral("failed"));
        QVERIFY(outcomes.rowMark(QStringLiteral("z")).isEmpty());
    }

    // D3: done for 6 s on the row; a failure until × / esc.
    void aDoneMarkGoesAfterItsTime()
    {
        ActionOutcomes outcomes;
        outcomes.setDoneDuration(std::chrono::milliseconds(50));
        QSignalSpy revision(&outcomes, &ActionOutcomes::revisionChanged);
        outcomes.report(outcome(QStringLiteral("stop"),
                                {QStringLiteral("a"), QStringLiteral("b")},
                                {QStringLiteral("b")}));
        QTRY_VERIFY(outcomes.rowMark(QStringLiteral("a")).isEmpty());
        QCOMPARE(outcomes.rowMark(QStringLiteral("b")).value(QStringLiteral("kind")).toString(),
                 QStringLiteral("failed"));
        QVERIFY(revision.count() >= 2);
        outcomes.dismiss();
        QVERIFY(outcomes.current().isEmpty());
        QVERIFY(outcomes.rowMark(QStringLiteral("b")).isEmpty());
    }

    // D3: the next action takes the strip, and what the last one left on the rows.
    void theNextActionTakesOver()
    {
        ActionOutcomes outcomes;
        outcomes.report(outcome(QStringLiteral("move"),
                                {QStringLiteral("a")},
                                {QStringLiteral("a")},
                                QStringLiteral("/x")));
        const int first = outcomes.current().value(QStringLiteral("serial")).toInt();
        outcomes.report(outcome(QStringLiteral("stop"), {QStringLiteral("c")}));
        QVERIFY(outcomes.rowMark(QStringLiteral("a")).isEmpty());
        QCOMPARE(outcomes.rowMark(QStringLiteral("c")).value(QStringLiteral("text")).toString(),
                 QStringLiteral("stopped"));
        // The first strip's time running out no longer takes the second away.
        outcomes.expire(first);
        QCOMPARE(outcomes.current().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Arcade Set 01 stopped"));
        outcomes.expire(outcomes.current().value(QStringLiteral("serial")).toInt());
        QVERIFY(outcomes.current().isEmpty());
        // A done row keeps its own 6 s after the strip went.
        QCOMPARE(outcomes.rowMark(QStringLiteral("c")).value(QStringLiteral("kind")).toString(),
                 QStringLiteral("done"));
    }

    void clearTakesEverything()
    {
        ActionOutcomes outcomes;
        outcomes.report(outcome(QStringLiteral("stop"), {QStringLiteral("a")}));
        outcomes.clear();
        QVERIFY(outcomes.current().isEmpty());
        QVERIFY(outcomes.rowMark(QStringLiteral("a")).isEmpty());
    }

    void fromAMap()
    {
        ActionOutcomes outcomes;
        outcomes.reportMap({{QStringLiteral("action"), QStringLiteral("start")},
                            {QStringLiteral("hashes"), QStringList({QStringLiteral("a")})},
                            {QStringLiteral("name"), QStringLiteral("Film")}});
        QCOMPARE(outcomes.current().value(QStringLiteral("headline")).toString(),
                 QStringLiteral("Film started"));
    }

    // #146: a creation's strip comes with its words made, and marks no row.
    void wordsAsGiven()
    {
        ActionOutcomes outcomes;
        outcomes.report(outcome(QStringLiteral("stop"), {QStringLiteral("a")}));
        outcomes.reportWords({{QStringLiteral("kind"), QStringLiteral("dim")},
                              {QStringLiteral("headline"), QStringLiteral("x wasn't made")}});
        QCOMPARE(outcomes.current().value(QStringLiteral("kind")).toString(),
                 QStringLiteral("dim"));
        QVERIFY(outcomes.current().value(QStringLiteral("serial")).toInt() > 0);
        QVERIFY(outcomes.rowMark(QStringLiteral("a")).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestActionOutcome)
#include "tst_actionoutcome.moc"
