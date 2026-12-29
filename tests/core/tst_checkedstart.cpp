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
    QStringList m_asked; ///< "stop", "recheck", "start", in the order asked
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

    void aStopOrAStartDuringTheCheckHolds()
    {
        point();
        read(QStringLiteral("checkingDL"), 0.9);
        m_checks->drop({kHash});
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

    void aStopFromElsewhereHolds()
    {
        m_rows[kHash].size = 100LL << 30;
        point(true, true);
        read(QStringLiteral("checkingUP"), 0.01);
        read(QStringLiteral("checkingUP"), 0.02);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked, QStringList{QStringLiteral("recheck")}); // finished, for its reading
        read(QStringLiteral("checkingUP"), 0.9);
        read(QStringLiteral("checkingUP"), 0.99);
        read(QStringLiteral("stoppedUP"), 1);
        QCOMPARE(m_asked.size(), 1);
        QCOMPARE(m_ended, (QList{qMakePair(CheckedStart::Why::Short, 100)}));
    }

    // Seen once, the next check's pace says that the first couldn't have ended.
    void aStopSeenOnceHoldsToo()
    {
        m_rows[kHash].size = 100LL << 30;
        point();
        read(QStringLiteral("checkingUP"), 0.01);
        read(QStringLiteral("stoppedUP"), 1);
        for (double done : {0.05, 0.25, 0.45, 0.65, 0.85, 0.96})
            read(QStringLiteral("checkingUP"), done);
        m_asked.clear();
        poll(false, 1);
        read(QStringLiteral("stoppedUP"), 1);
        QVERIFY(m_asked.isEmpty());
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
