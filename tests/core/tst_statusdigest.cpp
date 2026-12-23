#include "core/StatusDigest.hpp"
#include "core/engines/qbt/QbtTranslate.hpp"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

#include <limits>

using namespace omaseed::core;
namespace digest = omaseed::core::StatusDigest;

namespace {

Torrent seeding(const QString &hash, int swarmSeeds, int waiting = 0)
{
    Torrent t;
    t.hash = hash;
    t.name = hash.toUpper();
    t.status = omaseed::core::QbtTranslate::status(u"stalledUP");
    t.progress = 1.0;
    t.size = 1000;
    t.numComplete = swarmSeeds;
    t.numIncomplete = waiting;
    return t;
}

} // namespace

class TestStatusDigest : public QObject
{
    Q_OBJECT

private slots:
    void roundsToThreeFigures_data();
    void roundsToThreeFigures();
    void milestonesBetweenRatios();
    void milestonesNeedABefore();
    void aRecheckOfAddedDataPassesNoMilestone();
    void milestonesFromADiffMatchTheWholeList();
    void recentReplacesAndCaps();
};

void TestStatusDigest::roundsToThreeFigures_data()
{
    QTest::addColumn<qint64>("value");
    QTest::addColumn<qint64>("expected");
    QTest::newRow("zero") << qint64(0) << qint64(0);
    QTest::newRow("small") << qint64(999) << qint64(999);
    QTest::newRow("down") << qint64(1234) << qint64(1230);
    QTest::newRow("half up") << qint64(1235) << qint64(1240);
    QTest::newRow("no double rounding") << qint64(1234567) << qint64(1230000);
    QTest::newRow("carry") << qint64(999999) << qint64(1000000);
    QTest::newRow("negative") << qint64(-4567) << qint64(-4570);
}

void TestStatusDigest::roundsToThreeFigures()
{
    QFETCH(qint64, value);
    QFETCH(qint64, expected);
    QCOMPARE(digest::roundSignificant(value), expected);
}

void TestStatusDigest::milestonesBetweenRatios()
{
    QCOMPARE(digest::milestonesBetween(0.9, 1.2), QList<int>({1}));
    QCOMPARE(digest::milestonesBetween(1.9, 5.1), QList<int>({2, 5}));
    QCOMPARE(digest::milestonesBetween(1.0, 1.5), QList<int>());
    QCOMPARE(digest::milestonesBetween(2.5, 1.0), QList<int>());
}

void TestStatusDigest::milestonesNeedABefore()
{
    digest::RatioMilestones milestones;
    Torrent a = seeding(QStringLiteral("a"), 3);
    a.ratio = 0.9;
    Torrent b = seeding(QStringLiteral("b"), 3);
    b.ratio = 3.0;
    // The first sight (startup, a new add) only sets the starting point.
    QVERIFY(milestones.observe({a, b}).isEmpty());

    a.ratio = 1.1;
    Torrent c = seeding(QStringLiteral("c"), 3);
    c.ratio = 7.0;
    const auto crossings = milestones.observe({a, b, c});
    QCOMPARE(crossings.size(), 1);
    QCOMPARE(crossings.first().hash, QStringLiteral("a"));
    QCOMPARE(crossings.first().ratio, 1);
}

void TestStatusDigest::aRecheckOfAddedDataPassesNoMilestone()
{
    // Added over files that were there: nothing downloaded, so while a recheck has found none of
    // them yet the ratio is infinite, and then what it was (#391).
    constexpr double infinite = std::numeric_limits<double>::infinity();
    digest::RatioMilestones whole;
    digest::RatioMilestones diff;
    Torrent t;
    t.hash = QStringLiteral("a");
    const auto passed = [&](double ratio) {
        t.ratio = ratio;
        QList<int> marks;
        for (const auto &crossing : whole.observe({t}))
            marks.append(crossing.ratio);
        QList<int> again;
        for (const auto &crossing : diff.observeChanges({t}, {}))
            again.append(crossing.ratio);
        return marks == again ? marks : QList<int>({-1});
    };
    QCOMPARE(passed(0.5), QList<int>());
    QCOMPARE(passed(infinite), QList<int>());
    QCOMPARE(passed(0.5), QList<int>());
    // What it had before still counts: one really passed is told.
    QCOMPARE(passed(infinite), QList<int>());
    QCOMPARE(passed(1.1), QList<int>({1}));

    // First seen in the middle of one: where it ends is its starting point.
    t.hash = QStringLiteral("b");
    QCOMPARE(passed(infinite), QList<int>());
    QCOMPARE(passed(5.3), QList<int>());
}

// #36: a poll's diff gives the same crossings as the whole list.
void TestStatusDigest::milestonesFromADiffMatchTheWholeList()
{
    digest::RatioMilestones whole;
    digest::RatioMilestones diff;
    Torrent a = seeding(QStringLiteral("a"), 3);
    a.ratio = 0.9;
    Torrent b = seeding(QStringLiteral("b"), 3);
    b.ratio = 1.8;
    Torrent c = seeding(QStringLiteral("c"), 3);
    c.ratio = 4.0;
    QVERIFY(whole.observe({a, b, c}).isEmpty());
    QVERIFY(diff.observe({a, b, c}).isEmpty());

    const auto same = [](const QList<digest::RatioMilestones::Crossing> &x,
                         const QList<digest::RatioMilestones::Crossing> &y) {
        if (x.size() != y.size())
            return false;
        for (qsizetype i = 0; i < x.size(); ++i) {
            if (x.at(i).hash != y.at(i).hash || x.at(i).ratio != y.at(i).ratio)
                return false;
        }
        return true;
    };

    // a crosses 1, b crosses 2, c holds; a new torrent d only sets its start.
    a.ratio = 1.2;
    b.ratio = 2.1;
    Torrent d = seeding(QStringLiteral("d"), 3);
    d.ratio = 9.0;
    auto w = whole.observe({a, b, c, d});
    auto f = diff.observeChanges({a, b, d}, {});
    QCOMPARE(w.size(), 2);
    QVERIFY(same(w, f));

    // c removed, then added again later: a fresh start in both, nothing announced.
    w = whole.observe({a, b, d});
    f = diff.observeChanges({}, {QStringLiteral("c")});
    QVERIFY(w.isEmpty() && f.isEmpty());
    c.ratio = 5.5;
    w = whole.observe({a, b, c, d});
    f = diff.observeChanges({c}, {});
    QVERIFY(w.isEmpty() && f.isEmpty());

    // Removed and added again in one poll: still compared with what it had.
    d.ratio = 1.0; // went down: nothing
    c.ratio = 6.0;
    w = whole.observe({a, b, c, d});
    f = diff.observeChanges({c, d}, {QStringLiteral("c")});
    QVERIFY(same(w, f));
    a.ratio = 5.0;
    w = whole.observe({a, b, c, d});
    f = diff.observeChanges({a}, {});
    QCOMPARE(w.size(), 2); // 2 and 5
    QVERIFY(same(w, f));
}

// #47: the bar and the seed console count a swarm with one rule, so they cannot disagree.
// #36: the status file keeps `alive` until the moment its quiet count would move.
void TestStatusDigest::recentReplacesAndCaps()
{
    const auto entry = [](const QString &hash, const QString &kind, int ratio = 0) {
        QJsonObject object{{QStringLiteral("hash"), hash}, {QStringLiteral("kind"), kind}};
        if (ratio > 0)
            object.insert(QStringLiteral("ratio"), ratio);
        return object;
    };
    QJsonArray recent;
    for (int i = 0; i < 7; ++i)
        recent = digest::pushRecent(recent, entry(QString::number(i), QStringLiteral("completed")));
    QCOMPARE(recent.size(), 5);
    QCOMPARE(recent.first().toObject().value(QStringLiteral("hash")).toString(),
             QStringLiteral("6"));

    recent = digest::pushRecent(recent, entry(QStringLiteral("4"), QStringLiteral("completed")));
    QCOMPARE(recent.size(), 5);
    QCOMPARE(recent.first().toObject().value(QStringLiteral("hash")).toString(),
             QStringLiteral("4"));
    QCOMPARE(recent.at(1).toObject().value(QStringLiteral("hash")).toString(), QStringLiteral("6"));

    // A milestone sits beside its completion, and 2.0 beside 1.0.
    recent = digest::pushRecent(recent, entry(QStringLiteral("4"), QStringLiteral("milestone"), 1));
    recent = digest::pushRecent(recent, entry(QStringLiteral("4"), QStringLiteral("milestone"), 2));
    QCOMPARE(recent.at(0).toObject().value(QStringLiteral("ratio")).toInt(), 2);
    QCOMPARE(recent.at(1).toObject().value(QStringLiteral("ratio")).toInt(), 1);
    QCOMPARE(recent.at(2).toObject().value(QStringLiteral("kind")).toString(),
             QStringLiteral("completed"));
}

QTEST_GUILESS_MAIN(TestStatusDigest)
#include "tst_statusdigest.moc"
