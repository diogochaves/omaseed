// AltPresets (DECISIONS C32 D8 a) without a server: the presets per server, Settings' keys
// (the turtle at rest is the server's set, a saved copy while a burst runs), the burst's
// length, and a start that finds a burst whose set someone else changed. What a burst does
// with a server that refuses, is away or is edited goes against a stand-in (#395); the other
// writes are tst_altpresets_live's, against the playground.

#include "FakeHttp.hpp"

#include "core/AltPresets.hpp"
#include "core/GlobalState.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>
#include <QTimeZone>
#include <QUrlQuery>

#include <ctime>

using namespace omaseed::core;

class TestAltPresets : public QObject
{
    Q_OBJECT

private slots:
    void turtleIsTheServersSetAtRest();
    void burstKeysStayHereByServer();
    void aRunningBurstKeepsTheTurtleAside();
    void aSetSomeoneElseWroteIsForgotten();
    void oneLimitSomeoneElseWroteStaysAfterARestart();
    void aSetAnEngineRoundedIsStillBursts();
    void offsLimitsAndWhatABurstHandsBackTo();
    void anEndTheServerRefusedIsSentAgain();
    void aBurstHalfEndedIsStartedAgain_data();
    void aBurstHalfEndedIsStartedAgain();
    void anEndWithTheServerAwayWaitsForIt();
    void aBurstLeftWithNoEndIsEndedOnceTheServerTakesIt();
    void aTurtleTypedWhileABurstEndsIsTheOneWrittenBack();
    void aBurstKeepsTheTurtleTheServerHasNow();
    void aBurstWhoseTurtleCantBeReadDoesNotStart();
    void aPickMadeWhileTheTurtleIsReadWins();
    void aPickTheServerRefusedHasNotLanded();
    void aModeTakenWithoutAnAnswerIsNotFlippedBack();
    void anEditOfTheServerFlipsNothingBack();
    void aServerWithoutTheModeCallIsFlipped();
    void aBurstEndsAtItsTimeAfterASuspend();
    void aBurstsEndIsOneMomentInAnyZone();
    void anEditedServersSetIsLookedAtAgain();
    void aSetChosenElsewhereDuringABurstStays_data();
    void aSetChosenElsewhereDuringABurstStays();
    void eachLimitChosenElsewhereStaysByItself();
    void aChosenSetStaysWhileItsEndIsOwed();
    void theBurstsOwnSetIsKnownHoweverItGotThere();
    void anEndThatCantReadTheSetIsOwed();
    void aQuitBeforeTheSetIsReadWritesNothing();
    void aBurstPickedAgainKeepsWhatWasChosenElsewhere_data();
    void aBurstPickedAgainKeepsWhatWasChosenElsewhere();
    void aBurstPickedAgainThatCantReadTheSetWritesNothing();
    void aTurtleTypedWhileABurstStartsAgainWins();
    void aBurstPickedWhileItsEndIsOnItsWayKeepsTheTurtle_data();
    void aBurstPickedWhileItsEndIsOnItsWayKeepsTheTurtle();
};

namespace {

QVariantMap serverValues(qint64 altDl, qint64 altUp)
{
    return {{QStringLiteral("alt_dl_limit"), altDl},
            {QStringLiteral("alt_up_limit"), altUp},
            {QStringLiteral("dl_limit"), 0},
            {QStringLiteral("up_limit"), 4 * 1024 * 1024}};
}

QJsonObject runningStore(qint64 dl, qint64 up)
{
    return {{QStringLiteral("public"),
             QJsonObject{{QStringLiteral("running"),
                          QJsonObject{{QStringLiteral("turtleDl"), 300 * 1024},
                                      {QStringLiteral("turtleUp"), 50 * 1024},
                                      {QStringLiteral("dl"), dl},
                                      {QStringLiteral("up"), up},
                                      {QStringLiteral("until"), QString()}}}}}};
}

/// A qBittorrent's alternative set and mode, and the presets on it as App has them. A path in
/// `refused` answers with that status instead.
struct Stand
{
    fakehttp::FakeServer server;
    QJsonObject set = QJsonObject::fromVariantMap(serverValues(300 * 1024, 50 * 1024));
    bool on = false;
    QHash<QByteArray, int> refused;
    QStringList posts;

    QbtEngine engine;
    ServerPreferences prefs{&engine};
    GlobalState state;
    AltPresets presets;
    QDateTime now = QDateTime(QDate(2026, 12, 8), QTime(13, 0));

    explicit Stand(const QJsonObject &store = {})
    {
        server.setHandler([this](const fakehttp::Recorded &request, int) {
            const QByteArray path = request.target.mid(int(sizeof("/api/v2/")) - 1);
            const QUrlQuery form(QString::fromUtf8(request.body));
            if (request.method == "POST")
                posts << QString::fromLatin1(path);
            if (const int status = refused.value(path); status != 0)
                return fakehttp::httpResponse(status, "No", "no");
            if (path == "app/preferences")
                return fakehttp::httpResponse(
                    200, "OK", QJsonDocument(set).toJson(QJsonDocument::Compact));
            if (path == "app/setPreferences") {
                const QJsonObject changes =
                    QJsonDocument::fromJson(
                        form.queryItemValue(QStringLiteral("json"), QUrl::FullyDecoded).toUtf8())
                        .object();
                for (auto it = changes.constBegin(); it != changes.constEnd(); ++it)
                    set.insert(it.key(), it.value());
            } else if (path == "transfer/setSpeedLimitsMode") {
                on = form.queryItemValue(QStringLiteral("mode")) == QLatin1String("1");
            } else if (path == "transfer/toggleSpeedLimitsMode") {
                on = !on;
            }
            return fakehttp::httpResponse(200, "OK", "");
        });
        engine.setMaxRetries(0);
        engine.setBaseUrl(server.url());
        presets.setClock([this]() { return now; });
        presets.setTick(50);
        presets.setClient(&engine);
        presets.setPreferences(&prefs);
        presets.setGlobalState(&state);
        presets.setStore(store);
        presets.setServer(QStringLiteral("public"));
        state.setConnected(true);
        prefs.reload();
        [this]() { QTRY_VERIFY(prefs.isLoaded()); }();
    }

    qint64 dl() const { return set.value(QStringLiteral("alt_dl_limit")).toInteger(); }
    qint64 up() const { return set.value(QStringLiteral("alt_up_limit")).toInteger(); }
    bool holdsBurst() const { return on && dl() == 0 && up() == AltPresets::kDefaultBurstUp; }
    bool holdsTurtle() const { return dl() == 300 * 1024 && up() == 50 * 1024; }
    /// The server's word on the mode, as the sync has it.
    void synced()
    {
        ServerStatePatch patch;
        patch.altSpeedLimits = on;
        state.applyServerState(patch);
    }

    void burst(int minutes)
    {
        QSignalSpy landed(&presets, &AltPresets::picked);
        QVERIFY(presets.pickFor(QStringLiteral("burst"), minutes));
        QTRY_COMPARE(landed.count(), 1);
        QVERIFY(holdsBurst());
        QTRY_VERIFY(!prefs.isLoading());
        synced();
        posts.clear();
    }
};

} // namespace

void TestAltPresets::turtleIsTheServersSetAtRest()
{
    ServerPreferences prefs(nullptr);
    GlobalState state;
    AltPresets presets;
    presets.setPreferences(&prefs);
    presets.setGlobalState(&state);
    QVERIFY(!presets.isLoaded());
    QVERIFY(!presets.has(QStringLiteral("burst_up_limit")));
    QVERIFY(!presets.pick(QStringLiteral("burst"))); // no server, no client

    presets.setServer(QStringLiteral("public"));
    prefs.setOffline(serverValues(-1, 50 * 1024));
    QVERIFY(presets.isLoaded());
    QCOMPARE(presets.current(), QStringLiteral("off"));
    QCOMPARE(presets.turtleDl(), 0); // -1, no limit
    QCOMPARE(presets.turtleUp(), 50 * 1024);
    QCOMPARE(presets.values().value(QStringLiteral("alt_up_limit")).toLongLong(), 50 * 1024);
    // Burst's defaults: ↓ no limit, ↑ 2 MB/s, for an hour; A turns turtle on first.
    QCOMPARE(presets.burstDl(), 0);
    QCOMPARE(presets.burstUp(), AltPresets::kDefaultBurstUp);
    QCOMPARE(presets.burstMinutes(), 60);
    QCOMPARE(presets.lastPick(), QStringLiteral("turtle"));
    QVERIFY(!presets.burstOn());
    QVERIFY(presets.owns({{QStringLiteral("alt_dl_limit"), 1}}));
    QVERIFY(!presets.owns({{QStringLiteral("dl_limit"), 1}}));

    // At rest the turtle's keys go to the server's preferences.
    QSignalSpy posted(&prefs, &ServerPreferences::posted);
    presets.apply({{QStringLiteral("alt_dl_limit"), 200 * 1024}});
    QCOMPARE(posted.count(), 1);
    QCOMPARE(presets.turtleDl(), 200 * 1024);
}

void TestAltPresets::burstKeysStayHereByServer()
{
    ServerPreferences prefs(nullptr);
    prefs.setOffline(serverValues(300 * 1024, 50 * 1024));
    GlobalState state;
    AltPresets presets;
    presets.setPreferences(&prefs);
    presets.setGlobalState(&state);
    presets.setServer(QStringLiteral("public"));
    QSignalSpy stored(&presets, &AltPresets::storeChanged);
    QSignalSpy posted(&prefs, &ServerPreferences::posted);

    presets.apply(
        {{QStringLiteral("burst_up_limit"), 1024 * 1024}, {QStringLiteral("burst_minutes"), 30}});
    QCOMPARE(posted.count(), 0);
    QCOMPARE(stored.count(), 1);
    QCOMPARE(presets.burstUp(), 1024 * 1024);
    QCOMPARE(presets.burstMinutes(), 30);
    // Lengths are the three the choice offers; anything else is the hour.
    presets.setBurstMinutes(45);
    QCOMPARE(presets.burstMinutes(), 60);
    presets.setBurstMinutes(0);
    QCOMPARE(presets.burstMinutes(), 0);

    // Another server has its own.
    presets.setServer(QStringLiteral("private"));
    QCOMPARE(presets.burstUp(), AltPresets::kDefaultBurstUp);
    presets.setServer(QStringLiteral("public"));
    QCOMPARE(presets.burstUp(), 1024 * 1024);

    // And it comes back from state.json.
    AltPresets again;
    again.setStore(presets.store());
    again.setServer(QStringLiteral("public"));
    QCOMPARE(again.burstUp(), 1024 * 1024);
    QCOMPARE(again.burstMinutes(), 0);
}

void TestAltPresets::aRunningBurstKeepsTheTurtleAside()
{
    ServerPreferences prefs(nullptr);
    // The set holds burst's limits.
    prefs.setOffline(serverValues(0, 2 * 1024 * 1024));
    GlobalState state;
    AltPresets presets;
    presets.setPreferences(&prefs);
    presets.setGlobalState(&state);
    presets.setStore(runningStore(0, 2 * 1024 * 1024));
    presets.setServer(QStringLiteral("public"));
    QVERIFY(presets.burstOn());
    QVERIFY(!presets.burstUntil().isValid());           // until it is stopped
    QCOMPARE(presets.current(), QStringLiteral("off")); // the server isn't on them (yet)
    QCOMPARE(presets.turtleDl(), 300 * 1024);
    QCOMPARE(presets.values().value(QStringLiteral("alt_dl_limit")).toLongLong(), 300 * 1024);

    // Settings' turtle rows write the saved copy, not the server.
    QSignalSpy posted(&prefs, &ServerPreferences::posted);
    presets.apply({{QStringLiteral("alt_up_limit"), 64 * 1024}});
    QCOMPARE(posted.count(), 0);
    QCOMPARE(presets.turtleUp(), 64 * 1024);
}

void TestAltPresets::aSetSomeoneElseWroteIsForgotten()
{
    ServerPreferences prefs(nullptr);
    prefs.setOffline(serverValues(123 * 1024, 60 * 1024));
    GlobalState state;
    state.setConnected(true);
    AltPresets presets;
    presets.setPreferences(&prefs);
    presets.setGlobalState(&state);
    QSignalSpy stored(&presets, &AltPresets::storeChanged);
    presets.setStore(runningStore(0, 2 * 1024 * 1024));
    presets.setServer(QStringLiteral("public"));
    // The set isn't burst's any more: nothing to write back, the record goes.
    QVERIFY(!presets.burstOn());
    QCOMPARE(stored.count(), 1);
    QCOMPARE(presets.turtleDl(), 123 * 1024);

    // An end that landed as omaseed quit: the turtle's own set, one limit of it burst's too.
    prefs.setOffline(serverValues(300 * 1024, 50 * 1024));
    presets.setStore(runningStore(300 * 1024, 2 * 1024 * 1024));
    QVERIFY(!presets.burstOn());
}

// C85 RC4, BU5: each limit by itself at a start and after an edit too, as at a burst's own end. The
// pair whole, burst's 2 MB/s was left as the person's turtle.
void TestAltPresets::oneLimitSomeoneElseWroteStaysAfterARestart()
{
    // As left by a crash, with a download limit chosen since.
    Stand back;
    back.burst(60);
    back.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
    back.presets.leaveServer();
    back.prefs.reset();
    back.state.setConnected(false);
    back.presets.setStore(back.presets.store());
    back.state.setConnected(true);
    back.prefs.reload();
    QTRY_VERIFY(back.prefs.isLoaded());
    QVERIFY(back.presets.burstOn()); // its time hasn't come
    QCOMPARE(back.presets.turtleDl(), 900 * 1024);
    QVERIFY(back.posts.isEmpty());
    back.now = back.now.addSecs(61 * 60);
    QTRY_VERIFY_WITH_TIMEOUT(!back.presets.burstOn(), 3000);
    QCOMPARE(back.dl(), 900 * 1024);
    QCOMPARE(back.up(), 50 * 1024);
    QVERIFY(!back.on);
}

// C25 K20: Transmission keeps kB/s of 1000 bytes, so burst's 2 MiB/s reads back as 2098 kB/s.
// That is still burst's set: the burst is ended (here it can't be, with no client, so it is
// kept), not forgotten.
void TestAltPresets::aSetAnEngineRoundedIsStillBursts()
{
    ServerPreferences prefs(nullptr);
    prefs.setOffline(serverValues(0, 2098 * 1000));
    GlobalState state;
    state.setConnected(true);
    AltPresets presets;
    presets.setPreferences(&prefs);
    presets.setGlobalState(&state);
    QSignalSpy stored(&presets, &AltPresets::storeChanged);
    presets.setStore(runningStore(0, 2 * 1024 * 1024));
    presets.setServer(QStringLiteral("public"));
    QVERIFY(presets.burstOn());
    QCOMPARE(stored.count(), 0);
    QCOMPARE(presets.turtleDl(), 300 * 1024);
}

// DECISIONS C67 WT1: off's limits are the server's global set; a burst hands back to what
// the schedule has at its end (a running one's `until`, else one picked now for the server's
// length, else now). WT2: pickFor needs a server and a client, as pick does, and refuses a
// negative length.
void TestAltPresets::offsLimitsAndWhatABurstHandsBackTo()
{
    ServerPreferences prefs(nullptr);
    QVariantMap values = serverValues(300 * 1024, 50 * 1024);
    values.insert({{QStringLiteral("scheduler_enabled"), true},
                   {QStringLiteral("schedule_from_hour"), 23},
                   {QStringLiteral("schedule_from_min"), 0},
                   {QStringLiteral("schedule_to_hour"), 7},
                   {QStringLiteral("schedule_to_min"), 0},
                   {QStringLiteral("scheduler_days"), 0}});
    GlobalState state;
    AltPresets presets;
    const QDateTime at(QDate(2026, 12, 8), QTime(22, 20));
    presets.setClock([at]() { return at; });
    presets.setPreferences(&prefs);
    presets.setGlobalState(&state);
    QCOMPARE(presets.burstThen(), QStringLiteral("normal")); // nothing read
    QVERIFY(!presets.pickFor(QStringLiteral("burst"), 30));  // no server, no client
    presets.setServer(QStringLiteral("public"));
    prefs.setOffline(values);
    QVERIFY(!presets.pickFor(QStringLiteral("burst"), -1));

    QCOMPARE(presets.offDl(), 0);
    QCOMPARE(presets.offUp(), 4 * 1024 * 1024);
    // An hour from 22:20 is in the schedule's 23:00–07:00; half an hour isn't.
    QCOMPARE(presets.burstThen(), QStringLiteral("turtle"));
    presets.setBurstMinutes(30);
    QCOMPARE(presets.burstThen(), QStringLiteral("normal"));
    presets.setBurstMinutes(0); // until stopped: the schedule now
    QCOMPARE(presets.burstThen(), QStringLiteral("normal"));

    // A running burst: its own end decides.
    QJsonObject store = runningStore(0, 2 * 1024 * 1024);
    QJsonObject entry = store.value(QStringLiteral("public")).toObject();
    QJsonObject run = entry.value(QStringLiteral("running")).toObject();
    run.insert(QStringLiteral("until"), at.addSecs(2 * 3600).toString(Qt::ISODate));
    entry.insert(QStringLiteral("running"), run);
    store.insert(QStringLiteral("public"), entry);
    presets.setStore(store);
    QVERIFY(presets.burstOn());
    QCOMPARE(presets.burstThen(), QStringLiteral("turtle"));
}

// #395: the server refuses the write back at the burst's end, then takes it: the burst is ended
// then, not left on until the next start.
void TestAltPresets::anEndTheServerRefusedIsSentAgain()
{
    // Both halves, and each alone.
    const QList<QByteArrayList> halves{
        {"app/setPreferences", "transfer/setSpeedLimitsMode"},
        {"app/setPreferences"},
        {"transfer/setSpeedLimitsMode"},
    };
    for (const QByteArrayList &half : halves) {
        Stand at;
        at.burst(1);
        for (const QByteArray &path : half)
            at.refused.insert(path, 500);
        at.now = at.now.addSecs(61);
        at.presets.endBurst(); // its timer, a minute on
        QTRY_VERIFY(at.posts.size() >= 2);
        QTest::qWait(20);
        QVERIFY(at.presets.burstOn());
        at.refused.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
        QVERIFY(at.holdsTurtle());
        QVERIFY(!at.on);
        // Once it has landed nothing more is sent.
        const qsizetype sent = at.posts.size();
        QTest::qWait(150);
        QCOMPARE(at.posts.size(), sent);
    }
}

void TestAltPresets::aBurstHalfEndedIsStartedAgain_data()
{
    QTest::addColumn<bool>("picked");
    QTest::newRow("its time was up") << false;
    QTest::newRow("off was picked") << true;
}

// #395: its end wrote the turtle back and the mode was refused: more minutes picked then are a
// burst's, not the turtle's.
void TestAltPresets::aBurstHalfEndedIsStartedAgain()
{
    QFETCH(const bool, picked);
    Stand at;
    at.burst(1);
    at.presets.setTick(60 * 1000); // no second try meanwhile
    at.refused.insert("transfer/setSpeedLimitsMode", 500);
    if (picked)
        QVERIFY(at.presets.pick(QStringLiteral("off")));
    else
        at.presets.endBurst();
    QTRY_COMPARE(at.posts.size(), 2);
    QTRY_COMPARE(at.prefs.value(QStringLiteral("alt_dl_limit")).toLongLong(), 300 * 1024);
    QVERIFY(at.holdsTurtle());
    QCOMPARE(at.presets.current(), QStringLiteral("burst"));
    at.refused.clear();
    at.burst(60);
    QCOMPARE(at.presets.turtleDl(), 300 * 1024);
    QCOMPARE(at.presets.turtleUp(), 50 * 1024);
}

// #395: with the server away at the end nothing is sent into the void every tick; it is ended
// as soon as the server answers again.
void TestAltPresets::anEndWithTheServerAwayWaitsForIt()
{
    Stand at;
    at.burst(1);
    at.refused.insert("app/setPreferences", 503);
    at.refused.insert("transfer/setSpeedLimitsMode", 503);
    at.now = at.now.addSecs(61);
    at.presets.endBurst();
    at.state.setConnected(false);
    QTest::qWait(100);
    const qsizetype sent = at.posts.size();
    QVERIFY(sent >= 2);
    QTest::qWait(300);
    QCOMPARE(at.posts.size(), sent);
    QVERIFY(at.presets.burstOn());

    at.presets.setTick(60 * 1000); // the answer itself ends it, not the next tick
    QTest::qWait(100);
    at.refused.clear();
    at.state.setConnected(true);
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QVERIFY(at.holdsTurtle());
    QVERIFY(!at.on);
}

// A burst with no end that a crash left is ended at the next start (C32 D8 a), and a refusal
// then is not the last try either.
void TestAltPresets::aBurstLeftWithNoEndIsEndedOnceTheServerTakesIt()
{
    Stand at;
    at.burst(0);
    const QJsonObject left = at.presets.store();
    at.refused.insert("app/setPreferences", 500);
    at.presets.setStore(left); // as a start reads it
    QTRY_VERIFY(!at.posts.isEmpty());
    QTest::qWait(20);
    QVERIFY(at.presets.burstOn());
    at.refused.clear();
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QVERIFY(at.holdsTurtle());
}

// #395: limits typed while the turtle is on its way back are the turtle: they reach the server,
// and the burst is over.
void TestAltPresets::aTurtleTypedWhileABurstEndsIsTheOneWrittenBack()
{
    Stand at;
    at.burst(0);
    QSignalSpy landed(&at.presets, &AltPresets::picked);
    at.server.hold = true;
    QVERIFY(at.presets.pick(QStringLiteral("off")));
    // While the set is read (C85 RC4), then while the turtle is written.
    QTRY_COMPARE(at.server.heldCount(), 1);
    at.presets.apply({{QStringLiteral("alt_dl_limit"), 700 * 1024}});
    at.server.release();
    at.server.hold = true;
    QTRY_COMPARE(at.server.heldCount(), 2);
    QCOMPARE(at.dl(), 700 * 1024);
    at.presets.apply({{QStringLiteral("alt_up_limit"), 70 * 1024}});
    at.server.release();
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QCOMPARE(at.dl(), 700 * 1024);
    QCOMPARE(at.up(), 70 * 1024);
    QVERIFY(!at.on);
    QCOMPARE(landed.count(), 1);
}

// #395: the alternative limits changed elsewhere (qBittorrent's Web UI) since omaseed last read
// them: the turtle kept aside is what the server has at the pick, not what was last read.
void TestAltPresets::aBurstKeepsTheTurtleTheServerHasNow()
{
    Stand at;
    at.set.insert(QStringLiteral("alt_dl_limit"), 2048 * 1024);
    QCOMPARE(at.presets.turtleDl(), 300 * 1024);
    at.burst(60);
    QCOMPARE(at.presets.turtleDl(), 2048 * 1024);
    QCOMPARE(at.presets.turtleUp(), 50 * 1024);
    // Burst again as soon as it is over, before the preferences are read back: they still hold
    // burst's limits.
    qint64 lastRead = -1;
    const auto again = connect(&at.presets, &AltPresets::picked, this, [&](const QString &kind) {
        if (kind != QLatin1String("off"))
            return;
        lastRead = at.prefs.value(QStringLiteral("alt_up_limit")).toLongLong();
        QCOMPARE(at.dl(), 2048 * 1024);
        QVERIFY(at.presets.pick(QStringLiteral("burst")));
    });
    QVERIFY(at.presets.pick(QStringLiteral("off")));
    QTRY_COMPARE(lastRead, AltPresets::kDefaultBurstUp);
    QTRY_VERIFY(at.presets.burstOn());
    QCOMPARE(at.presets.turtleDl(), 2048 * 1024);
    QCOMPARE(at.presets.turtleUp(), 50 * 1024);
    disconnect(again);
}

// With nothing read there is no turtle to put back later: nothing is written, nothing kept.
void TestAltPresets::aBurstWhoseTurtleCantBeReadDoesNotStart()
{
    Stand at;
    at.refused.insert("app/preferences", 500);
    QSignalSpy landed(&at.presets, &AltPresets::picked);
    const qsizetype asked = at.server.requests.size();
    QVERIFY(at.presets.pick(QStringLiteral("burst")));
    QTRY_VERIFY(at.server.requests.size() > asked);
    QTest::qWait(100);
    QVERIFY(!at.presets.burstOn());
    QVERIFY(at.posts.isEmpty());
    QVERIFY(landed.isEmpty());
}

void TestAltPresets::aPickMadeWhileTheTurtleIsReadWins()
{
    Stand at;
    at.server.hold = true;
    QVERIFY(at.presets.pick(QStringLiteral("burst")));
    QTRY_COMPARE(at.server.heldCount(), 1);
    QVERIFY(at.presets.pick(QStringLiteral("turtle")));
    QTRY_COMPARE(at.server.heldCount(), 2);
    at.server.release();
    QTRY_VERIFY(at.on);
    QTest::qWait(100);
    QVERIFY(!at.presets.burstOn());
    QVERIFY(at.holdsTurtle());
}

// #395: picked() is what the notice waits for (C36 M9), so a pick the server refused never says it.
void TestAltPresets::aPickTheServerRefusedHasNotLanded()
{
    for (const bool burstFirst : {false, true}) {
        Stand at;
        if (burstFirst)
            at.burst(60);
        at.refused.insert("transfer/setSpeedLimitsMode", 500);
        QSignalSpy landed(&at.presets, &AltPresets::picked);
        QVERIFY(at.presets.pick(burstFirst ? QStringLiteral("off") : QStringLiteral("turtle")));
        QTRY_VERIFY(at.posts.contains(QStringLiteral("transfer/setSpeedLimitsMode")));
        QTest::qWait(100);
        QVERIFY(landed.isEmpty());
        QVERIFY(!at.posts.contains(QStringLiteral("transfer/toggleSpeedLimitsMode")));
        QCOMPARE(at.on, burstFirst); // as it was
        QCOMPARE(at.presets.burstOn(), burstFirst);
    }
}

// #395: a server too busy to answer in time still does what it was asked (measured on a stopped
// and resumed qBittorrent 5.3.1): flipping the mode after that would undo the pick.
void TestAltPresets::aModeTakenWithoutAnAnswerIsNotFlippedBack()
{
    Stand at;
    at.engine.setTimeout(std::chrono::milliseconds(150));
    at.server.hold = true;
    QVERIFY(at.presets.pick(QStringLiteral("turtle")));
    QTRY_VERIFY(at.on);
    QTest::qWait(400);
    QCOMPARE(at.posts, QStringList{QStringLiteral("transfer/setSpeedLimitsMode")});
    QVERIFY(at.on);
}

// The same for one cut off by an edit of the server's login (#395).
void TestAltPresets::anEditOfTheServerFlipsNothingBack()
{
    Stand at;
    at.server.hold = true;
    QVERIFY(at.presets.pick(QStringLiteral("turtle")));
    QTRY_VERIFY(at.on);
    at.server.hold = false;
    at.engine.clearAuth(); // as App applies the edit: what is in flight is dropped
    QTest::qWait(200);
    QVERIFY(!at.posts.contains(QStringLiteral("transfer/toggleSpeedLimitsMode")));
    QVERIFY(at.on);
}

// A qBittorrent without setSpeedLimitsMode answers 404: that one is flipped.
void TestAltPresets::aServerWithoutTheModeCallIsFlipped()
{
    Stand at;
    at.refused.insert("transfer/setSpeedLimitsMode", 404);
    QSignalSpy landed(&at.presets, &AltPresets::picked);
    QVERIFY(at.presets.pick(QStringLiteral("turtle")));
    QTRY_COMPARE(landed.count(), 1);
    QVERIFY(at.on);
    at.synced();

    // Its flip refused as well: the pick hasn't landed.
    at.refused.insert("transfer/toggleSpeedLimitsMode", 500);
    at.posts.clear();
    QVERIFY(at.presets.pick(QStringLiteral("off")));
    QTRY_COMPARE(at.posts.size(), 2);
    QTest::qWait(100);
    QCOMPARE(landed.count(), 1);
    QVERIFY(at.on);
}

// #395: Qt's timers stand still while the computer sleeps and the clock on the wall doesn't: the
// end is looked at every tick, so a burst whose time passed in a suspend ends soon after it.
void TestAltPresets::aBurstEndsAtItsTimeAfterASuspend()
{
    Stand at;
    at.burst(60);
    at.now = at.now.addSecs(59 * 60);
    QTest::qWait(150);
    QVERIFY(at.presets.burstOn());
    at.now = at.now.addSecs(4 * 3600); // asleep: no timer ran
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QVERIFY(at.holdsTurtle());
    QVERIFY(!at.on);
}

namespace {

/// The process's time zone for one test.
struct Zone
{
    QByteArray before = qgetenv("TZ");
    explicit Zone(const char *name) { set(name); }
    ~Zone()
    {
        if (before.isEmpty())
            qunsetenv("TZ");
        else
            qputenv("TZ", before);
        tzset();
    }
    void set(const char *name)
    {
        qputenv("TZ", name);
        tzset();
    }
};

} // namespace

// #395: an hour from 01:30 on the night the clocks go back is 01:30 again: the end is kept as a
// moment, not as a time of day, and a state.json from before is read as it was.
void TestAltPresets::aBurstsEndIsOneMomentInAnyZone()
{
    Zone zone("America/New_York");
    Stand at;
    // 2026-11-01 05:30 UTC, 01:30 EDT; an hour on it is 01:30 EST.
    const QDateTime first(QDate(2026, 11, 1), QTime(5, 30), QTimeZone::UTC);
    at.now = first.toLocalTime();
    QCOMPARE(at.now.time(), QTime(1, 30));
    at.burst(60);
    QCOMPARE(at.presets.burstUntil(), first.addSecs(3600));
    QCOMPARE(at.presets.burstUntil().timeSpec(), Qt::LocalTime); // as it is shown
    QCOMPARE(at.presets.burstUntil().time(), QTime(1, 30));
    QTest::qWait(150);
    QVERIFY(at.presets.burstOn());

    // Read back in another zone (a laptop that travelled): the same moment.
    zone.set("Asia/Tokyo");
    QCOMPARE(at.presets.burstUntil(), first.addSecs(3600));
    zone.set("America/New_York");
    // Its end moved: kept the same way.
    QVERIFY(at.presets.pickFor(QStringLiteral("burst"), 30));
    QVERIFY(at.presets.pickFor(QStringLiteral("burst"), 60));
    QCOMPARE(at.presets.burstUntil(), first.addSecs(3600));

    // An older omaseed's end, local with no offset.
    AltPresets old;
    QJsonObject store = runningStore(0, 2 * 1024 * 1024);
    QJsonObject entry = store.value(QStringLiteral("public")).toObject();
    QJsonObject run = entry.value(QStringLiteral("running")).toObject();
    run.insert(QStringLiteral("until"), QStringLiteral("2026-12-08T14:00:00"));
    entry.insert(QStringLiteral("running"), run);
    store.insert(QStringLiteral("public"), entry);
    old.setStore(store);
    old.setServer(QStringLiteral("public"));
    QCOMPARE(old.burstUntil(), QDateTime(QDate(2026, 12, 8), QTime(14, 0)));
}

// #395, C70 SS2: an edit of the server may point it at another machine: a burst running there is
// looked at again, and goes on only where the set is still burst's.
void TestAltPresets::anEditedServersSetIsLookedAtAgain()
{
    const auto edited = [](Stand &at) {
        at.presets.leaveServer(); // as App tells of it: the same server's id, its list read again
        at.prefs.reset();
        at.state.setConnected(false);
        at.presets.setServer(QStringLiteral("public"));
        at.state.setConnected(true);
        at.prefs.reload();
        [&at]() { QTRY_VERIFY(at.prefs.isLoaded()); }();
    };
    for (const int minutes : {60, 0}) {
        // The same machine (its login or its name): the burst goes on, to its end.
        Stand at;
        at.burst(minutes);
        edited(at);
        QTest::qWait(150);
        QVERIFY(at.presets.burstOn());
        QVERIFY(at.posts.isEmpty());
        if (minutes > 0) {
            at.now = at.now.addSecs(61 * 60);
            QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
            QVERIFY(at.holdsTurtle());
        }

        // Another machine: its own set, never written over.
        Stand moved;
        moved.burst(minutes);
        moved.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
        moved.set.insert(QStringLiteral("alt_up_limit"), 90 * 1024);
        edited(moved);
        QTRY_VERIFY(!moved.presets.burstOn());
        moved.now = moved.now.addSecs(61 * 60);
        QTest::qWait(150);
        QVERIFY(moved.posts.isEmpty());
        QCOMPARE(moved.dl(), 900 * 1024);
    }
}

void TestAltPresets::aSetChosenElsewhereDuringABurstStays_data()
{
    QTest::addColumn<QString>("end");
    QTest::addColumn<bool>("on"); // the alternative limits after it
    QTest::newRow("its time") << QString() << false;
    QTest::newRow("off") << QStringLiteral("off") << false;
    QTest::newRow("turtle") << QStringLiteral("turtle") << true;
    QTest::newRow("a quit") << QStringLiteral("quit") << false;
}

// #411, C85 RC4: the alternative limits changed elsewhere (qBittorrent's Web UI) while a burst
// ran are a person's choice: its end leaves them. The one nobody changed goes back to the turtle's.
void TestAltPresets::aSetChosenElsewhereDuringABurstStays()
{
    QFETCH(const QString, end);
    QFETCH(const bool, on);
    Stand at;
    at.burst(60);
    at.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
    QSignalSpy landed(&at.presets, &AltPresets::picked);
    if (end == QLatin1String("quit"))
        at.presets.endBurstAndWait(3000);
    else if (!end.isEmpty())
        QVERIFY(at.presets.pick(end));
    else
        at.now = at.now.addSecs(61 * 60);
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QCOMPARE(at.dl(), 900 * 1024);
    QCOMPARE(at.up(), 50 * 1024);
    QCOMPARE(at.on, on);
    // The turtle is theirs from now on, and a pick's notice says so.
    QTRY_COMPARE(at.presets.turtleDl(), 900 * 1024);
    if (end == QLatin1String("turtle")) {
        QCOMPARE(landed.count(), 1);
        QCOMPARE(landed.at(0).at(1).toLongLong(), 900 * 1024);
        QCOMPARE(landed.at(0).at(2).toLongLong(), 50 * 1024);
    }
}

void TestAltPresets::eachLimitChosenElsewhereStaysByItself()
{
    {
        Stand at;
        at.burst(1);
        at.set.insert(QStringLiteral("alt_up_limit"), 90 * 1024);
        at.now = at.now.addSecs(61);
        QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
        QCOMPARE(at.dl(), 300 * 1024);
        QCOMPARE(at.up(), 90 * 1024);
        // Read again after the end, as in the test above.
        QTRY_COMPARE(at.presets.turtleUp(), 90 * 1024);
    }
    Stand at;
    at.burst(1);
    at.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
    at.set.insert(QStringLiteral("alt_up_limit"), 90 * 1024);
    at.now = at.now.addSecs(61);
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    // Both are theirs: nothing to write but the mode.
    QCOMPARE(at.posts, QStringList{QStringLiteral("transfer/setSpeedLimitsMode")});
    QCOMPARE(at.dl(), 900 * 1024);
    QCOMPARE(at.up(), 90 * 1024);
}

// The mode refused then: the end is owed (C76 BU1), and what is sent again is never the old
// turtle. A turtle typed meanwhile is the newer choice.
void TestAltPresets::aChosenSetStaysWhileItsEndIsOwed()
{
    for (const bool typed : {false, true}) {
        Stand at;
        at.burst(1);
        at.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
        at.refused.insert("transfer/setSpeedLimitsMode", 500);
        at.now = at.now.addSecs(61);
        QTRY_VERIFY_WITH_TIMEOUT(at.posts.size() >= 2, 3000);
        QVERIFY(at.presets.burstOn());
        QCOMPARE(at.dl(), 900 * 1024);
        if (typed)
            at.presets.apply({{QStringLiteral("alt_dl_limit"), 700 * 1024}});
        at.refused.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
        QCOMPARE(at.dl(), (typed ? 700 : 900) * 1024);
        QCOMPARE(at.up(), 50 * 1024);
        QVERIFY(!at.on);
    }
}

// What isn't burst's now but got there by its doing: limits moved while it ran and not taken, or
// burst's never taken at all. The turtle goes back over them.
void TestAltPresets::theBurstsOwnSetIsKnownHoweverItGotThere()
{
    {
        Stand at;
        at.burst(1);
        at.refused.insert("app/setPreferences", 500);
        at.presets.apply({{QStringLiteral("burst_up_limit"), 9 * 1024 * 1024}});
        QTRY_VERIFY(at.posts.contains(QStringLiteral("app/setPreferences")));
        QTest::qWait(50);
        QVERIFY(at.holdsBurst()); // the limits it had
        at.refused.clear();
        at.now = at.now.addSecs(61);
        QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
        QVERIFY(at.holdsTurtle());
    }
    Stand at;
    at.refused.insert("app/setPreferences", 500);
    QSignalSpy failed(&at.presets, &AltPresets::pickFailed);
    QVERIFY(at.presets.pickFor(QStringLiteral("burst"), 60));
    QTRY_COMPARE(failed.count(), 1);
    at.presets.apply({{QStringLiteral("alt_dl_limit"), 700 * 1024}});
    at.refused.clear();
    QVERIFY(at.presets.pick(QStringLiteral("off")));
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QCOMPARE(at.dl(), 700 * 1024);
    QCOMPARE(at.up(), 50 * 1024);
}

// C85 RC4 with C76 BU1: nothing is written on a guess, and the end stays owed. More minutes picked
// meanwhile are only a later end.
void TestAltPresets::anEndThatCantReadTheSetIsOwed()
{
    for (const bool longer : {false, true}) {
        Stand at;
        at.burst(1);
        at.refused.insert("app/preferences", 500);
        at.now = at.now.addSecs(61);
        const qsizetype asked = at.server.requests.size();
        QTRY_VERIFY_WITH_TIMEOUT(at.server.requests.size() > asked + 1, 3000);
        QVERIFY(at.posts.isEmpty());
        QVERIFY(at.presets.burstOn());
        if (longer)
            QVERIFY(at.presets.pickFor(QStringLiteral("burst"), 60));
        at.refused.clear();
        if (longer) {
            QTest::qWait(200);
            QVERIFY(at.presets.burstOn());
            QVERIFY(at.posts.isEmpty());
            at.now = at.now.addSecs(61 * 60);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
        QVERIFY(at.holdsTurtle());
        QVERIFY(!at.on);
    }
}

// Cut off by the quit's deadline, or by a switch, before the answer: the burst is kept for the
// next start or visit, which looks at the set.
void TestAltPresets::aQuitBeforeTheSetIsReadWritesNothing()
{
    Stand at;
    at.burst(60);
    at.server.hold = true;
    at.presets.endBurstAndWait(150);
    QVERIFY(at.presets.burstOn());
    at.presets.setServer(QStringLiteral("private"));
    at.server.release();
    QTest::qWait(150);
    QVERIFY(at.posts.isEmpty());
    QVERIFY(at.holdsBurst());
    QVERIFY(at.presets.store()
                .value(QStringLiteral("public"))
                .toObject()
                .contains(QStringLiteral("running")));
}

void TestAltPresets::aBurstPickedAgainKeepsWhatWasChosenElsewhere_data()
{
    QTest::addColumn<bool>("down");
    QTest::addColumn<bool>("up");
    QTest::newRow("neither") << false << false;
    QTest::newRow("download") << true << false;
    QTest::newRow("upload") << false << true;
    QTest::newRow("both") << true << true;
}

// #422, C96 BP1: the alternative limits turned off and changed elsewhere while a burst is kept,
// then burst picked again: it runs, and what was chosen is what comes back after it.
void TestAltPresets::aBurstPickedAgainKeepsWhatWasChosenElsewhere()
{
    QFETCH(const bool, down);
    QFETCH(const bool, up);
    Stand at;
    at.burst(60);
    at.on = false;
    at.synced();
    if (down)
        at.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
    if (up)
        at.set.insert(QStringLiteral("alt_up_limit"), 90 * 1024);
    at.burst(1);
    QCOMPARE(at.presets.turtleDl(), (down ? 900 : 300) * 1024);
    QCOMPARE(at.presets.turtleUp(), (up ? 90 : 50) * 1024);
    at.now = at.now.addSecs(61);
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QCOMPARE(at.dl(), (down ? 900 : 300) * 1024);
    QCOMPARE(at.up(), (up ? 90 : 50) * 1024);
    QVERIFY(!at.on);
}

// Nothing is written on a guess (C76 BU2): the pick failed and is said, the burst is as it was, and
// its end still comes.
void TestAltPresets::aBurstPickedAgainThatCantReadTheSetWritesNothing()
{
    Stand at;
    at.burst(1);
    at.on = false;
    at.synced();
    at.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
    at.refused.insert("app/preferences", 500);
    QSignalSpy failed(&at.presets, &AltPresets::pickFailed);
    QVERIFY(at.presets.pick(QStringLiteral("burst")));
    QTRY_COMPARE(failed.count(), 1);
    QVERIFY(at.posts.isEmpty());
    QVERIFY(at.presets.burstOn());
    at.refused.clear();
    at.now = at.now.addSecs(61);
    QTRY_VERIFY_WITH_TIMEOUT(!at.presets.burstOn(), 3000);
    QCOMPARE(at.dl(), 900 * 1024);
    QCOMPARE(at.up(), 50 * 1024);
}

void TestAltPresets::aTurtleTypedWhileABurstStartsAgainWins()
{
    Stand at;
    at.burst(60);
    at.on = false;
    at.synced();
    at.set.insert(QStringLiteral("alt_dl_limit"), 900 * 1024);
    at.set.insert(QStringLiteral("alt_up_limit"), 90 * 1024);
    QSignalSpy landed(&at.presets, &AltPresets::picked);
    QVERIFY(at.presets.pick(QStringLiteral("burst")));
    at.presets.apply({{QStringLiteral("alt_dl_limit"), 700 * 1024}});
    QTRY_COMPARE(landed.count(), 1);
    QVERIFY(at.holdsBurst());
    QCOMPARE(at.presets.turtleDl(), 700 * 1024); // typed here, the newer choice
    QCOMPARE(at.presets.turtleUp(), 90 * 1024);
}

void TestAltPresets::aBurstPickedWhileItsEndIsOnItsWayKeepsTheTurtle_data()
{
    QTest::addColumn<int>("minutes");
    QTest::newRow("for an hour") << 60;
    QTest::newRow("until stopped") << 0; // its record then reads as the one before it
}

// Off, and burst again before the server took it: the turtle kept is still the turtle.
void TestAltPresets::aBurstPickedWhileItsEndIsOnItsWayKeepsTheTurtle()
{
    QFETCH(const int, minutes);
    Stand at;
    at.burst(minutes);
    QVERIFY(at.presets.pick(QStringLiteral("off")));
    QTRY_VERIFY(!at.posts.isEmpty()); // the end is written, its answers on their way
    QVERIFY(at.presets.pickFor(QStringLiteral("burst"), minutes));
    QTRY_VERIFY_WITH_TIMEOUT(at.holdsBurst() && at.presets.burstOn(), 3000);
    QTest::qWait(150);
    QVERIFY(at.holdsBurst());
    QVERIFY(at.presets.burstOn());
    QCOMPARE(at.presets.turtleDl(), 300 * 1024);
    QCOMPARE(at.presets.turtleUp(), 50 * 1024);
}

QTEST_MAIN(TestAltPresets)
#include "tst_altpresets.moc"
