// #408 (DECISIONS C78 AD2): the lookups behind the two add sheets, each on its own magnet, one per
// magnet on the server, and the adds that wait for one (#193). No server and no clock: the test
// answers the polls and moves the time.
#include "ui/app/AddLookups.hpp"

#include <QPointer>
#include <QSignalSpy>
#include <QTest>

using omaseed::app::AddLookups;
using omaseed::core::FetchedMetadata;
using omaseed::core::MetadataLookup;
using omaseed::core::Reply;
using omaseed::core::TorrentMetadata;
using Phase = MetadataLookup::Phase;

namespace {

const char *kPrivate = "http://private.example/announce";

QVariantMap magnet(char digit, const QStringList &trackers = {})
{
    const QString hash(40, QLatin1Char(digit));
    return {{QStringLiteral("kind"), QStringLiteral("magnet")},
            {QStringLiteral("valid"), true},
            {QStringLiteral("value"), QStringLiteral("magnet:?xt=urn:btih:") + hash},
            {QStringLiteral("infoHashV1"), hash},
            {QStringLiteral("trackers"), trackers}};
}

QString value(const QVariantMap &addable)
{
    return addable.value(QStringLiteral("value")).toString();
}

} // namespace

class TestAddLookups : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void eachSheetHasItsOwn();
    void oneMagnetInBothIsAskedOnce_data();
    void oneMagnetInBothIsAskedOnce();
    void aSecondSheetGetsAListAlreadyIn();
    void anAddWaitsWhicheverSheetAsks();
    void anAddWaitsForAMagnetLetGo();
    void aHeldAddKeepsItsLookup_data();
    void aHeldAddKeepsItsLookup();
    void aPrivateMagnetIsItsSheetsAlone();
    void anotherServerEndsWhatWaits();

private:
    /// Answers every poll of `addable` still out, "still looking" or with its list.
    void answer(const QVariantMap &addable, bool ready);
    /// Moves the clock and lets every lookup look at it.
    void at(double ms) { m_lookups->setTestClock(ms); }
    int polls(const QVariantMap &addable) const { return int(m_asked.count(value(addable))); }

    std::unique_ptr<AddLookups> m_lookups;
    QStringList m_asked;
    QList<std::pair<QString, QPointer<Reply<FetchedMetadata>>>> m_out;
    const QVariantMap m_one = magnet('1');
    const QVariantMap m_two = magnet('2');
};

void TestAddLookups::init()
{
    m_lookups = std::make_unique<AddLookups>(
        [this](const QString &source, const QString &) {
            auto *reply = new Reply<FetchedMetadata>(this);
            m_asked.append(source);
            m_out.append({source, reply});
            return reply;
        },
        [](const QStringList &trackers) {
            return trackers.contains(QLatin1String(kPrivate)) ? QStringLiteral("private.example")
                                                              : QString();
        });
    m_lookups->setServer(true, true);
    at(0);
}

void TestAddLookups::cleanup()
{
    m_lookups.reset();
    m_asked.clear();
    m_out.clear();
}

void TestAddLookups::answer(const QVariantMap &addable, bool ready)
{
    const auto out = std::exchange(m_out, {});
    for (const auto &[source, reply] : out) {
        if (source != value(addable)) {
            m_out.append({source, reply});
            continue;
        }
        FetchedMetadata fetched;
        fetched.ready = ready;
        if (ready) {
            TorrentMetadata metadata;
            metadata.name = source;
            fetched.metadata = metadata;
        }
        if (reply)
            reply->complete(fetched);
    }
    QTest::qWait(1);
}

void TestAddLookups::eachSheetHasItsOwn()
{
    QSignalSpy lists(m_lookups.get(), &AddLookups::listIn);
    m_lookups->lookUp(AddLookups::Main, m_one);
    m_lookups->lookUp(AddLookups::Window, m_two);
    QCOMPARE(m_lookups->of(AddLookups::Main)->source(), value(m_one));
    QCOMPARE(m_lookups->of(AddLookups::Window)->source(), value(m_two));
    answer(m_two, true);
    QCOMPARE(lists.count(), 1);
    QCOMPARE(lists.takeFirst().first().value<AddLookups::Sheet>(), AddLookups::Window);
    QCOMPARE(m_lookups->of(AddLookups::Main)->phase(), Phase::Quiet);
    answer(m_one, true);
    QCOMPARE(lists.count(), 1);
    QCOMPARE(lists.takeFirst().first().value<AddLookups::Sheet>(), AddLookups::Main);
    QCOMPARE(m_lookups->of(AddLookups::Main)->metadata().name, value(m_one));
    QCOMPARE(m_lookups->of(AddLookups::Window)->metadata().name, value(m_two));
}

void TestAddLookups::oneMagnetInBothIsAskedOnce_data()
{
    QTest::addColumn<int>("closes"); // -1: neither
    QTest::newRow("both stay") << -1;
    QTest::newRow("the one that asked closes") << int(AddLookups::Main);
    QTest::newRow("the one that came second closes") << int(AddLookups::Window);
}

void TestAddLookups::oneMagnetInBothIsAskedOnce()
{
    QFETCH(int, closes);
    QSignalSpy lists(m_lookups.get(), &AddLookups::listIn);
    m_lookups->lookUp(AddLookups::Main, m_one);
    m_lookups->lookUp(AddLookups::Window, m_one);
    QCOMPARE(polls(m_one), 1);
    if (closes >= 0) {
        m_lookups->letGo(AddLookups::Sheet(closes));
        QCOMPARE(m_lookups->of(AddLookups::Sheet(closes))->phase(), Phase::Idle);
    }
    answer(m_one, false);
    at(1000);
    QCOMPARE(polls(m_one), 2); // it goes on for the one still open
    answer(m_one, true);
    QCOMPARE(lists.count(), closes < 0 ? 2 : 1);
    if (closes >= 0)
        QCOMPARE(int(lists.first().first().value<AddLookups::Sheet>()), 1 - closes);

    m_lookups->letGo(AddLookups::Main);
    m_lookups->letGo(AddLookups::Window);
    at(70000);
    QCOMPARE(polls(m_one), 2);
}

void TestAddLookups::aSecondSheetGetsAListAlreadyIn()
{
    m_lookups->lookUp(AddLookups::Main, m_one);
    answer(m_one, true);
    m_lookups->setToken(AddLookups::Main, QStringLiteral("main"));
    QSignalSpy lists(m_lookups.get(), &AddLookups::listIn);
    m_lookups->lookUp(AddLookups::Window, m_one);
    QTRY_COMPARE(lists.count(), 1);
    QCOMPARE(lists.first().first().value<AddLookups::Sheet>(), AddLookups::Window);
    QCOMPARE(polls(m_one), 1);
    QCOMPARE(m_lookups->token(AddLookups::Window), QString()); // its own, not the other's
    // The same magnet read again keeps the token, another one doesn't.
    m_lookups->lookUp(AddLookups::Main, m_one);
    QCOMPARE(m_lookups->token(AddLookups::Main), QStringLiteral("main"));
    m_lookups->lookUp(AddLookups::Main, m_two);
    QCOMPARE(m_lookups->token(AddLookups::Main), QString());
}

// #193: the crash is about the magnet, whoever asked for it.
void TestAddLookups::anAddWaitsWhicheverSheetAsks()
{
    QSignalSpy ready(m_lookups.get(), &AddLookups::addReady);
    m_lookups->lookUp(AddLookups::Window, m_one);
    QVERIFY(!m_lookups->hold(m_two)); // nothing looks that one up
    QVERIFY(m_lookups->hold(m_one));
    QVariantMap second = m_one;
    second[QStringLiteral("untilMetadata")] = true;
    QVERIFY(m_lookups->hold(second));
    QCOMPARE(polls(m_one), 1);
    answer(m_one, false);
    QCOMPARE(ready.count(), 0);
    at(1000);
    answer(m_one, true);
    QCOMPARE(ready.count(), 2);
    QCOMPARE(ready.last().first().toMap().value(QStringLiteral("untilMetadata")), QVariant(false));
    QVERIFY(!m_lookups->holding());
    QVERIFY(!m_lookups->hold(m_one)); // answered
}

void TestAddLookups::anAddWaitsForAMagnetLetGo()
{
    m_lookups->lookUp(AddLookups::Main, m_one);
    m_lookups->lookUp(AddLookups::Main, m_two); // its field holds another now
    QVERIFY(m_lookups->hold(m_one));
    QCOMPARE(polls(m_one), 2); // asked again, for the add
    QCOMPARE(m_lookups->of(AddLookups::Main)->source(), value(m_two));
    QSignalSpy ready(m_lookups.get(), &AddLookups::addReady);
    answer(m_two, true);
    QCOMPARE(ready.count(), 0);
    answer(m_one, true);
    QCOMPARE(ready.count(), 1);
    QVERIFY(!m_lookups->hold(m_one));
    // One let go of with its list in is over on the server.
    m_lookups->letGo(AddLookups::Main);
    QVERIFY(!m_lookups->hold(m_two));
}

void TestAddLookups::aHeldAddKeepsItsLookup_data()
{
    QTest::addColumn<bool>("listed");
    QTest::newRow("until its list") << true;
    QTest::newRow("until the minute") << false;
}

void TestAddLookups::aHeldAddKeepsItsLookup()
{
    QFETCH(bool, listed);
    m_lookups->lookUp(AddLookups::Main, m_one);
    QVERIFY(m_lookups->hold(m_one));
    m_lookups->letGo(AddLookups::Main);
    m_lookups->lookUp(AddLookups::Window, m_two);
    QSignalSpy ready(m_lookups.get(), &AddLookups::addReady);
    answer(m_one, false);
    at(59000);
    QCOMPARE(ready.count(), 0);
    answer(m_one, listed);
    if (!listed)
        at(60000);
    QCOMPARE(ready.count(), 1);
    // Nothing wants that lookup now; the other sheet's goes on.
    const int before = polls(m_one);
    answer(m_two, false);
    at(80000);
    QCOMPARE(polls(m_one), before);
    QCOMPARE(m_lookups->of(AddLookups::Window)->phase(), Phase::Never);
    QCOMPARE(polls(m_two), 2);
}

// D7: the link in one sheet names a private tracker, the other's doesn't.
void TestAddLookups::aPrivateMagnetIsItsSheetsAlone()
{
    const QVariantMap itsPrivate = magnet('1', {QString::fromLatin1(kPrivate)});
    m_lookups->lookUp(AddLookups::Main, itsPrivate);
    QCOMPARE(m_lookups->of(AddLookups::Main)->phase(), Phase::Private);
    QCOMPARE(polls(m_one), 0);
    m_lookups->lookUp(AddLookups::Window, m_one);
    QCOMPARE(m_lookups->of(AddLookups::Window)->phase(), Phase::Quiet);
    QCOMPARE(m_lookups->of(AddLookups::Main)->phase(), Phase::Private);
    QVERIFY(m_lookups->hold(itsPrivate)); // the other sheet's is asking
    m_lookups->letGo(AddLookups::Main);
    m_lookups->letGo(AddLookups::Window);

    // Before the server is ready the library isn't known (F7): checked once it is.
    m_lookups->setServer(false, false);
    m_lookups->lookUp(AddLookups::Main, magnet('3'));
    QCOMPARE(m_lookups->of(AddLookups::Main)->phase(), Phase::Waiting);
    m_lookups->setServer(true, true);
    QCOMPARE(m_lookups->of(AddLookups::Main)->phase(), Phase::Quiet);
}

// C70 SS8.
void TestAddLookups::anotherServerEndsWhatWaits()
{
    m_lookups->lookUp(AddLookups::Main, m_one);
    m_lookups->lookUp(AddLookups::Window, m_two);
    QVERIFY(m_lookups->hold(m_one));
    m_lookups->letGo(AddLookups::Main);
    QSignalSpy ready(m_lookups.get(), &AddLookups::addReady);
    const QList<QVariantMap> ended = m_lookups->leaveServer();
    QCOMPARE(ended, QList<QVariantMap>{m_one});
    QVERIFY(!m_lookups->holding());
    QVERIFY(!m_lookups->hold(m_one)); // the next server was never asked
    answer(m_one, true);
    QCOMPARE(ready.count(), 0);
    // The open sheet's lookup follows the switch.
    QCOMPARE(m_lookups->of(AddLookups::Window)->phase(), Phase::Quiet);
}

QTEST_GUILESS_MAIN(TestAddLookups)
#include "tst_addlookups.moc"
