#include "QbtFeed.hpp"
#include "core/MoveFeed.hpp"
#include "core/MoveJob.hpp"
#include "core/TorrentModel.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using omaseed::core::ApiError;
using omaseed::core::FreeSpaceProbe;
using omaseed::core::MoveFeed;
using omaseed::core::MoveJob;
using omaseed::core::MovePlan;
using omaseed::core::PathMap;
using omaseed::core::StorageReading;
using omaseed::core::Torrent;
using omaseed::core::TorrentField;
using omaseed::core::TorrentModel;
using omaseed::core::TorrentPatch;

namespace {

const QString kRoot = QStringLiteral("/mnt/archive/games");
const QString kTo = QStringLiteral("/mnt/fast/games");
constexpr qint64 kMiB = 1024 * 1024;

QString hashOf(int i)
{
    return QStringLiteral("%1").arg(i, 40, 16, QLatin1Char('0'));
}

/// A small server: torrents with a save path and a state, applied to the model as a poll.
struct Library
{
    struct Row
    {
        QString name;
        QString savePath;
        QString state = QStringLiteral("stalledUP");
        qint64 bytes = 0;
        bool autoTmm = false;
        double progress = 1.0;
        qint64 completionOn = 1700000000; ///< -1 never complete
        qint64 addedOn = 1792075500;      ///< three days before the tests' clock
    };
    QMap<QString, Row> rows;

    void add(int i, qint64 bytes, const QString &savePath = kRoot)
    {
        rows.insert(hashOf(i),
                    {QStringLiteral("t%1").arg(i), savePath, QStringLiteral("stalledUP"), bytes});
    }
    /// Added to qBittorrent at `at`.
    void addAt(int i, qint64 bytes, const QDateTime &at, const QString &savePath = kRoot)
    {
        add(i, bytes, savePath);
        rows[hashOf(i)].addedOn = at.toSecsSinceEpoch();
    }
    void moving(int i) { rows[hashOf(i)].state = QStringLiteral("moving"); }
    void land(int i, const QString &at = kTo)
    {
        rows[hashOf(i)].savePath = at;
        rows[hashOf(i)].state = QStringLiteral("stalledUP");
    }
    void state(int i, const QString &state) { rows[hashOf(i)].state = state; }

    QJsonObject json() const
    {
        QJsonObject out;
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
            out.insert(it.key(),
                       QJsonObject{{QStringLiteral("name"), it->name},
                                   {QStringLiteral("save_path"), it->savePath},
                                   {QStringLiteral("content_path"), it->savePath + "/" + it->name},
                                   {QStringLiteral("state"), it->state},
                                   {QStringLiteral("completed"), it->bytes},
                                   {QStringLiteral("size"), it->bytes},
                                   {QStringLiteral("progress"), it->progress},
                                   {QStringLiteral("auto_tmm"), it->autoTmm},
                                   {QStringLiteral("completion_on"), it->completionOn},
                                   {QStringLiteral("added_on"), it->addedOn}});
        }
        return out;
    }
    QList<Torrent> torrents() const
    {
        TorrentModel model;
        qbtfeed::full(model, json());
        QList<Torrent> out;
        for (int row = 0; row < model.count(); ++row)
            out << model.torrentAt(row);
        return out;
    }
};

} // namespace

// Board 42 §4–§6 (DECISIONS C15 M6, M10–M16, M18): the job.
class TestMoveJob : public QObject
{
    Q_OBJECT

    Library m_library;
    TorrentModel *m_model = nullptr;
    MoveJob *m_job = nullptr;
    QDateTime m_now;
    QList<QPair<QStringList, QString>> m_sent;
    // DECISIONS C61: what the job asked for a copy already there.
    QList<QStringList> m_stopped;
    QList<QPair<QStringList, QString>> m_pointed;
    QList<QStringList> m_rechecked;
    QList<QStringList> m_started;
    QStringList m_autoOn;
    QStringList m_checked;
    // Whether one runs, asked of the server: stopped only by a person; `m_answers` false, the
    // test answers.
    QStringList m_asked;
    QStringList m_left;   ///< leftStopped: "hash percent"
    QStringList m_cycled; ///< started and stopped, before a check of Transmission's
    QStringList m_byPerson;
    bool m_answers = true;

    void poll(bool full = false)
    {
        qbtfeed::full(*m_model, m_library.json());
        m_job->onSynced(full);
    }
    /// A poll of Transmission's: `i` was asked to start while its files were gone.
    void pollLost(int i)
    {
        m_library.state(i, QStringLiteral("error"));
        qbtfeed::full(*m_model, m_library.json());
        Torrent values;
        values.hash = hashOf(i);
        values.errorMessage = QStringLiteral(
            "No data found! Ensure your drives are connected or use \"Set Location\"");
        m_model->applyPartial({TorrentPatch::of(values, TorrentField::ErrorMessage)}, {});
        m_job->onSynced();
    }
    void wait(qint64 seconds) { m_now = m_now.addSecs(seconds); }
    MovePlan plan(const QString &to = kTo) const
    {
        MovePlan::Input in;
        in.torrents = m_library.torrents();
        in.root = kRoot;
        in.newPath = to;
        return MovePlan::make(in);
    }
    /// A selection (C16 L1) to `to`, as the sheet would start it.
    MovePlan selection(const QStringList &hashes,
                       const QString &to,
                       MovePlan::Rule rule = MovePlan::Rule::OneFolder) const
    {
        MovePlan::Input in;
        in.torrents = m_library.torrents();
        in.hashes = hashes;
        in.newPath = to;
        in.rule = rule;
        return MovePlan::make(in);
    }
    static QJsonObject spec(const QString &title)
    {
        return {{QStringLiteral("kind"), QStringLiteral("selection")},
                {QStringLiteral("title"), title}};
    }
    QStringList sentHashes() const
    {
        QStringList out;
        for (const auto &one : m_sent)
            out += one.first;
        return out;
    }
    void newJob()
    {
        delete m_job;
        m_job = new MoveJob;
        m_job->setTorrents(m_model);
        m_job->setClock([this] { return m_now; });
        connect(m_job,
                &MoveJob::sendRequested,
                m_job,
                [this](const QStringList &h, const QString &l) { m_sent.append({h, l}); });
        connect(m_job, &MoveJob::stopRequested, m_job, [this](const QStringList &h) {
            m_stopped << h;
        });
        connect(m_job,
                &MoveJob::pointAtRequested,
                m_job,
                [this](const QStringList &h, const QString &p) { m_pointed.append({h, p}); });
        connect(m_job, &MoveJob::recheckRequested, m_job, [this](const QStringList &h) {
            m_rechecked << h;
        });
        connect(m_job, &MoveJob::startRequested, m_job, [this](const QStringList &h) {
            m_started << h;
        });
        connect(m_job, &MoveJob::leftStopped, m_job, [this](const QString &h, int percent) {
            m_left << h + QStringLiteral(" %1").arg(percent);
        });
        connect(
            m_job, &MoveJob::autoManagementRequested, m_job, [this](const QStringList &h, bool on) {
                if (on)
                    m_autoOn += h;
            });
        connect(m_job, &MoveJob::copyChecked, m_job, [this](const QString &h) { m_checked << h; });
        connect(m_job, &MoveJob::startThenStopRequested, m_job, [this](const QString &h) {
            m_cycled << h;
        });
        connect(m_job, &MoveJob::ranRequested, m_job, [this](const QString &h) {
            m_asked << h;
            if (m_answers)
                m_job->onRanResult(h, !m_byPerson.contains(h));
        });
    }
    /// A folder's plan as MoveJob::planJson writes it with `useCopies`: `copies` use the copy
    /// at kTo (one file each, its size noted), `moves` move.
    QJsonObject copyPlan(const QList<int> &copies, const QList<int> &moves = {}) const
    {
        QJsonArray items;
        const auto item = [this](int i, const QString &kind) {
            const qint64 bytes = m_library.rows.value(hashOf(i)).bytes;
            QJsonObject json{{QStringLiteral("hash"), hashOf(i)},
                             {QStringLiteral("name"), QStringLiteral("t%1").arg(i)},
                             {QStringLiteral("from"), kRoot},
                             {QStringLiteral("to"), kTo},
                             {QStringLiteral("bytes"), bytes},
                             {QStringLiteral("kind"), kind},
                             {QStringLiteral("why"), QString()}};
            if (m_library.rows.value(hashOf(i)).autoTmm)
                json.insert(QStringLiteral("autoTmm"), true);
            if (kind == QLatin1String("useCopy")) {
                json.insert(QStringLiteral("copyFiles"),
                            QJsonArray{QJsonObject{
                                {QStringLiteral("path"), QStringLiteral("t%1/t%1.bin").arg(i)},
                                {QStringLiteral("size"), bytes}}});
                json.insert(QStringLiteral("copyBytes"), bytes);
            }
            return json;
        };
        for (int i : moves)
            items.append(item(i, QStringLiteral("move")));
        for (int i : copies)
            items.append(item(i, QStringLiteral("useCopy")));
        return {{QStringLiteral("root"), kRoot},
                {QStringLiteral("newPath"), kTo},
                {QStringLiteral("items"), items},
                {QStringLiteral("spec"),
                 QJsonObject{{QStringLiteral("kind"), QStringLiteral("folder")},
                             {QStringLiteral("useCopies"), true}}}};
    }
    /// The recheck asked for `i` is taken and seen running.
    void passCheck(int i)
    {
        m_job->onRecheckResult({hashOf(i)}, ApiError());
        wait(1);
        m_library.state(i, QStringLiteral("checkingUP"));
        poll();
    }

    /// The copy of `i` is pointed at kTo, its recheck asked and the answer in.
    void pointCopy(int i)
    {
        m_library.land(i);
        m_library.state(i, QStringLiteral("stoppedUP"));
        poll();
        m_job->onRecheckResult({hashOf(i)}, ApiError());
    }
    /// A poll a second after the last one, `i` checking and `read` of it read.
    void checkingPoll(int i, double read)
    {
        wait(1);
        m_library.state(i, QStringLiteral("checkingUP"));
        m_library.rows[hashOf(i)].progress = read;
        poll();
    }
    /// A poll a second after the last one, `i` stopped, with the 100 % it had before its check
    /// (Transmission's words after a cut one and after one that passed: research/379).
    void stoppedPoll(int i, bool full = false)
    {
        wait(1);
        m_library.state(i, QStringLiteral("stoppedUP"));
        m_library.rows[hashOf(i)].progress = 1.0;
        poll(full);
    }

    /// t1 and t2 share their files, both seeding; the job moved t1, the files with it, and asked
    /// for t2 to be pointed at them (#402). `takenBy` is who has them at kTo.
    void pairMoved(int takenBy = 1)
    {
        m_library.add(1, kMiB);
        m_library.add(2, kMiB);
        poll();
        probePair(takenBy);
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
        m_library.land(1);
        m_library.state(2, QStringLiteral("error")); // its file left under it
        poll();
    }
    void probePair(int takenBy)
    {
        m_job->setSourceProbe([this](const QString &hash, const QString &) {
            return hash == hashOf(2) && m_library.rows.value(hashOf(1)).savePath == kTo
                       ? QStringLiteral("its files are gone")
                       : QString();
        });
        m_job->setSharersProbe([takenBy](const QString &hash, const QString &to) {
            return hash == hashOf(2) && to == kTo && takenBy > 0 ? QStringList{hashOf(takenBy)}
                                                                 : QStringList();
        });
    }

    /// t2 of pairMoved() is where the first took the files, its recheck asked and taken.
    void rejoined()
    {
        QVERIFY(!m_pointed.isEmpty());
        QCOMPARE(m_pointed.last(), qMakePair(QStringList({hashOf(2)}), kTo));
        m_library.rows[hashOf(2)].savePath = kTo;
        m_library.state(2, QStringLiteral("stoppedDL"));
        wait(1);
        poll();
        QCOMPARE(m_rechecked.last(), QStringList({hashOf(2)}));
        m_job->onRecheckResult({hashOf(2)}, ApiError());
    }

    /// A job whose one copy, t1, checked 90 %: it is being pointed back.
    void shortCopy()
    {
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        // Its copy at the source is the one it goes back to; once home, there is nothing more to
        // say.
        QCOMPARE(m_job->filesAlsoAt().value(hashOf(1)), (QStringList{kTo, kRoot}));
        pointCopy(1);
        checkingPoll(1, 0.9);
        wait(1);
        m_library.state(1, QStringLiteral("stoppedDL"));
        m_library.rows[hashOf(1)].progress = 0.9;
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Short);
        QCOMPARE(m_job->entry(hashOf(1))->backStage, 1);
        QCOMPARE(m_job->filesAlsoAt().value(hashOf(1)), QStringList{kRoot});
    }

private slots:
    void init()
    {
        m_library = Library();
        m_model = new TorrentModel;
        m_now = QDateTime(QDate(2026, 10, 18), QTime(14, 0), QTimeZone::UTC);
        m_left.clear();
        m_sent.clear();
        m_stopped.clear();
        m_cycled.clear();
        m_pointed.clear();
        m_rechecked.clear();
        m_started.clear();
        m_autoOn.clear();
        m_checked.clear();
        m_asked.clear();
        m_byPerson.clear();
        m_answers = true;
        newJob();
    }
    void cleanup()
    {
        delete m_job;
        m_job = nullptr;
        delete m_model;
        m_model = nullptr;
    }

    void wavesSmallestFirstThreeAhead()
    {
        for (int i = 1; i <= 6; ++i)
            m_library.add(i, i * kMiB, i % 2 ? kRoot : kRoot + "/handheld");
        poll();
        QSignalSpy finished(m_job, &MoveJob::finished);
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        // M6: the smallest goes alone.
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
        QCOMPARE(m_sent.at(0).second, kTo);
        m_library.moving(1);
        poll();
        QCOMPARE(m_job->current(), hashOf(1));
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Moving);
        QCOMPARE(m_sent.size(), 1);

        wait(5);
        m_library.land(1);
        poll();
        QCOMPARE(m_job->moved(), 1);
        // Then three with the server: one moving, two behind.
        QCOMPARE(sentHashes(), QStringList({hashOf(1), hashOf(2), hashOf(3), hashOf(4)}));
        QCOMPARE(m_sent.at(1).second, kTo + "/handheld"); // keeps its place below the folder
        QCOMPARE(m_job->withServer(), 3);
        m_library.moving(2);
        m_library.moving(3);
        m_library.moving(4);
        poll();
        QCOMPARE(m_job->current(), hashOf(2));
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Queued);

        wait(5);
        m_library.land(2, kTo + "/handheld");
        poll();
        QCOMPARE(m_sent.size(), 5);
        QCOMPARE(m_job->current(), hashOf(3));
        for (int i = 3; i <= 6; ++i) {
            wait(5);
            m_library.land(i, i % 2 ? kTo : kTo + "/handheld");
            poll();
        }
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(m_job->moved(), 6);
        QCOMPARE(m_job->percent(), 100);
        const MoveJob::Summary summary = m_job->summary();
        QCOMPARE(summary.moved, 6);
        QCOMPARE(summary.failed, 0);
        QVERIFY(!summary.endedEarly);
    }

    void theFirstFailingStopsTheJob()
    {
        for (int i = 1; i <= 3; ++i)
            m_library.add(i, i * kMiB);
        poll();
        QSignalSpy paused(m_job, &MoveJob::pausedItself);
        m_job->start(plan(), QStringLiteral("home"));
        m_job->onFailed(hashOf(1),
                        m_now,
                        QStringLiteral("Permission denied"),
                        QStringLiteral("noAccess"),
                        QStringLiteral("Failed to move torrent. …"));
        QCOMPARE(m_job->state(), MoveJob::State::Paused);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::FirstFailed);
        QCOMPARE(paused.count(), 1);
        QCOMPARE(m_job->entry(hashOf(1))->reason, QStringLiteral("Permission denied"));
        poll();
        QCOMPARE(m_sent.size(), 1); // nothing else was sent
        // T2's "end the move": nothing is with qBittorrent, so it ends at once.
        poll();
        m_job->end();
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
    }

    void aLaterFailureMarksAndGoesOn()
    {
        for (int i = 1; i <= 4; ++i)
            m_library.add(i, i * kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        QCOMPARE(m_sent.size(), 4);
        m_job->onFailed(hashOf(3),
                        m_now,
                        QStringLiteral("Input/output error"),
                        QStringLiteral("diskError"),
                        QString());
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(m_job->failed(), 1);
        // A line from before the send is about an earlier one.
        m_job->onFailed(hashOf(4), m_now.addSecs(-60), QStringLiteral("x"), QString(), QString());
        QCOMPARE(m_job->failed(), 1);
        // No space pauses it (T3).
        QSignalSpy paused(m_job, &MoveJob::pausedItself);
        m_job->onFailed(hashOf(4),
                        m_now,
                        QStringLiteral("No space left on device"),
                        QStringLiteral("diskFull"),
                        QString());
        QCOMPARE(paused.count(), 1);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::NoSpace);
    }

    void pauseLetsTheQueuedFinish()
    {
        for (int i = 1; i <= 8; ++i)
            m_library.add(i, kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        QCOMPARE(m_job->withServer(), 3);
        m_job->pause();
        QCOMPARE(m_job->state(), MoveJob::State::Pausing);
        for (int i = 2; i <= 4; ++i)
            m_library.land(i);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Paused);
        QCOMPARE(m_sent.size(), 4);
        m_job->resume();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(m_sent.size(), 7);
    }

    void endTheMove()
    {
        for (int i = 1; i <= 6; ++i)
            m_library.add(i, kMiB);
        poll();
        QSignalSpy finished(m_job, &MoveJob::finished);
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        m_job->end();
        QCOMPARE(m_job->state(), MoveJob::State::Ending);
        for (int i = 2; i <= 4; ++i)
            m_library.land(i);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
        QCOMPARE(finished.count(), 1);
        const MoveJob::Summary summary = m_job->summary();
        QVERIFY(summary.endedEarly);
        QCOMPARE(summary.moved, 4);
        QCOMPARE(summary.notMoved, 2);
        QCOMPARE(m_sent.size(), 4);
    }

    void nearlyFullPausesBeforeSending()
    {
        for (int i = 1; i <= 3; ++i)
            m_library.add(i, 100 * kMiB * i);
        poll();
        qint64 free = 10LL * 1024 * kMiB;
        m_job->setLowDiskThreshold(2LL * 1024 * kMiB);
        m_job->setRoomProbe([&free](const QString &) { return free; });
        QSignalSpy paused(m_job, &MoveJob::pausedItself);
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        free = 2LL * 1024 * kMiB + 250 * kMiB; // room for the second, not for the third
        poll();
        QCOMPARE(m_sent.size(), 2);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::NearlyFull);
        QCOMPARE(m_job->nearlyFullTorrent(), hashOf(3));
        QCOMPARE(paused.count(), 1);
    }

    // #426: what a torrent shares with one that went before it needs no room again.
    void aSharedFileNeedsItsRoomOnce()
    {
        // t1 is a file of t2, a pack: 100 of its 200 MiB.
        const QString pack = kRoot + QStringLiteral("/t2");
        m_library.add(1, 100 * kMiB, pack);
        m_library.add(2, 200 * kMiB);
        poll();
        MovePlan::Input in;
        in.torrents = m_library.torrents();
        in.root = kRoot;
        in.newPath = kTo;
        const auto file = [](const QString &path) {
            omaseed::core::ContentFile one;
            one.path = path;
            one.size = 100 * kMiB;
            one.progress = 1.0;
            return one;
        };
        in.contents.insert(hashOf(1), {file(QStringLiteral("t1"))});
        in.contents.insert(hashOf(2),
                           {file(QStringLiteral("t2/t1")), file(QStringLiteral("t2/other"))});
        const MovePlan shared = MovePlan::make(in);
        QCOMPARE(shared.item(hashOf(2))->sharedBytes, 100 * kMiB);

        qint64 free = 10LL * 1024 * kMiB;
        m_job->setLowDiskThreshold(2LL * 1024 * kMiB);
        m_job->setRoomProbe([&free](const QString &) { return free; });
        m_job->start(shared, QStringLiteral("home"));
        m_library.land(1, kTo + QStringLiteral("/t2"));
        free = 2LL * 1024 * kMiB + 150 * kMiB; // short of 200, enough for the other 100
        poll();
        QCOMPARE(m_sent.size(), 2);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::None);
    }

    /// Two drives this machine reads, /drive/a and /drive/b, with this much free on each.
    static FreeSpaceProbe twoDrives(const qint64 *a, const qint64 *b)
    {
        FreeSpaceProbe probe([a, b](const QString &path) {
            StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.rootPath = path.startsWith(QLatin1String("/usb")) ? QStringLiteral("/usb")
                               : path.startsWith(QLatin1String("/drive/b"))
                                   ? QStringLiteral("/drive/b")
                                   : QStringLiteral("/drive/a");
            reading.bytesFree = reading.rootPath.endsWith(u'b') ? *b : *a;
            reading.bytesTotal = 1LL << 50;
            return reading;
        });
        probe.setServer(QStringLiteral("/drive/a/default"), *a, PathMap(), false);
        return probe;
    }

    void aRenameNeedsNoRoomBeforeItsSend()
    {
        // #388: 10 GiB cross to b, 200 GiB already there are renamed: b's 50 GiB are enough.
        constexpr qint64 kGiB = 1024 * kMiB;
        qint64 a = 500 * kGiB;
        qint64 b = 50 * kGiB;
        const FreeSpaceProbe probe = twoDrives(&a, &b);
        const QString to = QStringLiteral("/drive/b/new");
        m_library.add(1, 10 * kGiB, QStringLiteral("/drive/a/x"));
        m_library.add(2, 200 * kGiB, QStringLiteral("/drive/b/old"));
        poll();
        m_job->setRoomProbe([&](const QString &path) { return probe.answer(path).bytesFree; });
        MovePlan::Input in;
        in.torrents = m_library.torrents();
        in.hashes = {hashOf(1), hashOf(2)};
        in.newPath = to;
        in.rule = MovePlan::Rule::OneFolder;
        in.probe = &probe;
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QVERIFY(m_job->start(
            plan, QStringLiteral("home"), false, 0, spec(QStringLiteral("2 torrents"))));
        // What it still writes, for the add sheet's room: the one that crosses.
        QCOMPARE(m_job->promisedMoves().size(), 1);
        const QJsonObject saved = m_job->toJson(); // kept through a restart
        QVERIFY(m_job->fromJson(saved));
        b -= 10 * kGiB;
        m_library.land(1, to);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(sentHashes(), QStringList({hashOf(1), hashOf(2)}));
    }

    void roomCountsOnlyWhatGoesToThatDrive()
    {
        // #388: a move back to two drives: what is on its way to a takes nothing from b.
        constexpr qint64 kGiB = 1024 * kMiB;
        qint64 a = 500 * kGiB;
        qint64 b = 50 * kGiB;
        const FreeSpaceProbe probe = twoDrives(&a, &b);
        const QString usb = QStringLiteral("/usb/x");
        m_library.add(1, kGiB, usb);
        m_library.add(2, 30 * kGiB, usb);
        m_library.add(3, 31 * kGiB, usb);
        poll();
        m_job->setRoomProbe([&](const QString &path) { return probe.answer(path).bytesFree; });
        MovePlan::Input in;
        in.torrents = m_library.torrents();
        in.hashes = {hashOf(1), hashOf(2), hashOf(3)};
        in.rule = MovePlan::Rule::EachOwn;
        in.targets = {{hashOf(1), QStringLiteral("/drive/b/1")},
                      {hashOf(2), QStringLiteral("/drive/a/2")},
                      {hashOf(3), QStringLiteral("/drive/b/3")}};
        in.probe = &probe;
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QVERIFY(m_job->start(
            plan, QStringLiteral("home"), false, 0, spec(QStringLiteral("3 torrents"))));
        b -= kGiB;
        m_library.land(1, QStringLiteral("/drive/b/1"));
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(sentHashes(), QStringList({hashOf(1), hashOf(2), hashOf(3)}));
    }

    void whatIsAlreadyCopiedIsNotCountedTwice()
    {
        // #388: half of the one moving is written, so the free space has it already.
        constexpr qint64 kGiB = 1024 * kMiB;
        qint64 free = 50 * kGiB;
        qint64 copied = -1;
        m_library.add(1, kGiB);
        m_library.add(2, 20 * kGiB);
        m_library.add(3, 25 * kGiB);
        poll();
        m_job->setAhead(1);
        m_job->setRoomProbe([&free](const QString &) { return free; });
        m_job->setGrowthProbe([&copied](const QString &, const QString &) { return copied; });
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        free -= kGiB;
        m_library.land(1);
        poll();
        m_library.moving(2);
        copied = 0;
        poll();
        copied = 10 * kGiB;
        free -= copied;
        m_job->setAhead(2);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(m_sent.size(), 3);
    }

    void stuckAfterFourTimesTheExpectedTime()
    {
        m_library.add(1, 10 * kMiB);
        m_library.add(2, 600 * kMiB);
        m_library.add(3, 700 * kMiB);
        poll();
        QSignalSpy paused(m_job, &MoveJob::pausedItself);
        m_job->start(plan(), QStringLiteral("home"));
        wait(1);
        m_library.land(1); // 10 MiB in 1 s
        poll();
        m_library.moving(2);
        m_library.moving(3);
        poll();
        QCOMPARE(m_job->current(), hashOf(2));
        // Nothing lands; never stuck before 10 min whatever the speed says.
        wait(9 * 60);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        wait(2 * 60);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Paused);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::Stuck);
        QCOMPARE(paused.count(), 1);
        m_job->keepWaiting();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        wait(60);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Running);
    }

    // C25 K22: Transmission has no moving state and holds its answers while it moves; the
    // engine's word that it is moving one makes it the one moving now, so it isn't sent again
    // as quiet, and M14's clock runs on it. One at a time.
    void theEnginesWordMakesOneMoving()
    {
        m_library.add(1, 10 * kMiB);
        m_library.add(2, 600 * kMiB);
        m_library.add(3, 700 * kMiB);
        poll();
        QString busy;
        m_job->setMovingHint([&busy](const QString &hash) { return hash == busy; });
        m_job->setAhead(1);
        QSignalSpy paused(m_job, &MoveJob::pausedItself);
        m_job->start(plan(), QStringLiteral("home"));
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
        busy = hashOf(1);
        wait(1);
        busy.clear();
        m_library.land(1);
        poll();
        QCOMPARE(sentHashes(), QStringList({hashOf(1), hashOf(2)}));
        busy = hashOf(2);
        // Polls that change nothing (the engine's held turns): moving, never quiet.
        for (int i = 0; i < 5; ++i) {
            wait(30);
            m_job->onSynced(false);
        }
        QCOMPARE(m_job->current(), hashOf(2));
        QCOMPARE(sentHashes().size(), 2);
        QCOMPARE(m_job->entry(hashOf(2))->sends, 1);
        // And stuck after M14's time, like any move.
        wait(10 * 60);
        m_job->onSynced(false);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::Stuck);
        QCOMPARE(paused.count(), 1);
    }

    // Board 47 §4: the system's words and the cause in an engine's text about a failed move.
    void anEnginesMoveTextGivesItsCause()
    {
        QCOMPARE(MoveFeed::causeOf(QStringLiteral(
                     "Couldn't move '/srv/a: b/x' to '/tmp/locked/x': Permission denied (13)")),
                 qMakePair(QStringLiteral("noAccess"), QStringLiteral("Permission denied")));
        QCOMPARE(MoveFeed::causeOf(QStringLiteral(
                     "Couldn't move '/a/x' to '/b/x': No space left on device (28)")),
                 qMakePair(QStringLiteral("diskFull"), QStringLiteral("No space left on device")));
        QCOMPARE(MoveFeed::causeOf(
                     QStringLiteral("Failed to move download folder: Read-only file system")),
                 qMakePair(QStringLiteral("readOnly"), QStringLiteral("Read-only file system")));
        QCOMPARE(MoveFeed::causeOf(QStringLiteral("Impossible de déplacer")).first,
                 QStringLiteral("other"));
    }

    void aGrowingFileIsProgress()
    {
        m_library.add(1, kMiB);
        m_library.add(2, 900 * kMiB);
        poll();
        qint64 grown = 0;
        m_job->setGrowthProbe([&grown](const QString &, const QString &) { return grown; });
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        m_library.moving(2);
        poll();
        for (int minute = 0; minute < 30; ++minute) {
            wait(60);
            grown += 10 * kMiB;
            poll();
        }
        QCOMPARE(m_job->state(), MoveJob::State::Running);
    }

    void aRestartOfTheServerSendsAgain()
    {
        for (int i = 1; i <= 2; ++i)
            m_library.add(i, kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        QCOMPARE(m_sent.size(), 2);
        // qBittorrent restarted: its queue is gone, the torrent reads stalled at the old place.
        wait(30);
        poll(true);
        QCOMPARE(m_sent.size(), 3);
        QCOMPARE(m_sent.at(2).first, QStringList({hashOf(2)}));
    }

    void aQuietSendIsSentAgainAfterTwoPolls()
    {
        m_library.add(1, kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        wait(2);
        poll();
        QCOMPARE(m_sent.size(), 1); // too soon to tell
        wait(20);
        poll();
        QCOMPARE(m_sent.size(), 1); // one quiet poll: the log may still say why
        wait(2);
        poll();
        QCOMPARE(m_sent.size(), 2);
    }

    void anUnansweredSendAfterAFailureGoesOn()
    {
        // #388: the first torrent's files are gone, so it fails before any
        // send. The next one's send with no answer fails nothing: the polls tell.
        for (int i = 1; i <= 3; ++i)
            m_library.add(i, i * kMiB);
        poll();
        m_job->setSourceProbe([](const QString &hash, const QString &) {
            return hash == hashOf(1) ? QStringLiteral("its files are gone") : QString();
        });
        QSignalSpy paused(m_job, &MoveJob::pausedItself);
        m_job->start(plan(), QStringLiteral("home"));
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Failed);
        QCOMPARE(sentHashes(), QStringList({hashOf(2)}));
        m_job->onSendResult({hashOf(2)}, ApiError(ApiError::Kind::Timeout, QStringLiteral("t")));
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(paused.count(), 0);
        QVERIFY(m_job->entry(hashOf(2))->unsure);
        // It was taken: the job goes on with the rest.
        m_library.land(2);
        poll();
        QCOMPARE(sentHashes(), QStringList({hashOf(2), hashOf(3)}));
    }

    void aSharerFollowsTheFilesThisMoveTook()
    {
        // #402 (C55 SF2, amended): stopped, pointed at them, rechecked, and moved.
        pairMoved();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Pointing);
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
        QCOMPARE(m_stopped, QList<QStringList>({{hashOf(2)}}));
        QCOMPARE(m_pointed.size(), 1);
        QCOMPARE(m_pointed.constFirst(), qMakePair(QStringList({hashOf(2)}), kTo));

        // There, and still in error for a moment after its recheck was taken (qBittorrent 5.3.1,
        // research/402-shared-pair): not read as a short copy.
        m_library.rows[hashOf(2)].savePath = kTo;
        m_library.rows[hashOf(2)].progress = 0;
        wait(1);
        poll();
        QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(2)}}));
        m_job->onRecheckResult({hashOf(2)}, ApiError());
        wait(1);
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        QCOMPARE(m_job->summary().copies, 0);
        QCOMPARE(m_job->bytesTotal(), 2 * kMiB);
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Moved);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(2)}})); // it ran before the move
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        const MoveJob::Summary summary = m_job->summary();
        QCOMPARE(summary.moved, 2);
        QCOMPARE(summary.failed, 0);
        QCOMPARE(summary.copies, 0);
        QVERIFY(m_checked.isEmpty()); // no source copy to delete
        QCOMPARE(m_job->movedFrom().value(hashOf(2)), kRoot);
    }

    void twoThatShareAFileAreNotSentTogether()
    {
        // #415: once the first has landed the job sends three at a time. t2 and t3 are the same
        // files, so the second of them waits for the first, and follows its files (#402).
        for (const auto &[i, size] : {std::pair{1, 1}, {2, 2}, {3, 2}, {4, 3}})
            m_library.add(i, size * kMiB);
        m_library.rows[hashOf(3)].name = m_library.rows.value(hashOf(2)).name;
        poll();
        const auto taken = [this](const QString &hash) {
            const QString other = hash == hashOf(2) ? hashOf(3) : hashOf(2);
            return (hash == hashOf(2) || hash == hashOf(3)) &&
                           m_library.rows.value(other).savePath == kTo
                       ? other
                       : QString();
        };
        m_job->setSourceProbe([taken](const QString &hash, const QString &) {
            return taken(hash).isEmpty() ? QString() : QStringLiteral("its files are gone");
        });
        m_job->setSharersProbe(
            [taken](const QString &hash, const QString &) { return QStringList{taken(hash)}; });
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
        m_library.land(1);
        poll();
        QCOMPARE(sentHashes(), QStringList({hashOf(1), hashOf(2), hashOf(4)}));
        // Moving, it reads at its new folder or its old one: it is still on its way.
        m_library.rows[hashOf(2)].savePath = kTo;
        m_library.moving(2);
        poll();
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Waiting);
        m_library.land(2);
        poll();
        QCOMPARE(sentHashes(), QStringList({hashOf(1), hashOf(2), hashOf(4)}));
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Pointing);
        QCOMPARE(m_pointed.size(), 1);
        QCOMPARE(m_pointed.constFirst(), qMakePair(QStringList({hashOf(3)}), kTo));
    }

    void whereTheFilesAreIsSaidAheadOfTheSavePath()
    {
        // #402: who uses a file counts a torrent where its files are, or are about to be.
        using Places = QHash<QString, QStringList>;
        m_library.add(1, kMiB);
        m_library.add(2, kMiB);
        poll();
        probePair(1);
        QVERIFY(m_job->filesAlsoAt().isEmpty());
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        QCOMPARE(m_job->filesAlsoAt(), (Places{{hashOf(1), {kTo, kRoot}}, {hashOf(2), {kTo}}}));
        // The first lands while the job is paused: nobody has looked for the second's files yet.
        m_job->pause();
        m_library.land(1);
        m_library.state(2, QStringLiteral("error"));
        poll();
        QVERIFY(!m_job->entry(hashOf(2))->rejoins);
        QCOMPARE(m_job->filesAlsoAt(), (Places{{hashOf(2), {kTo}}}));
        m_job->resume();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Pointing);
        QCOMPARE(m_job->filesAlsoAt(), (Places{{hashOf(2), {kTo}}}));
        rejoined();
        QCOMPARE(m_job->filesAlsoAt(), (Places{{hashOf(2), {kTo}}}));
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QVERIFY(m_job->filesAlsoAt().isEmpty());
    }

    void aSharerThatChecksShortStaysThere()
    {
        // #402: pointed back, qBittorrent would take the files from the one that has them.
        pairMoved();
        m_library.rows[hashOf(2)].savePath = kTo;
        poll();
        m_job->onRecheckResult({hashOf(2)}, ApiError());
        checkingPoll(2, 0.9);
        wait(1);
        m_library.state(2, QStringLiteral("stoppedDL"));
        poll();
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Failed);
        QCOMPARE(m_job->entry(hashOf(2))->reason,
                 QStringLiteral("its copy in %1 checked 90 %").arg(kTo));
        QCOMPARE(m_pointed.size(), 1);
        QVERIFY(m_started.isEmpty());
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_job->summary().failed, 1);
        QCOMPARE(m_job->summary().copiesShort, 0);
    }

    void aSharerStoppedWhileItWaitsStaysStopped_data()
    {
        QTest::addColumn<QString>("state");
        QTest::newRow("its state says so") << QStringLiteral("stoppedUP");
        QTest::newRow("in error, the server says so") << QStringLiteral("error");
    }
    void aSharerStoppedWhileItWaitsStaysStopped()
    {
        // It ran when the move began. A person stops it while it waits behind a copy's check.
        QFETCH(const QString, state);
        m_library.add(1, kMiB);
        m_library.add(2, 3 * kMiB);
        m_library.add(3, 2 * kMiB);
        poll();
        probePair(1);
        QVERIFY(m_job->startJson(copyPlan({3}, {1, 2}), QStringLiteral("home")));
        pointCopy(3);
        m_library.land(1);
        poll();
        QVERIFY(m_job->entry(hashOf(2))->rejoins);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Waiting);
        m_library.state(2, state);
        m_byPerson << hashOf(2);
        checkingPoll(3, 0.9);
        m_started.clear();
        stoppedPoll(3);
        m_started.removeAll(QStringList({hashOf(3)}));
        rejoined();
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Moved);
        QVERIFY(m_started.isEmpty());
    }

    void anIncompletePairLands_data()
    {
        QTest::addColumn<double>("read");
        QTest::addColumn<bool>("lands");
        QTest::newRow("as much as it had") << 0.4 << true;
        QTest::newRow("a piece half downloaded lost") << 0.395 << true;
        QTest::newRow("half of it") << 0.2 << false;
        QTest::newRow("nothing") << 0.0 << false;
    }
    void anIncompletePairLands()
    {
        // 40 % each: 40 % in the new folder is whole. In error it reads 0 % meanwhile
        // (qBittorrent 5.3.1, research/415-point-in-error), so what it had is from before.
        QFETCH(const double, read);
        QFETCH(const bool, lands);
        for (int i : {1, 2}) {
            m_library.add(i, 1000 * kMiB);
            m_library.state(i, QStringLiteral("stalledDL"));
            m_library.rows[hashOf(i)].progress = 0.4;
            m_library.rows[hashOf(i)].completionOn = -1;
        }
        poll();
        probePair(1);
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        m_library.land(1);
        m_library.state(2, QStringLiteral("error"));
        m_library.rows[hashOf(2)].progress = 0;
        poll();
        rejoined();
        for (double at : {0.6, 0.99})
            checkingPoll(2, at);
        wait(1);
        m_library.state(2, QStringLiteral("stoppedDL"));
        m_library.rows[hashOf(2)].progress = read;
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step,
                 lands ? MoveJob::Step::Moved : MoveJob::Step::Failed);
        QCOMPARE(m_started, lands ? QList<QStringList>({{hashOf(2)}}) : QList<QStringList>());
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void endingTakesTheSecondOfAPairAlong_data()
    {
        QTest::addColumn<QString>("when");
        QTest::newRow("the first with the server") << QStringLiteral("sent");
        QTest::newRow("paused, the first landed") << QStringLiteral("paused");
        QTest::newRow("the first stuck, landing after the end") << QStringLiteral("stuck");
    }
    void endingTakesTheSecondOfAPairAlong()
    {
        // The first lands with the files after "End the move": the second goes to them, and the
        // move is over then. The third, which shares nothing, isn't sent.
        QFETCH(const QString, when);
        QSignalSpy finished(m_job, &MoveJob::finished);
        for (int i : {1, 2, 3})
            m_library.add(i, kMiB);
        poll();
        probePair(1);
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        const bool stuck = when == u"stuck";
        const auto land = [this]() {
            m_library.land(1);
            m_library.state(2, QStringLiteral("error"));
            poll();
        };
        if (stuck) {
            m_job->pause(MoveJob::PauseReason::Stuck);
        } else if (when == u"paused") {
            m_job->pause();
            land();
            QCOMPARE(m_job->state(), MoveJob::State::Paused);
        }
        m_job->end();
        QCOMPARE(m_job->state(), stuck ? MoveJob::State::Ended : MoveJob::State::Ending);
        if (when != u"paused")
            land();
        rejoined();
        QCOMPARE(m_job->state(), stuck ? MoveJob::State::Ended : MoveJob::State::Ending);
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Moved);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(2)}}));
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Waiting);
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
    }

    void aSharerInErrorFailsWhereItCannotBeChecked_data()
    {
        QTest::addColumn<bool>("later");
        QTest::newRow("as the first lands") << false;
        QTest::newRow("while it waits its turn") << true;
    }
    void aSharerInErrorFailsWhereItCannotBeChecked()
    {
        // Deluge never ends such a check (research/294-locate (5)): failed as C55 SF2 says,
        // left as it was. One that isn't in error goes as anywhere.
        QFETCH(const bool, later);
        m_job->setChecksInError(false);
        if (!later) {
            pairMoved();
        } else {
            m_library.add(1, kMiB);
            m_library.add(2, 3 * kMiB);
            m_library.add(3, 2 * kMiB);
            poll();
            probePair(1);
            QVERIFY(m_job->startJson(copyPlan({3}, {1, 2}), QStringLiteral("home")));
            pointCopy(3);
            m_library.land(1);
            poll();
            QVERIFY(m_job->entry(hashOf(2))->rejoins);
            m_library.state(2, QStringLiteral("error"));
            checkingPoll(3, 0.9);
            stoppedPoll(3);
        }
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Failed);
        QCOMPARE(m_job->entry(hashOf(2))->causeKey, QStringLiteral("filesGone"));
        QCOMPARE(m_job->entry(hashOf(2))->reason, QStringLiteral("its files are gone"));
        QVERIFY(!m_stopped.contains(QStringList({hashOf(2)})));
        QCOMPARE(m_pointed.size(), later ? 1 : 0);
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void aJournalFromBeforeLeavesNoSharerStopped()
    {
        // v0.30.2 wrote no word of a waiting one's running, and its pair took the files while
        // omaseed was closed: in error by now, so the server is asked.
        m_library.add(1, kMiB);
        m_library.add(2, kMiB);
        poll();
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        QJsonObject json = m_job->toJson();
        QJsonArray entries = json.value(QStringLiteral("entries")).toArray();
        QJsonObject second = entries.at(1).toObject();
        QCOMPARE(second.value(QStringLiteral("hash")).toString(), hashOf(2));
        for (const char *key : {"wasRunning", "had"})
            second.remove(QLatin1String(key));
        entries.replace(1, second);
        json.insert(QStringLiteral("entries"), entries);
        newJob();
        probePair(1);
        QVERIFY(m_job->fromJson(json));
        m_library.land(1);
        m_library.state(2, QStringLiteral("error"));
        m_library.rows[hashOf(2)].progress = 0;
        poll(true);
        rejoined();
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Moved);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(2)}}));
    }

    void aSharersRunningIsAskedAgainWithNoAnswer()
    {
        m_answers = false;
        pairMoved();
        QCOMPARE(m_asked, QStringList({hashOf(2)}));
        QVERIFY(m_pointed.isEmpty());
        QVERIFY(m_stopped.isEmpty()); // stopped, it could no longer be told
        m_job->onRanResult(
            hashOf(2), std::nullopt, ApiError(ApiError::Kind::Timeout, QStringLiteral("t")));
        poll();
        QCOMPARE(m_asked.size(), 1);
        wait(11);
        poll();
        QCOMPARE(m_asked.size(), 2);
        // Paused meanwhile, it isn't pointed on the answer; it is asked again on its turn.
        m_job->pause();
        m_job->onRanResult(hashOf(2), true);
        QVERIFY(m_pointed.isEmpty());
        m_job->resume();
        QCOMPARE(m_asked.size(), 3);
        m_job->onRanResult(hashOf(2), false);
        rejoined();
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QVERIFY(m_started.isEmpty());

        // Never answered, or an engine that can't tell: as it was when the move began.
        for (bool answered : {false, true}) {
            cleanup();
            init();
            m_answers = false;
            pairMoved();
            if (answered)
                m_job->onRanResult(hashOf(2), std::nullopt);
            for (int i = 0; i < 3 && m_pointed.isEmpty(); ++i) {
                wait(11);
                poll();
            }
            QCOMPARE(m_asked.size(), answered ? 1 : 3);
            rejoined();
            checkingPoll(2, 0.9);
            stoppedPoll(2);
            QCOMPARE(m_started, QList<QStringList>({{hashOf(2)}}));
        }
    }

    // C88 PE1: it was in error, so it wrote nothing where it was; a start would clear that.
    void aSharerInErrorNeverPointedStaysStopped_data()
    {
        QTest::addColumn<QString>("why");
        QTest::newRow("refused") << QStringLiteral("refused");
        QTest::newRow("not taken") << QStringLiteral("notTaken");
        QTest::newRow("taken elsewhere") << QStringLiteral("elsewhere");
    }
    void aSharerInErrorNeverPointedStaysStopped()
    {
        QFETCH(const QString, why);
        pairMoved();
        QCOMPARE(m_pointed.size(), 1);
        if (why == QLatin1String("refused"))
            m_job->onPointResult({hashOf(2)},
                                 ApiError(ApiError::Kind::Conflict, QStringLiteral("refused")));
        else if (why == QLatin1String("elsewhere"))
            m_library.rows[hashOf(2)].savePath = QStringLiteral("/srv/other");
        for (int i = 0; i < 20 && m_job->state() == MoveJob::State::Running; ++i) {
            wait(11);
            poll();
        }
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_job->entry(hashOf(2))->step,
                 why == QLatin1String("elsewhere") ? MoveJob::Step::Elsewhere
                                                   : MoveJob::Step::Failed);
        QCOMPARE(m_started, QList<QStringList>());
        QCOMPARE(m_left, QStringList{hashOf(2) + QStringLiteral(" -1")});
    }

    // C88 PE1, SW3: a person stopped it and rechecked it. The server lists it as running for as
    // long as it checks.
    void aSharerStoppedThenRecheckedStaysStopped()
    {
        m_library.add(1, kMiB);
        m_library.add(2, kMiB);
        poll();
        probePair(1);
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        m_library.state(2, QStringLiteral("stoppedUP"));
        poll();
        m_library.state(2, QStringLiteral("checkingUP"));
        m_library.land(1);
        poll();
        rejoined();
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Moved);
        QCOMPARE(m_started, QList<QStringList>());
    }

    // C88 RU 3: a check that left early is asked again, whoever cut it; read whole, it runs.
    void aCopyWhoseCheckWasCutRunsOnceReadWhole()
    {
        m_library.add(1, 100 * 1024LL * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        m_library.land(1);
        m_library.state(1, QStringLiteral("stoppedUP"));
        poll();
        QCOMPARE(m_job->stoppedToRun(), QStringList{hashOf(1)});
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.01);
        checkingPoll(1, 0.02);
        stoppedPoll(1);
        QCOMPARE(m_rechecked.size(), 2);
        QVERIFY(m_started.isEmpty());
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.5);
        checkingPoll(1, 0.98);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
        QVERIFY(m_left.isEmpty());
    }

    // C88 RU 1: checking when it was first seen, nothing says that it ran: it stays stopped, said.
    void aCopyFirstSeenCheckingStaysStopped()
    {
        m_library.add(1, kMiB);
        m_library.state(1, QStringLiteral("checkingUP"));
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QVERIFY(!m_job->entry(hashOf(1))->wasRunning);
        pointCopy(1);
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        QVERIFY(m_started.isEmpty());
        QCOMPARE(m_left, QStringList{hashOf(1) + QStringLiteral(" 100")});
    }

    // A person starts it during that check, stopped by omaseed or not known to have run.
    void aCopyStartedDuringItsCheckRuns_data()
    {
        QTest::addColumn<QString>("was");
        QTest::newRow("stopped by a person before") << QStringLiteral("stoppedUP");
        QTest::newRow("in error") << QStringLiteral("error");
        QTest::newRow("first seen checking") << QStringLiteral("checkingUP");
    }
    void aCopyStartedDuringItsCheckRuns()
    {
        QFETCH(const QString, was);
        m_library.add(1, kMiB);
        m_library.state(1, was);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QVERIFY(m_job->stoppedToRun().isEmpty());
        pointCopy(1);
        checkingPoll(1, 0.5);
        m_job->noteStarted({hashOf(1), hashOf(2)});
        QCOMPARE(m_job->stoppedToRun(), QStringList{hashOf(1)});
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
        QVERIFY(m_left.isEmpty());
        // Over, its start isn't the job's any more.
        m_job->noteStopped({hashOf(1)});
        m_job->noteStarted({hashOf(1)});
        QVERIFY(m_job->stoppedToRun().isEmpty());
    }

    // Its re-point was lost and the move ended: it was started again, so a pause may stop it.
    void anEndedMoveHoldsNoStart()
    {
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QCOMPARE(m_pointed.size(), 1);
        m_job->pause();
        m_library.state(1, QStringLiteral("stoppedUP"));
        for (int i = 0; i < 10 && m_job->entry(hashOf(1))->step != MoveJob::Step::Waiting; ++i) {
            wait(11);
            poll();
        }
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Waiting);
        QCOMPARE(m_job->stoppedToRun(), QStringList{hashOf(1)});
        m_job->end();
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
        QVERIFY(m_job->stoppedToRun().isEmpty());
        // Pointed elsewhere later, it isn't started a second time.
        m_library.rows[hashOf(1)].savePath = QStringLiteral("/srv/other");
        poll();
        QCOMPARE(m_started.size(), 1);
    }

    // A pause stopped it, not a person: it runs again once the pause is over (CheckedStart).
    void aHeldCopyRunsAgain()
    {
        m_library.add(1, kMiB);
        m_library.state(1, QStringLiteral("stoppedUP"));
        poll();
        m_job->setHeldProbe([](const QString &) { return true; });
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QVERIFY(m_job->entry(hashOf(1))->wasRunning);
        // Stopped by a person since, it doesn't.
        QCOMPARE(m_job->noteStopped({hashOf(1), hashOf(2)}), QStringList{hashOf(1)});
        QVERIFY(m_job->stoppedToRun().isEmpty());
    }

    void filesTakenByNoneOfThisMoveFail_data()
    {
        QTest::addColumn<int>("takenBy");
        QTest::newRow("nowhere at the target") << 0;
        QTest::newRow("there by a torrent outside the move") << 9;
    }
    void filesTakenByNoneOfThisMoveFail()
    {
        // C55 SF2 as ruled.
        QFETCH(const int, takenBy);
        pairMoved(takenBy);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Failed);
        QCOMPARE(m_job->entry(hashOf(2))->causeKey, QStringLiteral("filesGone"));
        QVERIFY(m_pointed.isEmpty());
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void aSharerIsCheckedAgainAfterARestart()
    {
        QTemporaryDir tmp;
        const QString file = tmp.filePath(QStringLiteral("home.json"));
        m_job->setFilePath(file);
        pairMoved();
        m_library.rows[hashOf(2)].savePath = kTo;
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        m_job->saveNow();
        m_rechecked.clear();
        newJob();
        m_job->setFilePath(file);
        QVERIFY(m_job->restore());
        poll(true);
        QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(2)}}));
        m_job->onRecheckResult({hashOf(2)}, ApiError());
        checkingPoll(2, 0.9);
        stoppedPoll(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Moved);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(2)}}));
        QVERIFY(m_checked.isEmpty());
    }

    void aRefusedSendPauses()
    {
        for (int i = 1; i <= 3; ++i)
            m_library.add(i, i * kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        m_job->onSendResult(
            {hashOf(1)},
            ApiError::fromHttpStatus(409, QStringLiteral("POST torrents/setLocation: Conflict")));
        QCOMPARE(m_job->state(), MoveJob::State::Paused);
        QCOMPARE(m_job->pauseReason(), MoveJob::PauseReason::FirstFailed);
        QCOMPARE(m_job->entry(hashOf(1))->causeKey, QStringLiteral("cantCreate"));
        // No answer at all is not a failure: the polls tell.
        m_job->resume();
        m_job->onSendResult({hashOf(2)}, ApiError(ApiError::Kind::Timeout, QStringLiteral("t")));
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Queued);
        QVERIFY(m_job->entry(hashOf(2))->unsure);
    }

    void removedAndElsewhere()
    {
        for (int i = 1; i <= 4; ++i)
            m_library.add(i, i * kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        m_library.rows.remove(hashOf(2));
        m_library.land(4, QStringLiteral("/srv/category-folder"));
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Removed);
        QCOMPARE(m_job->entry(hashOf(4))->step, MoveJob::Step::Elsewhere);
    }

    void serverAwaySendsNothing()
    {
        for (int i = 1; i <= 3; ++i)
            m_library.add(i, kMiB);
        poll();
        m_job->setConnected(false);
        m_job->start(plan(), QStringLiteral("home"));
        QCOMPARE(m_sent.size(), 0);
        m_job->setConnected(true);
        QCOMPARE(m_sent.size(), 1);
    }

    void aDamagedJobFileIsKept()
    {
        // #394: the moves that waited are only there; the next job wrote over them.
        QTemporaryDir tmp;
        const QString file = tmp.filePath(QStringLiteral("home.json"));
        const QByteArray damaged = R"({"state": "running", "queued": [{},})";
        {
            QFile out(file);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(damaged);
        }
        m_job->setFilePath(file);
        QVERIFY(!m_job->restore());
        const QStringList kept =
            QDir(tmp.path()).entryList({QStringLiteral("home.json.unreadable-*")});
        QCOMPARE(kept.size(), 1);
        QFile in(tmp.filePath(kept.constFirst()));
        QVERIFY(in.open(QIODevice::ReadOnly));
        QCOMPARE(in.readAll(), damaged);
    }

    void savedAndTakenUpAgain()
    {
        QTemporaryDir tmp;
        const QString file = tmp.filePath(QStringLiteral("moves/home.json"));
        for (int i = 1; i <= 6; ++i)
            m_library.add(i, kMiB);
        poll();
        m_job->setFilePath(file);
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        m_job->saveNow();
        QVERIFY(QFile::exists(file));

        // omaseed closes for 9 min; qBittorrent goes on with the three it had.
        wait(9 * 60);
        for (int i = 2; i <= 4; ++i)
            m_library.land(i);
        m_sent.clear();
        newJob();
        m_job->setFilePath(file);
        QVERIFY(m_job->restore());
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(m_job->root(), kRoot);
        poll();
        QCOMPARE(m_job->landedWhileAway(), 3);
        QCOMPARE(m_job->secondsAway(), 9 * 60);
        QCOMPARE(m_job->moved(), 4);
        QCOMPARE(sentHashes(), QStringList({hashOf(5), hashOf(6)}));
    }

    void pauseAndQuitRunsAgainAtTheNextStart()
    {
        QTemporaryDir tmp;
        const QString file = tmp.filePath(QStringLiteral("home.json"));
        for (int i = 1; i <= 3; ++i)
            m_library.add(i, kMiB);
        poll();
        m_job->setFilePath(file);
        m_job->start(plan(), QStringLiteral("home"));
        m_job->pause(MoveJob::PauseReason::Quit);
        m_job->saveNow();
        newJob();
        m_job->setFilePath(file);
        QVERIFY(m_job->restore());
        QCOMPARE(m_job->state(), MoveJob::State::Running);
    }

    void aSecondMoveWaitsItsTurn()
    {
        m_library.add(1, kMiB);
        m_library.add(2, kMiB, QStringLiteral("/srv/media/films"));
        poll();
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        MovePlan::Input in;
        in.torrents = m_library.torrents();
        in.root = QStringLiteral("/srv/media/films");
        in.newPath = QStringLiteral("/mnt/fast/films");
        QVERIFY(!m_job->start(MovePlan::make(in), QStringLiteral("home")));
        QCOMPARE(m_job->queuedRoots(), QStringList({QStringLiteral("/srv/media/films")}));
        m_library.land(1);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        m_job->closeSummary();
        QCOMPARE(m_job->root(), QStringLiteral("/srv/media/films"));
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(m_sent.last().second, QStringLiteral("/mnt/fast/films"));
    }

    // ---- C16 (#103): every move is a job -------------------------------------------------

    void aSelectionShowsOnlyAfterTheDelay()
    {
        m_library.add(1, kMiB);
        m_library.add(2, kMiB, QStringLiteral("/srv/media/films"));
        poll();
        m_job->setShowDelay(std::chrono::milliseconds(50));
        // L6: one that lands sooner never shows.
        QVERIFY(m_job->start(selection({hashOf(1)}, kTo),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("t1"))));
        QVERIFY(m_job->isQuiet());
        QCOMPARE(m_job->kind(), QStringLiteral("selection"));
        QCOMPARE(m_job->title(), QStringLiteral("t1"));
        QVERIFY(!m_job->wasShown());
        m_library.land(1);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QTest::qWait(100);
        QVERIFY(!m_job->wasShown());
        QCOMPARE(m_job->summary().title, QStringLiteral("t1"));
        m_job->closeSummary();

        // One that is still moving after it does.
        QVERIFY(m_job->start(selection({hashOf(2)}, QStringLiteral("/mnt/fast/films")),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("t2"))));
        QVERIFY(!m_job->wasShown());
        QTRY_VERIFY(m_job->wasShown());

        // A folder's move shows at once (C15).
        m_library.land(2, QStringLiteral("/mnt/fast/films"));
        poll();
        m_job->closeSummary();
        m_library.add(3, kMiB);
        poll();
        QVERIFY(m_job->start(plan(QStringLiteral("/mnt/other/games")), QStringLiteral("home")));
        QCOMPARE(m_job->kind(), QStringLiteral("folder"));
        QVERIFY(m_job->wasShown());
    }

    void aQuietJobThatPausesItselfShows()
    {
        m_library.add(1, kMiB);
        m_library.add(2, 2 * kMiB);
        poll();
        QVERIFY(m_job->start(selection({hashOf(1), hashOf(2)}, kTo),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("2 torrents"))));
        QVERIFY(!m_job->wasShown());
        m_job->onFailed(hashOf(1), m_now, QStringLiteral("Permission denied"), "noAccess", "line");
        QCOMPARE(m_job->state(), MoveJob::State::Paused);
        QVERIFY(m_job->wasShown());
    }

    void liveBytesForOneBigTorrent()
    {
        // L10: what is already at the target is progress, speed and time left.
        m_library.add(1, 1000 * kMiB);
        poll();
        qint64 there = -1;
        m_job->setGrowthProbe([&there](const QString &, const QString &) { return there; });
        QVERIFY(m_job->start(selection({hashOf(1)}, kTo),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("t1"))));
        m_library.moving(1);
        poll();
        QCOMPARE(m_job->current(), hashOf(1));
        QCOMPARE(m_job->liveBytes(hashOf(1)), -1); // this machine can't tell
        QCOMPARE(m_job->bytesMoved(), 0);

        there = 100 * kMiB;
        m_job->sampleLive();
        QCOMPARE(m_job->liveBytes(hashOf(1)), 100 * kMiB);
        QCOMPARE(m_job->bytesMoved(), 100 * kMiB);
        QCOMPARE(m_job->percent(), 10);
        wait(10);
        there = 300 * kMiB;
        QSignalSpy changed(m_job, &MoveJob::changed);
        m_job->sampleLive();
        QVERIFY(changed.count() > 0);
        QCOMPARE(m_job->percent(), 30);
        QCOMPARE(m_job->speed(), 20 * kMiB);
        QCOMPARE(m_job->secondsLeft(), 35);

        // Landed: the bytes are the torrent's, not the probe's.
        there = 2000 * kMiB;
        m_library.land(1);
        poll();
        QCOMPARE(m_job->liveBytes(hashOf(1)), -1);
        QCOMPARE(m_job->bytesMoved(), 1000 * kMiB);
    }

    void aFirstReadingOfTheWholeSizeMeasuresNothing()
    {
        // #162 (a): qBittorrent makes the file at its target at full length before it
        // copies; a first reading already at the torrent's size is no progress, so the band
        // has no bytes for it (board 43 B2) until it lands, whatever later readings say.
        m_library.add(1, 1000 * kMiB);
        m_library.add(2, 2000 * kMiB);
        poll();
        QHash<QString, qint64> there;
        m_job->setGrowthProbe(
            [&there](const QString &hash, const QString &) { return there.value(hash, -1); });
        QVERIFY(m_job->start(selection({hashOf(1), hashOf(2)}, kTo),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("2 torrents"))));
        m_library.moving(1);
        poll();
        QCOMPARE(m_job->current(), hashOf(1));

        there.insert(hashOf(1), 1000 * kMiB);
        m_job->sampleLive();
        QCOMPARE(m_job->liveBytes(hashOf(1)), -1);
        QCOMPARE(m_job->bytesMoved(), 0);
        QCOMPARE(m_job->percent(), 0);
        QCOMPARE(m_job->speed(), 0);
        wait(10);
        m_job->sampleLive();
        QCOMPARE(m_job->liveBytes(hashOf(1)), -1);
        QCOMPARE(m_job->bytesMoved(), 0);

        // The next one measures again: its first reading is part of it.
        m_library.land(1);
        poll();
        m_library.moving(2);
        poll();
        QCOMPARE(m_job->current(), hashOf(2));
        QCOMPARE(m_job->bytesMoved(), 1000 * kMiB);
        there.insert(hashOf(2), 500 * kMiB);
        m_job->sampleLive();
        QCOMPARE(m_job->liveBytes(hashOf(2)), 500 * kMiB);
        QCOMPARE(m_job->bytesMoved(), 1500 * kMiB);
    }

    void itKeepsWhereEachWasForMoveBack()
    {
        m_library.add(1, kMiB, kRoot);
        m_library.add(2, 2 * kMiB, kRoot + "/handheld");
        m_library.rows[hashOf(2)].autoTmm = true;
        poll();
        QVERIFY(m_job->start(selection({hashOf(1), hashOf(2)}, QStringLiteral("/mnt/fast/all")),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("2 torrents"))));
        m_library.land(1, QStringLiteral("/mnt/fast/all"));
        poll();
        m_library.land(2, QStringLiteral("/mnt/fast/all"));
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_job->movedFrom().value(hashOf(2)), kRoot + "/handheld");
        QCOMPARE(m_job->movedTo().value(hashOf(1)), QStringLiteral("/mnt/fast/all"));
        QCOMPARE(m_job->hadAutoTmm(), QStringList({hashOf(2)}));
        // Kept in the file too, with the history record made for it (MoveController's key
        // for it: never its start and title, which two moves can share).
        m_job->setRecordId(QStringLiteral("rec-1"));
        MoveJob again;
        QVERIFY(again.fromJson(m_job->toJson()));
        QCOMPARE(again.recordId(), QStringLiteral("rec-1"));
        QCOMPARE(again.hadAutoTmm(), QStringList({hashOf(2)}));
        QCOMPARE(again.title(), QStringLiteral("2 torrents"));
        QVERIFY(!again.wasShown()); // it ended unseen
    }

    void aQueuedMoveIsCheckedAgainWhenItsTurnComes()
    {
        m_library.add(1, kMiB);
        m_library.add(2, kMiB, QStringLiteral("/srv/media/films"));
        m_library.add(3, kMiB, QStringLiteral("/srv/media/music"));
        poll();
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        // L12: two selections wait behind the folder's move.
        QJsonObject gone = spec(QStringLiteral("t2"));
        gone.insert(QStringLiteral("gone"), true);
        QVERIFY(!m_job->start(selection({hashOf(2)}, QStringLiteral("/mnt/fast/films")),
                              QStringLiteral("home"),
                              false,
                              0,
                              gone));
        QVERIFY(!m_job->start(selection({hashOf(3)}, QStringLiteral("/mnt/fast/music")),
                              QStringLiteral("home"),
                              false,
                              0,
                              spec(QStringLiteral("t3"))));
        QCOMPARE(m_job->queuedTitles(), QStringList({QStringLiteral("t2"), QStringLiteral("t3")}));
        QCOMPARE(m_job->queuedSpecs().at(1).value(QStringLiteral("newPath")).toString(),
                 QStringLiteral("/mnt/fast/music"));
        QStringList replanned;
        m_job->setReplan([this, &replanned](const QJsonObject &spec) {
            replanned << spec.value(QStringLiteral("title")).toString();
            if (spec.value(QStringLiteral("gone")).toBool())
                return QJsonObject();
            return MoveJob::planJson(
                selection({hashOf(3)}, QStringLiteral("/mnt/fast/music2")), false, 0, spec);
        });
        QSignalSpy dropped(m_job, &MoveJob::queuedDropped);
        m_library.land(1);
        poll();
        m_job->closeSummary();
        QCOMPARE(replanned, QStringList({QStringLiteral("t2"), QStringLiteral("t3")}));
        QCOMPARE(dropped.count(), 1);
        QCOMPARE(dropped.at(0).at(0).toString(), QStringLiteral("t2"));
        QCOMPARE(m_job->title(), QStringLiteral("t3"));
        QCOMPARE(m_job->newPath(), QStringLiteral("/mnt/fast/music2"));
        QCOMPARE(m_sent.last().second, QStringLiteral("/mnt/fast/music2"));
    }

    void aQueuedMoveNotKnownYetKeepsItsPlace()
    {
        // #388: what the queued move needs to be checked is still being read: it waits, first in
        // line, and through a restart.
        m_library.add(1, kMiB);
        m_library.add(2, kMiB);
        m_library.add(3, kMiB);
        poll();
        const auto start = [this](int i) {
            return m_job->start(selection({hashOf(i)}, QStringLiteral("/srv/x")),
                                QStringLiteral("home"),
                                false,
                                0,
                                spec(QStringLiteral("t%1").arg(i)));
        };
        bool known = false;
        const MoveJob::Replan replan = [&](const QJsonObject &one) -> std::optional<QJsonObject> {
            if (!known)
                return std::nullopt;
            const int i = one.value(QStringLiteral("title")).toString().mid(1).toInt();
            return MoveJob::planJson(
                selection({hashOf(i)}, QStringLiteral("/srv/x")), false, 0, one);
        };
        m_job->setReplan(replan);
        QSignalSpy dropped(m_job, &MoveJob::queuedDropped);
        QVERIFY(start(1));
        QVERIFY(!start(2));
        m_library.land(1, QStringLiteral("/srv/x"));
        poll();
        m_job->closeSummary();
        QCOMPARE(m_job->state(), MoveJob::State::Idle);
        QVERIFY(!start(3)); // behind it
        QCOMPARE(m_job->queuedTitles(), QStringList({QStringLiteral("t2"), QStringLiteral("t3")}));
        const QJsonObject saved = m_job->toJson();
        newJob();
        m_job->setReplan(replan);
        QVERIFY(m_job->fromJson(saved));
        QCOMPARE(m_job->state(), MoveJob::State::Idle);
        known = true;
        m_job->startQueued();
        QCOMPARE(m_job->title(), QStringLiteral("t2"));
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        QCOMPARE(m_job->queuedTitles(), QStringList({QStringLiteral("t3")}));
        QCOMPARE(dropped.count(), 0);
    }

    void looseFilesComeAfter()
    {
        m_library.add(1, kMiB);
        poll();
        QSignalSpy carry(m_job, &MoveJob::carryWanted);
        QSignalSpy finished(m_job, &MoveJob::finished);
        m_job->start(plan(), QStringLiteral("home"), true, 5 * kMiB);
        m_library.land(1);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Carrying);
        QCOMPARE(carry.count(), 1);
        QCOMPARE(finished.count(), 0);
        m_job->finishCarry(149, 5);
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(finished.count(), 1);
    }

    void laterProblemsAreTiedToTheJob()
    {
        m_library.add(1, kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        m_library.land(1);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        wait(3600);
        m_library.state(1, QStringLiteral("missingFiles"));
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->later, QStringLiteral("missingFiles"));
    }

    void speedAndTimeLeft()
    {
        for (int i = 1; i <= 4; ++i)
            m_library.add(i, 100 * kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        QCOMPARE(m_job->secondsLeft(), qint64(-1));
        wait(10);
        m_library.land(1); // 100 MiB in 10 s
        poll();
        QCOMPARE(m_job->speed(), 10 * kMiB);
        QCOMPARE(m_job->secondsLeft(), qint64(30));
        QCOMPARE(m_job->percent(), 25);
    }

    void addedDuringIsNamed()
    {
        m_library.add(1, kMiB);
        poll();
        m_job->start(plan(), QStringLiteral("home"));
        wait(30);
        m_library.addAt(9, kMiB, m_now);
        poll();
        QCOMPARE(m_job->addedDuring(), QStringList({hashOf(9)}));
    }

    void addedDuringIsOnlyWhatCameAfterTheStart()
    {
        // #164 (a): a torrent's move has its save path for root, which others share. Those
        // were there before the job, so they are not "added during the move".
        for (int i = 1; i <= 4; ++i)
            m_library.add(i, i * kMiB);
        poll();
        QVERIFY(m_job->start(selection({hashOf(1)}, kTo),
                             QStringLiteral("home"),
                             false,
                             0,
                             spec(QStringLiteral("t1"))));
        QCOMPARE(m_job->root(), kRoot);
        // The second it started counts (added_on is in whole seconds), the one before doesn't.
        m_library.addAt(8, kMiB, m_now.addSecs(-1));
        m_library.addAt(9, kMiB, m_now);
        wait(40);
        m_library.addAt(10, kMiB, m_now, kRoot + "/handheld");
        m_library.addAt(11, kMiB, m_now, QStringLiteral("/mnt/elsewhere"));
        m_library.land(1);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_job->addedDuring(), QStringList({hashOf(9), hashOf(10)}));

        // A folder's move: the root is the folder; an old torrent saved into it since is not
        // new either, and only the one added after the start counts.
        m_library = Library();
        m_library.add(1, kMiB);
        m_library.add(2, 2 * kMiB, kRoot + "/handheld");
        poll();
        newJob();
        QVERIFY(m_job->start(plan(), QStringLiteral("home")));
        m_library.addAt(3, kMiB, m_now.addSecs(-3600));
        wait(5);
        m_library.addAt(4, kMiB, m_now, kRoot + "/handheld");
        poll();
        QCOMPARE(m_job->addedDuring(), QStringList({hashOf(4)}));
    }

    // ---- DECISIONS C61: a copy already there (board 72 FT2, FT3, FT5, FT8; #330) ----------

    void aCopyOfOneInErrorIsStoppedFirst()
    {
        // #415: qBittorrent never ends the check of one in error and not stopped. It wasn't
        // running, so nothing starts it after (C20).
        m_library.add(1, kMiB);
        m_library.state(1, QStringLiteral("error"));
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QCOMPARE(m_stopped, QList<QStringList>({{hashOf(1)}}));
        QCOMPARE(m_pointed.size(), 1);
        pointCopy(1);
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        QVERIFY(m_started.isEmpty());
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void aCopyTransmissionWouldStartIsSettledFirst()
    {
        // Transmission starts a torrent that lost its files by itself once a check ended, whatever
        // it read, a stop or not (research/415-point-in-error), and would download over the copy.
        // It forgets that by a start and a stop, once it is pointed; the check goes after them.
        m_library.add(1, kMiB);
        pollLost(1);
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QCOMPARE(m_pointed.size(), 1);
        m_library.rows[hashOf(1)].savePath = kTo;
        pollLost(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        QVERIFY(m_rechecked.isEmpty());
        QCOMPARE(m_cycled, QStringList({hashOf(1)}));
        // Nothing before the answer; omaseed restarted meanwhile asks both again.
        const QJsonObject json = m_job->toJson();
        newJob();
        QVERIFY(m_job->fromJson(json));
        m_library.state(1, QStringLiteral("stoppedUP"));
        poll(true);
        wait(1);
        poll();
        QCOMPARE(m_cycled, QStringList({hashOf(1), hashOf(1)}));
        QVERIFY(m_rechecked.isEmpty());
        // Taken: its stop lands a moment later.
        m_job->onStartThenStopResult(hashOf(1), ApiError());
        m_library.state(1, QStringLiteral("stalledUP"));
        for (int i = 0; i < 3; ++i) {
            wait(1);
            poll();
            QVERIFY(m_rechecked.isEmpty());
        }
        stoppedPoll(1);
        QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(1)}}));
        QCOMPARE(m_cycled.size(), 2);
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        QVERIFY(m_started.isEmpty()); // in error, it wasn't running (C20)
    }

    void aCopyIsSettledOnceThePauseIsOver()
    {
        // DECISIONS C96 PT4 (#420): that start and stop are a start all the same.
        bool paused = true;
        m_job->setPausedProbe([&paused]() { return paused; });
        m_library.add(1, kMiB);
        pollLost(1);
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        m_library.rows[hashOf(1)].savePath = kTo;
        for (int i = 0; i < 8; ++i)
            pollLost(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        QVERIFY(m_cycled.isEmpty());
        QVERIFY(m_rechecked.isEmpty());
        paused = false;
        pollLost(1);
        QCOMPARE(m_cycled, QStringList({hashOf(1)}));
        m_job->setPausedProbe({});
    }

    void aCopyItCannotSettleIsNeverChecked()
    {
        m_library.add(1, kMiB);
        pollLost(1);
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        m_library.rows[hashOf(1)].savePath = kTo;
        for (int i = 1; i <= 3; ++i) {
            pollLost(1);
            QCOMPARE(m_cycled.size(), i);
            m_job->onStartThenStopResult(
                hashOf(1), ApiError(ApiError::Kind::Timeout, QStringLiteral("timed out")));
        }
        m_stopped.clear();
        pollLost(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Failed);
        QCOMPARE(m_job->entry(hashOf(1))->reason,
                 QStringLiteral("its copy in %1 couldn't be checked").arg(kTo));
        QCOMPARE(m_stopped, QList<QStringList>({{hashOf(1)}}));
        QVERIFY(m_rechecked.isEmpty());
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void aCopyIsPointedCheckedAndStarted()
    {
        // FT2: no wave and no room: the move goes out as ever, the copies one at a time,
        // smallest first, each stopped, re-pointed, rechecked, read, started again.
        m_library.add(1, 3 * kMiB);
        m_library.add(2, 2 * kMiB);
        m_library.add(3, 1 * kMiB);
        m_library.rows[hashOf(3)].autoTmm = true;
        poll();
        QVERIFY(m_job->startJson(copyPlan({2, 3}, {1}), QStringLiteral("home")));
        QCOMPARE(sentHashes(), QStringList({hashOf(1)}));
        QCOMPARE(m_pointed.size(), 1);
        QCOMPARE(m_pointed.constFirst(), qMakePair(QStringList({hashOf(3)}), kTo));
        QCOMPARE(m_stopped, QList<QStringList>({{hashOf(3)}}));
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Pointing);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Waiting);
        QCOMPARE(m_job->bytesTotal(), 3 * kMiB); // the copies copy nothing
        QVERIFY(m_job->promisedMoves().size() == 1);

        // A poll shows it there: rechecked there.
        m_job->onPointResult({hashOf(3)}, ApiError());
        m_library.land(3);
        m_library.state(3, QStringLiteral("stoppedUP"));
        poll();
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Checking);
        QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(3)}}));
        // The old progress reads 100 % before the check: not read until the check is seen.
        poll();
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Checking);
        m_job->onRecheckResult({hashOf(3)}, ApiError());
        m_library.state(3, QStringLiteral("checkingUP"));
        poll();
        QCOMPARE(m_job->summary().copiesChecking, 1);
        QVERIFY(m_checked.isEmpty());

        // FT3's gate: 100 %, not checking, no error.
        m_library.state(3, QStringLiteral("stoppedUP"));
        poll();
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Checked);
        QCOMPARE(m_job->entry(hashOf(3))->checkedPercent, 100);
        QCOMPARE(m_checked, QStringList({hashOf(3)}));
        QCOMPARE(m_started, QList<QStringList>({{hashOf(3)}}));
        // The next copy goes.
        QCOMPARE(m_pointed.last(), qMakePair(QStringList({hashOf(2)}), kTo));

        m_job->onPointResult({hashOf(2)}, ApiError());
        m_library.land(2);
        poll();
        m_job->onRecheckResult({hashOf(2)}, ApiError());
        m_library.state(2, QStringLiteral("checkingUP"));
        poll();
        m_library.state(2, QStringLiteral("stoppedUP"));
        m_library.land(1);
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        // FT8: the summary counts them; a copy used is a move (L11) and keeps its automatic
        // management for move back (#349).
        m_job->noteSourceDeleted(hashOf(3), kMiB);
        const MoveJob::Summary summary = m_job->summary();
        QCOMPARE(summary.moved, 1);
        QCOMPARE(summary.copies, 2);
        QCOMPARE(summary.copiesChecked, 2);
        QCOMPARE(summary.copiesShort, 0);
        QCOMPARE(summary.bytesDeleted, kMiB);
        QCOMPARE(summary.total, 3);
        QCOMPARE(m_job->movedFrom().value(hashOf(2)), kRoot);
        QCOMPARE(m_job->movedTo().value(hashOf(3)), kTo);
        QCOMPARE(m_job->hadAutoTmm(), QStringList({hashOf(3)}));
        QVERIFY(m_autoOn.isEmpty());
    }

    void whatItStopsIsWrittenDownFirst()
    {
        // Killed right after the stop, omaseed must still know that it is the one that stopped it.
        // One that wasn't running has nothing to remember, so nothing is written for it then.
        QTemporaryDir tmp;
        const QString path = tmp.filePath(QStringLiteral("home.json"));
        QList<QJsonObject> atStop;
        const auto stops = [&]() {
            m_job->setFilePath(path);
            connect(m_job, &MoveJob::stopRequested, m_job, [&]() {
                QFile file(path);
                atStop << (file.open(QIODevice::ReadOnly)
                               ? QJsonDocument::fromJson(file.readAll()).object()
                               : QJsonObject());
            });
        };
        m_library.add(1, kMiB);
        m_library.add(2, 2 * kMiB);
        m_library.state(1, QStringLiteral("error"));
        poll();
        stops();
        QVERIFY(m_job->startJson(copyPlan({1, 2}), QStringLiteral("home")));
        QCOMPARE(atStop.size(), 1);
        QVERIFY(atStop.constFirst().isEmpty());
        pointCopy(1);
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_stopped.last(), QStringList({hashOf(2)}));
        QCOMPARE(atStop.size(), 2);
        const QJsonObject json = atStop.constLast();

        newJob();
        QVERIFY(m_job->fromJson(json));
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Pointing);
        QVERIFY(m_job->entry(hashOf(2))->wasRunning);
    }

    void aRePointBehindAnotherMoveWaits()
    {
        // #399: qBittorrent moves one at a time: a re-point behind a long move reads moving
        // where it was. It is with the server: not sent again, nor given up on.
        m_library.add(1, 9 * kMiB);
        m_library.add(2, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({2}, {1}), QStringLiteral("home")));
        QCOMPARE(m_pointed.size(), 1);
        m_job->onPointResult({hashOf(2)}, ApiError());
        m_library.moving(1);
        m_library.moving(2);
        for (int i = 0; i < 8; ++i) {
            wait(20);
            poll(i == 4); // a full answer from the server changes nothing
        }
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Pointing);
        QCOMPARE(m_pointed.size(), 1);
        // Its turn comes: rechecked there.
        m_library.land(1);
        m_library.land(2);
        m_library.state(2, QStringLiteral("stoppedUP"));
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(2)}}));
    }

    void aShortCopyGoesBack()
    {
        // FT5: below 100 %, it is pointed back, rechecked there, started again if it ran, and
        // its automatic management is put back (#349); the copy there is left as found.
        m_library.add(1, kMiB);
        m_library.rows[hashOf(1)].autoTmm = true;
        poll();
        QSignalSpy shorts(m_job, &MoveJob::copyShort);
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        m_library.land(1);
        poll();
        passCheck(1);
        m_library.state(1, QStringLiteral("stoppedDL"));
        m_library.rows[hashOf(1)].progress = 0.9;
        poll();
        const MoveJob::Entry *entry = m_job->entry(hashOf(1));
        QCOMPARE(entry->step, MoveJob::Step::Short);
        QCOMPARE(entry->checkedPercent, 90);
        QCOMPARE(entry->causeKey, QStringLiteral("copyShort"));
        QCOMPARE(entry->reason, QStringLiteral("its copy in %1 checked 90 %").arg(kTo));
        QCOMPARE(shorts.count(), 1);
        QCOMPARE(m_pointed.last(), qMakePair(QStringList({hashOf(1)}), kRoot));
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->state(), MoveJob::State::Running); // not over before it is home (#378)

        // Back at its folder: rechecked there, then started again.
        m_library.land(1, kRoot);
        m_library.state(1, QStringLiteral("stoppedUP"));
        m_library.rows[hashOf(1)].progress = 1.0;
        poll();
        QCOMPARE(m_rechecked.size(), 2);
        QCOMPARE(m_rechecked.last(), QStringList({hashOf(1)}));
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        for (int i = 0; i < 4; ++i)
            poll();
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
        QCOMPARE(m_autoOn, QStringList({hashOf(1)}));
        QCOMPARE(m_job->entry(hashOf(1))->backStage, 0);
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        const MoveJob::Summary summary = m_job->summary();
        QCOMPARE(summary.copiesShort, 1);
        QCOMPARE(summary.copiesChecked, 0);
        QVERIFY(m_job->movedFrom().isEmpty());
    }

    void aShortCopysWayBackHoldsTheJob()
    {
        // #378: the job is not over, its summary doesn't close and the next move waits while a
        // short copy is on its way home: the job stopped it and is all that starts it again.
        QSignalSpy finished(m_job, &MoveJob::finished);
        shortCopy();
        m_library.add(2, kMiB);
        QVERIFY(!m_job->start(selection({hashOf(2)}, QStringLiteral("/srv/x")),
                              QStringLiteral("home"),
                              false,
                              0,
                              spec(QStringLiteral("t2"))));
        QCOMPARE(finished.count(), 0);
        m_job->closeSummary();
        QVERIFY(m_job->entry(hashOf(1)) != nullptr);
        QVERIFY(m_sent.isEmpty());

        // Ended by the person: the same, then it is over.
        m_job->end();
        QCOMPARE(m_job->state(), MoveJob::State::Ending);
        m_library.land(1, kRoot);
        stoppedPoll(1);
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.6);
        QCOMPARE(m_job->state(), MoveJob::State::Ending);
        stoppedPoll(1);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
        QCOMPARE(finished.count(), 1);
    }

    void endingWaitsForTheCopyBeingChecked()
    {
        // #388: "end the move" with a copy under its check: the job is over once that is read, so
        // its record has the torrent whose source copy goes.
        QSignalSpy finished(m_job, &MoveJob::finished);
        m_library.add(1, kMiB);
        m_library.add(2, 2 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1, 2}), QStringLiteral("home")));
        pointCopy(1);
        checkingPoll(1, 0.6);
        m_job->end();
        QCOMPARE(m_job->state(), MoveJob::State::Ending);
        QCOMPARE(finished.count(), 0);
        stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(m_job->movedFrom().keys(), QStringList({hashOf(1)}));
        // The one behind it was never touched.
        QCOMPARE(m_pointed.size(), 1);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
    }

    void endingStartsACopyThatNeverGotThere()
    {
        // #388: stopped by the job, its re-point lost: not sent again once the move ends, and not
        // left stopped.
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        QCOMPARE(m_stopped.size(), 1);
        m_job->end();
        QCOMPARE(m_job->state(), MoveJob::State::Ending);
        for (int i = 0; i < 3 && m_job->state() == MoveJob::State::Ending; ++i) {
            wait(11);
            poll();
        }
        QCOMPARE(m_job->state(), MoveJob::State::Ended);
        QCOMPARE(m_pointed.size(), 1);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
    }

    void aWayBackWithNoAnswerIsFollowed_data()
    {
        QTest::addColumn<ApiError::Kind>("kind");
        QTest::newRow("timeout") << ApiError::Kind::Timeout;
        QTest::newRow("network") << ApiError::Kind::Network;
        QTest::newRow("cancelled") << ApiError::Kind::Cancelled;
        QTest::newRow("server") << ApiError::Kind::Server;
    }
    void aWayBackWithNoAnswerIsFollowed()
    {
        // #388: no answer to the re-point home isn't a refusal. Taken after all: rechecked at
        // home and started, as any short copy.
        QFETCH(ApiError::Kind, kind);
        shortCopy();
        m_job->onPointResult({hashOf(1)}, ApiError(kind, QStringLiteral("t")));
        QCOMPARE(m_job->state(), MoveJob::State::Running);
        m_library.land(1, kRoot);
        stoppedPoll(1);
        QCOMPARE(m_rechecked.size(), 2);
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        for (int i = 0; i < 4; ++i)
            poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
        QVERIFY(m_job->entry(hashOf(1))->line.isEmpty());

        // Lost: sent again.
        cleanup();
        init();
        shortCopy();
        const int pointed = m_pointed.size();
        m_job->onPointResult({hashOf(1)}, ApiError(kind, QStringLiteral("t")));
        for (int i = 0; i < 2; ++i) {
            wait(11);
            poll();
        }
        QCOMPARE(m_pointed.size(), pointed + 1);
        QCOMPARE(m_pointed.last(), qMakePair(QStringList({hashOf(1)}), kRoot));
    }

    void aWayBackThatFailsDoesNotHoldTheJobForGood()
    {
        // #378: every way it can stop ends the wait. Removed on the way:
        shortCopy();
        m_library.rows.remove(hashOf(1));
        m_library.add(9, kMiB); // the list is not empty
        poll();
        QCOMPARE(m_job->state(), MoveJob::State::Done);

        // Its recheck at home refused: said, and started again.
        cleanup();
        init();
        shortCopy();
        m_library.land(1, kRoot);
        stoppedPoll(1);
        m_job->onRecheckResult({hashOf(1)},
                               ApiError(ApiError::Kind::Conflict, QStringLiteral("refused")));
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_job->entry(hashOf(1))->line,
                 QStringLiteral("its copy in %1 couldn't be checked: refused").arg(kRoot));
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));

        // The re-point taken and never seen: sent again, then given up, said.
        cleanup();
        init();
        shortCopy();
        const int pointed = m_pointed.size();
        for (int i = 0; i < 12 && m_job->state() == MoveJob::State::Running; ++i) {
            wait(11);
            poll();
        }
        QCOMPARE(m_job->state(), MoveJob::State::Done);
        QCOMPARE(m_pointed.size(), pointed + 2);
        QCOMPARE(m_job->entry(hashOf(1))->line,
                 QStringLiteral("qBittorrent didn't point it at %1").arg(kRoot));
    }

    void aCopyInErrorThereGoesBack()
    {
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        m_library.land(1);
        poll();
        passCheck(1);
        m_library.state(1, QStringLiteral("error"));
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Short);
        QVERIFY(m_checked.isEmpty());
    }

    void aCheckThatNeverEndsGoesBack()
    {
        // #330's B2 (FT5): a recheck whose reading stands still for half an hour never ends
        // (Deluge's, research/294-locate (5)): Short in its own words, nothing deleted.
        m_library.add(1, kMiB);
        poll();
        QSignalSpy shorts(m_job, &MoveJob::copyShort);
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        m_library.land(1);
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->checkingAt, m_now); // the story's "Checking in TO"
        m_library.rows[hashOf(1)].progress = 0.0;
        passCheck(1);
        // A check that reads on is not stuck, however long it takes.
        for (int i = 1; i <= 4; ++i) {
            wait(20 * 60);
            m_library.rows[hashOf(1)].progress = 0.2 * i;
            poll();
            QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        }
        // One that stands still is, after kCheckStuckSeconds.
        wait(MoveJob::kCheckStuckSeconds - 60);
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        wait(60);
        poll();
        const MoveJob::Entry *entry = m_job->entry(hashOf(1));
        QCOMPARE(entry->step, MoveJob::Step::Short);
        QCOMPARE(entry->causeKey, QStringLiteral("copyStuck"));
        QCOMPARE(entry->checkedPercent, -1);
        QCOMPARE(entry->reason,
                 QStringLiteral("its copy in %1 was still checking after 30 min; nothing deleted")
                     .arg(kTo));
        QCOMPARE(shorts.count(), 1);
        QCOMPARE(m_pointed.last(), qMakePair(QStringList({hashOf(1)}), kRoot));
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->summary().copiesShort, 1);

        // Its check at home hangs too: after the same clock it is left there, said.
        m_library.land(1, kRoot);
        poll();
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        m_library.state(1, QStringLiteral("checkingUP"));
        poll();
        wait(MoveJob::kCheckStuckSeconds);
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->backStage, 0);
        QCOMPARE(m_job->entry(hashOf(1))->line,
                 QStringLiteral("its recheck in %1 didn't end").arg(kRoot));
    }

    void quitMidCheckRestartsTheCheck()
    {
        // FT5 after a quit (M13): a cut recheck is started again, and a copy that passed with
        // no delete noted is said again only once omaseed reads the gate again.
        QTemporaryDir tmp;
        const QString file = tmp.filePath(QStringLiteral("home.json"));
        m_library.add(1, kMiB);
        m_library.add(2, 2 * kMiB);
        poll();
        m_job->setFilePath(file);
        QVERIFY(m_job->startJson(copyPlan({1, 2}), QStringLiteral("home")));
        m_library.land(1);
        poll();
        passCheck(1);
        m_library.state(1, QStringLiteral("stoppedUP"));
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        m_library.land(2);
        poll();
        passCheck(2);
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        m_job->saveNow();

        // omaseed quits mid-check; qBittorrent restarts and the check is cut.
        m_library.state(2, QStringLiteral("stoppedUP"));
        m_library.rows[hashOf(2)].progress = 0.4;
        m_rechecked.clear();
        m_checked.clear();
        newJob();
        m_job->setFilePath(file);
        QVERIFY(m_job->restore());
        poll();
        QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(2)}}));
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        // The old reading (40 %) isn't the gate's: only the check started again.
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        passCheck(2);
        m_library.state(2, QStringLiteral("stoppedUP"));
        m_library.rows[hashOf(2)].progress = 1.0;
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checked);
        QCOMPARE(m_checked, QStringList({hashOf(1), hashOf(2)}));

        // A delete noted is not asked again.
        m_job->noteSourceDeleted(hashOf(1), kMiB);
        m_job->noteSourceDeleted(hashOf(2), 2 * kMiB);
        m_job->saveNow();
        m_checked.clear();
        newJob();
        m_job->setFilePath(file);
        QVERIFY(m_job->restore());
        poll();
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->summary().bytesDeleted, 3 * kMiB);
    }

    void aPassedCopyInErrorIsStoppedForItsCheck_data()
    {
        QTest::addColumn<bool>("byPerson");
        QTest::addColumn<bool>("quitAgain");
        QTest::newRow("it ran") << false << false;
        QTest::newRow("a person stopped it") << true << false;
        QTest::newRow("omaseed quits during that check") << false << true;
    }
    void aPassedCopyInErrorIsStoppedForItsCheck()
    {
        // It passed and ran, no delete noted, and is in error once omaseed is back: not stopped,
        // qBittorrent's check of it never ends (research/415-point-in-error).
        QFETCH(const bool, byPerson);
        QFETCH(const bool, quitAgain);
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checked);
        m_library.state(1, QStringLiteral("error"));
        m_library.rows[hashOf(1)].progress = 0;
        if (byPerson)
            m_byPerson << hashOf(1);
        for (int i = 0; i < (quitAgain ? 2 : 1); ++i) {
            const QJsonObject json = m_job->toJson();
            newJob();
            QVERIFY(m_job->fromJson(json));
            m_stopped.clear();
            m_rechecked.clear();
            m_checked.clear();
            m_started.clear();
            wait(1);
            poll(true);
            QCOMPARE(m_stopped, QList<QStringList>({{hashOf(1)}}));
            QVERIFY(m_rechecked.isEmpty()); // a poll later: the stop goes first
            wait(1);
            poll();
            QCOMPARE(m_rechecked, QList<QStringList>({{hashOf(1)}}));
        }
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.9);
        stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
        QCOMPARE(m_started, byPerson ? QList<QStringList>() : QList<QStringList>({{hashOf(1)}}));
    }

    void aCheckCutBeforeARestartIsNotBelievedUnseen_data()
    {
        QTest::addColumn<QString>("how");
        QTest::newRow("cut, then quit") << QStringLiteral("cut");
        QTest::newRow("quit during it") << QStringLiteral("quit");
        QTest::newRow("killed during it") << QStringLiteral("kill");
        QTest::newRow("a journal from before") << QStringLiteral("old");
    }

    void aCheckCutBeforeARestartIsNotBelievedUnseen()
    {
        // #407: at 2 % a second, a check no poll saw running never ended between two polls. The
        // journal keeps that pace: believed after a restart, it would let the source copy go. A
        // check that wasn't cut before may only have grown fast since, from the page cache: it is
        // believed once every one asked again went the same, and until then nothing is deleted.
        QFETCH(const QString, how);
        QTemporaryDir tmp;
        const QString path = tmp.filePath(QStringLiteral("home.json"));
        const auto journal = [&path]() {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object()
                                                  : QJsonObject();
        };
        m_library.add(1, 200 * kMiB);
        poll();
        m_job->setFilePath(path);
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        if (how != u"old") {
            checkingPoll(1, 0.02);
            m_job->saveNow();
            checkingPoll(1, 0.04);
        }
        if (how == u"cut")
            stoppedPoll(1);
        if (how == u"kill")
            QTest::qWait(1500); // only what it had written by itself
        else
            m_job->saveNow();
        if (how == u"old") {
            QJsonObject json = journal();
            QJsonObject entry = json.value(QStringLiteral("entries")).toArray().at(0).toObject();
            QCOMPARE(entry.value(QStringLiteral("step")).toString(), QStringLiteral("Checking"));
            entry.remove(QStringLiteral("checkOwnPace"));
            entry.remove(QStringLiteral("checksCut"));
            json.insert(QStringLiteral("entries"), QJsonArray{entry});
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write(QJsonDocument(json).toJson());
        }

        newJob();
        m_job->setFilePath(path);
        QVERIFY(m_job->restore());
        m_library.state(1, QStringLiteral("stoppedUP"));
        m_library.rows[hashOf(1)].progress = 1.0;
        poll(true);
        int asked = 0;
        for (; m_job->entry(hashOf(1))->step == MoveJob::Step::Checking && asked < 10; ++asked) {
            QVERIFY(m_checked.isEmpty());
            m_job->onRecheckResult({hashOf(1)}, ApiError());
            for (int i = 0; i < 4; ++i)
                stoppedPoll(1);
        }
        // The one cut before the restart counts among those asked again.
        QCOMPARE(asked, how == u"cut" ? 3 : 4);
        QCOMPARE(m_job->entry(hashOf(1))->step,
                 how == u"cut" || how == u"old" ? MoveJob::Step::Short : MoveJob::Step::Checked);
    }

    void aSmallCheckStillPassesAfterARestart_data()
    {
        QTest::addColumn<bool>("old");
        QTest::newRow("no poll sees it") << false;
        QTest::newRow("a journal from before, seen to its end") << true;
    }

    void aSmallCheckStillPassesAfterARestart()
    {
        // The other side of #407: nothing was cut before the quit, so nothing is doubted; and a
        // journal that doesn't say is only doubted until a check is seen at its own pace.
        QFETCH(const bool, old);
        m_library.add(1, 200 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        QJsonObject json = m_job->toJson();
        if (old) {
            QJsonObject entry = json.value(QStringLiteral("entries")).toArray().at(0).toObject();
            entry.remove(QStringLiteral("checkOwnPace"));
            json.insert(QStringLiteral("entries"), QJsonArray{entry});
        }
        newJob();
        QVERIFY(m_job->fromJson(json));
        poll(true);
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        if (old) {
            checkingPoll(1, 0.4);
            checkingPoll(1, 0.8);
        }
        for (int i = 0; i < 4; ++i)
            stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
    }

    void aServerLostMidCheckStartsTheCheckAgain()
    {
        // FT5 (#379): the engine doesn't take a cut check up again, and says 100 % after it.
        // Lost and back, or a full update (it restarted): the check is asked again, seen
        // before or not.
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        QCOMPARE(m_rechecked.size(), 1);
        checkingPoll(1, 0.5);
        stoppedPoll(1, true);
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        QCOMPARE(m_rechecked.size(), 2);

        // Never seen checking, quiet for a while: the restart starts it over too.
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        stoppedPoll(1);
        stoppedPoll(1);
        stoppedPoll(1);
        stoppedPoll(1, true);
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_rechecked.size(), 3);

        // The same when only the connection says so.
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.5);
        m_job->setConnected(false);
        m_job->setConnected(true);
        stoppedPoll(1);
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_rechecked.size(), 4);

        // One that runs to its end passes.
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.6);
        stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
    }

    void aServerLostDuringTheCheckAtHomeStartsItAgain()
    {
        m_library.add(1, kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        checkingPoll(1, 0.9);
        wait(1);
        m_library.state(1, QStringLiteral("stoppedDL"));
        m_library.rows[hashOf(1)].progress = 0.9;
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Short);
        m_library.land(1, kRoot);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->backStage, 2);
        QCOMPARE(m_rechecked.size(), 2);
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.5);
        stoppedPoll(1, true);
        QCOMPARE(m_rechecked.size(), 3);
        QCOMPARE(m_job->entry(hashOf(1))->backStage, 2);
        QVERIFY(m_started.isEmpty());
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.5);
        stoppedPoll(1);
        QCOMPARE(m_job->entry(hashOf(1))->backStage, 0);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(1)}}));
    }

    void aCheckStoppedEarlyIsAskedAgainThenGoesBack()
    {
        // #379: someone stops it 6 % in, and the engine still says 100 %. Checked again; cut
        // each time, it goes back with the source kept, and says the check didn't finish.
        m_library.add(1, 100 * 1024 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        for (int asked = 1; asked <= 4; ++asked) {
            QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
            QCOMPARE(m_rechecked.size(), asked);
            m_job->onRecheckResult({hashOf(1)}, ApiError());
            checkingPoll(1, 0.02);
            checkingPoll(1, 0.04);
            checkingPoll(1, 0.06);
            stoppedPoll(1);
            QVERIFY(m_checked.isEmpty());
        }
        const MoveJob::Entry *entry = m_job->entry(hashOf(1));
        QCOMPARE(entry->step, MoveJob::Step::Short);
        QCOMPARE(entry->causeKey, QStringLiteral("copyShort"));
        QCOMPARE(entry->checkedPercent, -1);
        QCOMPARE(entry->reason,
                 QStringLiteral("its copy in %1 couldn't be checked: its check was stopped before "
                                "the end")
                     .arg(kTo));
        QCOMPARE(m_pointed.last(), qMakePair(QStringList({hashOf(1)}), kRoot));
        QCOMPARE(m_rechecked.size(), 4);
    }

    void aLongCheckThatEndsPassesAtOnce()
    {
        m_library.add(1, 100 * 1024 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        for (int i = 1; i <= 49; ++i)
            checkingPoll(1, 0.02 * i);
        stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
        QCOMPARE(m_rechecked.size(), 1);
    }

    void transmissionsCheckIsReadByItsOwnFigure()
    {
        // research/379: Transmission says 100 % for the whole check, and how far it is apart.
        // That figure is the one read: a long check is not stuck, a cut one not passed.
        m_library.add(1, 100 * 1024 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        const auto read = [this](double share) {
            m_library.state(1, QStringLiteral("checkingUP"));
            qbtfeed::full(*m_model, m_library.json());
            Torrent values;
            values.hash = hashOf(1);
            values.recheckProgress = share;
            m_model->applyPartial({TorrentPatch::of(values, TorrentField::RecheckProgress)}, {});
            m_job->onSynced();
        };
        for (int i = 1; i <= 4; ++i) {
            wait(20 * 60);
            read(0.1 * i);
            QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        }
        stoppedPoll(1);
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        QCOMPARE(m_rechecked.size(), 2);
    }

    void aCheckOnlyQueuedIsNotSeen()
    {
        // #379: waiting behind another check proves nothing.
        m_library.add(1, 100 * 1024 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        wait(1);
        m_library.state(1, QStringLiteral("queuedForChecking"));
        poll();
        for (int i = 0; i < 4; ++i)
            stoppedPoll(1);
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Checking);
        QCOMPARE(m_rechecked.size(), 2); // 100 GB weren't read between two polls
    }

    void aSmallCheckEndsBetweenTwoPolls()
    {
        // The other side of #379: a small check ends unseen, or last seen far from its end.
        // It passes, checked again once at most here.
        m_library.add(1, kMiB);
        m_library.add(2, 1024 * kMiB);
        m_library.add(3, 2048 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1, 2, 3}), QStringLiteral("home")));
        pointCopy(1);
        for (int i = 0; i < 4; ++i)
            stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
        QCOMPARE(m_rechecked.size(), 1);

        // 1 GB never seen: twice the same is a check that ended, not one that was stopped.
        pointCopy(2);
        for (int i = 0; i < 4; ++i)
            stoppedPoll(2);
        QCOMPARE(m_checked.size(), 1);
        QCOMPARE(m_rechecked.size(), 3);
        m_job->onRecheckResult({hashOf(2)}, ApiError());
        for (int i = 0; i < 4; ++i)
            stoppedPoll(2);
        QCOMPARE(m_checked, QStringList({hashOf(1), hashOf(2)}));

        // Seen once at 10 %: too early to tell; seen again past half, it ended.
        pointCopy(3);
        checkingPoll(3, 0.1);
        stoppedPoll(3);
        QCOMPARE(m_checked.size(), 2);
        m_job->onRecheckResult({hashOf(3)}, ApiError());
        checkingPoll(3, 0.6);
        stoppedPoll(3);
        QCOMPARE(m_checked, QStringList({hashOf(1), hashOf(2), hashOf(3)}));
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void aSmallCheckSeenOnceEarlyTwicePasses()
    {
        // #379: a small check over by the poll after the one that saw it 5 % in. The polls and the
        // ask keep in step, so it is seen there again: it ended both times.
        m_library.add(1, 100 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        checkingPoll(1, 0.05);
        stoppedPoll(1);
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_rechecked.size(), 2);
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        checkingPoll(1, 0.05);
        stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
        QCOMPARE(m_rechecked.size(), 2);
    }

    void aCheckSeenAtItsPaceAndStoppedNeverPasses_data()
    {
        QTest::addColumn<qint64>("bytes");
        QTest::addColumn<QList<double>>("seen");
        // Read at two polls, its pace is known: this one had long to go.
        QTest::newRow("small, slow") << 200 * kMiB << QList<double>{0.02, 0.04};
        QTest::newRow("big, seen once") << 2048 * kMiB << QList<double>{0.05};
    }

    void aCheckSeenAtItsPaceAndStoppedNeverPasses()
    {
        QFETCH(qint64, bytes);
        QFETCH(QList<double>, seen);
        m_library.add(1, bytes);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        for (int asked = 1; asked <= 4; ++asked) {
            m_job->onRecheckResult({hashOf(1)}, ApiError());
            for (const double read : std::as_const(seen))
                checkingPoll(1, read);
            stoppedPoll(1);
        }
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Short);
    }

    void aCheckCutAtItsPaceIsNotBelievedWhenSeenOnce()
    {
        // #379: one attempt read at two polls was cut with long to go. A later one seen once is no
        // second time of the same: it proves nothing, however often it comes.
        m_library.add(1, 200 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        const QList<QList<double>> attempts{{0.02, 0.04}, {0.02}, {0.02}, {0.02}};
        for (const QList<double> &seen : attempts) {
            m_job->onRecheckResult({hashOf(1)}, ApiError());
            for (const double read : seen)
                checkingPoll(1, read);
            stoppedPoll(1);
            QVERIFY(m_checked.isEmpty());
        }
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Short);
    }

    void aCheckCutAtItsPaceIsNotBelievedUnseen_data()
    {
        QTest::addColumn<bool>("lost");
        QTest::newRow("stopped") << false;
        QTest::newRow("server lost") << true;
    }

    void aCheckCutAtItsPaceIsNotBelievedUnseen()
    {
        // #379: 2 % a second, then cut. A later one never seen running, however small, can't have
        // read it all between two polls at that pace. Asked again a few times, never for ever.
        QFETCH(const bool, lost);
        m_library.add(1, 200 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        checkingPoll(1, 0.02);
        checkingPoll(1, 0.04);
        stoppedPoll(1, lost);
        int asked = 0;
        for (; m_job->entry(hashOf(1))->step == MoveJob::Step::Checking && asked < 10; ++asked) {
            m_job->onRecheckResult({hashOf(1)}, ApiError());
            for (int i = 0; i < 4; ++i)
                stoppedPoll(1);
            QVERIFY(m_checked.isEmpty());
        }
        QCOMPARE(asked, lost ? 4 : 3);
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Short);
        QVERIFY(m_job->entry(hashOf(1))->reason.contains(QStringLiteral("couldn't be checked")));
    }

    void aCheckUnseenPassesWhenItsPaceReadsItAll()
    {
        // The other side: at 20 % a second a whole one fits in the ten seconds between two polls.
        m_library.add(1, 200 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1}), QStringLiteral("home")));
        pointCopy(1);
        checkingPoll(1, 0.2);
        checkingPoll(1, 0.3);
        stoppedPoll(1);
        QVERIFY(m_checked.isEmpty());
        m_job->onRecheckResult({hashOf(1)}, ApiError());
        wait(9);
        for (int i = 0; i < 4; ++i)
            stoppedPoll(1);
        QCOMPARE(m_checked, QStringList({hashOf(1)}));
    }

    void removedOrPointedElsewhereDeletesNothing()
    {
        // FT5: removed, or found pointed elsewhere: no delete, said.
        m_library.add(1, kMiB);
        m_library.add(2, 2 * kMiB);
        m_library.add(3, 3 * kMiB);
        poll();
        QVERIFY(m_job->startJson(copyPlan({1, 2, 3}), QStringLiteral("home")));
        m_library.rows.remove(hashOf(1));
        poll();
        QCOMPARE(m_job->entry(hashOf(1))->step, MoveJob::Step::Removed);
        QCOMPARE(m_job->entry(hashOf(1))->reason,
                 QStringLiteral("removed from the server; nothing deleted"));
        // The next one, pointed elsewhere during its check.
        QCOMPARE(m_pointed.last().first, QStringList({hashOf(2)}));
        m_library.land(2);
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Checking);
        m_library.land(2, QStringLiteral("/srv/other"));
        poll();
        QCOMPARE(m_job->entry(hashOf(2))->step, MoveJob::Step::Elsewhere);
        QVERIFY(m_job->entry(hashOf(2))->reason.endsWith(QStringLiteral("nothing deleted")));
        // A refused re-point fails it and starts what was stopped.
        QCOMPARE(m_pointed.last().first, QStringList({hashOf(3)}));
        m_job->onPointResult({hashOf(3)},
                             ApiError(ApiError::Kind::Conflict, QStringLiteral("refused")));
        QCOMPARE(m_job->entry(hashOf(3))->step, MoveJob::Step::Failed);
        QCOMPARE(m_started, QList<QStringList>({{hashOf(3)}}));
        // C88 PE1: not the one taken elsewhere, with the copy nobody has read.
        QCOMPARE(m_left, QStringList{hashOf(2) + QStringLiteral(" -1")});
        QVERIFY(m_checked.isEmpty());
        QCOMPARE(m_job->state(), MoveJob::State::Done);
    }

    void aCopyIsSavedWithItsNotedSizes()
    {
        // FT3 (#349): the noted sizes, the kept source and its sharers survive a quit.
        m_library.add(1, kMiB);
        m_library.add(2, kMiB);
        poll();
        QJsonObject plan = copyPlan({1, 2});
        QJsonArray items = plan.value(QStringLiteral("items")).toArray();
        QJsonObject second = items.at(1).toObject();
        second.insert(QStringLiteral("keepSource"), true);
        second.insert(QStringLiteral("sharedWith"), QJsonArray{QStringLiteral("Other")});
        items.replace(1, second);
        plan.insert(QStringLiteral("items"), items);
        QVERIFY(m_job->startJson(plan, QStringLiteral("home")));
        const QJsonObject json = m_job->toJson();

        newJob();
        QVERIFY(m_job->fromJson(json));
        const MoveJob::Entry *one = m_job->entry(hashOf(1));
        QVERIFY(one->useCopy);
        QCOMPARE(one->step, MoveJob::Step::Pointing);
        QCOMPARE(one->copyBytes, kMiB);
        QCOMPARE(one->copyFiles.size(), 1);
        QCOMPARE(one->copyFiles.constFirst().path, QStringLiteral("t1/t1.bin"));
        QCOMPARE(one->copyFiles.constFirst().size, kMiB);
        QVERIFY(!one->keepSource);
        const MoveJob::Entry *two = m_job->entry(hashOf(2));
        QCOMPARE(two->step, MoveJob::Step::Waiting);
        QVERIFY(two->keepSource);
        QCOMPARE(two->sharedWith, QStringList({QStringLiteral("Other")}));
        QCOMPARE(m_job->toJson().value(QStringLiteral("entries")),
                 json.value(QStringLiteral("entries")));

        // FT4: the sheet's tick off keeps every source copy.
        newJob();
        QJsonObject keep = copyPlan({1});
        keep.insert(QStringLiteral("spec"),
                    QJsonObject{{QStringLiteral("kind"), QStringLiteral("folder")},
                                {QStringLiteral("keepSource"), true}});
        QVERIFY(m_job->startJson(keep, QStringLiteral("home")));
        QVERIFY(m_job->entry(hashOf(1))->keepSource);
    }
};

QTEST_GUILESS_MAIN(TestMoveJob)

#include "tst_movejob.moc"
