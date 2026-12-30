#include "QbtFeed.hpp"
#include "core/CheckedStart.hpp"
#include "core/PauseHold.hpp"
#include "core/TorrentModel.hpp"

#include <QJsonArray>
#include <QSignalSpy>
#include <QTest>
#include <QTimeZone>

using omaseed::core::ApiError;
using omaseed::core::CheckedStart;
using omaseed::core::CheckReading;
using omaseed::core::PauseHold;
using omaseed::core::TorrentModel;

namespace {

const QString kHash = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
const QString kOther = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
const QString kFrom = QStringLiteral("/mnt/old");
const QString kTo = QStringLiteral("/mnt/new");

} // namespace

// DECISIONS C88 PE1, C50 GT2 (#415, #418): stopped, checked, started only once read whole.
class TestCheckedStart : public QObject
{
    Q_OBJECT

    struct Row
    {
        QString state;
        double progress = 1.0;
        QString savePath = kFrom;
        qint64 size = 1 << 20;
    };

    QMap<QString, Row> m_rows;
    TorrentModel *m_model = nullptr;
    CheckedStart *m_checks = nullptr;
    QDateTime m_now;
    PauseHold *m_pause = nullptr;
    bool m_ownFigure = false; ///< Transmission: 100 % throughout, how far a check is said apart
    QStringList m_asked;      ///< "stop", "recheck", "start", in the order asked
    QList<QPair<CheckedStart::Why, int>> m_ended;

    void make(const QJsonObject &store = {})
    {
        delete m_checks;
        m_checks = new CheckedStart(this);
        m_checks->setTorrents(m_model);
        m_checks->setStore(store);
        m_checks->setServer(QStringLiteral("home"));
        m_checks->setClock([this]() { return m_now; });
        m_checks->setPauseHold(m_pause);
        connect(m_checks, &CheckedStart::stopRequested, this, [this]() { m_asked << "stop"; });
        connect(m_checks, &CheckedStart::startThenStopRequested, this, [this]() {
            m_asked << "cycle";
        });
        connect(m_checks, &CheckedStart::startRequested, this, [this]() { m_asked << "start"; });
        connect(m_checks, &CheckedStart::recheckRequested, this, [this](const QStringList &hashes) {
            m_asked << "recheck";
            m_checks->onRecheckResult(hashes, ApiError());
        });
        connect(m_checks,
                &CheckedStart::ended,
                this,
                [this](const QString &, CheckedStart::Why why, int percent) {
                    m_ended << qMakePair(why, percent);
                });
    }
    void poll(bool full = false, int seconds = 2)
    {
        m_now = m_now.addSecs(seconds);
        QJsonObject out;
        for (auto it = m_rows.cbegin(); it != m_rows.cend(); ++it)
            out.insert(it.key(),
                       QJsonObject{{QStringLiteral("name"), QStringLiteral("t")},
                                   {QStringLiteral("save_path"), it->savePath},
                                   {QStringLiteral("state"), it->state},
                                   {QStringLiteral("size"), it->size},
                                   {QStringLiteral("progress"), it->progress}});
        qbtfeed::full(*m_model, out);
        if (m_ownFigure) {
            using namespace omaseed::core;
            QList<TorrentPatch> own;
            for (auto it = m_rows.cbegin(); it != m_rows.cend(); ++it) {
                Torrent values;
                values.hash = it.key();
                values.progress = 1.0;
                values.recheckProgress =
                    it->state.startsWith(QLatin1String("checking")) ? it->progress : 0;
                own << TorrentPatch::of(values, TorrentField::Progress)
                    << TorrentPatch::of(values, TorrentField::RecheckProgress);
            }
            m_model->applyPartial(own, {});
        }
        m_checks->onSynced(full);
    }
    void read(const QString &state, double progress)
    {
        m_rows[kHash].state = state;
        m_rows[kHash].progress = progress;
        poll();
    }
    /// Pause Torrents has it.
    void hold()
    {
        m_pause->setStore(
            {{QStringLiteral("home"),
              QJsonObject{{QStringLiteral("hashes"), QJsonArray{QJsonValue(kHash)}}}}});
    }
    /// Stopped and pointed at kTo, its check asked for.
    void point(bool starts = true, bool fills = false)
    {
        m_checks->add({kHash}, kTo, starts, fills);
        m_checks->go({kHash});
        m_rows[kHash].savePath = kTo;
        read(QStringLiteral("error"), 0);
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
        m_asked.clear();
    }

private slots:
    void init()
    {
        m_now = QDateTime(QDate(2026, 12, 29), QTime(12, 0), QTimeZone::UTC);
        m_model = new TorrentModel(this);
        m_rows = {{kHash, {QStringLiteral("error"), 0}}};
        m_pause = new PauseHold(this);
        m_pause->setServer(QStringLiteral("home"));
        m_ownFigure = false;
        m_asked.clear();
        m_ended.clear();
        make();
    }
    void cleanup()
    {
        delete m_checks;
        m_checks = nullptr;
        delete m_pause;
        delete m_model;
        m_model = nullptr;
    }

    void aWholeOneIsStartedOnceRead()
    {
        point();
        read(QStringLiteral("checkingDL"), 0.4);
        read(QStringLiteral("checkingDL"), 0.8);
        QVERIFY(m_asked.isEmpty());
        QVERIFY(m_checks->waits(kHash));
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
        QVERIFY(m_checks->waits(kHash)); // until the start is taken
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(!m_checks->waits(kHash));
        QVERIFY(m_checks->store().isEmpty());
        QVERIFY(m_ended.isEmpty());
    }

    void aShortOneStaysStopped()
    {
        point();
        read(QStringLiteral("checkingDL"), 0.5);
        read(QStringLiteral("stoppedDL"), 0.938);
        QVERIFY(m_asked.isEmpty());
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 93)}));
        QVERIFY(!m_checks->waits(kHash));
    }

    // "download the rest there": what is missing is filled in.
    void aFilledOneIsStartedShort()
    {
        point(true, true);
        read(QStringLiteral("checkingDL"), 0.5);
        read(QStringLiteral("stoppedDL"), 0.938);
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
        QVERIFY(m_ended.isEmpty());
    }

    void onePersonStoppedStaysStopped()
    {
        point(false);
        read(QStringLiteral("checkingDL"), 0.9);
        read(QStringLiteral("stoppedUP"), 1);
        QVERIFY(m_asked.isEmpty());
        QVERIFY(m_ended.isEmpty());
        QVERIFY(!m_checks->waits(kHash));
    }

    // Checked for the first time when it was first seen: nothing says that it ran.
    void oneNotKnownToHaveRunStaysStoppedAndIsSaid()
    {
        m_checks->add({kHash}, QString(), std::nullopt, false);
        QVERIFY(!m_checks->starts(kHash));
        make(m_checks->store()); // after a quit too
        for (int i = 0; i < 4; ++i)
            poll(i == 0);
        QCOMPARE(m_asked.last(), QStringLiteral("recheck"));
        read(QStringLiteral("checkingUP"), 0.9);
        read(QStringLiteral("stoppedUP"), 1);
        QVERIFY(!m_asked.contains(QStringLiteral("start")));
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 100)}));
    }

    void aStopOrAStartDuringTheCheckHolds()
    {
        point();
        read(QStringLiteral("checkingDL"), 0.9);
        m_checks->leave({kHash});
        read(QStringLiteral("stoppedUP"), 1);
        QVERIFY(m_asked.isEmpty());

        // qBittorrent loses a start sent during the check (research/415-point-in-error).
        m_rows[kHash].savePath = kFrom;
        point(false);
        m_checks->fill({kHash});
        read(QStringLiteral("checkingDL"), 0.9);
        read(QStringLiteral("stoppedDL"), 0.9);
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
    }

    // A pause holds it, and its start with it; the real hold, as App wires the two.
    void nothingStartsDuringAPause()
    {
        point();
        hold();
        read(QStringLiteral("checkingDL"), 0.9);
        read(QStringLiteral("stoppedUP"), 1);
        poll();
        QVERIFY(m_asked.isEmpty());
        QVERIFY(m_pause->held());
        m_pause->setStore({});
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
    }

    // DECISIONS C96 PT1 (#420): held, with no check of its own, and stopped by a person.
    void aPersonsStopLeavesTheHold()
    {
        hold();
        m_checks->leave({kHash});
        QVERIFY(!m_pause->held());
    }

    // DECISIONS C96 PT3 (#420): "Free the space…" gives it back during a pause.
    void aBorrowedOneWaitsForThePause()
    {
        m_rows[kHash] = {QStringLiteral("stoppedUP")};
        for (const bool pieces : {false, true}) {
            m_checks->borrow(kHash, true);
            if (pieces)
                m_checks->borrowedLosesPieces(kHash);
            QCOMPARE(m_checks->starting(), QStringList{kHash});
            hold();
            QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Later);
            for (int i = 0; i < 3; ++i)
                poll();
            QCOMPARE(m_asked.contains(QStringLiteral("recheck")), pieces);
            if (pieces) {
                read(QStringLiteral("checkingUP"), 0.5);
                read(QStringLiteral("stoppedDL"), 0.9);
            }
            QVERIFY(!m_asked.contains(QStringLiteral("start")));
            m_pause->setStore({});
            poll();
            QCOMPARE(m_asked.count(QStringLiteral("start")), 1);
            m_checks->onStartResult({kHash}, ApiError());
            QVERIFY(m_checks->store().isEmpty());
            QVERIFY(m_ended.isEmpty());
            m_asked.clear();
            m_rows[kHash] = {QStringLiteral("stoppedUP")};
        }
        // No pause: whoever asks starts it. Stopped by a person meanwhile: never.
        m_checks->borrow(kHash, true);
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Now);
        m_checks->onStartResult({kHash}, ApiError());
        m_checks->borrow(kHash, true);
        m_checks->leave({kHash});
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Never);
        m_checks->borrow(kHash, false);
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Never);
        QVERIFY(m_checks->store().isEmpty());
    }

    // DECISIONS C96 PT5 (#403): its server was left meanwhile.
    void aBorrowedOneStartsWhenItsServerIsBack()
    {
        const QString home = QStringLiteral("home");
        m_rows[kHash] = {QStringLiteral("stoppedUP")};
        m_checks->borrow(kHash, true);
        poll();
        QVERIFY(m_asked.isEmpty()); // still in use
        m_checks->leaveServer();
        m_checks->setServer(QStringLiteral("other"));
        QVERIFY(m_checks->startsBackOn(home, kHash));
        QVERIFY(!m_checks->startsBackOn(QStringLiteral("other"), kHash));
        poll();
        QVERIFY(m_asked.isEmpty());
        m_checks->setServer(home);
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(!m_checks->startsBackOn(home, kHash));

        // It lost pieces: checked first, then started whatever it reads. A quit is the same.
        m_asked.clear();
        m_checks->borrow(kHash, true);
        m_checks->borrowedLosesPieces(kHash);
        make(m_checks->store());
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
        read(QStringLiteral("checkingUP"), 0.5);
        read(QStringLiteral("stoppedDL"), 0.9);
        QCOMPARE(m_asked.last(), QStringLiteral("start"));

        // Running by then, it is left alone.
        m_asked.clear();
        make({});
        m_checks->borrow(kHash, true);
        make(m_checks->store());
        read(QStringLiteral("stalledUP"), 1);
        QVERIFY(m_asked.isEmpty());
        QVERIFY(m_checks->store().isEmpty());
    }

    // PT3: running while others are held, it isn't the pause's.
    void aBorrowedOneIsntHeldByAPauseFromBefore()
    {
        m_pause->setStore(
            {{QStringLiteral("home"),
              QJsonObject{{QStringLiteral("hashes"), QJsonArray{QStringLiteral("bb")}}}}});
        m_rows[kHash] = {QStringLiteral("stoppedUP")};
        m_checks->borrow(kHash, true);
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Now);
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(m_checks->store().isEmpty());
        // Left with its server, the same.
        m_checks->borrow(kHash, true);
        make(m_checks->store());
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
    }

    // PT5: started again, and its server left before its check was asked.
    void aBorrowedOneIsCheckedThoughItRuns()
    {
        m_rows[kHash] = {QStringLiteral("stoppedUP")};
        m_checks->borrow(kHash, true);
        m_checks->borrowedLosesPieces(kHash);
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Now);
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(m_checks->starting().isEmpty()); // a pause stops it as any other
        const QJsonObject left = m_checks->store();
        QVERIFY(!left.isEmpty());
        m_checks->borrowedIsChecked(kHash);
        QVERIFY(m_checks->store().isEmpty());

        make(left);
        read(QStringLiteral("stalledUP"), 1);
        QCOMPARE(m_asked, QStringList{QStringLiteral("stop")});
        read(QStringLiteral("stoppedUP"), 1);
        poll();
        QCOMPARE(m_asked.last(), QStringLiteral("recheck"));
        read(QStringLiteral("checkingUP"), 0.5);
        read(QStringLiteral("stoppedDL"), 0.9);
        QCOMPARE(m_asked, (QStringList{"stop", "recheck", "start"}));
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(m_checks->store().isEmpty());

        // Nothing went after all: no check.
        m_checks->borrow(kHash, true);
        m_checks->borrowedLosesPieces(kHash);
        m_checks->borrowedLosesPieces(kHash, false);
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Now);
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(m_checks->store().isEmpty());
    }

    // PT5: its check had no answer. It is asked again, with the torrent stopped for it.
    void aBorrowedOneIsCheckedAgainWithNoAnswer()
    {
        const auto borrow = [this]() {
            m_rows[kHash] = {QStringLiteral("stoppedUP")};
            m_checks->borrow(kHash, true);
            m_checks->borrowedLosesPieces(kHash);
            QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Now);
            m_checks->onStartResult({kHash}, ApiError());
        };
        borrow();
        m_checks->borrowedIsChecked(kHash, ApiError(ApiError::Kind::Network, QString()));
        for (int i = 0; i < 4; ++i)
            read(QStringLiteral("stalledUP"), 1);
        QCOMPARE(m_asked, QStringList{QStringLiteral("stop")});
        read(QStringLiteral("stoppedUP"), 1);
        poll();
        QCOMPARE(m_asked, (QStringList{"stop", "recheck"}));
        read(QStringLiteral("checkingUP"), 0.5);
        read(QStringLiteral("stoppedDL"), 0.9);
        QCOMPARE(m_asked, (QStringList{"stop", "recheck", "start"}));
        m_checks->onStartResult({kHash}, ApiError());
        QVERIFY(m_checks->store().isEmpty());
        QVERIFY(m_ended.isEmpty());

        borrow();
        m_checks->borrowedIsChecked(kHash, ApiError::fromHttpStatus(409));
        QVERIFY(m_checks->store().isEmpty());
    }

    // The stop cut a check of omaseed's own: that is asked again, and decides.
    void aBorrowedOneGoesBackToItsCheck()
    {
        point();
        read(QStringLiteral("checkingUP"), 0.5);
        m_checks->borrow(kHash, true);
        read(QStringLiteral("stoppedUP"), 1);
        poll();
        QVERIFY(m_asked.isEmpty());
        QCOMPARE(m_checks->giveBack(kHash), CheckedStart::Start::Later);
        poll();
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
        read(QStringLiteral("checkingUP"), 0.5);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.last(), QStringLiteral("start"));
    }

    // What isn't to start leaves the hold, or the resume would start it.
    void aShortOneLeavesTheHold()
    {
        point();
        hold();
        read(QStringLiteral("checkingDL"), 0.5);
        read(QStringLiteral("stoppedDL"), 0.938);
        QVERIFY(!m_pause->held());
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 93)}));

        // Held before it was pointed, its re-point refused while in error.
        hold();
        m_rows[kHash] = {QStringLiteral("error"), 0, kFrom};
        poll();
        m_checks->add({kHash}, kTo, true, false);
        m_checks->undo({kHash}, true);
        QVERIFY(!m_pause->held());
        QVERIFY(m_asked.isEmpty());
        QCOMPARE(m_ended.last().first, CheckedStart::Why::Errored);
    }

    // research/415-point-in-error, `missing`: asked too early after a re-point, it reads nothing.
    void aCheckThatReadNothingIsAskedOnceMore()
    {
        point();
        for (int i = 0; i < CheckReading::kCheckQuietPolls; ++i)
            read(QStringLiteral("stoppedDL"), 0);
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
        QVERIFY(m_ended.isEmpty());
        for (int i = 0; i < CheckReading::kCheckQuietPolls; ++i)
            read(QStringLiteral("stoppedDL"), 0);
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 0)}));
        QCOMPARE(m_asked.size(), 1);
    }

    // #379: a check cut far from its end leaves 100 % standing on Transmission.
    void aCutCheckProvesNothing()
    {
        m_ownFigure = true;
        m_rows[kHash].size = 100LL << 30;
        point();
        for (int i = 0; i <= CheckReading::kCheckRepeats; ++i) {
            read(QStringLiteral("checkingUP"), 0.01);
            read(QStringLiteral("checkingUP"), 0.02);
            read(QStringLiteral("stoppedUP"), 1);
        }
        QCOMPARE(m_asked.count(QStringLiteral("recheck")), CheckReading::kCheckRepeats);
        QVERIFY(!m_asked.contains(QStringLiteral("start")));
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::NotEnded, -1)}));
    }

    void aCheckThatNeverEndsIsLetGo()
    {
        point();
        // Behind another one that reads on, its clock doesn't run.
        m_rows.insert(kOther, {QStringLiteral("checkingUP"), 0.1});
        read(QStringLiteral("checkingUP"), 0);
        for (int i = 2; i < 6; ++i) {
            m_rows[kOther].progress = 0.1 * i;
            poll(false, 20 * 60);
        }
        QVERIFY(m_ended.isEmpty());
        poll(false, CheckReading::kCheckStuckSeconds);
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::NotEnded, -1)}));
        QVERIFY(m_asked.isEmpty());
    }

    void oneInErrorAgainIsSaid()
    {
        point();
        read(QStringLiteral("checkingUP"), 0.3);
        read(QStringLiteral("error"), 0);
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Errored, -1)}));
        QVERIFY(m_asked.isEmpty());
    }

    // Transmission's stop lands after its answer: a check then would start it at the end.
    void theCheckWaitsForTheStopToLand()
    {
        m_checks->add({kHash}, QString(), true, false);
        read(QStringLiteral("stalledUP"), 1); // not sent yet
        poll();
        m_checks->go({kHash});
        poll();
        QVERIFY(m_asked.isEmpty());
        poll(false, 5); // it didn't: again
        QCOMPARE(m_asked, QStringList{QStringLiteral("stop")});
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.last(), QStringLiteral("recheck"));
    }

    void aRefusedRecheckIsAskedAgain()
    {
        point();
        m_checks->onRecheckResult({kHash}, ApiError(ApiError::Kind::Server, QStringLiteral("no")));
        poll();
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
    }

    // A quit or a switch between the stop and the start.
    void whatWaitedIsCheckedAgainWhenItsServerIsBack()
    {
        point();
        read(QStringLiteral("checkingDL"), 0.5);
        const QJsonObject kept = m_checks->store();
        QVERIFY(!kept.isEmpty());

        make(kept);
        m_rows[kHash] = {QStringLiteral("stoppedUP"), 1, kTo};
        poll(true); // reads 100 %, but was that check cut?
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
        read(QStringLiteral("checkingUP"), 0.9);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.last(), QStringLiteral("start"));

        m_checks->onStartResult({kHash}, ApiError());
        m_asked.clear();

        // The same through a switch and back.
        m_rows[kHash].savePath = kFrom;
        point();
        m_checks->leaveServer();
        m_checks->setServer(QStringLiteral("away"));
        poll(true);
        QVERIFY(m_asked.isEmpty());
        QVERIFY(!m_checks->waits(kHash));
        m_checks->setServer(QStringLiteral("home"));
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
    }

    void oneNeverPointedRunsAgainWhereItWas()
    {
        read(QStringLiteral("stalledUP"), 1);
        m_checks->add({kHash}, kTo, true, false);
        make(m_checks->store());
        m_rows[kHash].state = QStringLiteral("stoppedUP");
        poll(true);
        QCOMPARE(m_asked, QStringList{QStringLiteral("start")});
    }

    // In error it wrote nothing: started, it would download there again.
    void oneInErrorNeverPointedStaysStopped()
    {
        poll();
        m_checks->add({kHash}, kTo, true, false);
        make(m_checks->store());
        poll(true);
        QVERIFY(m_asked.isEmpty());
        QVERIFY(!m_checks->waits(kHash));
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Errored, -1)}));
    }

    // Killed before the stop landed: in error it doesn't say so, and its check would never end.
    void oneInErrorIsStoppedAgainAfterAQuit()
    {
        poll();
        m_checks->add({kHash}, QString(), true, false);
        make(m_checks->store());
        for (int i = 0; i < 4; ++i)
            poll(i == 0);
        QCOMPARE(m_asked, (QStringList{QStringLiteral("stop"), QStringLiteral("recheck")}));
    }

    // Read at the disk's pace, then past files that aren't there in one step, as libtorrent does
    // (research/415-point-in-error, `cut`): a download that lost its drive, or skips its last file.
    void whatIsAbsentIsNoStop_data()
    {
        QTest::addColumn<bool>("fills");
        QTest::newRow("to fill") << true;
        QTest::newRow("to be whole") << false;
    }
    void whatIsAbsentIsNoStop()
    {
        QFETCH(const bool, fills);
        m_rows[kHash].size = 2LL << 30;
        point(true, fills);
        read(QStringLiteral("checkingDL"), 0.15);
        read(QStringLiteral("checkingDL"), 0.3);
        read(QStringLiteral("checkingDL"), 0.45);
        read(QStringLiteral("stoppedDL"), 0.5);
        QCOMPARE(m_asked, fills ? QStringList{QStringLiteral("start")} : QStringList());
        decltype(m_ended) said;
        if (!fills)
            said << qMakePair(CheckedStart::Why::Short, 50);
        QCOMPARE(m_ended, said);
    }

    // The rest of it was in memory: it ends faster than its pace says. On Transmission, where a cut
    // check reads 100 % too (#379), it is read again, from memory by then.
    void aWholeOneWhoseEndWasInMemoryIsStarted_data()
    {
        QTest::addColumn<bool>("transmission");
        QTest::newRow("qBittorrent, Deluge") << false;
        QTest::newRow("Transmission") << true;
    }
    void aWholeOneWhoseEndWasInMemoryIsStarted()
    {
        QFETCH(const bool, transmission);
        m_ownFigure = transmission;
        m_rows[kHash].size = 2LL << 30;
        point();
        for (double done : {0.15, 0.3, 0.45})
            read(QStringLiteral("checkingUP"), done);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked,
                 QStringList{transmission ? QStringLiteral("recheck") : QStringLiteral("start")});
        for (int i = 0; transmission && i < 40 && m_asked.last() != QLatin1String("start"); ++i)
            read(QStringLiteral("stoppedUP"), 1); // each over between two polls
        QCOMPARE(m_asked.last(), QStringLiteral("start"));
        QVERIFY(m_ended.isEmpty());
    }

    // A stop sent from another client. Its files, read short, never run; Transmission says nothing
    // of it, and what is asked again and reads whole runs (DECISIONS C88 RU 3).
    void aStopFromElsewhereIsSeenAsAShortRead()
    {
        m_rows[kHash].size = 100LL << 30;
        point();
        read(QStringLiteral("checkingUP"), 0.01);
        read(QStringLiteral("checkingUP"), 0.02);
        read(QStringLiteral("stoppedDL"), 0.02);
        QVERIFY(m_asked.isEmpty());
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 2)}));
    }

    // Transmission, stopped from another client, then started by the person during the next check.
    void aStartAfterThatHolds()
    {
        m_ownFigure = true;
        m_rows[kHash].size = 100LL << 30;
        point();
        read(QStringLiteral("checkingUP"), 0.01);
        read(QStringLiteral("checkingUP"), 0.02);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
        m_checks->fill({kHash});
        read(QStringLiteral("checkingUP"), 0.9);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.last(), QStringLiteral("start"));
        QVERIFY(m_ended.isEmpty());
    }

    // Rechecked while its drive was still away: omaseed's own stop, under the error, isn't a
    // person's, so the next recheck starts it. After a quit too, not once a person stopped it.
    void oneLeftInErrorIsStillOmaseedsToStart_data()
    {
        QTest::addColumn<QString>("then");
        QTest::newRow("") << QString();
        QTest::newRow("omaseed quit in between") << QStringLiteral("quit");
        QTest::newRow("a person stopped it") << QStringLiteral("stop");
        QTest::newRow("started and stopped elsewhere") << QStringLiteral("elsewhere");
    }
    void oneLeftInErrorIsStillOmaseedsToStart()
    {
        QFETCH(const QString, then);
        point();
        read(QStringLiteral("checkingUP"), 0.3);
        read(QStringLiteral("error"), 0);
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Errored, -1)}));
        QVERIFY(!m_checks->waits(kHash));
        QVERIFY(!m_checks->starts(kHash));
        QVERIFY(m_checks->starting().isEmpty());
        if (then == QLatin1String("quit")) {
            make(m_checks->store());
        } else if (then == QLatin1String("stop")) {
            m_checks->leave({kHash});
        } else if (then == QLatin1String("elsewhere")) {
            read(QStringLiteral("stalledUP"), 1);
            read(QStringLiteral("stoppedUP"), 1);
            read(QStringLiteral("error"), 0);
        }
        for (int i = 0; i < 5; ++i)
            poll();
        QVERIFY(m_asked.isEmpty());

        const bool ours = then.isEmpty() || then == QLatin1String("quit");
        m_checks->add({kHash}, QString(), false, false); // the server says it is stopped
        QCOMPARE(m_checks->starts(kHash), ours);
        m_checks->go({kHash});
        poll();
        poll();
        read(QStringLiteral("checkingUP"), 0.5);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.contains(QStringLiteral("start")), ours);
    }

    // "add it again" hands over a torrent that the list has a poll later (#410). Gone after that,
    // it was removed.
    void oneJustAddedIsWaitedFor()
    {
        for (const bool comes : {true, false}) {
            m_rows.clear();
            m_asked.clear();
            poll();
            m_checks->add({kHash}, QString(), true, false);
            m_checks->go({kHash});
            poll();
            QVERIFY(m_checks->waits(kHash));
            if (comes) {
                read(QStringLiteral("stoppedDL"), 0);
                poll();
                QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
            } else {
                poll();
                poll();
                QVERIFY(!m_checks->waits(kHash));
                QCOMPARE(m_asked, QStringList());
            }
        }
    }

    void aRemovedOneIsForgotten()
    {
        point();
        const Row row = m_rows.take(kHash);
        poll();
        QVERIFY(!m_checks->waits(kHash));
        m_rows.insert(kHash, row);
        for (int i = 0; i < 5; ++i)
            read(QStringLiteral("stoppedUP"), 1);
        QVERIFY(m_asked.isEmpty());
    }

    // Transmission's (CheckReading::startsByItself): the start and the stop come before the check.
    void oneThatStartsByItselfIsStartedAndStoppedFirst()
    {
        const auto lost = [this]() {
            poll();
            omaseed::core::Torrent values;
            values.hash = kHash;
            values.errorMessage = QStringLiteral("No data found! Ensure your drives are connected");
            m_model->applyPartial({omaseed::core::TorrentPatch::of(
                                      values, omaseed::core::TorrentField::ErrorMessage)},
                                  {});
        };
        lost();
        m_checks->add({kHash}, QString(), true, false);
        make(m_checks->store()); // after a quit too
        for (int i = 0; i < 4 && !m_asked.contains(QStringLiteral("cycle")); ++i)
            poll(i == 0);
        QCOMPARE(m_asked, (QStringList{QStringLiteral("stop"), QStringLiteral("cycle")}));
        m_checks->onStartThenStopResult({kHash}, ApiError());
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.size(), 2);
        poll();
        QCOMPARE(m_asked.last(), QStringLiteral("recheck"));
    }

    void oneStartedOrRemovedWhileAwayIsLeftAlone()
    {
        m_checks->add({kHash}, QString(), true, false);
        const QJsonObject kept = m_checks->store();
        make(kept);
        m_rows[kHash] = {QStringLiteral("stalledUP"), 1};
        poll(true);
        QVERIFY(!m_checks->waits(kHash));

        make(kept);
        m_rows.clear();
        poll(true);
        QVERIFY(!m_checks->waits(kHash));
        QVERIFY(m_asked.isEmpty());
        QVERIFY(m_checks->store().isEmpty());
    }

    void aServerStartedAgainCutTheCheck()
    {
        point();
        read(QStringLiteral("checkingUP"), 0.5);
        m_rows[kHash] = {QStringLiteral("stoppedUP"), 1, kTo};
        poll(true);
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")});
    }

    void aStartThatWasRefusedIsSentAgain()
    {
        point();
        read(QStringLiteral("checkingUP"), 0.9);
        read(QStringLiteral("stoppedUP"), 1);
        m_checks->onStartResult({kHash}, ApiError(ApiError::Kind::Timeout, QStringLiteral("late")));
        poll();
        QCOMPARE(m_asked.count(QStringLiteral("start")), 2);

        // With no answer, for as long as it takes; refused, a few times, and then it is said.
        for (int i = 0; i < 5; ++i) {
            m_checks->onStartResult({kHash},
                                    ApiError(ApiError::Kind::Timeout, QStringLiteral("late")));
            poll();
        }
        QCOMPARE(m_asked.count(QStringLiteral("start")), 7);
        QVERIFY(m_ended.isEmpty());
        for (int i = 0; i < 3; ++i) {
            m_checks->onStartResult({kHash},
                                    ApiError(ApiError::Kind::Conflict, QStringLiteral("no")));
            poll();
        }
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 100)}));
        QVERIFY(!m_checks->waits(kHash));
    }
};

QTEST_GUILESS_MAIN(TestCheckedStart)
#include "tst_checkedstart.moc"
