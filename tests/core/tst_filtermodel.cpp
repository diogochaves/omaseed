// TorrentFilterModel: the rail's five filters, the hero's search box, and sorting — natural
// for names, total so a speed tick never shuffles the table (spec §1).

#include "QbtFeed.hpp"
#include "core/AgentSpace.hpp"
#include "core/FilterCounts.hpp"
#include "core/LocalDay.hpp"
#include "core/Torrent.hpp"
#include "core/TorrentFilterModel.hpp"
#include "core/TorrentModel.hpp"
#include "core/TrackerModel.hpp"

#include <QAbstractItemModelTester>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

using namespace omaseed::core;

namespace {

QJsonObject torrentJson(const QString &name,
                        const QString &state,
                        double progress,
                        const QString &category,
                        const QString &tags,
                        const QString &tracker,
                        qint64 dlspeed = 0,
                        qint64 size = 1000)
{
    return QJsonObject{
        {QStringLiteral("name"), name},
        {QStringLiteral("state"), state},
        {QStringLiteral("progress"), progress},
        {QStringLiteral("category"), category},
        {QStringLiteral("tags"), tags},
        {QStringLiteral("tracker"), tracker},
        // One announce URL, or none; a test that needs failing trackers raises it.
        {QStringLiteral("trackers_count"), tracker.isEmpty() ? 0 : 1},
        {QStringLiteral("dlspeed"), dlspeed},
        {QStringLiteral("size"), size},
    };
}

/// Six torrents covering every rail row the spec draws.
QJsonObject library()
{
    const QString arch = QStringLiteral("udp://tracker.archlinux.org:6969/announce");
    const QString open = QStringLiteral("https://tracker.opentrackr.org:443/announce");
    return QJsonObject{
        {QStringLiteral("1111"),
         torrentJson(QStringLiteral("archlinux-2026.09.01-x86_64.iso"),
                     QStringLiteral("downloading"),
                     0.489,
                     QStringLiteral("linux"),
                     QStringLiteral("keep,private"),
                     arch,
                     1929379,
                     1404304589)},
        {QStringLiteral("2222"),
         torrentJson(QStringLiteral("Big Buck Bunny 4K"),
                     QStringLiteral("uploading"),
                     1.0,
                     QStringLiteral("movies"),
                     QStringLiteral("4k"),
                     open,
                     0,
                     4209067950)},
        {QStringLiteral("3333"),
         torrentJson(QStringLiteral("debian part 10"),
                     QStringLiteral("stalledDL"),
                     0.031,
                     QStringLiteral("linux"),
                     QString(),
                     arch,
                     0,
                     100)},
        {QStringLiteral("4444"),
         torrentJson(QStringLiteral("debian part 2"),
                     QStringLiteral("stoppedUP"),
                     1.0,
                     QString(),
                     QStringLiteral("keep"),
                     QString(),
                     0,
                     200)},
        {QStringLiteral("5555"),
         torrentJson(QStringLiteral("Elephants Dream"),
                     QStringLiteral("missingFiles"),
                     0.0,
                     QStringLiteral("movies"),
                     QString(),
                     open,
                     0,
                     300)},
        {QStringLiteral("6666"),
         torrentJson(QStringLiteral("NixOS minimal"),
                     QStringLiteral("checkingUP"),
                     1.0,
                     QStringLiteral("linux"),
                     QStringLiteral("keep"),
                     QString(),
                     0,
                     400)},
    };
}

QStringList visibleHashes(const TorrentFilterModel &proxy)
{
    QStringList list;
    for (int row = 0; row < proxy.rowCount(); ++row)
        list.append(proxy.hashAt(row));
    return list;
}

/// The clock the question tests stand on: a Friday afternoon, local time.
QDateTime questionNow()
{
    return QDateTime(QDate(2026, 10, 23), QTime(15, 0));
}

QJsonObject questionJson(const QString &state, double progress, const QDateTime &completed)
{
    return QJsonObject{
        {QStringLiteral("name"), state},
        {QStringLiteral("state"), state},
        {QStringLiteral("progress"), progress},
        {QStringLiteral("completion_on"),
         completed.isValid() ? completed.toSecsSinceEpoch() : qint64(-1)},
    };
}

/// One torrent per way into each question (DECISIONS C24 H2, #167's assumed answers), keyed
/// by the question it answers at questionNow(); "failed" also gets a logged failure.
QJsonObject questionLibrary()
{
    const QDateTime today = QDateTime(QDate(2026, 10, 23), QTime(9, 0));
    const QDateTime yesterday = QDateTime(QDate(2026, 10, 22), QTime(23, 30));
    const QDateTime none;
    return QJsonObject{
        {QStringLiteral("needs-error"), questionJson(QStringLiteral("error"), 0.4, none)},
        {QStringLiteral("needs-missing"),
         questionJson(QStringLiteral("missingFiles"), 1.0, yesterday)},
        {QStringLiteral("needs-failed"), questionJson(QStringLiteral("uploading"), 1.0, yesterday)},
        {QStringLiteral("arriving-down"), questionJson(QStringLiteral("downloading"), 0.5, none)},
        {QStringLiteral("arriving-meta"), questionJson(QStringLiteral("metaDL"), 0.0, none)},
        {QStringLiteral("arriving-queued"), questionJson(QStringLiteral("queuedDL"), 0.2, none)},
        {QStringLiteral("arriving-checking"),
         questionJson(QStringLiteral("checkingDL"), 0.3, none)},
        {QStringLiteral("landed-seeding"), questionJson(QStringLiteral("stalledUP"), 1.0, today)},
        {QStringLiteral("landed-stopped"), questionJson(QStringLiteral("stoppedUP"), 1.0, today)},
        {QStringLiteral("giving-seeding"),
         questionJson(QStringLiteral("uploading"), 1.0, yesterday)},
        {QStringLiteral("giving-checking"),
         questionJson(QStringLiteral("checkingUP"), 1.0, yesterday)},
        {QStringLiteral("resting-done"), questionJson(QStringLiteral("stoppedUP"), 1.0, yesterday)},
        {QStringLiteral("resting-half"), questionJson(QStringLiteral("stoppedDL"), 0.4, none)},
    };
}

QString questionPrefix(TorrentFilterModel::Question question)
{
    switch (question) {
    case TorrentFilterModel::NeedsYou:
        return QStringLiteral("needs-");
    case TorrentFilterModel::Arriving:
        return QStringLiteral("arriving-");
    case TorrentFilterModel::LandedToday:
        return QStringLiteral("landed-");
    case TorrentFilterModel::GivingBack:
        return QStringLiteral("giving-");
    case TorrentFilterModel::Resting:
        return QStringLiteral("resting-");
    case TorrentFilterModel::AnyQuestion:
        break;
    }
    return {};
}

/// `count` idle seeds, "torrent-000" up, in hash order a shuffle of their name order so a
/// poll's rows are scattered in the proxy. Speeds start at `speedStep` times the name's number.
QJsonObject seedLibrary(int count, qint64 speedStep = 0)
{
    QJsonObject torrents;
    for (int i = 0; i < count; ++i) {
        const int n = (i * 37) % count; // 37 is prime to the counts used
        torrents.insert(QStringLiteral("h%1").arg(i, 4, 10, QLatin1Char('0')),
                        QJsonObject{
                            {QStringLiteral("name"),
                             QStringLiteral("torrent-%1").arg(n, 3, 10, QLatin1Char('0'))},
                            {QStringLiteral("state"), QStringLiteral("stalledUP")},
                            {QStringLiteral("progress"), 1.0},
                            {QStringLiteral("upspeed"), speedStep * n},
                        });
    }
    return torrents;
}

/// Whether the proxy's rows read in its sort: upspeed descending, ties by name a to z.
bool sortedBySpeedDescending(const TorrentFilterModel &proxy)
{
    for (int row = 1; row < proxy.rowCount(); ++row) {
        const QModelIndex above = proxy.index(row - 1, 0);
        const QModelIndex below = proxy.index(row, 0);
        const qint64 a = proxy.data(above, TorrentModel::UpspeedRole).toLongLong();
        const qint64 b = proxy.data(below, TorrentModel::UpspeedRole).toLongLong();
        if (a < b)
            return false;
        if (a == b && proxy.data(above, TorrentModel::NameRole).toString() >
                          proxy.data(below, TorrentModel::NameRole).toString())
            return false;
    }
    return true;
}

QSet<QString> selectedHashes(const QItemSelectionModel &selection)
{
    QSet<QString> hashes;
    for (const QModelIndex &index : selection.selectedRows())
        hashes.insert(index.data(TorrentModel::HashRole).toString());
    return hashes;
}

QStringList visibleNames(const TorrentFilterModel &proxy)
{
    QStringList list;
    for (int row = 0; row < proxy.rowCount(); ++row)
        list.append(proxy.data(proxy.index(row, 0), TorrentModel::NameRole).toString());
    return list;
}

} // namespace

class TestFilterModel : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void statusFilters_data();
    void statusFilters();
    void categoryFilterIsThreeValued();
    void tagFilterIsThreeValued();
    void folderFilterTakesTheFoldersBelow();
    void onlyHashesKeepsThoseTorrents();
    void trackerFilterGroupsByHostAndTrackerless();
    void trackerFilterListsWhatTheRailCounts();
    void textMatchesNameHashCategoryAndTags();
    void textMatchesWordsAcrossSeparators();
    void textRanksPhraseThenOrderThenAny();
    void textRankHoldsEitherSortOrder();
    void filtersCombine();
    void sortsNamesNaturally();
    void sortByRoleNameAndOrder();
    void sortIsStableAcrossSpeedTicks();
    void tiesReadAToZEitherWay();
    void selectRowsIsOneRange();
    void countFollowsTheFilter();
    void liveSortRelayoutsOncePerPoll_data();
    void liveSortRelayoutsOncePerPoll();
    void liveSortKeepingTheOrderDoesNotRelayout();
    void heldSortStillFilters();
    void tiesFollowRenamesAndNewRows();
    void heldOrderKeepsRowsWhileValuesMove();
    void heldOrderStillFiltersAndTakesNewRows();
    void heldOrderPlacesAddsAtOnce();
    void explicitChangesApplyWhileHeld();
    void heldOrderOutlastsAPollBracket();
    void questionsSplitTheLibrary_data();
    void questionsSplitTheLibrary();
    void landedTodayTurnsOverAtMidnight();
    void aLoggedFailureNeedsYouAtOnce();
    void isWordsNameStates_data();
    void isWordsNameStates();
    void groupsRunUnderTheQuestions();
    void groupOrder();
    void hiddenGroupOnlyUnderQuestions();
    void spaceGroupsByFolderTheLargestFirst();
    void spaceGroupsCarryDrawnAndSmallRows();
    void spaceGroupDrawsItsEightLargest();
    void spaceFilterDropsScatteredRows();
    void spaceRemovalOfScatteredRows();
    void spaceInsertsThatTurnTheOrder();
    void spaceChangesThatLeaveTheFilter();
    void spaceSortsOncePerRemoval();
    void spaceGroupsCarryHealthSplit();
    void spaceHealthRole();
    void seedsWordFiltersByHealth_data();
    void seedsWordFiltersByHealth();
    void seedsWordAndsWithIs();
    void partialSeedsWordNarrowsNothing();
    void drivePlaceIsTheDeepestRailRow();
    void spaceByTrackerUsesOneHostPerTorrent();
    void spaceByDriveGroupsElsewhere();
    void spaceByTrackerMatchesAgentSums();
    void aTorrentThatChangesGroupMoves();
    void aHeldOrderStillRegroups();
    void aLoggedFailureRegroupsAtOnce();
    void midnightRegroups();
    void rowWordsAreRolesThatFollowTheSource();

private:
    TorrentModel m_source;
    TorrentFilterModel m_proxy;
};

void TestFilterModel::init()
{
    qbtfeed::full(m_source, library());
    m_proxy.setSourceModel(&m_source);
    m_proxy.setStatusFilter(TorrentFilterModel::All);
    m_proxy.clearCategory();
    m_proxy.clearTag();
    m_proxy.clearTracker();
    m_proxy.setText(QString());
    m_proxy.setFolder(QString());
    m_proxy.setOnlyHashes({});
    m_proxy.setSortRole(TorrentModel::NameRole);
    m_proxy.setSortOrder(Qt::AscendingOrder);
}

void TestFilterModel::statusFilters_data()
{
    QTest::addColumn<int>("filter");
    QTest::addColumn<QStringList>("hashes");

    QTest::newRow("all") << int(TorrentFilterModel::All)
                         << QStringList({QStringLiteral("1111"),
                                         QStringLiteral("2222"),
                                         QStringLiteral("3333"),
                                         QStringLiteral("4444"),
                                         QStringLiteral("5555"),
                                         QStringLiteral("6666")});
    QTest::newRow("downloading") << int(TorrentFilterModel::Downloading)
                                 << QStringList({QStringLiteral("1111"), QStringLiteral("3333")});
    QTest::newRow("seeding") << int(TorrentFilterModel::Seeding)
                             << QStringList({QStringLiteral("2222"), QStringLiteral("6666")});
    QTest::newRow("completed") << int(TorrentFilterModel::Completed)
                               << QStringList({QStringLiteral("2222"),
                                               QStringLiteral("4444"),
                                               QStringLiteral("6666")});
    QTest::newRow("stopped") << int(TorrentFilterModel::Stopped)
                             << QStringList({QStringLiteral("4444")});
    QTest::newRow("active") << int(TorrentFilterModel::Active)
                            << QStringList({QStringLiteral("1111"), QStringLiteral("2222")});
    QTest::newRow("stalled") << int(TorrentFilterModel::Stalled)
                             << QStringList({QStringLiteral("3333")});
    QTest::newRow("checking") << int(TorrentFilterModel::Checking)
                              << QStringList({QStringLiteral("6666")});
    QTest::newRow("errored") << int(TorrentFilterModel::Errored)
                             << QStringList({QStringLiteral("5555")});
}

void TestFilterModel::statusFilters()
{
    QFETCH(int, filter);
    QFETCH(QStringList, hashes);

    m_proxy.setStatusFilter(TorrentFilterModel::StatusFilter(filter));
    QStringList visible = visibleHashes(m_proxy);
    visible.sort();
    QStringList expected = hashes;
    expected.sort();
    QCOMPARE(visible, expected);
}

void TestFilterModel::categoryFilterIsThreeValued()
{
    QCOMPARE(m_proxy.rowCount(), 6); // unset: any category

    m_proxy.setCategory(QStringLiteral("linux"));
    QCOMPARE(m_proxy.rowCount(), 3);

    m_proxy.setCategory(QString()); // the rail's "none" row
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("4444")}));

    m_proxy.clearCategory();
    QCOMPARE(m_proxy.rowCount(), 6);
    QVERIFY(!m_proxy.category().isValid());
}

void TestFilterModel::folderFilterTakesTheFoldersBelow()
{
    // Board 42 F1: a picked folder lists its torrents and those of the save paths below it,
    // and only at a path-component boundary ("games-old" is not under "games").
    QJsonObject partial;
    const auto at = [&partial](const char *hash, const char *path) {
        partial.insert(QLatin1String(hash),
                       QJsonObject{{QStringLiteral("save_path"), QLatin1String(path)}});
    };
    at("1111", "/mnt/archive/games");
    at("2222", "/mnt/archive/games/handheld/");
    at("3333", "/mnt/archive/games-old");
    at("4444", "/mnt/archive");
    at("5555", "/srv/media/films");
    at("6666", "/mnt/archive/games");
    qbtfeed::partial(m_source, partial, {});

    QSignalSpy changed(&m_proxy, &TorrentFilterModel::folderChanged);
    m_proxy.setFolder(QStringLiteral("/mnt/archive/games/"));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(m_proxy.folder(), QStringLiteral("/mnt/archive/games"));
    QStringList hashes = visibleHashes(m_proxy);
    hashes.sort();
    QCOMPARE(hashes,
             QStringList({QStringLiteral("1111"), QStringLiteral("2222"), QStringLiteral("6666")}));

    m_proxy.setFolder(QStringLiteral("/mnt/archive"));
    QCOMPARE(m_proxy.rowCount(), 5);

    // It ANDs with the others, like every rail filter.
    m_proxy.setCategory(QStringLiteral("linux"));
    hashes = visibleHashes(m_proxy);
    hashes.sort();
    QCOMPARE(hashes,
             QStringList({QStringLiteral("1111"), QStringLiteral("3333"), QStringLiteral("6666")}));

    m_proxy.setFolder(QString());
    m_proxy.clearCategory();
    QCOMPARE(m_proxy.rowCount(), 6);
}

void TestFilterModel::onlyHashesKeepsThoseTorrents()
{
    // Board 42 J1: a move's "show" lists the job's torrents and no others.
    m_proxy.setOnlyHashes({QStringLiteral("2222"), QStringLiteral("5555"), QStringLiteral("9999")});
    QStringList hashes = visibleHashes(m_proxy);
    hashes.sort();
    QCOMPARE(hashes, QStringList({QStringLiteral("2222"), QStringLiteral("5555")}));
    m_proxy.setStatusFilter(TorrentFilterModel::Errored);
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("5555")}));
    m_proxy.setStatusFilter(TorrentFilterModel::All);
    m_proxy.setOnlyHashes({});
    QCOMPARE(m_proxy.rowCount(), 6);
}

void TestFilterModel::tagFilterIsThreeValued()
{
    m_proxy.setTag(QStringLiteral("keep"));
    QCOMPARE(m_proxy.rowCount(), 3);

    m_proxy.setTag(QStringLiteral("4k"));
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("2222")}));

    m_proxy.setTag(QString()); // untagged
    QStringList untagged = visibleHashes(m_proxy);
    untagged.sort();
    QCOMPARE(untagged, QStringList({QStringLiteral("3333"), QStringLiteral("5555")}));

    m_proxy.clearTag();
    QCOMPARE(m_proxy.rowCount(), 6);
}

void TestFilterModel::trackerFilterGroupsByHostAndTrackerless()
{
    m_proxy.setTracker(QStringLiteral("tracker.archlinux.org"));
    QStringList arch = visibleHashes(m_proxy);
    arch.sort();
    QCOMPARE(arch, QStringList({QStringLiteral("1111"), QStringLiteral("3333")}));

    m_proxy.setTracker(QStringLiteral("trackerless"));
    QStringList none = visibleHashes(m_proxy);
    none.sort();
    QCOMPARE(none, QStringList({QStringLiteral("4444"), QStringLiteral("6666")}));

    m_proxy.clearTracker();
    QCOMPARE(m_proxy.rowCount(), 6);
}

void TestFilterModel::trackerFilterListsWhatTheRailCounts()
{
    // 1111 announces to archlinux now and also lists opentrackr; 5555's only tracker is
    // opentrackr. 4444's trackers all fail, so its current tracker is "", but it still has an
    // opentrackr URL. The rail counts opentrackr 4; the filter lists 4. Review Q11: 4444 has
    // a tracker, so it is not trackerless; only 6666 (trackers_count 0) is.
    qbtfeed::partial(
        m_source,
        QJsonObject{{QStringLiteral("4444"), QJsonObject{{QStringLiteral("trackers_count"), 1}}}},
        QJsonArray());
    const QString arch = QStringLiteral("udp://tracker.archlinux.org:6969/announce");
    const QString open = QStringLiteral("https://tracker.opentrackr.org:443/announce");
    TrackerModel trackers;
    qbtfeed::full(trackers,
                  QJsonObject{
                      {arch, QJsonArray{QStringLiteral("1111"), QStringLiteral("3333")}},
                      {open,
                       QJsonArray{QStringLiteral("1111"),
                                  QStringLiteral("2222"),
                                  QStringLiteral("4444"),
                                  QStringLiteral("5555")}},
                  });
    trackers.setTrackerlessHashes({QStringLiteral("6666")});
    m_proxy.setTrackerModel(&trackers);

    const QString host = QStringLiteral("tracker.opentrackr.org");
    m_proxy.setTracker(host);
    QStringList shown = visibleHashes(m_proxy);
    shown.sort();
    QCOMPARE(shown, trackers.hashesFor(host));
    QCOMPARE(m_proxy.count(), 4);

    // The trackerless row lists what it counts: no tracker at all. 4444 is only under its
    // host.
    m_proxy.setTracker(trackerlessKey());
    shown = visibleHashes(m_proxy);
    shown.sort();
    QCOMPARE(shown, trackers.hashesFor(trackerlessKey()));
    QCOMPARE(shown, QStringList({QStringLiteral("6666")}));
    m_proxy.setTracker(QStringLiteral("")); // the three-valued "none" is the same row
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("6666")}));

    // A poll that drops 1111's opentrackr URL re-filters the open row.
    m_proxy.setTracker(host);
    QSignalSpy count(&m_proxy, &TorrentFilterModel::countChanged);
    qbtfeed::partial(
        trackers,
        QJsonObject{
            {open,
             QJsonArray{QStringLiteral("2222"), QStringLiteral("4444"), QStringLiteral("5555")}}},
        QJsonArray());
    QCOMPARE(m_proxy.count(), 3);
    QVERIFY(count.count() > 0);
    QVERIFY(!visibleHashes(m_proxy).contains(QStringLiteral("1111")));

    m_proxy.setTrackerModel(nullptr);
}

void TestFilterModel::textMatchesNameHashCategoryAndTags()
{
    m_proxy.setText(QStringLiteral("ARCHLINUX")); // case-insensitive on the name
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("1111")}));

    m_proxy.setText(QStringLiteral("22")); // hash prefix, not a substring anywhere
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("2222")}));

    m_proxy.setText(QStringLiteral("movies")); // category
    QCOMPARE(m_proxy.rowCount(), 2);

    m_proxy.setText(QStringLiteral("4k")); // tag
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("2222")}));

    m_proxy.setText(QStringLiteral("fedora 45")); // spec §7 Fig. 24
    QCOMPARE(m_proxy.rowCount(), 0);

    m_proxy.setText(QString());
    QCOMPARE(m_proxy.rowCount(), 6);
}

void TestFilterModel::textMatchesWordsAcrossSeparators()
{
    // DECISIONS C22 (#125): `.`, `_`, `-` and spaces fold to one space on both sides.
    m_proxy.setText(QStringLiteral("archlinux 2026 09")); // the name has dots and dashes
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("1111")}));

    m_proxy.setText(QStringLiteral("x86.64")); // "x86_64": the query folds too
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("1111")}));

    m_proxy.setText(QStringLiteral("bunny big")); // every word, any order
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("2222")}));

    m_proxy.setText(QStringLiteral("bunny movies")); // a word from the name, one from the category
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("2222")}));

    m_proxy.setText(QStringLiteral("bunny sintel")); // one word missing
    QCOMPARE(m_proxy.rowCount(), 0);

    m_proxy.setText(QStringLiteral("1111")); // a hash prefix, as typed
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("1111")}));
    m_proxy.setText(QStringLiteral("11.11")); // is never folded into one
    QCOMPARE(m_proxy.rowCount(), 0);

    m_proxy.setText(QStringLiteral(" ._- ")); // nothing left to look for: every row
    QCOMPARE(m_proxy.rowCount(), 6);
}

void TestFilterModel::textRanksPhraseThenOrderThenAny()
{
    TorrentModel source;
    const auto row = [](const QString &name, qint64 size) {
        return torrentJson(name, QStringLiteral("stoppedUP"), 1.0, {}, {}, {}, 0, size);
    };
    qbtfeed::full(
        source,
        QJsonObject{
            // Name order: a, b, c, d; size order: d, c, b, a.
            {QStringLiteral("aaaa"), row(QStringLiteral("a Bunny.Buck.Big"), 4)},       // any order
            {QStringLiteral("bbbb"), row(QStringLiteral("b Big.Buck.Bunny.1080p"), 3)}, // phrase
            {QStringLiteral("cccc"), row(QStringLiteral("c big_old_buck_bunny"), 2)},   // in order
            {QStringLiteral("dddd"), row(QStringLiteral("d Sintel"), 1)},
        });
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::SizeRole);
    proxy.setSortOrder(Qt::AscendingOrder);
    QCOMPARE(visibleHashes(proxy),
             QStringList({QStringLiteral("dddd"),
                          QStringLiteral("cccc"),
                          QStringLiteral("bbbb"),
                          QStringLiteral("aaaa")}));

    proxy.setText(QStringLiteral("big buck bunny"));
    QCOMPARE(visibleHashes(proxy),
             QStringList({QStringLiteral("bbbb"), QStringLiteral("cccc"), QStringLiteral("aaaa")}));

    // Rows of one rank keep the sort among them.
    proxy.setText(QStringLiteral("b"));
    QCOMPARE(visibleHashes(proxy),
             QStringList({QStringLiteral("cccc"), QStringLiteral("bbbb"), QStringLiteral("aaaa")}));

    // Cleared, the table's own sort is back.
    proxy.setText(QString());
    QCOMPARE(visibleHashes(proxy),
             QStringList({QStringLiteral("dddd"),
                          QStringLiteral("cccc"),
                          QStringLiteral("bbbb"),
                          QStringLiteral("aaaa")}));
}

void TestFilterModel::textRankHoldsEitherSortOrder()
{
    TorrentModel source;
    const auto row = [](const QString &name, qint64 size) {
        return torrentJson(name, QStringLiteral("stoppedUP"), 1.0, {}, {}, {}, 0, size);
    };
    qbtfeed::full(source,
                  QJsonObject{
                      {QStringLiteral("aaaa"), row(QStringLiteral("bunny big"), 1)},
                      {QStringLiteral("bbbb"), row(QStringLiteral("big.bunny"), 2)},
                      {QStringLiteral("cccc"), row(QStringLiteral("big x bunny"), 3)},
                  });
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::SizeRole);
    proxy.setText(QStringLiteral("big bunny"));
    const QStringList ranked{
        QStringLiteral("bbbb"), QStringLiteral("cccc"), QStringLiteral("aaaa")};
    proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(visibleHashes(proxy), ranked);
    proxy.setSortOrder(Qt::AscendingOrder);
    QCOMPARE(visibleHashes(proxy), ranked);

    // While the pointer holds the order, a new query still ranks at once.
    proxy.setHoldOrder(true);
    proxy.setText(QStringLiteral("bunny big"));
    QCOMPARE(visibleHashes(proxy),
             QStringList({QStringLiteral("aaaa"), QStringLiteral("bbbb"), QStringLiteral("cccc")}));
    proxy.setHoldOrder(false);
}

void TestFilterModel::filtersCombine()
{
    m_proxy.setStatusFilter(TorrentFilterModel::Completed);
    m_proxy.setCategory(QStringLiteral("linux"));
    QCOMPARE(visibleHashes(m_proxy), QStringList({QStringLiteral("6666")}));

    m_proxy.setTag(QStringLiteral("4k"));
    QCOMPARE(m_proxy.rowCount(), 0);
}

void TestFilterModel::sortsNamesNaturally()
{
    m_proxy.setSortRole(TorrentModel::NameRole);
    const QStringList names = visibleNames(m_proxy);

    // Case-insensitive and numeric: "part 2" before "part 10", "Big" between "arch" and "deb".
    QCOMPARE(names,
             QStringList({QStringLiteral("archlinux-2026.09.01-x86_64.iso"),
                          QStringLiteral("Big Buck Bunny 4K"),
                          QStringLiteral("debian part 2"),
                          QStringLiteral("debian part 10"),
                          QStringLiteral("Elephants Dream"),
                          QStringLiteral("NixOS minimal")}));
}

void TestFilterModel::sortByRoleNameAndOrder()
{
    m_proxy.setSortByRoleName(QStringLiteral("size"));
    QCOMPARE(m_proxy.sortRole(), int(TorrentModel::SizeRole));
    QCOMPARE(m_proxy.sortRoleName(), QStringLiteral("size"));
    QCOMPARE(visibleHashes(m_proxy).first(), QStringLiteral("3333")); // 100 bytes

    m_proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(visibleHashes(m_proxy).first(), QStringLiteral("2222")); // the biggest

    // A new role re-sorts by itself, in the order already chosen.
    m_proxy.setSortByRoleName(QStringLiteral("name"));
    QCOMPARE(visibleHashes(m_proxy).first(), QStringLiteral("6666")); // NixOS, z to a
    m_proxy.setSortByRoleName(QStringLiteral("size"));

    m_proxy.setSortByRoleName(QStringLiteral("nonsense"));
    QCOMPARE(m_proxy.sortRole(), int(TorrentModel::SizeRole)); // unchanged
}

void TestFilterModel::sortIsStableAcrossSpeedTicks()
{
    m_proxy.setSortRole(TorrentModel::NameRole);
    const QStringList before = visibleHashes(m_proxy);

    // Every torrent gets a different speed: sorted by name, nothing may move.
    qbtfeed::partial(
        m_source,
        QJsonObject{{QStringLiteral("1111"), QJsonObject{{QStringLiteral("dlspeed"), 5}}},
                    {QStringLiteral("2222"), QJsonObject{{QStringLiteral("dlspeed"), 4}}},
                    {QStringLiteral("3333"), QJsonObject{{QStringLiteral("dlspeed"), 3}}},
                    {QStringLiteral("4444"), QJsonObject{{QStringLiteral("dlspeed"), 2}}},
                    {QStringLiteral("5555"), QJsonObject{{QStringLiteral("dlspeed"), 1}}}},
        QJsonArray());
    QCOMPARE(visibleHashes(m_proxy), before);

    // Sorting by the speed itself does move them, and ties keep a deterministic order.
    m_proxy.setSortRole(TorrentModel::DlspeedRole);
    m_proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(visibleHashes(m_proxy).first(), QStringLiteral("1111"));
    const QStringList descending = visibleHashes(m_proxy);
    qbtfeed::partial(
        m_source,
        QJsonObject{{QStringLiteral("6666"), QJsonObject{{QStringLiteral("upspeed"), 99}}}},
        QJsonArray());
    QCOMPARE(visibleHashes(m_proxy), descending);
}

void TestFilterModel::tiesReadAToZEitherWay()
{
    // Five of the six are at 0 B/s: under "↓" (the default, descending) the downloading one
    // leads and the idle ones follow by name, a to z, not z to a.
    const QStringList idleByName{QStringLiteral("Big Buck Bunny 4K"),
                                 QStringLiteral("debian part 2"),
                                 QStringLiteral("debian part 10"),
                                 QStringLiteral("Elephants Dream"),
                                 QStringLiteral("NixOS minimal")};
    m_proxy.setSortRole(TorrentModel::DlspeedRole);
    m_proxy.setSortOrder(Qt::DescendingOrder);
    QStringList names = visibleNames(m_proxy);
    QCOMPARE(names.takeFirst(), QStringLiteral("archlinux-2026.09.01-x86_64.iso"));
    QCOMPARE(names, idleByName);

    // Ascending, the ties still read a to z, and the downloading one goes last.
    m_proxy.setSortOrder(Qt::AscendingOrder);
    names = visibleNames(m_proxy);
    QCOMPARE(names.takeLast(), QStringLiteral("archlinux-2026.09.01-x86_64.iso"));
    QCOMPARE(names, idleByName);
}

void TestFilterModel::selectRowsIsOneRange()
{
    QItemSelectionModel selection(&m_proxy);
    QSignalSpy changed(&selection, &QItemSelectionModel::selectionChanged);
    m_proxy.selectRows(&selection, 0, m_proxy.rowCount() - 1);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(selection.selectedRows().size(), m_proxy.rowCount());
    QCOMPARE(selection.selection().size(), 1); // one range, not one per row

    // Either order, clamped to the rows there are; added to what is selected.
    selection.clearSelection();
    m_proxy.selectRows(&selection, 4, 2);
    QCOMPARE(selection.selectedRows().size(), 3);
    m_proxy.selectRows(&selection, -5, 0);
    QCOMPARE(selection.selectedRows().size(), 4);
    m_proxy.selectRows(&selection, 5, 99);
    QCOMPARE(selection.selectedRows().size(), 5);

    // `replace` puts the range in place of what is selected, in one change: a shift+click.
    changed.clear();
    m_proxy.selectRows(&selection, 3, 2, true);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(selection.selectedRows().size(), 2);
    QVERIFY(selection.isRowSelected(2) && selection.isRowSelected(3));
    QVERIFY(!selection.isRowSelected(0));

    // A selection model over another model is left alone.
    QItemSelectionModel other(&m_source);
    m_proxy.selectRows(&other, 0, 3);
    QVERIFY(!other.hasSelection());
}

void TestFilterModel::countFollowsTheFilter()
{
    QSignalSpy spy(&m_proxy, &TorrentFilterModel::countChanged);
    m_proxy.setStatusFilter(TorrentFilterModel::Errored);
    QCOMPARE(m_proxy.count(), 1);
    QVERIFY(spy.count() > 0);

    m_proxy.setStatusFilter(TorrentFilterModel::All);
    QCOMPARE(m_proxy.count(), 6);
}

void TestFilterModel::liveSortRelayoutsOncePerPoll_data()
{
    QTest::addColumn<int>("busy");
    QTest::newRow("one") << 1;
    QTest::newRow("two") << 2;
    QTest::newRow("ten") << 10;
    QTest::newRow("sixty") << 60;
    QTest::newRow("all") << 200; // one run: Qt's own re-sort
}

void TestFilterModel::liveSortRelayoutsOncePerPoll()
{
    // Sorted by upload speed, a poll moving the speed of scattered rows re-sorts once, not
    // once per run of changed rows (#48), and the selection follows its torrents.
    QFETCH(int, busy);
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(200));
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    QItemSelectionModel selection(&proxy);
    proxy.selectRows(&selection, 0, 19);
    const QSet<QString> selected = selectedHashes(selection);

    QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
    for (int poll = 1; poll <= 3; ++poll) {
        QJsonObject diff;
        for (int i = 0; i < busy; ++i) {
            const int row = (i * 200 / busy + poll) % 200; // spread over the source rows
            diff.insert(
                source.torrentAt(row).hash,
                QJsonObject{{QStringLiteral("upspeed"), (i * 7919 + poll * 13) % 5000 + 1}});
        }
        layouts.clear();
        qbtfeed::partial(source, diff, QJsonArray());
        QVERIFY2(layouts.count() <= 1, qPrintable(QString::number(layouts.count())));
        QVERIFY(sortedBySpeedDescending(proxy));
        QCOMPARE(selectedHashes(selection), selected);
        QCOMPARE(proxy.rowCount(), 200);
        QVERIFY(proxy.dynamicSortFilter());
    }
}

void TestFilterModel::liveSortKeepingTheOrderDoesNotRelayout()
{
    // Speeds a step apart, each nudged by less than a step: the order stands, so no layout
    // change reaches the table, held or not.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(100, 10));
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    const QStringList before = visibleHashes(proxy);

    QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
    QSignalSpy changed(&proxy, &QAbstractItemModel::dataChanged);
    QJsonObject diff;
    for (int row = 0; row < 100; row += 3) {
        const Torrent &t = source.torrentAt(row);
        diff.insert(t.hash, QJsonObject{{QStringLiteral("upspeed"), t.upspeed + 3}});
    }
    qbtfeed::partial(source, diff, QJsonArray());
    QCOMPARE(layouts.count(), 0);
    QVERIFY(changed.count() > 0);
    QCOMPARE(visibleHashes(proxy), before);
}

void TestFilterModel::heldSortStillFilters()
{
    // Under "active", one poll starts scattered idle seeds and stops busy ones: while the sort
    // is held the rows still come and go, in order.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(120));
    QJsonObject start;
    for (int row = 0; row < 120; row += 4)
        start.insert(source.torrentAt(row).hash, QJsonObject{{QStringLiteral("upspeed"), row + 1}});
    qbtfeed::partial(source, start, QJsonArray());

    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setStatusFilter(TorrentFilterModel::Active);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(proxy.rowCount(), 30);

    QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
    QJsonObject diff;
    QSet<QString> expected;
    for (int row = 0; row < 120; ++row) {
        const QString hash = source.torrentAt(row).hash;
        if (row % 8 == 0) {
            diff.insert(hash, QJsonObject{{QStringLiteral("upspeed"), 0}}); // stops
        } else if (row % 4 == 0) {
            diff.insert(hash, QJsonObject{{QStringLiteral("upspeed"), 500 - row}}); // reorders
            expected.insert(hash);
        } else if (row % 10 == 1) {
            diff.insert(hash, QJsonObject{{QStringLiteral("upspeed"), 1000 + row}}); // starts
            expected.insert(hash);
        }
    }
    qbtfeed::partial(source, diff, QJsonArray());
    QVERIFY(layouts.count() <= 1);
    const QStringList visible = visibleHashes(proxy);
    QCOMPARE(QSet<QString>(visible.cbegin(), visible.cend()), expected);
    QVERIFY(sortedBySpeedDescending(proxy));
}

void TestFilterModel::tiesFollowRenamesAndNewRows()
{
    // The name tie-break is cached; a rename or a new torrent must not read a stale rank.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(50));
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(visibleNames(proxy).first(), QStringLiteral("torrent-000"));

    // A rename alone, every speed tied at 0.
    const QString first = proxy.hashAt(0);
    qbtfeed::partial(
        source,
        QJsonObject{{first, QJsonObject{{QStringLiteral("name"), QStringLiteral("zz last")}}}},
        QJsonArray());
    QCOMPARE(proxy.hashAt(proxy.rowCount() - 1), first);
    QVERIFY(sortedBySpeedDescending(proxy));

    // A rename in a poll that also re-sorts scattered rows (the held sort).
    const QString second = proxy.hashAt(0);
    QJsonObject diff;
    for (int row = 0; row < 50; row += 5)
        diff.insert(source.torrentAt(row).hash, QJsonObject{{QStringLiteral("upspeed"), row + 1}});
    diff.insert(second, QJsonObject{{QStringLiteral("name"), QStringLiteral("zzz later")}});
    qbtfeed::partial(source, diff, QJsonArray());
    QVERIFY(sortedBySpeedDescending(proxy));
    QCOMPARE(proxy.hashAt(proxy.rowCount() - 1), second);

    // A new torrent lands among the ties by name.
    qbtfeed::partial(
        source,
        QJsonObject{{QStringLiteral("new"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("aaa new")},
                                 {QStringLiteral("state"), QStringLiteral("stalledUP")}}}},
        QJsonArray());
    QVERIFY(sortedBySpeedDescending(proxy));
    QCOMPARE(proxy.rowCount(), 51);
}

namespace {

/// Every row's upload speed turned around (`base` less it), so a sort by speed turns the
/// table upside down.
QJsonObject reverseSpeeds(const TorrentModel &source, qint64 base)
{
    QJsonObject diff;
    for (int row = 0; row < source.rowCount(); ++row) {
        const Torrent &t = source.torrentAt(row);
        diff.insert(t.hash, QJsonObject{{QStringLiteral("upspeed"), base - t.upspeed}});
    }
    return diff;
}

} // namespace

void TestFilterModel::heldOrderKeepsRowsWhileValuesMove()
{
    // #51 D9: while the pointer is over the rows, a poll that re-sorts by speed changes the
    // values but not the order; letting go sorts once, and the selection follows its torrents.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(60, 10));
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    QItemSelectionModel selection(&proxy);
    proxy.selectRows(&selection, 0, 4);
    const QSet<QString> selected = selectedHashes(selection);
    const QStringList before = visibleHashes(proxy);

    QSignalSpy holds(&proxy, &TorrentFilterModel::holdOrderChanged);
    proxy.setHoldOrder(true);
    QVERIFY(proxy.holdOrder());
    QCOMPARE(holds.count(), 1);

    QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
    QSignalSpy changed(&proxy, &QAbstractItemModel::dataChanged);
    qbtfeed::partial(source, reverseSpeeds(source, 1000), QJsonArray());
    QCOMPARE(visibleHashes(proxy), before);
    QVERIFY(changed.count() > 0);
    QCOMPARE(layouts.count(), 0);
    // The values did change: the top row is now the slowest.
    QCOMPARE(proxy.data(proxy.index(0, 0), TorrentModel::UpspeedRole).toLongLong(), 1000 - 590);

    proxy.setHoldOrder(false);
    QCOMPARE(layouts.count(), 1);
    QVERIFY(sortedBySpeedDescending(proxy));
    QVERIFY(visibleHashes(proxy) != before);
    QCOMPARE(selectedHashes(selection), selected);
    QVERIFY(proxy.dynamicSortFilter());
}

void TestFilterModel::heldOrderStillFiltersAndTakesNewRows()
{
    // Held under "active": a torrent that stops leaves, one that starts comes in below the
    // held rows (nothing above it moves), and a new torrent takes its sorted place at once
    // (DECISIONS C20); on release all sort.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(40, 10)); // torrent-000 idle, the rest busy
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setStatusFilter(TorrentFilterModel::Active);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(proxy.rowCount(), 39);
    QStringList before = visibleHashes(proxy);
    proxy.setHoldOrder(true);

    const QString stopping = before.at(10);
    QString starting;
    for (int row = 0; row < source.rowCount(); ++row) {
        if (source.torrentAt(row).upspeed == 0)
            starting = source.torrentAt(row).hash;
    }
    QVERIFY(!starting.isEmpty());
    qbtfeed::partial(source,
                     QJsonObject{
                         {stopping, QJsonObject{{QStringLiteral("upspeed"), 0}}},
                         {starting, QJsonObject{{QStringLiteral("upspeed"), 99999}}},
                         {QStringLiteral("fresh"),
                          QJsonObject{{QStringLiteral("name"), QStringLiteral("fresh")},
                                      {QStringLiteral("state"), QStringLiteral("uploading")},
                                      {QStringLiteral("progress"), 1.0},
                                      {QStringLiteral("upspeed"), 88888}}},
                     },
                     QJsonArray());

    before.removeOne(stopping);
    const QStringList held = visibleHashes(proxy);
    QCOMPARE(held.size(), 40);
    // The fastest of all, so above every held row; the starting one below them.
    QCOMPARE(held.first(), QStringLiteral("fresh"));
    QCOMPARE(held.mid(1, 38), before);
    QCOMPARE(held.last(), starting);

    proxy.setHoldOrder(false);
    QVERIFY(sortedBySpeedDescending(proxy));
    QCOMPARE(proxy.hashAt(0), starting);
    QCOMPARE(proxy.hashAt(1), QStringLiteral("fresh"));
    QCOMPARE(proxy.rowOfHash(stopping), -1);
}

void TestFilterModel::heldOrderPlacesAddsAtOnce()
{
    // #124 (DECISIONS C20): sorted by date added, newest first, with the pointer over the
    // rows. Adds one after another each land where the sort puts them on the poll that brings
    // them, never at the end first; the held rows keep their order around them.
    const auto torrent = [](const QString &name, qint64 added, qint64 upspeed = 0) {
        return QJsonObject{{QStringLiteral("name"), name},
                           {QStringLiteral("state"), QStringLiteral("stalledUP")},
                           {QStringLiteral("progress"), 1.0},
                           {QStringLiteral("added_on"), added},
                           {QStringLiteral("upspeed"), upspeed}};
    };
    TorrentModel source;
    QJsonObject library;
    for (int i = 0; i < 20; ++i)
        library.insert(QStringLiteral("h%1").arg(i, 2, 10, QLatin1Char('0')),
                       torrent(QStringLiteral("old-%1").arg(i), 1000 + 10 * i));
    qbtfeed::full(source, library);
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::AddedOnRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    const QStringList before = visibleHashes(proxy);
    QCOMPARE(before.first(), QStringLiteral("h19"));
    proxy.setHoldOrder(true);

    // Three adds, one poll each: every one is the newest, so each goes to the top.
    for (int n = 1; n <= 3; ++n) {
        const QString hash = QStringLiteral("new%1").arg(n);
        qbtfeed::partial(source, QJsonObject{{hash, torrent(hash, 2000 + n)}}, QJsonArray());
        QCOMPARE(proxy.hashAt(0), hash);
        QCOMPARE(proxy.rowCount(), 20 + n);
    }
    QCOMPARE(visibleHashes(proxy).mid(3), before);

    // One added between two held rows (an older date) goes between them.
    qbtfeed::partial(source,
                     QJsonObject{{QStringLiteral("mid"), torrent(QStringLiteral("mid"), 1055)}},
                     QJsonArray());
    const int at = proxy.rowOfHash(QStringLiteral("mid"));
    QCOMPARE(proxy.hashAt(at - 1), QStringLiteral("h06"));
    QCOMPARE(proxy.hashAt(at + 1), QStringLiteral("h05"));
    // Two in one poll, the same slot: by their own order.
    qbtfeed::partial(source,
                     QJsonObject{{QStringLiteral("a"), torrent(QStringLiteral("a"), 3001)},
                                 {QStringLiteral("b"), torrent(QStringLiteral("b"), 3002)}},
                     QJsonArray());
    QCOMPARE(proxy.hashAt(0), QStringLiteral("b"));
    QCOMPARE(proxy.hashAt(1), QStringLiteral("a"));

    // The held rows still hold while their values move (sorted by speed now, ascending).
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::AscendingOrder);
    const QStringList bySpeed = visibleHashes(proxy);
    QJsonObject faster;
    for (int i = 0; i < 20; ++i)
        faster.insert(QStringLiteral("h%1").arg(i, 2, 10, QLatin1Char('0')),
                      QJsonObject{{QStringLiteral("upspeed"), 100 - i}});
    faster.insert(QStringLiteral("quick"), torrent(QStringLiteral("quick"), 4000, 1000000));
    qbtfeed::partial(source, faster, QJsonArray());
    QStringList held = visibleHashes(proxy);
    QCOMPARE(held.last(), QStringLiteral("quick")); // the fastest: last, ascending
    held.removeLast();
    QCOMPARE(held, bySpeed);

    proxy.setHoldOrder(false);
    QCOMPARE(proxy.hashAt(proxy.rowCount() - 1), QStringLiteral("quick"));
}

void TestFilterModel::explicitChangesApplyWhileHeld()
{
    // A new sort order, sort role or filter, asked for while the order is held, applies at
    // once; the hold then starts again from the new order.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(30, 10));
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    proxy.setHoldOrder(true);
    qbtfeed::partial(source, reverseSpeeds(source, 1000), QJsonArray());
    QVERIFY(!sortedBySpeedDescending(proxy));

    // The direction flips twice: back where it was, but sorted by the new speeds.
    proxy.setSortOrder(Qt::AscendingOrder);
    proxy.setSortOrder(Qt::DescendingOrder);
    QVERIFY(sortedBySpeedDescending(proxy));
    QVERIFY(proxy.holdOrder());
    // Still held: the next poll moves nothing.
    const QStringList afterSort = visibleHashes(proxy);
    qbtfeed::partial(source, reverseSpeeds(source, 1000), QJsonArray());
    QCOMPARE(visibleHashes(proxy), afterSort);

    // The filter text: sorted at once, and held again. (One word, so every match ranks the
    // same and the speed sort shows: 001 and 010 to 019.)
    proxy.setText(QStringLiteral("01"));
    QCOMPARE(proxy.rowCount(), 11);
    QVERIFY(sortedBySpeedDescending(proxy));
    const QStringList afterText = visibleHashes(proxy);
    qbtfeed::partial(source, reverseSpeeds(source, 1000), QJsonArray());
    QCOMPARE(visibleHashes(proxy), afterText);

    // A rail scope, likewise.
    proxy.setText(QString());
    proxy.setStatusFilter(TorrentFilterModel::Seeding);
    QCOMPARE(proxy.rowCount(), 30);
    QVERIFY(sortedBySpeedDescending(proxy));

    // The sort role: names, a to z.
    proxy.setSortRole(TorrentModel::NameRole);
    proxy.setSortOrder(Qt::AscendingOrder);
    QCOMPARE(visibleNames(proxy).first(), QStringLiteral("torrent-000"));
    QCOMPARE(visibleNames(proxy).last(), QStringLiteral("torrent-029"));
}

void TestFilterModel::heldOrderOutlastsAPollBracket()
{
    // A poll scattered over many runs takes #48's bracket; the hover hold lasts through the
    // bracket's own sort, and the release still sorts once with the selection following.
    TorrentModel source;
    qbtfeed::full(source, seedLibrary(200));
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setSortRole(TorrentModel::UpspeedRole);
    proxy.setSortOrder(Qt::DescendingOrder);
    QItemSelectionModel selection(&proxy);
    proxy.selectRows(&selection, 3, 9);
    const QSet<QString> selected = selectedHashes(selection);
    const QStringList before = visibleHashes(proxy);
    proxy.setHoldOrder(true);

    QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
    for (int poll = 1; poll <= 3; ++poll) {
        QJsonObject diff;
        for (int i = 0; i < 60; ++i) {
            const int row = (i * 200 / 60 + poll) % 200;
            diff.insert(
                source.torrentAt(row).hash,
                QJsonObject{{QStringLiteral("upspeed"), (i * 7919 + poll * 13) % 5000 + 1}});
        }
        qbtfeed::partial(source, diff, QJsonArray());
        QCOMPARE(visibleHashes(proxy), before);
        QVERIFY(proxy.dynamicSortFilter());
    }
    QCOMPARE(layouts.count(), 0);

    proxy.setHoldOrder(false);
    QCOMPARE(layouts.count(), 1);
    QVERIFY(sortedBySpeedDescending(proxy));
    QCOMPARE(selectedHashes(selection), selected);
}

void TestFilterModel::questionsSplitTheLibrary_data()
{
    QTest::addColumn<int>("question");
    QTest::newRow("needs you") << int(TorrentFilterModel::NeedsYou);
    QTest::newRow("arriving") << int(TorrentFilterModel::Arriving);
    QTest::newRow("landed today") << int(TorrentFilterModel::LandedToday);
    QTest::newRow("giving back") << int(TorrentFilterModel::GivingBack);
    QTest::newRow("resting") << int(TorrentFilterModel::Resting);
}

// DECISIONS C24 H2: each torrent answers one question, the rail's count is the rows the
// question shows, and the five together are the library.
void TestFilterModel::questionsSplitTheLibrary()
{
    QFETCH(int, question);
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    qbtfeed::full(source, questionLibrary());
    source.setFailure(QStringLiteral("needs-failed"),
                      {{QStringLiteral("headline"), QStringLiteral("didn't move")}});
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    FilterCounts counts;
    counts.setDay(&day);
    counts.setModel(&source);

    const auto asked = TorrentFilterModel::Question(question);
    QSignalSpy changed(&proxy, &TorrentFilterModel::questionChanged);
    proxy.setQuestion(asked);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(proxy.question(), asked);
    QStringList shown = visibleHashes(proxy);
    shown.sort();
    QStringList expected;
    for (const QString &hash : questionLibrary().keys()) {
        if (hash.startsWith(questionPrefix(asked)))
            expected.append(hash);
    }
    expected.sort();
    QCOMPARE(shown, expected);
    QCOMPARE(counts.questionCount(question), int(expected.size()));
    // C30 F9: each torrent's own question, whatever the proxy shows.
    for (const QString &hash : expected)
        QCOMPARE(proxy.questionOfHash(hash), question);
    QCOMPARE(proxy.questionOfHash(QStringLiteral("not-in-the-library")),
             int(TorrentFilterModel::AnyQuestion));
    // The rail's scope, the words aside: words that hide every row leave each in scope.
    proxy.setText(QStringLiteral("zzz-no-such-name"));
    QCOMPARE(proxy.rowCount(), 0);
    for (const QString &hash : questionLibrary().keys())
        QCOMPARE(proxy.hashInScope(hash), expected.contains(hash));
    QVERIFY(!proxy.hashInScope(QStringLiteral("not-in-the-library")));
    proxy.setText(QString());

    int sum = 0;
    for (int q = TorrentFilterModel::NeedsYou; q <= TorrentFilterModel::Resting; ++q)
        sum += counts.questionCount(q);
    QCOMPARE(sum, counts.total());
    QCOMPARE(counts.questionCount(TorrentFilterModel::AnyQuestion), counts.total());
    QCOMPARE(counts.needsYou(), 3);
    QCOMPARE(counts.arriving(), 4);
    QCOMPARE(counts.landedToday(), 2);
    QCOMPARE(counts.givingBack(), 2);
    QCOMPARE(counts.resting(), 2);

    proxy.setQuestion(TorrentFilterModel::AnyQuestion);
    QCOMPARE(proxy.rowCount(), int(questionLibrary().size()));
}

// "Landed today" is since local midnight: past it, with no poll, yesterday's arrivals are
// giving back or resting, in the rows and in the count.
void TestFilterModel::landedTodayTurnsOverAtMidnight()
{
    QDateTime now(QDate(2026, 10, 23), QTime(23, 59, 30));
    LocalDay day;
    day.setClock([&now]() { return now; });
    TorrentModel source;
    qbtfeed::full(
        source,
        QJsonObject{
            {QStringLiteral("seeding"),
             questionJson(
                 QStringLiteral("uploading"), 1.0, QDateTime(QDate(2026, 10, 23), QTime(8, 0)))},
            {QStringLiteral("stopped"),
             questionJson(
                 QStringLiteral("stoppedUP"), 1.0, QDateTime(QDate(2026, 10, 23), QTime(0, 0, 1)))},
        });
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    FilterCounts counts;
    counts.setDay(&day);
    counts.setModel(&source);
    proxy.setQuestion(TorrentFilterModel::LandedToday);
    QCOMPARE(proxy.rowCount(), 2);
    QCOMPARE(counts.landedToday(), 2);

    // Not a new day yet: nothing moves.
    QSignalSpy turned(&day, &LocalDay::dayChanged);
    day.check();
    QCOMPARE(turned.count(), 0);
    QCOMPARE(proxy.rowCount(), 2);

    now = QDateTime(QDate(2026, 10, 24), QTime(0, 0, 1));
    QSignalSpy countChanged(&proxy, &TorrentFilterModel::countChanged);
    QSignalSpy countsChanged(&counts, &FilterCounts::changed);
    day.check();
    QCOMPARE(turned.count(), 1);
    QCOMPARE(day.start(), QDateTime(QDate(2026, 10, 24), QTime(0, 0)));
    QCOMPARE(proxy.rowCount(), 0);
    QVERIFY(countChanged.count() >= 1);
    QCOMPARE(countsChanged.count(), 1);
    QCOMPARE(counts.landedToday(), 0);
    QCOMPARE(counts.givingBack(), 1);
    QCOMPARE(counts.resting(), 1);
    proxy.setQuestion(TorrentFilterModel::GivingBack);
    QCOMPARE(visibleHashes(proxy), QStringList{QStringLiteral("seeding")});

    // The timer that calls check() aims a second past the next midnight.
    QCOMPARE(LocalDay::msecsToNextMidnight(QDateTime(QDate(2026, 10, 24), QTime(23, 59, 0))),
             qint64(61000));
}

// The log's word makes a working torrent need you, and dismissing it gives it back, with no
// poll in between.
void TestFilterModel::aLoggedFailureNeedsYouAtOnce()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    qbtfeed::full(source, questionLibrary());
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    FilterCounts counts;
    counts.setDay(&day);
    counts.setModel(&source);
    proxy.setQuestion(TorrentFilterModel::NeedsYou);
    QCOMPARE(proxy.rowCount(), 2);
    QCOMPARE(counts.needsYou(), 2);

    source.setFailure(QStringLiteral("giving-seeding"),
                      {{QStringLiteral("headline"), QStringLiteral("didn't move")}});
    QVERIFY(visibleHashes(proxy).contains(QStringLiteral("giving-seeding")));
    QCOMPARE(counts.needsYou(), 3);
    QCOMPARE(counts.givingBack(), 2); // "needs-failed" has no failure here: it gives back too

    source.setFailure(QStringLiteral("giving-seeding"), {});
    QVERIFY(!visibleHashes(proxy).contains(QStringLiteral("giving-seeding")));
    QCOMPARE(counts.needsYou(), 2);
}

void TestFilterModel::isWordsNameStates_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QStringList>("hashes");

    const QStringList all{QStringLiteral("1111"),
                          QStringLiteral("2222"),
                          QStringLiteral("3333"),
                          QStringLiteral("4444"),
                          QStringLiteral("5555"),
                          QStringLiteral("6666")};
    QTest::newRow("a state") << QStringLiteral("is:stalled") << QStringList{QStringLiteral("3333")};
    QTest::newRow("any case") << QStringLiteral("IS:Errored")
                              << QStringList{QStringLiteral("5555")};
    QTest::newRow("a prefix only one has")
        << QStringLiteral("is:sta") << QStringList{QStringLiteral("3333")};
    QTest::newRow("two states, both")
        << QStringLiteral("is:downloading is:active") << QStringList{QStringLiteral("1111")};
    QTest::newRow("with words") << QStringLiteral("is:completed bunny")
                                << QStringList{QStringLiteral("2222")};
    QTest::newRow("words first") << QStringLiteral("bunny is:seeding")
                                 << QStringList{QStringLiteral("2222")};
    // While one is typed nothing empties: "is:" and a prefix two states share narrow nothing.
    QTest::newRow("is: alone") << QStringLiteral("is:") << all;
    QTest::newRow("a shared prefix") << QStringLiteral("is:s") << all;
    // A word no state starts with is a word of the query, which nothing matches.
    QTest::newRow("no such state") << QStringLiteral("is:sleeping") << QStringList();
}

// DECISIONS C24 H2: the rail lost its state rows; every state stays in the filter as `is:`.
void TestFilterModel::isWordsNameStates()
{
    QFETCH(QString, text);
    QFETCH(QStringList, hashes);
    m_proxy.setText(text);
    QStringList shown = visibleHashes(m_proxy);
    shown.sort();
    QCOMPARE(shown, hashes);
    QCOMPARE(m_proxy.text(), text);
    QCOMPARE(TorrentFilterModel::statusFilterForWord(u"stalled"), TorrentFilterModel::Stalled);
    QCOMPARE(TorrentFilterModel::statusFilterForWord(u"st"), TorrentFilterModel::All);
    QCOMPARE(TorrentFilterModel::isWords().size(), 8);
}

namespace {

/// The question of each shown row, in order.
QList<int> questionsShown(const TorrentFilterModel &proxy)
{
    QList<int> list;
    for (int row = 0; row < proxy.rowCount(); ++row)
        list.append(proxy.data(proxy.index(row, 0), TorrentFilterModel::QuestionRole).toInt());
    return list;
}

QStringList groupKeys(const TorrentFilterModel &proxy)
{
    QStringList keys;
    for (const QVariant &group : proxy.groups())
        keys.append(group.toMap().value(QStringLiteral("key")).toString());
    return keys;
}

} // namespace

// DECISIONS C24 H3: the rows display lists each question's torrents together, in the rail's
// order, the sort inside each whichever way it runs.
void TestFilterModel::groupsRunUnderTheQuestions()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    qbtfeed::full(source, questionLibrary());
    source.setFailure(QStringLiteral("needs-failed"),
                      {{QStringLiteral("headline"), QStringLiteral("didn't move")}});
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    proxy.setSortByRoleName(QStringLiteral("name"));
    QVERIFY(proxy.groups().isEmpty());

    QSignalSpy groupsChanged(&proxy, &TorrentFilterModel::groupsChanged);
    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    QCOMPARE(groupsChanged.count(), 1);
    for (const Qt::SortOrder order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        proxy.setSortOrder(order);
        const QList<int> shown = questionsShown(proxy);
        QVERIFY(std::is_sorted(shown.cbegin(), shown.cend()));
        QCOMPARE(groupKeys(proxy),
                 (QStringList{QStringLiteral("needsYou"),
                              QStringLiteral("arriving"),
                              QStringLiteral("landedToday"),
                              QStringLiteral("givingBack"),
                              QStringLiteral("resting")}));
        // Inside a group, the sort: arriving's four by name, either way.
        const QVariantMap arriving = proxy.groups().at(1).toMap();
        QCOMPARE(arriving.value(QStringLiteral("title")).toString(), QStringLiteral("arriving"));
        QCOMPARE(arriving.value(QStringLiteral("first")).toInt(), 3);
        QCOMPARE(arriving.value(QStringLiteral("count")).toInt(), 4);
        QCOMPARE(arriving.value(QStringLiteral("question")).toInt(),
                 int(TorrentFilterModel::Arriving));
        QStringList names;
        for (int row = 3; row < 7; ++row)
            names.append(proxy.data(proxy.index(row, 0), TorrentModel::NameRole).toString());
        QStringList sorted = names;
        std::sort(sorted.begin(), sorted.end());
        if (order == Qt::DescendingOrder)
            std::reverse(sorted.begin(), sorted.end());
        QCOMPARE(names, sorted);
    }
    QCOMPARE(proxy.groups().at(0).toMap().value(QStringLiteral("line")).toString(),
             QStringLiteral("3 fixes wait"));
    QCOMPARE(proxy.data(proxy.index(0, 0), TorrentFilterModel::GroupRole).toString(),
             QStringLiteral("needsYou"));

    // A question picked: one group. The table: none.
    proxy.setQuestion(TorrentFilterModel::Resting);
    QCOMPARE(groupKeys(proxy), QStringList{QStringLiteral("resting")});
    proxy.setGroupBy(TorrentFilterModel::NoGroups);
    QVERIFY(proxy.groups().isEmpty());
    QCOMPARE(proxy.data(proxy.index(0, 0), TorrentFilterModel::GroupRole).toString(), QString());
}

// DECISIONS C49 LY5 a: the layout's rows.order puts the groups in its order (`landed` is
// LandedToday, #288 build call 2); needs you stays first (LY4 a), the unnamed follow in theirs.
void TestFilterModel::groupOrder()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    qbtfeed::full(source, questionLibrary());
    source.setFailure(QStringLiteral("needs-failed"),
                      {{QStringLiteral("headline"), QStringLiteral("didn't move")}});
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    proxy.setSortByRoleName(QStringLiteral("name"));
    proxy.setGroupOrder({QStringLiteral("resting"),
                         QStringLiteral("needsYou"),
                         QStringLiteral("landed"),
                         QStringLiteral("nonsense")});
    // Nothing groups yet: the order waits for the rows display.
    QVERIFY(proxy.groups().isEmpty());
    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    const QStringList expected{QStringLiteral("needsYou"),
                               QStringLiteral("resting"),
                               QStringLiteral("landedToday"),
                               QStringLiteral("arriving"),
                               QStringLiteral("givingBack")};
    for (const Qt::SortOrder order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        proxy.setSortOrder(order);
        QCOMPARE(groupKeys(proxy), expected);
    }

    // A new order applies at once; an empty one is the questions' own.
    QSignalSpy groupsChanged(&proxy, &TorrentFilterModel::groupsChanged);
    proxy.setGroupOrder({QStringLiteral("givingBack")});
    QVERIFY(groupsChanged.count() >= 1);
    QCOMPARE(groupKeys(proxy).mid(0, 2),
             (QStringList{QStringLiteral("needsYou"), QStringLiteral("givingBack")}));
    proxy.setGroupOrder({});
    QCOMPARE(groupKeys(proxy),
             (QStringList{QStringLiteral("needsYou"),
                          QStringLiteral("arriving"),
                          QStringLiteral("landedToday"),
                          QStringLiteral("givingBack"),
                          QStringLiteral("resting")}));
}

// C49 LY4 a: rows.hidden leaves a group's rows out of the rows display only: the table (no
// groups) and a picked question still show them, the scope's facts still count them, and
// needs you is never hidden.
void TestFilterModel::hiddenGroupOnlyUnderQuestions()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    qbtfeed::full(source, questionLibrary());
    source.setFailure(QStringLiteral("needs-failed"),
                      {{QStringLiteral("headline"), QStringLiteral("didn't move")}});
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    const int all = proxy.count();
    const ScopeFacts before = proxy.scopeFacts();

    proxy.setHiddenGroups({QStringLiteral("resting"), QStringLiteral("needsYou")});
    QCOMPARE(proxy.count(), all); // the table: every row

    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    QCOMPARE(groupKeys(proxy),
             (QStringList{QStringLiteral("needsYou"),
                          QStringLiteral("arriving"),
                          QStringLiteral("landedToday"),
                          QStringLiteral("givingBack")}));
    const QList<int> shown = questionsShown(proxy);
    QVERIFY(!shown.contains(int(TorrentFilterModel::Resting)));
    QVERIFY(proxy.count() < all);
    QCOMPARE(proxy.scopeFacts().resting, before.resting);
    QVERIFY(before.resting > 0);

    // The rail's question picks resting: its rows show.
    proxy.setQuestion(TorrentFilterModel::Resting);
    QCOMPARE(groupKeys(proxy), QStringList{QStringLiteral("resting")});
    QVERIFY(proxy.count() > 0);
    proxy.setQuestion(TorrentFilterModel::AnyQuestion);
    QVERIFY(!groupKeys(proxy).contains(QStringLiteral("resting")));

    // `landed` is LandedToday; shown again when the layout lets go.
    proxy.setHiddenGroups({QStringLiteral("landed")});
    QCOMPARE(groupKeys(proxy),
             (QStringList{QStringLiteral("needsYou"),
                          QStringLiteral("arriving"),
                          QStringLiteral("givingBack"),
                          QStringLiteral("resting")}));
    proxy.setHiddenGroups({});
    QCOMPARE(groupKeys(proxy).size(), 5);

    // Back to the table with a group hidden: every row again.
    proxy.setHiddenGroups({QStringLiteral("arriving")});
    QVERIFY(proxy.count() < all);
    proxy.setGroupBy(TorrentFilterModel::NoGroups);
    QCOMPARE(proxy.count(), all);
}

// Board 51 D12 a (C32): space groups by save path, the largest folder first, and inside each
// the largest torrent first whatever the sort; a folder that grows past another moves up.
void TestFilterModel::spaceGroupsByFolderTheLargestFirst()
{
    QJsonObject partial;
    const auto at = [&partial](const char *hash, const char *path) {
        partial.insert(QLatin1String(hash),
                       QJsonObject{{QStringLiteral("save_path"), QLatin1String(path)}});
    };
    // Sizes: 1111 1.4 GB, 2222 4.2 GB, 3333 100 B, 4444 200 B, 5555 300 B, 6666 400 B.
    at("1111", "/data/linux");
    at("2222", "/data/films/");
    at("3333", "/data/linux");
    at("4444", "/data/misc");
    at("5555", "/data/films");
    at("6666", "/data/linux");
    qbtfeed::partial(m_source, partial, {});
    m_proxy.setSortByRoleName(QStringLiteral("name"));
    m_proxy.setSortOrder(Qt::AscendingOrder);
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);
    QCOMPARE(groupKeys(m_proxy),
             (QStringList{QStringLiteral("/data/films"),
                          QStringLiteral("/data/linux"),
                          QStringLiteral("/data/misc")}));
    QCOMPARE(visibleHashes(m_proxy),
             (QStringList{QStringLiteral("2222"),
                          QStringLiteral("5555"),
                          QStringLiteral("1111"),
                          QStringLiteral("6666"),
                          QStringLiteral("3333"),
                          QStringLiteral("4444")}));
    const QVariantMap films = m_proxy.groups().at(0).toMap();
    QCOMPARE(films.value(QStringLiteral("title")).toString(), QStringLiteral("/data/films"));
    QCOMPARE(films.value(QStringLiteral("count")).toInt(), 2);
    QCOMPARE(films.value(QStringLiteral("bytes")).toLongLong(), 4209067950LL + 300);
    QVERIFY(
        films.value(QStringLiteral("line")).toString().startsWith(QStringLiteral("2 torrents · ")));
    QCOMPARE(m_proxy.data(m_proxy.index(0, 0), TorrentFilterModel::GroupRole).toString(),
             QStringLiteral("/data/films"));
    // The sort's direction changes nothing in space.
    m_proxy.setSortOrder(Qt::DescendingOrder);
    QCOMPARE(visibleHashes(m_proxy).first(), QStringLiteral("2222"));
    QCOMPARE(visibleHashes(m_proxy).last(), QStringLiteral("4444"));
    m_proxy.setSortOrder(Qt::AscendingOrder);

    // The rows shown decide: without the 4.2 GB film, linux is the largest.
    m_proxy.setText(QStringLiteral("debian"));
    QCOMPARE(groupKeys(m_proxy),
             (QStringList{QStringLiteral("/data/misc"), QStringLiteral("/data/linux")}));
    m_proxy.setText(QString());

    // misc grows past everything (a magnet's metadata came): it goes first.
    qbtfeed::partial(
        m_source,
        QJsonObject{{QStringLiteral("4444"), QJsonObject{{QStringLiteral("size"), 9000000000LL}}}},
        {});
    QCOMPARE(groupKeys(m_proxy).first(), QStringLiteral("/data/misc"));
    QCOMPARE(visibleHashes(m_proxy).first(), QStringLiteral("4444"));
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
}

namespace {

/// The six torrents in three folders, as spaceGroupsByFolderTheLargestFirst() puts them, each
/// with `fields` of its own beside its save path.
void spaceFolders(TorrentModel &source, const QHash<QString, QJsonObject> &fields = {})
{
    const QList<std::pair<const char *, const char *>> paths{{"1111", "/data/linux"},
                                                             {"2222", "/data/films"},
                                                             {"3333", "/data/linux"},
                                                             {"4444", "/data/misc"},
                                                             {"5555", "/data/films"},
                                                             {"6666", "/data/linux"}};
    QJsonObject partial;
    for (const auto &[hash, path] : paths) {
        QJsonObject torrent = fields.value(QLatin1String(hash));
        torrent.insert(QStringLiteral("save_path"), QLatin1String(path));
        partial.insert(QLatin1String(hash), torrent);
    }
    qbtfeed::partial(source, partial, {});
}

QList<int> ints(const QVariant &list)
{
    QList<int> out;
    for (const QVariant &value : list.toList())
        out << value.toInt();
    return out;
}

QList<qint64> longs(const QVariant &list)
{
    QList<qint64> out;
    for (const QVariant &value : list.toList())
        out << value.toLongLong();
    return out;
}

} // namespace

// #314, C58 SB11: each space group carries Space's split, made once a poll: the rows drawn as
// blocks (at or over 1 % of the group) with their sizes, and the rows under it, for the chips.
void TestFilterModel::spaceGroupsCarryDrawnAndSmallRows()
{
    spaceFolders(m_source);
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);
    // films: 2222 (4.2 GB) 5555 (300 B); linux: 1111 (1.4 GB) 6666 (400 B) 3333 (100 B);
    // misc: 4444 (200 B) alone, so drawn: it is all of its group.
    const QVariantList groups = m_proxy.groups();
    QCOMPARE(groups.size(), 3);
    const QVariantMap films = groups.at(0).toMap();
    QCOMPARE(ints(films.value(QStringLiteral("drawn"))), QList<int>{0});
    QCOMPARE(longs(films.value(QStringLiteral("drawnSizes"))), QList<qint64>{4209067950LL});
    QCOMPARE(films.value(QStringLiteral("drawnBytes")).toLongLong(), 4209067950LL);
    QCOMPARE(ints(films.value(QStringLiteral("small"))), QList<int>{1});
    const QVariantMap linux = groups.at(1).toMap();
    QCOMPARE(ints(linux.value(QStringLiteral("drawn"))), QList<int>{2});
    QCOMPARE(ints(linux.value(QStringLiteral("small"))), (QList<int>{3, 4}));
    const QVariantMap misc = groups.at(2).toMap();
    QCOMPARE(ints(misc.value(QStringLiteral("drawn"))), QList<int>{5});
    QCOMPARE(longs(misc.value(QStringLiteral("drawnSizes"))), QList<qint64>{200});
    QVERIFY(misc.value(QStringLiteral("small")).toList().isEmpty());
    // Every row is drawn or small, once.
    for (const QVariant &value : groups) {
        const QVariantMap group = value.toMap();
        QCOMPARE(group.value(QStringLiteral("drawn")).toList().size() +
                     group.value(QStringLiteral("small")).toList().size(),
                 group.value(QStringLiteral("count")).toInt());
    }

    // Other groupings carry none of it.
    m_proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    QVERIFY(!m_proxy.groups().at(0).toMap().contains(QStringLiteral("drawn")));
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
}

// C58 SB2 b (assumed, #352): a big group of like-sized torrents, each far under 1 % of it,
// still draws its 8 largest as blocks; the rest are chips. (A small group, where a speck sits
// beside a big one, is as before: the test above.)
void TestFilterModel::spaceGroupDrawsItsEightLargest()
{
    QJsonObject many;
    for (int i = 0; i < 3000; ++i) {
        QJsonObject torrent = torrentJson(QStringLiteral("t%1").arg(i),
                                          QStringLiteral("uploading"),
                                          1.0,
                                          QString(),
                                          QString(),
                                          QString(),
                                          0,
                                          1000);
        torrent.insert(QStringLiteral("save_path"), QStringLiteral("/data/many"));
        many.insert(QStringLiteral("h%1").arg(i, 4, 10, QLatin1Char('0')), torrent);
    }
    qbtfeed::full(m_source, many);
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);
    const QVariantList groups = m_proxy.groups();
    QCOMPARE(groups.size(), 1);
    const QVariantMap group = groups.at(0).toMap();
    QCOMPARE(group.value(QStringLiteral("count")).toInt(), 3000);
    QCOMPARE(ints(group.value(QStringLiteral("drawn"))), (QList<int>{0, 1, 2, 3, 4, 5, 6, 7}));
    QCOMPARE(group.value(QStringLiteral("drawnBytes")).toLongLong(), 8000);
    QCOMPARE(group.value(QStringLiteral("small")).toList().size(), 2992);
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
}

namespace {

QJsonObject spaceTorrent(const char *name, const char *folder, qint64 gb)
{
    return QJsonObject{
        {QStringLiteral("name"), QLatin1String(name)},
        {QStringLiteral("save_path"), QLatin1String(folder)},
        {QStringLiteral("size"), gb * 1000000000LL},
        {QStringLiteral("state"), QStringLiteral("stoppedUP")},
        {QStringLiteral("progress"), 1.0},
    };
}

/// Two folders: /A holds 100 GB in three rows, /B 90 GB in one, so /A comes first until its
/// rows go. Fed one at a time, a1 and a3 are neighbours in the source and apart in the proxy.
void feedTwoFolders(TorrentModel &source)
{
    const auto add = [&source](const char *hash, const QJsonObject &torrent) {
        qbtfeed::partial(source, QJsonObject{{QLatin1String(hash), torrent}}, {});
    };
    add("a1", spaceTorrent("x1", "/A", 40));
    add("a3", spaceTorrent("x3", "/A", 30));
    add("a2", spaceTorrent("x2 keep", "/A", 30));
    add("b1", spaceTorrent("keep b", "/B", 90));
}

/// `proxy` against one set up on the same source from the start: the same rows, the same
/// groups, and a mapping that agrees both ways.
void compareWithFresh(const TorrentFilterModel &proxy, TorrentModel &source)
{
    TorrentFilterModel fresh;
    fresh.setSourceModel(&source);
    fresh.setText(proxy.text());
    fresh.setGroupBy(TorrentFilterModel::BySpace);
    QCOMPARE(visibleHashes(proxy), visibleHashes(fresh));
    QCOMPARE(proxy.groups(), fresh.groups());
    for (int row = 0; row < proxy.rowCount(); ++row)
        QCOMPARE(proxy.mapFromSource(proxy.mapToSource(proxy.index(row, 0))).row(), row);
}

} // namespace

// #375: several proxy rows leave in one operation, and without the first of them the other
// folder is the larger. A re-sort in the middle of Qt's own loop took the wrong rows.
void TestFilterModel::spaceFilterDropsScatteredRows()
{
    TorrentModel source;
    feedTwoFolders(source);
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setGroupBy(TorrentFilterModel::BySpace);
    QCOMPARE(visibleHashes(proxy),
             (QStringList{QStringLiteral("a1"),
                          QStringLiteral("a2"),
                          QStringLiteral("a3"),
                          QStringLiteral("b1")}));
    const QAbstractItemModelTester tester(&proxy);
    proxy.setText(QStringLiteral("keep"));
    QCOMPARE(visibleHashes(proxy), (QStringList{QStringLiteral("b1"), QStringLiteral("a2")}));
    compareWithFresh(proxy, source);
    // And back: the two return apart, and turn the order again.
    proxy.setText(QString());
    QCOMPARE(visibleHashes(proxy).first(), QStringLiteral("a1"));
    compareWithFresh(proxy, source);
}

void TestFilterModel::spaceRemovalOfScatteredRows()
{
    TorrentModel source;
    feedTwoFolders(source);
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setGroupBy(TorrentFilterModel::BySpace);
    const QAbstractItemModelTester tester(&proxy);
    qbtfeed::partial(source, {}, {QStringLiteral("a1"), QStringLiteral("a3")});
    QCOMPARE(visibleHashes(proxy), (QStringList{QStringLiteral("b1"), QStringLiteral("a2")}));
    compareWithFresh(proxy, source);
}

void TestFilterModel::spaceInsertsThatTurnTheOrder()
{
    TorrentModel source;
    qbtfeed::partial(source,
                     QJsonObject{{QStringLiteral("a2"), spaceTorrent("x2 keep", "/A", 30)},
                                 {QStringLiteral("b1"), spaceTorrent("keep b", "/B", 90)}},
                     {});
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setGroupBy(TorrentFilterModel::BySpace);
    const QAbstractItemModelTester tester(&proxy);
    qbtfeed::partial(source,
                     QJsonObject{{QStringLiteral("a1"), spaceTorrent("x1", "/A", 40)},
                                 {QStringLiteral("a3"), spaceTorrent("x3", "/A", 30)},
                                 {QStringLiteral("b0"), spaceTorrent("a", "/B", 1)}},
                     {});
    QCOMPARE(visibleHashes(proxy),
             (QStringList{QStringLiteral("a1"),
                          QStringLiteral("a2"),
                          QStringLiteral("a3"),
                          QStringLiteral("b1"),
                          QStringLiteral("b0")}));
    compareWithFresh(proxy, source);
}

// The same rows leave the filter by a change of their own (renamed): one run of source rows,
// then two runs with one between them.
void TestFilterModel::spaceChangesThatLeaveTheFilter()
{
    TorrentModel source;
    feedTwoFolders(source);
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setText(QStringLiteral("e"));
    proxy.setGroupBy(TorrentFilterModel::BySpace);
    const QAbstractItemModelTester tester(&proxy);
    const auto rename = [&source](const char *one, const char *other, const char *name) {
        const QJsonObject named{{QStringLiteral("name"), QLatin1String(name)}};
        qbtfeed::partial(
            source, QJsonObject{{QLatin1String(one), named}, {QLatin1String(other), named}}, {});
    };
    rename("a1", "a3", "x1 e");
    QCOMPARE(visibleHashes(proxy).size(), 4);
    compareWithFresh(proxy, source);
    rename("a1", "a3", "x1");
    QCOMPARE(visibleHashes(proxy), (QStringList{QStringLiteral("b1"), QStringLiteral("a2")}));
    compareWithFresh(proxy, source);
    rename("a1", "a2", "x1 e");
    compareWithFresh(proxy, source);
    rename("a1", "a2", "x1");
    QCOMPARE(visibleHashes(proxy), QStringList{QStringLiteral("b1")});
    compareWithFresh(proxy, source);
}

// A sort of the whole list only when a folder's size changed, and one for a delete of many:
// 3,500 torrents, every fifth gone; then polls of speeds, which sort nothing.
void TestFilterModel::spaceSortsOncePerRemoval()
{
    TorrentModel source;
    QJsonObject library = seedLibrary(3500);
    int at = 0;
    for (auto it = library.begin(); it != library.end(); ++it, ++at) {
        QJsonObject torrent = it->toObject();
        torrent.insert(QStringLiteral("save_path"), QStringLiteral("/data/%1").arg(at % 40));
        torrent.insert(QStringLiteral("size"), 1000 + (at * 7919) % 5000);
        *it = torrent;
    }
    qbtfeed::full(source, library);
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setGroupBy(TorrentFilterModel::BySpace);
    QSignalSpy layouts(&proxy, &QAbstractItemModel::layoutChanged);
    QJsonArray gone;
    for (int row = 0; row < source.rowCount(); row += 5)
        gone.append(source.torrentAt(row).hash);
    qbtfeed::partial(source, {}, gone);
    QCOMPARE(proxy.rowCount(), 2800);
    QVERIFY2(layouts.count() <= 1, qPrintable(QString::number(layouts.count())));
    compareWithFresh(proxy, source);

    layouts.clear();
    for (int poll = 1; poll <= 3; ++poll) {
        QJsonObject diff;
        for (int row = poll; row < source.rowCount(); row += 9)
            diff.insert(source.torrentAt(row).hash,
                        QJsonObject{{QStringLiteral("upspeed"), row * poll}});
        qbtfeed::partial(source, diff, {});
    }
    QCOMPARE(layouts.count(), 0);
}

// C58 SB5, SB11: each space group splits its bytes and counts by swarm health, by the rule
// `omaseed space` uses (core/SpaceSums), thin under 10.
void TestFilterModel::spaceGroupsCarryHealthSplit()
{
    const auto swarm = [](double progress, int seeders) {
        return QJsonObject{{QStringLiteral("progress"), progress},
                           {QStringLiteral("num_complete"), seeders}};
    };
    spaceFolders(m_source,
                 {{QStringLiteral("2222"), swarm(1.0, 12)},
                  {QStringLiteral("5555"), swarm(0.5, 40)},
                  {QStringLiteral("1111"), swarm(1.0, 1)},
                  {QStringLiteral("6666"), swarm(1.0, 0)},
                  {QStringLiteral("3333"), swarm(1.0, 9)},
                  {QStringLiteral("4444"), swarm(1.0, -1)}});
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);
    const QVariantList groups = m_proxy.groups();
    const auto slot = [&groups](int group, const char *health) {
        const QVariantMap split = groups.at(group).toMap().value(QStringLiteral("health")).toMap();
        const QVariantMap one = split.value(QLatin1String(health)).toMap();
        return std::pair<int, qint64>{one.value(QStringLiteral("count")).toInt(),
                                      one.value(QStringLiteral("bytes")).toLongLong()};
    };
    using Slot = std::pair<int, qint64>;
    QCOMPARE(slot(0, "wellSeeded"), (Slot{1, 4209067950LL}));
    QCOMPARE(slot(0, "incomplete"), (Slot{1, 300}));
    QCOMPARE(slot(0, "thin"), (Slot{0, 0}));
    QCOMPARE(slot(1, "alone"), (Slot{1, 1404304589LL}));
    QCOMPARE(slot(1, "notCounted"), (Slot{1, 400}));
    QCOMPARE(slot(1, "thin"), (Slot{1, 100}));
    QCOMPARE(slot(2, "unknown"), (Slot{1, 200}));
    // Every word is there, zero or not.
    QCOMPARE(groups.at(2).toMap().value(QStringLiteral("health")).toMap().size(), 6);
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
}

// C58 SB3, SB5: each row's health is a role (the one its group's split counts it under, 10
// seeders for thin), and its fact in the health paint the board's words: seeders, "only you",
// S7's hint (private "replaced?", public "no count"), "not asked yet", the percent done.
namespace {

/// C58 SB7's six healths over the six torrents: 2222 well, 3333 thin, 1111 alone, 6666 no
/// count, 4444 unknown, 5555 incomplete.
void sixHealths(TorrentModel &source)
{
    const auto swarm = [](double progress, int seeders) {
        return QJsonObject{{QStringLiteral("progress"), progress},
                           {QStringLiteral("num_complete"), seeders}};
    };
    spaceFolders(source,
                 {{QStringLiteral("2222"), swarm(1.0, 38)},
                  {QStringLiteral("5555"), swarm(0.5, 40)},
                  {QStringLiteral("1111"), swarm(1.0, 1)},
                  {QStringLiteral("6666"), swarm(1.0, 0)},
                  {QStringLiteral("3333"), swarm(1.0, 4)},
                  {QStringLiteral("4444"), swarm(1.0, -1)}});
}

QStringList sortedShown(const TorrentFilterModel &proxy)
{
    QStringList shown = visibleHashes(proxy);
    shown.sort();
    return shown;
}

} // namespace

void TestFilterModel::seedsWordFiltersByHealth_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QStringList>("hashes");
    QTest::newRow("well") << QStringLiteral("seeds:well") << QStringList{QStringLiteral("2222")};
    QTest::newRow("thin") << QStringLiteral("seeds:thin") << QStringList{QStringLiteral("3333")};
    QTest::newRow("alone") << QStringLiteral("seeds:alone") << QStringList{QStringLiteral("1111")};
    QTest::newRow("no count, any case")
        << QStringLiteral("SEEDS:NoCount") << QStringList{QStringLiteral("6666")};
    QTest::newRow("unknown") << QStringLiteral("seeds:unknown")
                             << QStringList{QStringLiteral("4444")};
    QTest::newRow("incomplete") << QStringLiteral("seeds:incomplete")
                                << QStringList{QStringLiteral("5555")};
    // Several are a set: a torrent has one health.
    QTest::newRow("thin or alone") << QStringLiteral("seeds:thin seeds:alone")
                                   << QStringList{QStringLiteral("1111"), QStringLiteral("3333")};
    // A word no health starts with stays a word of the query, which nothing matches.
    QTest::newRow("no such health") << QStringLiteral("seeds:plenty") << QStringList();
}

// DECISIONS C58 SB7: `seeds:` keeps the torrents of a swarm health, as Space paints them
// (SpaceSums::healthOf at 10 seeders).
void TestFilterModel::seedsWordFiltersByHealth()
{
    QFETCH(QString, text);
    QFETCH(QStringList, hashes);
    sixHealths(m_source);
    m_proxy.setText(text);
    QCOMPARE(sortedShown(m_proxy), hashes);
    QCOMPARE(TorrentFilterModel::seedsWords(),
             (QStringList{QStringLiteral("well"),
                          QStringLiteral("thin"),
                          QStringLiteral("alone"),
                          QStringLiteral("nocount"),
                          QStringLiteral("unknown"),
                          QStringLiteral("incomplete")}));
    QCOMPARE(TorrentFilterModel::seedsWordOfHealth(QStringLiteral("notCounted")),
             QStringLiteral("nocount"));
    QCOMPARE(TorrentFilterModel::healthOfSeedsWord(QStringLiteral("well")),
             QStringLiteral("wellSeeded"));
    // Each row's word is its SpaceHealthRole's.
    for (int row = 0; row < m_proxy.rowCount(); ++row) {
        const QString health =
            m_proxy.data(m_proxy.index(row, 0), TorrentFilterModel::SpaceHealthRole).toString();
        QVERIFY(text.contains(TorrentFilterModel::seedsWordOfHealth(health), Qt::CaseInsensitive));
    }
}

// C58 SB7: the word ANDs with `is:` and with the rest of the query.
void TestFilterModel::seedsWordAndsWithIs()
{
    sixHealths(m_source);
    m_proxy.setText(QStringLiteral("is:downloading seeds:thin"));
    QCOMPARE(sortedShown(m_proxy), QStringList{QStringLiteral("3333")});
    m_proxy.setText(QStringLiteral("seeds:thin is:downloading seeds:alone"));
    QCOMPARE(sortedShown(m_proxy), (QStringList{QStringLiteral("1111"), QStringLiteral("3333")}));
    m_proxy.setText(QStringLiteral("seeds:well is:downloading"));
    QCOMPARE(sortedShown(m_proxy), QStringList());
    m_proxy.setText(QStringLiteral("bunny seeds:well"));
    QCOMPARE(sortedShown(m_proxy), QStringList{QStringLiteral("2222")});
    m_proxy.setText(QStringLiteral("bunny seeds:alone"));
    QCOMPARE(sortedShown(m_proxy), QStringList());
    // A place narrows too: the word works inside it.
    m_proxy.setFolder(QStringLiteral("/data/linux"));
    m_proxy.setText(QStringLiteral("seeds:alone"));
    QCOMPARE(sortedShown(m_proxy), QStringList{QStringLiteral("1111")});
    m_proxy.setFolder(QStringLiteral("/data/films"));
    QCOMPARE(sortedShown(m_proxy), QStringList());
}

// C58 SB7: while one is typed nothing empties.
void TestFilterModel::partialSeedsWordNarrowsNothing()
{
    sixHealths(m_source);
    const QStringList all{QStringLiteral("1111"),
                          QStringLiteral("2222"),
                          QStringLiteral("3333"),
                          QStringLiteral("4444"),
                          QStringLiteral("5555"),
                          QStringLiteral("6666")};
    for (const char *text : {"seeds:", "seeds:al", "seeds:no", "seeds:w", "seeds:i"}) {
        m_proxy.setText(QLatin1String(text));
        QCOMPARE(sortedShown(m_proxy), all);
    }
    // Only a whole word narrows, even a part only one word has.
    m_proxy.setText(QStringLiteral("seeds:alon"));
    QCOMPARE(sortedShown(m_proxy), all);
    m_proxy.setText(QStringLiteral("seeds:alone"));
    QCOMPARE(sortedShown(m_proxy), QStringList{QStringLiteral("1111")});
}

// C58 SB6: a drive's name goes to the deepest rail row over all its folders, never "/".
void TestFilterModel::drivePlaceIsTheDeepestRailRow()
{
    const QStringList rows{QStringLiteral("/mnt/a"),
                           QStringLiteral("/mnt/a/films"),
                           QStringLiteral("/mnt/a/films/old"),
                           QStringLiteral("/mnt/a/music"),
                           QStringLiteral("/home/me/t")};
    const auto isRow = [&rows](const QString &path) { return rows.contains(path); };
    QCOMPARE(TorrentFilterModel::drivePlaceOf(
                 {QStringLiteral("/mnt/a/films"), QStringLiteral("/mnt/a/music")}, isRow),
             QStringLiteral("/mnt/a"));
    QCOMPARE(TorrentFilterModel::drivePlaceOf(
                 {QStringLiteral("/mnt/a/films/old"), QStringLiteral("/mnt/a/films")}, isRow),
             QStringLiteral("/mnt/a/films"));
    QCOMPARE(TorrentFilterModel::drivePlaceOf({QStringLiteral("/mnt/a/films/old/")}, isRow),
             QStringLiteral("/mnt/a/films/old"));
    // Folders with only "/" in common: no place; nor with none.
    QCOMPARE(TorrentFilterModel::drivePlaceOf(
                 {QStringLiteral("/mnt/a/films"), QStringLiteral("/home/me/t")}, isRow),
             QString());
    QCOMPARE(TorrentFilterModel::drivePlaceOf({}, isRow), QString());
    // "/mnt/ab" is not under "/mnt/a".
    QCOMPARE(TorrentFilterModel::drivePlaceOf(
                 {QStringLiteral("/mnt/a/films"), QStringLiteral("/mnt/ab/x")}, isRow),
             QString());
}

void TestFilterModel::spaceHealthRole()
{
    const auto swarm = [](double progress, int seeders, bool isPrivate = false) {
        return QJsonObject{{QStringLiteral("progress"), progress},
                           {QStringLiteral("num_complete"), seeders},
                           {QStringLiteral("private"), isPrivate}};
    };
    spaceFolders(m_source,
                 {{QStringLiteral("2222"), swarm(1.0, 38)},
                  {QStringLiteral("5555"), swarm(0.629, 40)},
                  {QStringLiteral("1111"), swarm(1.0, 1)},
                  {QStringLiteral("6666"), swarm(1.0, 0, true)},
                  {QStringLiteral("3333"), swarm(1.0, 4)},
                  {QStringLiteral("4444"), swarm(1.0, -1)}});
    QCOMPARE(m_proxy.roleNames().value(TorrentFilterModel::SpaceHealthRole), "spaceHealth");
    QCOMPARE(m_proxy.roleNames().value(TorrentFilterModel::SpaceFactRole), "spaceFact");
    const auto at = [this](const char *hash, int role) {
        for (int row = 0; row < m_proxy.rowCount(); ++row) {
            if (m_proxy.hashAt(row) == QLatin1String(hash))
                return m_proxy.data(m_proxy.index(row, 0), role).toString();
        }
        return QStringLiteral("(no row)");
    };
    const int health = TorrentFilterModel::SpaceHealthRole;
    const int fact = TorrentFilterModel::SpaceFactRole;
    QCOMPARE(at("2222", health), QStringLiteral("wellSeeded"));
    QCOMPARE(at("2222", fact), QStringLiteral("38 seeders"));
    QCOMPARE(at("3333", health), QStringLiteral("thin"));
    QCOMPARE(at("3333", fact), QStringLiteral("4 seeders"));
    QCOMPARE(at("1111", health), QStringLiteral("alone"));
    QCOMPARE(at("1111", fact), QStringLiteral("only you"));
    QCOMPARE(at("6666", health), QStringLiteral("notCounted"));
    QCOMPARE(at("6666", fact), QStringLiteral("replaced?"));
    QCOMPARE(at("4444", health), QStringLiteral("unknown"));
    QCOMPARE(at("4444", fact), QStringLiteral("not asked yet"));
    QCOMPARE(at("5555", health), QStringLiteral("incomplete"));
    QCOMPARE(at("5555", fact), QStringLiteral("62 %"));
    // A public tracker's no count says S7's other hint; 99.9 % done is never 100 %.
    spaceFolders(m_source,
                 {{QStringLiteral("6666"), swarm(1.0, 0, false)},
                  {QStringLiteral("5555"), swarm(0.999, 40)}});
    QCOMPARE(at("6666", fact), QStringLiteral("no count"));
    QCOMPARE(at("5555", fact), QStringLiteral("99 %"));
    // The role follows the source: a change to the swarm names it.
    QSignalSpy changed(&m_proxy, &QAbstractItemModel::dataChanged);
    spaceFolders(m_source, {{QStringLiteral("3333"), swarm(1.0, 12)}});
    QCOMPARE(at("3333", health), QStringLiteral("wellSeeded"));
    bool named = false;
    for (const QList<QVariant> &args : std::as_const(changed))
        named = named || args.at(2).value<QList<int>>().contains(health);
    QVERIFY(named);
}

namespace {

/// The rail's trackers for library(): 1111 announces to archlinux now and lists opentrackr
/// too; 4444's trackers all fail (no current tracker, one URL on opentrackr); 6666 has none.
void railTrackers(TorrentModel &source, TrackerModel &trackers)
{
    qbtfeed::partial(
        source,
        QJsonObject{{QStringLiteral("4444"), QJsonObject{{QStringLiteral("trackers_count"), 1}}}},
        QJsonArray());
    const QString arch = QStringLiteral("udp://tracker.archlinux.org:6969/announce");
    const QString open = QStringLiteral("https://tracker.opentrackr.org:443/announce");
    qbtfeed::full(trackers,
                  QJsonObject{
                      {arch, QJsonArray{QStringLiteral("1111"), QStringLiteral("3333")}},
                      {open,
                       QJsonArray{QStringLiteral("1111"),
                                  QStringLiteral("2222"),
                                  QStringLiteral("4444"),
                                  QStringLiteral("5555")}},
                  });
    trackers.setTrackerlessHashes({QStringLiteral("6666")});
}

QHash<QString, qint64> groupBytes(const TorrentFilterModel &proxy)
{
    QHash<QString, qint64> bytes;
    for (const QVariant &value : proxy.groups()) {
        const QVariantMap group = value.toMap();
        bytes.insert(group.value(QStringLiteral("key")).toString(),
                     group.value(QStringLiteral("bytes")).toLongLong());
    }
    return bytes;
}

} // namespace

// C58 SB10, C52 S3: by tracker, a torrent sits under one host: its current tracker's, else the
// first real host it lists in the rail's order, else trackerless; the groups add up to the
// library. SB9: a tracker whose torrents are all private says so.
void TestFilterModel::spaceByTrackerUsesOneHostPerTorrent()
{
    TrackerModel trackers;
    railTrackers(m_source, trackers);
    qbtfeed::partial(
        m_source,
        QJsonObject{{QStringLiteral("1111"), QJsonObject{{QStringLiteral("private"), true}}},
                    {QStringLiteral("3333"), QJsonObject{{QStringLiteral("private"), true}}},
                    {QStringLiteral("2222"), QJsonObject{{QStringLiteral("private"), true}}}},
        QJsonArray());
    m_proxy.setTrackerModel(&trackers);
    m_proxy.setSpaceBy(TorrentFilterModel::SpaceByTracker);
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);
    QCOMPARE(groupKeys(m_proxy),
             (QStringList{QStringLiteral("tracker.opentrackr.org"),
                          QStringLiteral("tracker.archlinux.org"),
                          trackerlessKey()}));
    // 1111 lists opentrackr too, but sits under archlinux, its current tracker; 4444 under
    // opentrackr, the one it lists.
    QCOMPARE(visibleHashes(m_proxy),
             (QStringList{QStringLiteral("2222"),
                          QStringLiteral("5555"),
                          QStringLiteral("4444"),
                          QStringLiteral("1111"),
                          QStringLiteral("3333"),
                          QStringLiteral("6666")}));
    const QHash<QString, qint64> bytes = groupBytes(m_proxy);
    QCOMPARE(bytes.value(QStringLiteral("tracker.opentrackr.org")), 4209067950LL + 300 + 200);
    QCOMPARE(bytes.value(QStringLiteral("tracker.archlinux.org")), 1404304589LL + 100);
    QCOMPARE(bytes.value(trackerlessKey()), 400);
    const QVariantList groups = m_proxy.groups();
    QCOMPARE(groups.at(0).toMap().value(QStringLiteral("by")).toString(),
             QStringLiteral("tracker"));
    QCOMPARE(groups.at(0).toMap().value(QStringLiteral("private")).toBool(), false);
    QCOMPARE(groups.at(1).toMap().value(QStringLiteral("private")).toBool(), true);
    QCOMPARE(groups.at(2).toMap().value(QStringLiteral("title")).toString(),
             QStringLiteral("trackerless"));
    QCOMPARE(m_proxy.data(m_proxy.index(2, 0), TorrentFilterModel::GroupRole).toString(),
             QStringLiteral("tracker.opentrackr.org"));

    // 4444 stops listing opentrackr: it is trackerless now, regrouped at once.
    qbtfeed::partial(
        trackers,
        QJsonObject{
            {QStringLiteral("https://tracker.opentrackr.org:443/announce"),
             QJsonArray{QStringLiteral("1111"), QStringLiteral("2222"), QStringLiteral("5555")}}},
        QJsonArray());
    QCOMPARE(groupBytes(m_proxy).value(trackerlessKey()), 600);

    // Back by folder, the same rows.
    m_proxy.setSpaceBy(TorrentFilterModel::SpaceByFolder);
    QCOMPARE(groupKeys(m_proxy).size(), 1);
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
    m_proxy.setTrackerModel(nullptr);
}

// C58 SB8, C52 S2: by drive, each folder under the drive read for it; a folder with no drive
// known (not here, or not read yet) is `elsewhere`.
void TestFilterModel::spaceByDriveGroupsElsewhere()
{
    spaceFolders(m_source);
    m_proxy.setSpaceBy(TorrentFilterModel::SpaceByDrive);
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);
    QCOMPARE(groupKeys(m_proxy), QStringList{TorrentFilterModel::elsewhereKey()});
    m_proxy.setDriveOf({{QStringLiteral("/data/films"), QStringLiteral("/mnt/media")},
                        {QStringLiteral("/data/linux"), QStringLiteral("/mnt/media")}});
    QCOMPARE(groupKeys(m_proxy),
             (QStringList{QStringLiteral("/mnt/media"), TorrentFilterModel::elsewhereKey()}));
    const QVariantList groups = m_proxy.groups();
    const QVariantMap media = groups.at(0).toMap();
    QCOMPARE(media.value(QStringLiteral("count")).toInt(), 5);
    QCOMPARE(media.value(QStringLiteral("by")).toString(), QStringLiteral("drive"));
    // Inside a drive, its torrents the largest first, whichever folder they are in (SB2).
    QCOMPARE(visibleHashes(m_proxy).mid(0, 3),
             (QStringList{QStringLiteral("2222"), QStringLiteral("1111"), QStringLiteral("6666")}));
    const QVariantMap elsewhere = groups.at(1).toMap();
    QCOMPARE(elsewhere.value(QStringLiteral("title")).toString(), QStringLiteral("elsewhere"));
    QCOMPARE(elsewhere.value(QStringLiteral("count")).toInt(), 1);
    QCOMPARE(elsewhere.value(QStringLiteral("private")).toBool(), false);
    m_proxy.setDriveOf({});
    m_proxy.setSpaceBy(TorrentFilterModel::SpaceByFolder);
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
}

// C58 SB10: the window's groups by tracker and `omaseed space --by tracker` (AgentSpace, the
// same torrents through C52's code) agree byte for byte, at the whole library's scope.
void TestFilterModel::spaceByTrackerMatchesAgentSums()
{
    TrackerModel trackers;
    railTrackers(m_source, trackers);
    m_proxy.setTrackerModel(&trackers);
    m_proxy.setSpaceBy(TorrentFilterModel::SpaceByTracker);
    m_proxy.setGroupBy(TorrentFilterModel::BySpace);

    AgentAnswers::SpaceInput input;
    input.options.by = QStringLiteral("tracker");
    const QHash<QString, QString> hostOf = SpaceSums::fallbackHosts(trackers);
    for (int row = 0; row < m_source.rowCount(); ++row) {
        const Torrent &torrent = m_source.torrentAt(row);
        SpaceTorrent out;
        out.hash = torrent.hash;
        out.name = torrent.name;
        out.folder = torrent.savePath;
        out.tracker = SpaceSums::trackerOf(torrent, hostOf);
        out.drive = TorrentFilterModel::elsewhereKey();
        out.size = torrent.size;
        out.completed = torrent.completed;
        out.progress = torrent.progress;
        out.seeders = torrent.numComplete;
        input.torrents.append(out);
    }
    const QJsonObject answer = QJsonDocument::fromJson(AgentAnswers::space(input)).object();
    QHash<QString, qint64> agent;
    QHash<QString, QJsonObject> agentHealth;
    for (const QJsonValue &value : answer.value(QStringLiteral("groups")).toArray()) {
        const QJsonObject group = value.toObject();
        agent.insert(group.value(QStringLiteral("key")).toString(),
                     group.value(QStringLiteral("bytes")).toInteger());
        agentHealth.insert(group.value(QStringLiteral("key")).toString(),
                           group.value(QStringLiteral("health")).toObject());
    }
    QCOMPARE(groupBytes(m_proxy), agent);
    // The health split too, word by word.
    for (const QVariant &value : m_proxy.groups()) {
        const QVariantMap group = value.toMap();
        const QVariantMap health = group.value(QStringLiteral("health")).toMap();
        const QJsonObject theirs = agentHealth.value(group.value(QStringLiteral("key")).toString());
        for (const QString &word : SpaceSums::healths())
            QCOMPARE(health.value(word).toMap().value(QStringLiteral("bytes")).toLongLong(),
                     theirs.value(word).toObject().value(QStringLiteral("bytes")).toInteger());
    }
    m_proxy.setSpaceBy(TorrentFilterModel::SpaceByFolder);
    m_proxy.setGroupBy(TorrentFilterModel::NoGroups);
    m_proxy.setTrackerModel(nullptr);
}

// A download that lands moves from arriving to landed today in one sort, even when the two
// groups touch and its place in the order would not change.
void TestFilterModel::aTorrentThatChangesGroupMoves()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    const QDateTime none;
    qbtfeed::full(
        source,
        QJsonObject{
            {QStringLiteral("a"), questionJson(QStringLiteral("downloading"), 0.5, none)},
            {QStringLiteral("b"), questionJson(QStringLiteral("downloading"), 0.9, none)},
            {QStringLiteral("c"),
             questionJson(
                 QStringLiteral("uploading"), 1.0, QDateTime(QDate(2026, 10, 23), QTime(8, 0)))},
        });
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    proxy.setSortByRoleName(QStringLiteral("name"));
    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    QCOMPARE(groupKeys(proxy),
             (QStringList{QStringLiteral("arriving"), QStringLiteral("landedToday")}));
    QCOMPARE(visibleHashes(proxy), (QStringList{"a", "b", "c"}));

    QSignalSpy layout(&proxy, &QAbstractItemModel::layoutChanged);
    QJsonObject landed = questionJson(
        QStringLiteral("uploading"), 1.0, QDateTime(QDate(2026, 10, 23), QTime(14, 0)));
    landed.remove(QStringLiteral("name"));
    qbtfeed::partial(source, QJsonObject{{QStringLiteral("b"), landed}}, {});
    QVERIFY(layout.count() >= 1);
    QCOMPARE(visibleHashes(proxy), (QStringList{"a", "b", "c"}));
    QCOMPARE(questionsShown(proxy),
             (QList<int>{TorrentFilterModel::Arriving,
                         TorrentFilterModel::LandedToday,
                         TorrentFilterModel::LandedToday}));
    QCOMPARE(proxy.groups().at(1).toMap().value(QStringLiteral("first")).toInt(), 1);
    QCOMPARE(proxy.groups().at(1).toMap().value(QStringLiteral("count")).toInt(), 2);

    // "a" lands too, past "b" and "c" in the name order of its new group.
    QJsonObject aLanded = landed;
    qbtfeed::partial(source, QJsonObject{{QStringLiteral("a"), aLanded}}, {});
    QCOMPARE(groupKeys(proxy), QStringList{QStringLiteral("landedToday")});
}

// #51 D9: under the pointer the rows hold still, but a torrent that changes group goes to it.
void TestFilterModel::aHeldOrderStillRegroups()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    const QDateTime none;
    const QDateTime yesterday(QDate(2026, 10, 22), QTime(10, 0));
    qbtfeed::full(
        source,
        QJsonObject{
            {QStringLiteral("a"), questionJson(QStringLiteral("downloading"), 0.5, none)},
            {QStringLiteral("b"), questionJson(QStringLiteral("uploading"), 1.0, yesterday)},
            {QStringLiteral("c"), questionJson(QStringLiteral("uploading"), 1.0, yesterday)},
        });
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    proxy.setSortByRoleName(QStringLiteral("name"));
    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    proxy.setHoldOrder(true);
    qbtfeed::partial(
        source, QJsonObject{{QStringLiteral("c"), QJsonObject{{"state", "stoppedUP"}}}}, {});
    QCOMPARE(groupKeys(proxy),
             (QStringList{QStringLiteral("arriving"),
                          QStringLiteral("givingBack"),
                          QStringLiteral("resting")}));
    QCOMPARE(visibleHashes(proxy), (QStringList{"a", "b", "c"}));
    qbtfeed::partial(
        source, QJsonObject{{QStringLiteral("a"), QJsonObject{{"state", "stoppedDL"}}}}, {});
    QCOMPARE(visibleHashes(proxy), (QStringList{"b", "a", "c"}));
    QCOMPARE(groupKeys(proxy),
             (QStringList{QStringLiteral("givingBack"), QStringLiteral("resting")}));
    proxy.setHoldOrder(false);
}

// The log's word moves a torrent under needs you with no poll.
void TestFilterModel::aLoggedFailureRegroupsAtOnce()
{
    LocalDay day;
    day.setClock(questionNow);
    TorrentModel source;
    qbtfeed::full(source, questionLibrary());
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    QCOMPARE(proxy.groups().at(0).toMap().value(QStringLiteral("count")).toInt(), 2);
    source.setFailure(QStringLiteral("giving-seeding"),
                      {{QStringLiteral("headline"), QStringLiteral("didn't move")},
                       {QStringLiteral("kind"), QStringLiteral("move")}});
    QCOMPARE(proxy.groups().at(0).toMap().value(QStringLiteral("count")).toInt(), 3);
    const int row = proxy.rowOfHash(QStringLiteral("giving-seeding"));
    QVERIFY(row < 3);
    QCOMPARE(proxy.data(proxy.index(row, 0), TorrentFilterModel::RowFactRole).toString(),
             QStringLiteral("didn't move"));
    source.setFailure(QStringLiteral("giving-seeding"), {});
    QCOMPARE(proxy.groups().at(0).toMap().value(QStringLiteral("count")).toInt(), 2);
}

// What landed today gives back from midnight on, under its new head.
void TestFilterModel::midnightRegroups()
{
    QDateTime now(QDate(2026, 10, 23), QTime(23, 59, 30));
    LocalDay day;
    day.setClock([&now]() { return now; });
    TorrentModel source;
    qbtfeed::full(
        source,
        QJsonObject{
            {QStringLiteral("seeding"),
             questionJson(
                 QStringLiteral("uploading"), 1.0, QDateTime(QDate(2026, 10, 23), QTime(8, 0)))},
        });
    TorrentFilterModel proxy;
    proxy.setSourceModel(&source);
    proxy.setDay(&day);
    proxy.setGroupBy(TorrentFilterModel::ByQuestion);
    QCOMPARE(groupKeys(proxy), QStringList{QStringLiteral("landedToday")});
    now = QDateTime(QDate(2026, 10, 24), QTime(0, 0, 1));
    day.check();
    QCOMPARE(groupKeys(proxy), QStringList{QStringLiteral("givingBack")});
}

// The row's words are the proxy's roles, and a change to the torrent names them too.
void TestFilterModel::rowWordsAreRolesThatFollowTheSource()
{
    const QHash<int, QByteArray> names = m_proxy.roleNames();
    QCOMPARE(names.value(TorrentFilterModel::RowFactRole), QByteArray("rowFact"));
    QCOMPARE(names.value(TorrentFilterModel::QuestionRole), QByteArray("question"));
    QCOMPARE(names.value(TorrentFilterModel::MonogramRole), QByteArray("monogram"));
    QCOMPARE(names.value(TorrentFilterModel::RowCaptionAlertRole), QByteArray("rowCaptionAlert"));
    QCOMPARE(names.value(TorrentModel::NameRole), QByteArray("name"));

    const int row = m_proxy.rowOfHash(QStringLiteral("2222"));
    const QModelIndex at = m_proxy.index(row, 0);
    QCOMPARE(m_proxy.data(at, TorrentFilterModel::RowCaptionRole).toString(),
             QStringLiteral("given"));
    QCOMPARE(m_proxy.data(at, TorrentFilterModel::RowCaptionAlertRole).toBool(), false);
    QCOMPARE(m_proxy.data(at, TorrentFilterModel::MonogramRole).toString(), QStringLiteral("BB"));
    QCOMPARE(m_proxy.data(at, TorrentFilterModel::RowSentenceRole).toString(),
             QStringLiteral("nobody is asking now"));

    QSignalSpy changed(&m_proxy, &QAbstractItemModel::dataChanged);
    qbtfeed::partial(m_source,
                     QJsonObject{{QStringLiteral("2222"),
                                  QJsonObject{{QStringLiteral("upspeed"), 2048},
                                              {QStringLiteral("num_leechs"), 1}}}},
                     {});
    bool named = false;
    for (const QList<QVariant> &args : std::as_const(changed)) {
        const auto roles = args.at(2).value<QList<int>>();
        named = named || roles.contains(TorrentFilterModel::RowSentenceRole);
    }
    QVERIFY(named);
    QCOMPARE(m_proxy
                 .data(m_proxy.index(m_proxy.rowOfHash(QStringLiteral("2222")), 0),
                       TorrentFilterModel::RowSentenceRole)
                 .toString(),
             QStringLiteral("sending 2 KB/s to 1 peer"));
}

QTEST_MAIN(TestFilterModel)
#include "tst_filtermodel.moc"
