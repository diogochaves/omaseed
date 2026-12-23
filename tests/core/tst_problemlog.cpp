// ProblemLog (docs/28, #54) with no server: the torrent model is fed maindata-shaped objects,
// the log lines go in through applyEntries(), and what comes out is read off the model's
// `problem` and `statusCause` roles.

#include "QbtFeed.hpp"
#include "core/ProblemLog.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/TorrentPatch.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

using omaseed::core::ProblemLog;
using omaseed::core::TorrentModel;
using omaseed::core::TorrentProblem;

namespace {

const QString kA = QStringLiteral("ad91d5aa00000000000000000000000000000000");
const QString kB = QStringLiteral("81f2da0000000000000000000000000000000000");

QJsonObject torrent(const QString &name, const QString &state)
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("state"), state},
            {QStringLiteral("save_path"), QStringLiteral("/d")},
            {QStringLiteral("content_path"), QStringLiteral("/d/") + name}};
}

QJsonObject entry(int id, const QString &message)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("timestamp"), 1791928475},
            {QStringLiteral("type"), 4},
            {QStringLiteral("message"), message}};
}

QString fileError(const QString &prefix, const QString &name, const QString &error)
{
    return QStringLiteral("File error alert. Torrent: \"%2\". File: \"/d/%2\". Reason: \"%1 "
                          "file_open (/d/%2) error: %3\"")
        .arg(prefix, name, error);
}

QVariantMap problemOf(const TorrentModel &model, const QString &hash)
{
    return model.data(model.index(model.indexOfHash(hash)), TorrentModel::ProblemRole).toMap();
}

QString causeOf(const TorrentModel &model, const QString &hash)
{
    return model.data(model.index(model.indexOfHash(hash)), TorrentModel::StatusCauseRole)
        .toString();
}

} // namespace

class TestProblemLog : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void anErroredTorrentGetsItsLine();
    void noLineSaysNotLogged();
    void aHybridErroredAfterACheckIsLibtorrentsHybridError();
    void aLineFromAnEarlierErrorIsNotThisOnes();
    void aLineFromBeforeATorrentWasAddedIsNotItsReason();
    void leavingErrorDropsTheProblem();
    void repeatedLinesAreCounted();
    void missingFilesGetsTheRestoreLine();
    void noticeOnlyForErrorsWhileWatching();
    void aStartFromOmaseedThatFailsAlikeIsQuiet();
    void aFullUpdateReadsTheLogAgain();
    void healthyTorrentsAreLeftAlone();
    void withoutALogTheTorrentsOwnWordsAreRead();
    void linesNamingKeepsThree();

private:
    TorrentModel *m_model = nullptr;
    ProblemLog *m_log = nullptr;
};

void TestProblemLog::init()
{
    m_model = new TorrentModel;
    m_log = new ProblemLog;
    m_log->setTorrents(m_model);
    qbtfeed::full(*m_model,
                  {{kA, torrent(QStringLiteral("a.bin"), QStringLiteral("error"))},
                   {kB, torrent(QStringLiteral("b.txt"), QStringLiteral("stalledUP"))}});
    m_log->onSynced(true);
}

void TestProblemLog::cleanup()
{
    delete m_log;
    delete m_model;
}

void TestProblemLog::anErroredTorrentGetsItsLine()
{
    QSignalSpy changed(m_model, &TorrentModel::problemsChanged);
    qbtfeed::entries(*m_log,
                     {entry(30,
                            fileError(QStringLiteral("ad91d5"),
                                      QStringLiteral("a.bin"),
                                      QStringLiteral("Permission denied")))});
    QCOMPARE(m_log->lastId(), 30);
    QCOMPARE(changed.count(), 1);

    const QVariantMap problem = problemOf(*m_model, kA);
    QCOMPARE(problem.value(QStringLiteral("found")).toBool(), true);
    QCOMPARE(problem.value(QStringLiteral("headline")).toString(),
             QStringLiteral("Can't write to its save folder"));
    QCOMPARE(problem.value(QStringLiteral("detail")).toString(),
             QStringLiteral("Permission denied, opening a.bin"));
    QCOMPARE(problem.value(QStringLiteral("folder")).toString(), QStringLiteral("/d"));
    QCOMPARE(problem.value(QStringLiteral("count")).toInt(), 1);
    QVERIFY(problem.value(QStringLiteral("line")).toString().startsWith(u"File error alert."));
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("no access"));

    // The same read again changes nothing.
    qbtfeed::entries(*m_log, {});
    QCOMPARE(changed.count(), 1);
}

void TestProblemLog::noLineSaysNotLogged()
{
    qbtfeed::entries(*m_log, {entry(3, QStringLiteral("WebUI: Now listening on IP: 127.0.0.1"))});
    QCOMPARE(m_log->lineCount(), 0);
    const QVariantMap problem = problemOf(*m_model, kA);
    QCOMPARE(problem.value(QStringLiteral("found")).toBool(), false);
    QCOMPARE(problem.value(QStringLiteral("headline")).toString(),
             QStringLiteral("qBittorrent didn't log a reason"));
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("error"));
}

void TestProblemLog::aHybridErroredAfterACheckIsLibtorrentsHybridError()
{
    // Board 44 §2 (C17 D3, #115): nothing is logged; a hybrid that errors right after a check
    // is torrent_inconsistent_hashes, and "add it again" is the one way out.
    const QString hybrid = QStringLiteral("c0ffee0000000000000000000000000000000000");
    const QString v1 = QStringLiteral("d00d000000000000000000000000000000000000");
    QJsonObject h = torrent(QStringLiteral("h.bin"), QStringLiteral("checkingUP"));
    h.insert(QStringLiteral("infohash_v1"), hybrid);
    h.insert(QStringLiteral("infohash_v2"), QStringLiteral("aa").repeated(32));
    QJsonObject plain = torrent(QStringLiteral("v.bin"), QStringLiteral("stalledUP"));
    plain.insert(QStringLiteral("infohash_v1"), v1);
    qbtfeed::partial(*m_model, QJsonObject{{hybrid, h}, {v1, plain}}, {});
    m_log->onSynced(false);
    // omaseed asked for the v1 torrent's recheck itself; the hybrid was seen checking.
    m_log->noteRechecked({v1});
    qbtfeed::partial(
        *m_model,
        QJsonObject{{hybrid, QJsonObject{{QStringLiteral("state"), QStringLiteral("error")}}},
                    {v1, QJsonObject{{QStringLiteral("state"), QStringLiteral("error")}}}},
        {});
    m_log->onSynced(false);
    qbtfeed::entries(*m_log, {entry(3, QStringLiteral("WebUI: Now listening on IP: 127.0.0.1"))});

    const QVariantMap problem = problemOf(*m_model, hybrid);
    QCOMPARE(problem.value(QStringLiteral("causeKey")).toString(), QStringLiteral("hybridRecheck"));
    QCOMPARE(problem.value(QStringLiteral("actions")).toStringList(),
             QStringList{QStringLiteral("addAgain")});
    // A v1-only torrent is never that error, rechecked or not.
    QCOMPARE(problemOf(*m_model, v1).value(QStringLiteral("causeKey")).toString(),
             QStringLiteral("notLogged"));
    // A hybrid that errored with no check before it says nothing new.
    QCOMPARE(problemOf(*m_model, kA).value(QStringLiteral("causeKey")).toString(),
             QStringLiteral("notLogged"));
}

// #396: errored on a full disk, fixed and seeding since; a recheck then ends in libtorrent's hybrid
// error, which is never logged. The old line said the disk was full.
void TestProblemLog::aLineFromAnEarlierErrorIsNotThisOnes()
{
    const auto state = [this](const QString &now) {
        QJsonObject h = torrent(QStringLiteral("a.bin"), now);
        h.insert(QStringLiteral("infohash_v1"), kA);
        h.insert(QStringLiteral("infohash_v2"), QStringLiteral("ad91d5").leftJustified(64, u'0'));
        qbtfeed::partial(*m_model, QJsonObject{{kA, h}}, {});
        m_log->onSynced(false);
    };
    const QString full = fileError(QStringLiteral("ad91d5"),
                                   QStringLiteral("a.bin"),
                                   QStringLiteral("No space left on device"));
    qbtfeed::entries(*m_log, {entry(1, full)});
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("disk full"));
    state(QStringLiteral("stalledUP"));
    state(QStringLiteral("checkingUP"));
    state(QStringLiteral("error"));
    qbtfeed::entries(*m_log, {entry(3, QStringLiteral("WebUI: Now listening on IP: 127.0.0.1"))});
    QCOMPARE(problemOf(*m_model, kA).value(QStringLiteral("causeKey")).toString(),
             QStringLiteral("hybridRecheck"));

    // The disk is full again: said, and that it isn't the first time.
    qbtfeed::entries(*m_log, {entry(4, full)});
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("disk full"));
    QCOMPARE(problemOf(*m_model, kA).value(QStringLiteral("count")).toInt(), 2);
}

void TestProblemLog::aLineFromBeforeATorrentWasAddedIsNotItsReason()
{
    QJsonObject again = torrent(QStringLiteral("a.bin"), QStringLiteral("error"));
    again.insert(QStringLiteral("added_on"), 1791928476); // a second after the line
    qbtfeed::partial(*m_model, QJsonObject{{kA, again}}, {});
    m_log->onSynced(false);
    qbtfeed::entries(*m_log,
                     {entry(1,
                            fileError(QStringLiteral("ad91d5"),
                                      QStringLiteral("a.bin"),
                                      QStringLiteral("No space left on device")))});
    QCOMPARE(problemOf(*m_model, kA).value(QStringLiteral("causeKey")).toString(),
             QStringLiteral("notLogged"));
}

void TestProblemLog::leavingErrorDropsTheProblem()
{
    qbtfeed::entries(*m_log,
                     {entry(1,
                            fileError(QStringLiteral("ad91d5"),
                                      QStringLiteral("a.bin"),
                                      QStringLiteral("No space left on device")))});
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("disk full"));

    qbtfeed::partial(*m_model,
                     {{kA, QJsonObject{{QStringLiteral("state"), QStringLiteral("downloading")}}}},
                     {});
    m_log->onSynced(false);
    QVERIFY(problemOf(*m_model, kA).isEmpty());
    QVERIFY(causeOf(*m_model, kA).isEmpty());
}

void TestProblemLog::repeatedLinesAreCounted()
{
    const QString line = fileError(
        QStringLiteral("ad91d5"), QStringLiteral("a.bin"), QStringLiteral("Permission denied"));
    qbtfeed::entries(*m_log, {entry(1, line), entry(2, line)});
    QCOMPARE(problemOf(*m_model, kA).value(QStringLiteral("count")).toInt(), 2);
}

void TestProblemLog::missingFilesGetsTheRestoreLine()
{
    qbtfeed::partial(*m_model,
                     {{kB, QJsonObject{{QStringLiteral("state"), QStringLiteral("missingFiles")}}}},
                     {});
    m_log->onSynced(false);
    qbtfeed::entries(*m_log,
                     {entry(28,
                            QStringLiteral("Failed to restore torrent. Files were probably "
                                           "moved or storage isn't accessible. Torrent: "
                                           "\"b.txt\". Reason: \"81f2da fast resume "
                                           "rejected. file_stat(/d/b.txt): mismatching file "
                                           "size\""))});
    const QVariantMap problem = problemOf(*m_model, kB);
    QCOMPARE(problem.value(QStringLiteral("missingFiles")).toBool(), true);
    QCOMPARE(problem.value(QStringLiteral("actions")).toStringList(),
             (QStringList{QStringLiteral("location"), QStringLiteral("recheck")}));
    QCOMPARE(causeOf(*m_model, kB), QStringLiteral("missing files"));
}

void TestProblemLog::noticeOnlyForErrorsWhileWatching()
{
    QSignalSpy errored(m_log, &ProblemLog::torrentErrored);
    // kA was already errored at the first sync: no notice for it.
    qbtfeed::entries(*m_log, {});
    QCOMPARE(errored.count(), 0);

    qbtfeed::partial(
        *m_model, {{kB, QJsonObject{{QStringLiteral("state"), QStringLiteral("error")}}}}, {});
    m_log->onSynced(false);
    QCOMPARE(errored.count(), 0); // waits for the log to say why
    qbtfeed::entries(*m_log,
                     {entry(40,
                            fileError(QStringLiteral("81f2da"),
                                      QStringLiteral("b.txt"),
                                      QStringLiteral("Read-only file system")))});
    QCOMPARE(errored.count(), 1);
    QCOMPARE(errored.at(0).at(0).toString(), kB);
    QCOMPARE(errored.at(0).at(1).toString(), QStringLiteral("b.txt"));
    QCOMPARE(errored.at(0).at(2).value<TorrentProblem>().cause, QStringLiteral("read-only"));

    // Once per entry into error, not once per read.
    qbtfeed::entries(*m_log, {});
    QCOMPARE(errored.count(), 1);
}

// DECISIONS C39 (#255): after omaseed starts an errored torrent, the same error again, before
// the torrent has worked, sends no notice. A different error, an error after it worked, or
// one after a start from elsewhere, does.
void TestProblemLog::aStartFromOmaseedThatFailsAlikeIsQuiet()
{
    const auto state = [this](const QString &value) {
        qbtfeed::partial(*m_model, {{kB, QJsonObject{{QStringLiteral("state"), value}}}}, {});
        m_log->onSynced(false);
    };
    const QString error = QStringLiteral("error");
    QSignalSpy errored(m_log, &ProblemLog::torrentErrored);
    state(error);
    qbtfeed::entries(*m_log,
                     {entry(40,
                            fileError(QStringLiteral("81f2da"),
                                      QStringLiteral("b.txt"),
                                      QStringLiteral("Permission denied")))});
    QCOMPARE(errored.count(), 1);

    // `p`: out of error, checking and queued (not working yet), then the same error again.
    m_log->noteStarted({kB});
    state(QStringLiteral("checkingDL"));
    state(QStringLiteral("queuedDL"));
    state(error);
    qbtfeed::entries(*m_log,
                     {entry(41,
                            fileError(QStringLiteral("81f2da"),
                                      QStringLiteral("b.txt"),
                                      QStringLiteral("Permission denied")))});
    QCOMPARE(errored.count(), 1);
    QCOMPARE(causeOf(*m_model, kB), QStringLiteral("no access")); // the row still says it

    // Started again, and it fails another way: news.
    m_log->noteStarted({kB});
    state(QStringLiteral("checkingDL"));
    state(error);
    qbtfeed::entries(*m_log,
                     {entry(42,
                            fileError(QStringLiteral("81f2da"),
                                      QStringLiteral("b.txt"),
                                      QStringLiteral("No space left on device")))});
    QCOMPARE(errored.count(), 2);
    QCOMPARE(errored.at(1).at(2).value<TorrentProblem>().cause, QStringLiteral("disk full"));

    // Started, and it worked (stalled counts) before the same error came back: news.
    m_log->noteStarted({kB});
    state(QStringLiteral("stalledDL"));
    state(error);
    qbtfeed::entries(*m_log, {});
    QCOMPARE(errored.count(), 3);

    // Started from elsewhere (nothing noted): the same error again is news.
    state(QStringLiteral("checkingDL"));
    state(error);
    qbtfeed::entries(*m_log, {});
    QCOMPARE(errored.count(), 4);

    // A start of a torrent not in error keeps nothing.
    state(QStringLiteral("stoppedDL"));
    m_log->noteStarted({kB});
    state(error);
    qbtfeed::entries(*m_log, {});
    QCOMPARE(errored.count(), 5);
}

// DECISIONS C25 K24: an engine with no log (Transmission). Nothing is read; an errored
// torrent's problem comes from its own text in the engine's name at the next sync, and its
// notice goes then, once.
void TestProblemLog::withoutALogTheTorrentsOwnWordsAreRead()
{
    using omaseed::core::Torrent;
    using omaseed::core::TorrentField;
    const auto said = [this](const QString &hash, const QString &state, const QString &text) {
        QList<omaseed::core::TorrentPatch> patches = omaseed::core::QbtTranslate::torrents(
            {{hash, QJsonObject{{QStringLiteral("state"), state}}}});
        patches[0].set(&Torrent::errorMessage, TorrentField::ErrorMessage, text);
        m_model->applyPartial(patches, {});
    };
    said(kA, QStringLiteral("error"), QStringLiteral("Permission denied (13)"));
    QSignalSpy errored(m_log, &ProblemLog::torrentErrored);
    m_log->setEngine(QStringLiteral("Transmission"), false);
    QVariantMap problem = problemOf(*m_model, kA);
    QCOMPARE(problem.value(QStringLiteral("engine")).toString(), QStringLiteral("Transmission"));
    QCOMPARE(problem.value(QStringLiteral("headline")).toString(),
             QStringLiteral("Transmission can't write to its save folder"));
    QCOMPARE(problem.value(QStringLiteral("line")).toString(),
             QStringLiteral("Permission denied (13)"));
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("no access"));
    QCOMPARE(errored.count(), 0); // in error when first seen: no notice

    // A torrent going into error while watched: its words and its notice at the next sync.
    said(kB, QStringLiteral("error"), QStringLiteral("No space left on device (28)"));
    m_log->onSynced(false);
    QCOMPARE(problemOf(*m_model, kB).value(QStringLiteral("headline")).toString(),
             QStringLiteral("The disk is full"));
    QCOMPARE(errored.count(), 1);
    QCOMPARE(errored.at(0).at(0).toString(), kB);
    QCOMPARE(errored.at(0).at(2).value<TorrentProblem>().engine, QStringLiteral("Transmission"));
    m_log->onSynced(false);
    QCOMPARE(errored.count(), 1);
    QCOMPARE(m_log->lastId(), -1); // never read

    // Out of error: the problem goes.
    said(kB, QStringLiteral("stalledUP"), QString());
    m_log->onSynced(false);
    QVERIFY(problemOf(*m_model, kB).isEmpty());

    // Back on qBittorrent's log, the engine's words go until the log says why.
    m_log->setEngine(QStringLiteral("qBittorrent"), true);
    QVERIFY(problemOf(*m_model, kA).isEmpty());
}

void TestProblemLog::aFullUpdateReadsTheLogAgain()
{
    qbtfeed::entries(*m_log, {entry(33, QStringLiteral("x"))});
    QCOMPARE(m_log->lastId(), 33);
    qbtfeed::full(*m_model, {{kA, torrent(QStringLiteral("a.bin"), QStringLiteral("error"))}});
    m_log->onSynced(true);
    QCOMPARE(m_log->lastId(), -1);
    QVERIFY(problemOf(*m_model, kA).isEmpty()); // until the log has been read again
    qbtfeed::entries(*m_log,
                     {entry(28,
                            fileError(QStringLiteral("ad91d5"),
                                      QStringLiteral("a.bin"),
                                      QStringLiteral("Permission denied")))});
    QCOMPARE(causeOf(*m_model, kA), QStringLiteral("no access"));
}

void TestProblemLog::healthyTorrentsAreLeftAlone()
{
    qbtfeed::entries(*m_log,
                     {entry(1,
                            fileError(QStringLiteral("81f2da"),
                                      QStringLiteral("b.txt"),
                                      QStringLiteral("Permission denied")))});
    QVERIFY(problemOf(*m_model, kB).isEmpty());
    QVERIFY(causeOf(*m_model, kB).isEmpty());
}

// DECISIONS C45 V9: errors carries at most 3 of a torrent's lines, the newest last, with their
// level; another torrent's lines aren't among them.
void TestProblemLog::linesNamingKeepsThree()
{
    QJsonArray lines;
    for (int id = 10; id < 15; ++id)
        lines.append(entry(id,
                           fileError(QStringLiteral("ad91d5"),
                                     QStringLiteral("a.bin"),
                                     QStringLiteral("Permission denied"))));
    QJsonObject critical = entry(15,
                                 fileError(QStringLiteral("81f2da"),
                                           QStringLiteral("b.txt"),
                                           QStringLiteral("Permission denied")));
    critical.insert(QStringLiteral("type"), 8);
    lines.append(critical);
    qbtfeed::entries(*m_log, lines);

    const auto a = m_log->linesNaming(QStringLiteral("a.bin"), QStringLiteral("ad91d5"), 3);
    QCOMPARE(a.size(), 3);
    QCOMPARE(a.at(0).id, 12);
    QCOMPARE(a.at(2).id, 14);
    QCOMPARE(a.at(2).type, 4);
    QCOMPARE(a.at(2).timestamp, qint64(1791928475));
    const auto b = m_log->linesNaming(QStringLiteral("b.txt"), QStringLiteral("81f2da"), 3);
    QCOMPARE(b.size(), 1);
    QCOMPARE(b.at(0).type, 8);
    QVERIFY(m_log->linesNaming(QStringLiteral("c.bin"), QStringLiteral("000000"), 3).isEmpty());
}

QTEST_GUILESS_MAIN(TestProblemLog)
#include "tst_problemlog.moc"
