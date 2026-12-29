// TorrentModel: the full map, the partial merge, removals, the shape of dataChanged and the
// derived roles the table binds to. The JSON here has the same shape as the recorded
// fixtures in tests/fixtures/maindata/.

#include "QbtFeed.hpp"
#include "core/Format.hpp"
#include "core/Torrent.hpp"
#include "core/TorrentFilterModel.hpp"
#include "core/TorrentModel.hpp"

#include <QAbstractItemModelTester>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include <QTimeZone>

using namespace omaseed::core;

namespace {

/// One object of maindata's `torrents` map, through the translator, into `t`.
TorrentFields applyJson(Torrent &t, const QJsonObject &json)
{
    return t.apply(QbtTranslate::torrent(t.hash, json));
}

QJsonObject
torrentJson(const QString &name, const QString &state, double progress, qint64 dlspeed = 0)
{
    return QJsonObject{
        {QStringLiteral("name"), name},
        {QStringLiteral("state"), state},
        {QStringLiteral("progress"), progress},
        {QStringLiteral("dlspeed"), dlspeed},
        {QStringLiteral("upspeed"), 0},
        {QStringLiteral("size"), 1404304589},
        {QStringLiteral("eta"), 160},
        {QStringLiteral("num_seeds"), 21},
        {QStringLiteral("num_leechs"), 42},
        {QStringLiteral("ratio"), 0.15},
        {QStringLiteral("category"), QStringLiteral("linux")},
        {QStringLiteral("tags"), QStringLiteral("keep, private")},
        {QStringLiteral("tracker"), QStringLiteral("udp://tracker.opentrackr.org:1337/announce")},
        {QStringLiteral("added_on"), 1789833476},
        {QStringLiteral("completion_on"), -1},
        {QStringLiteral("num_complete"), 1204},
        {QStringLiteral("num_incomplete"), 88},
        {QStringLiteral("total_size"), 1404304589},
        {QStringLiteral("downloaded"), 687865856},
        {QStringLiteral("uploaded"), 103179878},
        {QStringLiteral("amount_left"), 716438733},
        {QStringLiteral("availability"), 38.2},
        {QStringLiteral("dl_limit"), 0},
        {QStringLiteral("up_limit"), 204800},
        {QStringLiteral("priority"), 3},
        {QStringLiteral("last_activity"), 1789833476},
    };
}

QJsonObject threeTorrents()
{
    return QJsonObject{
        {QStringLiteral("aaaa"),
         torrentJson(QStringLiteral("alpha"), QStringLiteral("downloading"), 0.489, 1929379)},
        {QStringLiteral("bbbb"),
         torrentJson(QStringLiteral("bravo"), QStringLiteral("uploading"), 1.0)},
        {QStringLiteral("cccc"),
         torrentJson(QStringLiteral("charlie"), QStringLiteral("stoppedDL"), 0.0)},
    };
}

int roleOf(const TorrentModel &model, const char *name)
{
    const QHash<int, QByteArray> names = model.roleNames();
    for (auto it = names.constBegin(); it != names.constEnd(); ++it) {
        if (it.value() == name)
            return it.key();
    }
    return -1;
}

} // namespace

class TestTorrentModel : public QObject
{
    Q_OBJECT

private slots:
    void fullUpdateFillsRowsAndIndex();
    void rolesCoverTheTableAndTheDetails();
    void partialMergesOnlyThePresentKeys();
    void shareLimitActionParsesAndDefaults();
    void perTorrentOptionsParse();
    void inactiveSeedingTimeLimitParsesAndDefaults();
    void partialAppendsUnknownHashes();
    void partialRemovesInContiguousRuns();
    void aHashRemovedTwiceRemovesOneRow();
    void aScatteredRemovalKeepsLookupsTrueAtEverySignal();
    void theHashColumnFallsBack();
    void lastChangeNamesWhatAPollTouched();
    void aNewDayRefreshesTheRelativeTexts();
    void dataChangedIsBatchedPerRun();
    void dataChangedNamesOnlyTheChangedRoles();
    void statusGroupsFollowTheRail();
    void stateTextAndColourRole_data();
    void stateTextAndColourRole();
    void etaTextFollowsTheState_data();
    void etaTextFollowsTheState();
    void stateChangeRefreshesTheEtaText();
    void anErroredTorrentThatIsStoppedReadsStopped();
    void aStopUnderAnErrorOrACheckIsKept();
};

// DECISIONS C88 PE1: what a torrent read before an error or a check hid it.
void TestTorrentModel::aStopUnderAnErrorOrACheckIsKept()
{
    TorrentModel model;
    const QString hash = QStringLiteral("aaaa");
    const auto reads = [&](const char *state, bool full = false) {
        const QJsonObject rows{
            {hash, QJsonObject{{QStringLiteral("state"), QString::fromLatin1(state)}}}};
        if (full)
            qbtfeed::full(model, rows);
        else
            qbtfeed::partial(model, rows, {});
    };
    using Known = std::optional<bool>;
    reads("error", true); // first seen so: it isn't known
    QCOMPARE(model.stoppedUnder(hash), Known());
    reads("stalledUP");
    reads("checkingUP");
    QCOMPARE(model.stoppedUnder(hash), Known(false));
    reads("stoppedUP");
    reads("checkingUP");
    QCOMPARE(model.stoppedUnder(hash), Known(true));
    reads("error", true); // through a whole list too
    QCOMPARE(model.stoppedUnder(hash), Known(true));
    QCOMPARE(model.stopsUnder(), QSet<QString>{hash});
    model.noteStarted({hash});
    QCOMPARE(model.stoppedUnder(hash), Known());
    model.setErrorStops({hash}, {hash}); // the server says it
    QCOMPARE(model.stoppedUnder(hash), Known(true));
    reads("stalledUP");
    QCOMPARE(model.stoppedUnder(hash), Known());
    // Stopped and rechecked between two polls.
    model.noteStopped({hash});
    reads("checkingUP");
    QCOMPARE(model.stoppedUnder(hash), Known(true));
    qbtfeed::partial(model, {}, {hash});
    QVERIFY(model.stopsUnder().isEmpty());
}

// DECISIONS C20 (#142): "stopped" in the Status column, and the flag that colours it, only
// while the torrent is in error; a full update keeps the set, which maindata never carries.
void TestTorrentModel::anErroredTorrentThatIsStoppedReadsStopped()
{
    TorrentModel model;
    const auto torrent = [](const QString &state) {
        return QJsonObject{{QStringLiteral("name"), QStringLiteral("x")},
                           {QStringLiteral("state"), state}};
    };
    qbtfeed::full(model,
                  QJsonObject{{QStringLiteral("eeee"), torrent(QStringLiteral("error"))},
                              {QStringLiteral("ssss"), torrent(QStringLiteral("stoppedDL"))}});
    const QModelIndex errored = model.index(model.indexOfHash(QStringLiteral("eeee")));
    const QModelIndex stopped = model.index(model.indexOfHash(QStringLiteral("ssss")));
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    model.setErrorStops({QStringLiteral("eeee"), QStringLiteral("ssss")});
    QCOMPARE(changed.count(), 2);
    QCOMPARE(model.data(errored, TorrentModel::StatusCauseRole).toString(),
             QStringLiteral("stopped"));
    QCOMPARE(model.data(errored, TorrentModel::ErrorStoppedRole).toBool(), true);
    QVERIFY(model.isErrorStopped(QStringLiteral("eeee")));
    // A plain stopped torrent says it with its own state, not as an error.
    QCOMPARE(model.data(stopped, TorrentModel::StatusCauseRole).toString(), QString());
    QCOMPARE(model.data(stopped, TorrentModel::ErrorStoppedRole).toBool(), false);

    qbtfeed::full(model,
                  QJsonObject{{QStringLiteral("eeee"), torrent(QStringLiteral("error"))},
                              {QStringLiteral("ssss"), torrent(QStringLiteral("stoppedDL"))}});
    QVERIFY(model.isErrorStopped(QStringLiteral("eeee")));

    changed.clear();
    model.setErrorStops({});
    QCOMPARE(changed.count(), 2);
    QVERIFY(!model.isErrorStopped(QStringLiteral("eeee")));
    QCOMPARE(model
                 .data(model.index(model.indexOfHash(QStringLiteral("eeee"))),
                       TorrentModel::StatusCauseRole)
                 .toString(),
             QString());
}

void TestTorrentModel::fullUpdateFillsRowsAndIndex()
{
    TorrentModel model;
    QSignalSpy countSpy(&model, &TorrentModel::countChanged);
    QSignalSpy updatedSpy(&model, &TorrentModel::updated);

    qbtfeed::full(model, threeTorrents());

    QCOMPARE(model.count(), 3);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(updatedSpy.count(), 1);
    QCOMPARE(model.hashes(),
             QStringList({QStringLiteral("aaaa"), QStringLiteral("bbbb"), QStringLiteral("cccc")}));
    QCOMPARE(model.indexOfHash(QStringLiteral("bbbb")), 1);
    QCOMPARE(model.indexOfHash(QStringLiteral("nope")), -1);
    QCOMPARE(model.torrent(QStringLiteral("aaaa")).name, QStringLiteral("alpha"));
    QVERIFY(model.torrent(QStringLiteral("nope")).hash.isEmpty());

    // A second full update replaces, it does not append.
    qbtfeed::full(
        model,
        QJsonObject{{QStringLiteral("dddd"),
                     torrentJson(QStringLiteral("delta"), QStringLiteral("stalledUP"), 1.0)}});
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.indexOfHash(QStringLiteral("aaaa")), -1);
}

void TestTorrentModel::rolesCoverTheTableAndTheDetails()
{
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    const QModelIndex first = model.index(0);

    // Spec §1 Fig. 1 columns: Name (+ dim category), Size, Progress, Status, S/P, ↓, ↑, ETA.
    QCOMPARE(model.data(first, TorrentModel::NameRole).toString(), QStringLiteral("alpha"));
    QCOMPARE(model.data(first, TorrentModel::CategoryRole).toString(), QStringLiteral("linux"));
    QCOMPARE(model.data(first, TorrentModel::SizeTextRole).toString(), QStringLiteral("1.31 GB"));
    QCOMPARE(model.data(first, TorrentModel::ProgressTextRole).toString(), QStringLiteral("48.9%"));
    QCOMPARE(model.data(first, TorrentModel::ProgressPercentRole).toString(),
             QStringLiteral("48.9 %"));
    QCOMPARE(model.data(first, TorrentModel::StateTextRole).toString(),
             QStringLiteral("downloading"));
    QCOMPARE(model.data(first, TorrentModel::SeedsPeersTextRole).toString(),
             QStringLiteral("21 / 42"));
    QCOMPARE(model.data(first, TorrentModel::DlspeedTextRole).toString(),
             QStringLiteral("1.84 MB/s"));
    QCOMPARE(model.data(first, TorrentModel::UpspeedTextRole).toString(), QStringLiteral("0"));
    QCOMPARE(model.data(first, TorrentModel::EtaTextRole).toString(), QStringLiteral("2m 40s"));
    QCOMPARE(model.data(first, TorrentModel::RatioTextRole).toString(), QStringLiteral("0.15"));
    QCOMPARE(model.data(first, TorrentModel::TagsRole).toStringList(),
             QStringList({QStringLiteral("keep"), QStringLiteral("private")}));
    QCOMPARE(model.data(first, TorrentModel::TrackerHostRole).toString(),
             QStringLiteral("tracker.opentrackr.org"));
    QVERIFY(!model.data(first, TorrentModel::AddedOnRole).toDateTime().isNull());

    // A completed torrent shows no estimate.
    QCOMPARE(model.data(model.index(1), TorrentModel::EtaTextRole).toString(), QStringLiteral("—"));

    // Every role has a name and every name resolves back.
    // docs/10 §4: the optional columns' texts.
    QCOMPARE(model.data(first, TorrentModel::TotalSizeTextRole).toString(),
             QStringLiteral("1.31 GB"));
    QCOMPARE(model.data(first, TorrentModel::DownloadedTextRole).toString(),
             Format::size(687865856));
    QCOMPARE(model.data(first, TorrentModel::UploadedTextRole).toString(), Format::size(103179878));
    QCOMPARE(model.data(first, TorrentModel::AmountLeftTextRole).toString(),
             Format::size(716438733));
    QCOMPARE(model.data(first, TorrentModel::AvailabilityTextRole).toString(),
             QStringLiteral("38.20"));
    QCOMPARE(model.data(first, TorrentModel::DlLimitTextRole).toString(), QStringLiteral("∞"));
    QCOMPARE(model.data(first, TorrentModel::UpLimitTextRole).toString(), Format::speed(204800));
    QCOMPARE(model.data(first, TorrentModel::PriorityTextRole).toString(), QStringLiteral("3"));
    QCOMPARE(model.data(first, TorrentModel::SeedsTextRole).toString(),
             QStringLiteral("21 (%1)").arg(Format::count(1204)));
    QCOMPARE(model.data(first, TorrentModel::PeersTextRole).toString(), QStringLiteral("42 (88)"));
    QCOMPARE(model.data(first, TorrentModel::AddedOnShortTextRole).toString(),
             Format::relativeTime(model.data(first, TorrentModel::AddedOnRole).toDateTime()));
    QVERIFY(model.data(first, TorrentModel::LastActivityRole).toDateTime().isValid());
    QVERIFY(!model.data(first, TorrentModel::LastActivityTextRole).toString().isEmpty());

    QCOMPARE(model.roleNames().size(), 81);
    QCOMPARE(roleOf(model, "problem"), int(TorrentModel::ProblemRole));
    QCOMPARE(roleOf(model, "statusCause"), int(TorrentModel::StatusCauseRole));
    QCOMPARE(roleOf(model, "failure"), int(TorrentModel::FailureRole));
    QCOMPARE(roleOf(model, "errorStopped"), int(TorrentModel::ErrorStoppedRole));
    QCOMPARE(roleOf(model, "stuckMove"), int(TorrentModel::StuckMoveRole)); // docs/44 D13
    // Nothing in maindata sets them: ProblemLog does (docs/28, docs/32), and SyncEngine's
    // read of the stopped filter (DECISIONS C20, #142).
    QVERIFY(model.data(first, TorrentModel::ProblemRole).toMap().isEmpty());
    QVERIFY(model.data(first, TorrentModel::FailureRole).toMap().isEmpty());
    QCOMPARE(model.data(first, TorrentModel::ErrorStoppedRole).toBool(), false);
    QCOMPARE(roleOf(model, "stateText"), int(TorrentModel::StateTextRole));
    QCOMPARE(roleOf(model, "stateRole"), int(TorrentModel::StateColorRoleRole));
    QCOMPARE(roleOf(model, "seedsPeersText"), int(TorrentModel::SeedsPeersTextRole));
}

void TestTorrentModel::partialMergesOnlyThePresentKeys()
{
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());

    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("dlspeed"), 4414997}}}},
        QJsonArray());

    const Torrent &t = model.torrent(QStringLiteral("aaaa"));
    QCOMPARE(t.dlspeed, 4414997);
    QCOMPARE(t.name, QStringLiteral("alpha"));     // untouched
    QCOMPARE(t.category, QStringLiteral("linux")); // untouched
    QCOMPARE(t.progress, 0.489);                   // untouched
    QCOMPARE(model.count(), 3);
}

void TestTorrentModel::shareLimitActionParsesAndDefaults()
{
    // T5.5 Q14: `share_limit_action` (API 2.15.1) rides along as a plain string. A server
    // that never sends the key (pre-2.15.1, and the JSON above) leaves it at "Default".
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    const int role = roleOf(model, "shareLimitAction");
    QCOMPARE(role, int(TorrentModel::ShareLimitActionRole));
    QCOMPARE(model.torrent(QStringLiteral("aaaa")).shareLimitAction, QStringLiteral("Default"));
    QCOMPARE(model.data(model.index(0), role).toString(), QStringLiteral("Default"));

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    qbtfeed::partial(model,
                     QJsonObject{{QStringLiteral("aaaa"),
                                  QJsonObject{{QStringLiteral("share_limit_action"),
                                               QStringLiteral("RemoveWithContent")}}}},
                     QJsonArray());
    QCOMPARE(model.torrent(QStringLiteral("aaaa")).shareLimitAction,
             QStringLiteral("RemoveWithContent"));
    QCOMPARE(model.data(model.index(0), role).toString(), QStringLiteral("RemoveWithContent"));
    QCOMPARE(changed.count(), 1);
    QVERIFY(changed.first().at(2).value<QList<int>>().contains(role));
    // The other rows are untouched.
    QCOMPARE(model.torrent(QStringLiteral("bbbb")).shareLimitAction, QStringLiteral("Default"));
}

void TestTorrentModel::perTorrentOptionsParse()
{
    // docs/12 G4: the four options General's Options group shows, straight off the row.
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    const auto &before = model.torrent(QStringLiteral("aaaa"));
    QCOMPARE(before.superSeeding, false);
    QCOMPARE(before.autoTmm, false);

    QSignalSpy updated(&model, &TorrentModel::updated);
    qbtfeed::partial(model,
                     QJsonObject{{QStringLiteral("aaaa"),
                                  QJsonObject{{QStringLiteral("seq_dl"), true},
                                              {QStringLiteral("f_l_piece_prio"), true},
                                              {QStringLiteral("super_seeding"), true},
                                              {QStringLiteral("auto_tmm"), true}}}},
                     QJsonArray());
    const auto &after = model.torrent(QStringLiteral("aaaa"));
    QVERIFY(after.seqDl);
    QVERIFY(after.firstLastPiecePrio);
    QVERIFY(after.superSeeding);
    QVERIFY(after.autoTmm);
    // Views that snapshot the row (the details pane) hear about it.
    QCOMPARE(updated.count(), 1);

    // docs/16 §5: the private flag, for the table's marker.
    QVERIFY(!after.isPrivate);
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("private"), true}}}},
        QJsonArray());
    QVERIFY(model.torrent(QStringLiteral("aaaa")).isPrivate);
    QCOMPARE(roleOf(model, "isPrivate"), int(TorrentModel::IsPrivateRole));
}

void TestTorrentModel::inactiveSeedingTimeLimitParsesAndDefaults()
{
    // qBittorrent 4.6 (API 2.9.x) sends `inactive_seeding_time_limit`; a server that does
    // not leaves it on the global sentinel, -2, which is what the Limits sheet sends back.
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    const int role = roleOf(model, "inactiveSeedingTimeLimit");
    QCOMPARE(role, int(TorrentModel::InactiveSeedingTimeLimitRole));
    QCOMPARE(model.torrent(QStringLiteral("aaaa")).inactiveSeedingTimeLimit,
             MinutesLimit::global());
    QCOMPARE(model.data(model.index(0), role).toLongLong(), qint64(-2));

    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"),
                     QJsonObject{{QStringLiteral("inactive_seeding_time_limit"), 30}}}},
        QJsonArray());
    QCOMPARE(model.torrent(QStringLiteral("aaaa")).inactiveSeedingTimeLimit, MinutesLimit::of(30));
    QCOMPARE(model.data(model.index(0), role).toLongLong(), qint64(30));
    QCOMPARE(changed.count(), 1);
    QVERIFY(changed.first().at(2).value<QList<int>>().contains(role));
}

void TestTorrentModel::partialAppendsUnknownHashes()
{
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);

    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("dddd"),
                     torrentJson(QStringLiteral("delta"), QStringLiteral("metaDL"), 0.0)}},
        QJsonArray());

    QCOMPARE(model.count(), 4);
    QCOMPARE(model.indexOfHash(QStringLiteral("dddd")), 3);
    QCOMPARE(inserted.count(), 1);
    QCOMPARE(inserted.first().at(1).toInt(), 3);
    QCOMPARE(inserted.first().at(2).toInt(), 3);
}

void TestTorrentModel::partialRemovesInContiguousRuns()
{
    TorrentModel model;
    QJsonObject five = threeTorrents();
    five.insert(QStringLiteral("dddd"),
                torrentJson(QStringLiteral("delta"), QStringLiteral("uploading"), 1.0));
    five.insert(QStringLiteral("eeee"),
                torrentJson(QStringLiteral("echo"), QStringLiteral("uploading"), 1.0));
    qbtfeed::full(model, five);
    QCOMPARE(model.count(), 5);

    QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
    qbtfeed::partial(
        model,
        QJsonObject(),
        QJsonArray({QStringLiteral("bbbb"), QStringLiteral("cccc"), QStringLiteral("eeee")}));

    QCOMPARE(model.count(), 2);
    QCOMPARE(model.hashes(), QStringList({QStringLiteral("aaaa"), QStringLiteral("dddd")}));
    QCOMPARE(model.indexOfHash(QStringLiteral("dddd")), 1); // the index map followed the shift
    QCOMPARE(removed.count(), 2);                           // {4} and {1,2}, not three signals
}

void TestTorrentModel::aHashRemovedTwiceRemovesOneRow()
{
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    qbtfeed::partial(
        model, QJsonObject(), QJsonArray({QStringLiteral("bbbb"), QStringLiteral("bbbb")}));
    QCOMPARE(model.hashes(), QStringList({QStringLiteral("aaaa"), QStringLiteral("cccc")}));
}

// #46: one poll that drops thousands of scattered torrents is removed as a thousand runs, and
// between them the table, the details pane and the seed console look torrents up by hash (the
// proxy's rowsRemoved arrives inside each run's beginRemoveRows). The hash index has to be true
// at every one of those signals: a stale row from indexOfHash() made torrent() read past the
// rows in a Release build.
void TestTorrentModel::aScatteredRemovalKeepsLookupsTrueAtEverySignal()
{
    constexpr int kRows = 3000;
    const auto hashOf = [](int i) { return QStringLiteral("%1").arg(i, 40, 16, QLatin1Char('0')); };
    QJsonObject all;
    for (int i = 0; i < kRows; ++i) {
        // Names run the other way from the hashes, so the proxy's order is not the model's.
        all.insert(hashOf(i),
                   torrentJson(QStringLiteral("t%1").arg(kRows - i, 5, 10, QLatin1Char('0')),
                               QStringLiteral("uploading"),
                               1.0));
    }
    TorrentModel model;
    qbtfeed::full(model, all);
    QCOMPARE(model.count(), kRows);

    TorrentFilterModel proxy;
    proxy.setSourceModel(&model);
    proxy.setSortByRoleName(QStringLiteral("name"));
    const QAbstractItemModelTester sourceTester(
        &model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    const QAbstractItemModelTester proxyTester(
        &proxy, QAbstractItemModelTester::FailureReportingMode::QtTest);

    // Two of every three rows go, the first and the last among them: a thousand runs, named
    // out of order and one of them twice, the way torrents_removed lists them.
    QJsonArray removed;
    QSet<QString> gone;
    for (int i = kRows - 1; i >= 0; --i) {
        if (i % 3 != 1) {
            removed.append(hashOf(i));
            gone.insert(hashOf(i));
        }
    }
    removed.append(hashOf(0));

    // What a view holds across the removal: a multi-selection and the rows it points at.
    QItemSelectionModel selection(&proxy);
    QList<QPair<QPersistentModelIndex, QString>> held;
    for (int row = 0; row < proxy.rowCount(); row += 7) {
        const QModelIndex index = proxy.index(row, 0);
        selection.select(index, QItemSelectionModel::Select);
        held.append({QPersistentModelIndex(index), proxy.hashAt(row)});
    }

    // Every listener's question: does each torrent still shown look itself up?
    QString firstFault;
    int checks = 0;
    const auto check = [&](const char *when) {
        ++checks;
        if (!firstFault.isEmpty())
            return;
        for (int row = 0; row < proxy.rowCount(); ++row) {
            const QModelIndex source = proxy.mapToSource(proxy.index(row, 0));
            const QString hash = proxy.hashAt(row);
            const int found = model.indexOfHash(hash);
            if (found != source.row() || found >= model.count() ||
                model.torrentAt(found).hash != hash || model.torrent(hash).hash != hash) {
                firstFault = QStringLiteral("%1: %2 is source row %3, indexOfHash says %4 of %5")
                                 .arg(QLatin1StringView(when), hash)
                                 .arg(source.row())
                                 .arg(found)
                                 .arg(model.count());
                return;
            }
        }
    };
    // The proxy filters nothing, so its rows are every source row. Its countChanged (the
    // seed console's cue) comes from its rowsRemoved, at the same moment.
    connect(&model, &QAbstractItemModel::rowsAboutToBeRemoved, this, [&] {
        check("source about to remove");
    });
    connect(&model, &QAbstractItemModel::rowsRemoved, this, [&] { check("source removed"); });
    connect(&proxy, &QAbstractItemModel::rowsRemoved, this, [&] { check("proxy removed"); });

    qbtfeed::partial(model, QJsonObject(), removed);

    QVERIFY2(firstFault.isEmpty(), qPrintable(firstFault));
    QVERIFY(checks > 1000); // the runs really were signalled one by one
    QCOMPARE(model.count(), kRows - int(gone.size()));
    QCOMPARE(proxy.rowCount(), model.count());
    for (const auto &[index, hash] : held) {
        if (gone.contains(hash)) {
            QVERIFY(!index.isValid());
            QCOMPARE(model.indexOfHash(hash), -1);
            QVERIFY(model.torrent(hash).hash.isEmpty());
        } else {
            QVERIFY(index.isValid());
            QCOMPARE(index.data(TorrentModel::HashRole).toString(), hash);
            QVERIFY(selection.isSelected(index));
        }
    }
    for (int row = 0; row < model.count(); ++row)
        QCOMPARE(model.indexOfHash(model.torrentAt(row).hash), row);
}

// #404: the table's Hash column: the v1 hash, else the v2 one, else the engine's id, as `Y` copies
// (Q14). Deluge says no v1 hash in its list, and the column isn't blank there.
void TestTorrentModel::theHashColumnFallsBack()
{
    TorrentModel model;
    const QString hash(40, QLatin1Char('a'));
    const auto shown = [&model]() {
        return model.index(0).data(TorrentModel::HashTextRole).toString();
    };
    const auto v1Said = [&model]() {
        return model.index(0).data(TorrentModel::InfohashV1Role).toString();
    };
    qbtfeed::full(model, QJsonObject{{hash, QJsonObject{{QStringLiteral("name"), hash}}}});
    QCOMPARE(shown(), hash);
    const QString v2(64, QLatin1Char('b'));
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    qbtfeed::partial(model, QJsonObject{{hash, QJsonObject{{QStringLiteral("infohash_v2"), v2}}}});
    QCOMPARE(shown(), v2);
    const auto roles = changed.constLast().at(2).value<QList<int>>();
    QVERIFY(roles.contains(TorrentModel::HashTextRole));
    // The v1 role never answers with another hash.
    QVERIFY(!roles.contains(TorrentModel::InfohashV1Role));
    QCOMPARE(v1Said(), QString());
    const QString v1(40, QLatin1Char('c'));
    qbtfeed::partial(model, QJsonObject{{hash, QJsonObject{{QStringLiteral("infohash_v1"), v1}}}});
    QCOMPARE(shown(), v1);
    QCOMPARE(v1Said(), v1);
}

// #36: code that keeps state per torrent follows the rows a poll touched, not the library.
void TestTorrentModel::lastChangeNamesWhatAPollTouched()
{
    TorrentModel model;
    const quint64 start = model.revision();
    qbtfeed::full(model, threeTorrents());
    QVERIFY(model.lastChange().full);
    QCOMPARE(model.revision(), start + 1);
    QVERIFY(!model.lastChangeFollows(start)); // a full update is walked whole

    // An idle poll: nothing changed, the revision stays, and it follows on.
    quint64 seen = model.revision();
    qbtfeed::partial(model, QJsonObject(), QJsonArray());
    QVERIFY(!model.lastChange().full);
    QVERIFY(model.lastChange().changed.isEmpty());
    QVERIFY(model.lastChange().removed.isEmpty());
    QCOMPARE(model.revision(), seen);
    QVERIFY(model.lastChangeFollows(seen));

    // A key that holds its value is not a change; one that moves is. New rows count too.
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("ratio"), 0.15}}},
                    {QStringLiteral("bbbb"), QJsonObject{{QStringLiteral("ratio"), 2.5}}},
                    {QStringLiteral("dddd"),
                     torrentJson(QStringLiteral("delta"), QStringLiteral("uploading"), 1.0)}},
        QJsonArray({QStringLiteral("cccc"), QStringLiteral("cccc"), QStringLiteral("zzzz")}));
    QCOMPARE(model.lastChange().changed,
             QStringList({QStringLiteral("bbbb"), QStringLiteral("dddd")}));
    QCOMPARE(model.lastChange().removed, QStringList({QStringLiteral("cccc")}));
    QCOMPARE(model.revision(), seen + 1);
    QVERIFY(model.lastChangeFollows(seen));

    // A caller that missed a poll walks again.
    seen = model.revision();
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("ratio"), 0.5}}}},
        QJsonArray());
    qbtfeed::partial(model, QJsonObject(), QJsonArray());
    QVERIFY(!model.lastChangeFollows(seen));

    // clear() then an idle poll: the clear is not lost.
    seen = model.revision();
    model.clear();
    qbtfeed::partial(model, QJsonObject(), QJsonArray());
    QVERIFY(!model.lastChangeFollows(seen));
}

void TestTorrentModel::aNewDayRefreshesTheRelativeTexts()
{
    const QTimeZone zone = QTimeZone::systemTimeZone();
    const QDateTime evening(QDate(2026, 9, 23), QTime(23, 59, 0), zone);
    QCOMPARE(TorrentModel::msecsToNextMidnight(evening), qint64(61000));
    const QDateTime morning(QDate(2026, 9, 24), QTime(0, 0, 30), zone);
    QCOMPARE(TorrentModel::msecsToNextMidnight(morning), qint64(86400000 - 30000 + 1000));

    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    model.refreshDayRelativeTexts();
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first().at(0).toModelIndex().row(), 0);
    QCOMPARE(changed.first().at(1).toModelIndex().row(), 2);
    const auto roles = changed.first().at(2).value<QList<int>>();
    QVERIFY(roles.contains(TorrentModel::AddedOnTextRole));
    QVERIFY(roles.contains(TorrentModel::LastActivityTextRole));
}

void TestTorrentModel::dataChangedIsBatchedPerRun()
{
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    // Rows 0 and 1 are contiguous, row 2 is untouched: one signal covering 0..1.
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("dlspeed"), 10}}},
                    {QStringLiteral("bbbb"), QJsonObject{{QStringLiteral("upspeed"), 20}}}},
        QJsonArray());

    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first().at(0).toModelIndex().row(), 0);
    QCOMPARE(changed.first().at(1).toModelIndex().row(), 1);

    // Rows 0 and 2 are not contiguous: two signals.
    changed.clear();
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("dlspeed"), 11}}},
                    {QStringLiteral("cccc"), QJsonObject{{QStringLiteral("dlspeed"), 12}}}},
        QJsonArray());
    QCOMPARE(changed.count(), 2);

    // A key that did not move emits nothing at all.
    changed.clear();
    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("dlspeed"), 11}}}},
        QJsonArray());
    QCOMPARE(changed.count(), 0);
}

void TestTorrentModel::dataChangedNamesOnlyTheChangedRoles()
{
    TorrentModel model;
    qbtfeed::full(model, threeTorrents());
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    qbtfeed::partial(
        model,
        QJsonObject{{QStringLiteral("aaaa"), QJsonObject{{QStringLiteral("dlspeed"), 4414997}}}},
        QJsonArray());

    QCOMPARE(changed.count(), 1);
    const QList<int> roles = changed.first().at(2).value<QList<int>>();
    QVERIFY(!roles.isEmpty());
    QVERIFY(roles.contains(int(TorrentModel::DlspeedRole)));
    QVERIFY(roles.contains(int(TorrentModel::DlspeedTextRole)));
    QVERIFY(roles.contains(int(TorrentModel::StatusGroupsRole))); // active follows the speed
    QVERIFY(roles.contains(int(TorrentModel::TorrentRole)));
    QVERIFY(!roles.contains(int(TorrentModel::NameRole)));

    // Many keys at once: the run falls back to "every role".
    changed.clear();
    QJsonObject everything =
        torrentJson(QStringLiteral("alpha renamed"), QStringLiteral("stalledUP"), 1.0, 0);
    everything.insert(QStringLiteral("uploaded"), 4096);
    everything.insert(QStringLiteral("downloaded"), 8192);
    everything.insert(QStringLiteral("time_active"), 862);
    qbtfeed::partial(model, QJsonObject{{QStringLiteral("aaaa"), everything}}, QJsonArray());
    QCOMPARE(changed.count(), 1);
    QVERIFY(changed.first().at(2).value<QList<int>>().isEmpty());
}

void TestTorrentModel::statusGroupsFollowTheRail()
{
    Torrent downloading;
    applyJson(downloading,
              torrentJson(QStringLiteral("d"), QStringLiteral("downloading"), 0.5, 100));
    QVERIFY(downloading.inGroup(StatusGroup::Downloading));
    QVERIFY(downloading.inGroup(StatusGroup::Active));
    QVERIFY(!downloading.inGroup(StatusGroup::Completed));
    QVERIFY(!downloading.inGroup(StatusGroup::Seeding));

    Torrent stalled;
    applyJson(stalled, torrentJson(QStringLiteral("s"), QStringLiteral("stalledDL"), 0.227));
    QVERIFY(stalled.inGroup(StatusGroup::Downloading));
    QVERIFY(stalled.inGroup(StatusGroup::Stalled));
    QVERIFY(!stalled.inGroup(StatusGroup::Active));

    Torrent seeding;
    applyJson(seeding, torrentJson(QStringLiteral("u"), QStringLiteral("uploading"), 1.0));
    QVERIFY(seeding.inGroup(StatusGroup::Seeding));
    QVERIFY(seeding.inGroup(StatusGroup::Completed));
    QVERIFY(seeding.inGroup(StatusGroup::Active)); // uploading counts as active

    Torrent stoppedComplete;
    applyJson(stoppedComplete, torrentJson(QStringLiteral("p"), QStringLiteral("stoppedUP"), 1.0));
    QVERIFY(stoppedComplete.inGroup(StatusGroup::Stopped));
    QVERIFY(stoppedComplete.inGroup(StatusGroup::Completed));
    QVERIFY(!stoppedComplete.inGroup(StatusGroup::Seeding));
    QVERIFY(!stoppedComplete.inGroup(StatusGroup::Downloading));

    Torrent stoppedIncomplete;
    applyJson(stoppedIncomplete,
              torrentJson(QStringLiteral("q"), QStringLiteral("stoppedDL"), 0.0));
    QVERIFY(stoppedIncomplete.inGroup(StatusGroup::Stopped));
    QVERIFY(stoppedIncomplete.inGroup(StatusGroup::Downloading));
    QVERIFY(!stoppedIncomplete.inGroup(StatusGroup::Completed));

    // A force-started magnet still fetching metadata (qBittorrent 4.6+).
    Torrent forcedMeta;
    applyJson(forcedMeta, torrentJson(QStringLiteral("m"), QStringLiteral("forcedMetaDL"), 0.0));
    QVERIFY(forcedMeta.inGroup(StatusGroup::Downloading));
    QVERIFY(forcedMeta.inGroup(StatusGroup::Active));
    QVERIFY(!forcedMeta.inGroup(StatusGroup::Stopped));

    Torrent checking;
    applyJson(checking, torrentJson(QStringLiteral("c"), QStringLiteral("checkingUP"), 1.0));
    QVERIFY(checking.inGroup(StatusGroup::Checking));
    QVERIFY(checking.inGroup(StatusGroup::Seeding));

    Torrent broken;
    applyJson(broken, torrentJson(QStringLiteral("e"), QStringLiteral("missingFiles"), 0.0));
    QVERIFY(broken.inGroup(StatusGroup::Errored));

    // The pre-5.0 spellings behave exactly like the new ones.
    Torrent paused;
    applyJson(paused, torrentJson(QStringLiteral("x"), QStringLiteral("pausedUP"), 1.0));
    QCOMPARE(paused.statusGroups(), stoppedComplete.statusGroups());
}

void TestTorrentModel::stateTextAndColourRole_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<QString>("text");
    QTest::addColumn<QString>("colourRole");

    QTest::newRow("downloading") << QStringLiteral("downloading") << QStringLiteral("downloading")
                                 << QStringLiteral("stateDownloading");
    QTest::newRow("forcedDL") << QStringLiteral("forcedDL") << QStringLiteral("downloading")
                              << QStringLiteral("stateDownloading");
    QTest::newRow("metaDL") << QStringLiteral("metaDL") << QStringLiteral("metadata")
                            << QStringLiteral("stateDownloading");
    QTest::newRow("forcedMetaDL") << QStringLiteral("forcedMetaDL") << QStringLiteral("metadata")
                                  << QStringLiteral("stateDownloading");
    QTest::newRow("uploading") << QStringLiteral("uploading") << QStringLiteral("seeding")
                               << QStringLiteral("stateSeeding");
    QTest::newRow("stalledDL") << QStringLiteral("stalledDL") << QStringLiteral("stalled")
                               << QStringLiteral("stateStalled");
    // A finished torrent with no peers to upload to is seeding as usual, not stuck.
    QTest::newRow("stalledUP") << QStringLiteral("stalledUP") << QStringLiteral("seeding")
                               << QStringLiteral("stateSeeding");
    QTest::newRow("queuedDL") << QStringLiteral("queuedDL") << QStringLiteral("queued")
                              << QStringLiteral("stateQueued");
    QTest::newRow("checkingDL") << QStringLiteral("checkingDL") << QStringLiteral("checking")
                                << QStringLiteral("stateChecking");
    QTest::newRow("checkingResumeData")
        << QStringLiteral("checkingResumeData") << QStringLiteral("checking")
        << QStringLiteral("stateChecking");
    QTest::newRow("moving") << QStringLiteral("moving") << QStringLiteral("moving")
                            << QStringLiteral("stateChecking");
    QTest::newRow("stoppedDL") << QStringLiteral("stoppedDL") << QStringLiteral("stopped")
                               << QStringLiteral("stateStopped");
    QTest::newRow("stoppedUP") << QStringLiteral("stoppedUP") << QStringLiteral("completed")
                               << QStringLiteral("stateSeeding");
    QTest::newRow("error") << QStringLiteral("error") << QStringLiteral("error")
                           << QStringLiteral("stateError");
    QTest::newRow("missingFiles") << QStringLiteral("missingFiles")
                                  << QStringLiteral("missing files")
                                  << QStringLiteral("stateError");
    QTest::newRow("nonsense") << QStringLiteral("wat") << QStringLiteral("unknown")
                              << QStringLiteral("stateStopped");
}

void TestTorrentModel::stateTextAndColourRole()
{
    QFETCH(QString, state);
    QFETCH(QString, text);
    QFETCH(QString, colourRole);

    Torrent t;
    applyJson(t, QJsonObject{{QStringLiteral("state"), state}});
    QCOMPARE(t.stateText(), text);
    QCOMPARE(t.stateRole(), colourRole);
    if (state != QStringLiteral("wat"))
        QCOMPARE(t.status.word, state);
}

void TestTorrentModel::etaTextFollowsTheState_data()
{
    QTest::addColumn<QString>("state");
    QTest::addColumn<double>("progress");
    QTest::addColumn<qint64>("eta");
    QTest::addColumn<QString>("text");

    const QString dash = QStringLiteral("—");
    const QString twoForty = Format::etaShort(160);
    const QString infinity = Format::etaShort(8640000);
    QTest::newRow("downloading") << QStringLiteral("downloading") << 0.5 << qint64(160) << twoForty;
    QTest::newRow("forcedDL") << QStringLiteral("forcedDL") << 0.5 << qint64(160) << twoForty;
    QTest::newRow("forcedMetaDL") << QStringLiteral("forcedMetaDL") << 0.0 << qint64(8640000)
                                  << infinity;
    QTest::newRow("stalledDL") << QStringLiteral("stalledDL") << 0.5 << qint64(8640000) << infinity;
    // The rest keep whatever estimate the server last sent; it no longer means anything.
    QTest::newRow("error") << QStringLiteral("error") << 0.5 << qint64(985) << dash;
    QTest::newRow("missingFiles") << QStringLiteral("missingFiles") << 0.5 << qint64(985) << dash;
    QTest::newRow("stoppedDL") << QStringLiteral("stoppedDL") << 0.5 << qint64(985) << dash;
    QTest::newRow("queuedDL") << QStringLiteral("queuedDL") << 0.5 << qint64(985) << dash;
    QTest::newRow("checkingDL") << QStringLiteral("checkingDL") << 0.5 << qint64(985) << dash;
    QTest::newRow("uploading") << QStringLiteral("uploading") << 1.0 << qint64(0) << dash;
    // A download at 100 % that has not flipped state yet.
    QTest::newRow("downloading done") << QStringLiteral("downloading") << 1.0 << qint64(0) << dash;
}

void TestTorrentModel::etaTextFollowsTheState()
{
    QFETCH(QString, state);
    QFETCH(double, progress);
    QFETCH(qint64, eta);
    QFETCH(QString, text);

    QJsonObject json = torrentJson(QStringLiteral("t"), state, progress);
    json.insert(QStringLiteral("eta"), eta);
    TorrentModel model;
    qbtfeed::full(model, QJsonObject{{QStringLiteral("aaaa"), json}});
    const QModelIndex index = model.index(0, 0);
    QCOMPARE(index.data(TorrentModel::EtaTextRole).toString(), text);
    if (text == QStringLiteral("—"))
        QCOMPARE(index.data(TorrentModel::EtaLongTextRole).toString(), text);
}

void TestTorrentModel::stateChangeRefreshesTheEtaText()
{
    TorrentModel model;
    qbtfeed::full(
        model,
        QJsonObject{{QStringLiteral("aaaa"),
                     torrentJson(QStringLiteral("a"), QStringLiteral("downloading"), 0.5)}});
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);

    // Only the state moves: the ETA text must still be re-read.
    qbtfeed::partial(model,
                     QJsonObject{{QStringLiteral("aaaa"),
                                  QJsonObject{{QStringLiteral("state"), QStringLiteral("error")}}}},
                     QJsonArray());

    QCOMPARE(changed.count(), 1);
    const QList<int> roles = changed.first().at(2).value<QList<int>>();
    QVERIFY(roles.contains(int(TorrentModel::EtaTextRole)));
    QVERIFY(roles.contains(int(TorrentModel::EtaLongTextRole)));
    QCOMPARE(model.index(0, 0).data(TorrentModel::EtaTextRole).toString(), QStringLiteral("—"));
}

QTEST_MAIN(TestTorrentModel)
#include "tst_torrentmodel.moc"
