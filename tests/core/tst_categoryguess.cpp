// DECISIONS C57 AX6 (board 68 §6): the add window's guessed category. The library's torrents
// sharing a tracker host with the source, each counted once, uncategorized ones in the total;
// at least 3 and at least 3 in 4 in one category, or no guess.

#include "core/CategoryGuess.hpp"

#include <QTest>

using omaseed::core::CategoryGuess;
using Row = CategoryGuess::Row;

namespace {

const QString kFilms = QStringLiteral("tracker.films.example");
const QString kOther = QStringLiteral("tracker.other.example");

Row row(const QString &hash, const QStringList &hosts, const QString &category)
{
    return Row{hash, hosts, category};
}

} // namespace

class TestCategoryGuess : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void threeOfFourIsAGuess();
    void underThreeIsNone();
    void underThreeInFourIsNone();
    void aPublicTrackerThatCarriesEverythingGuessesNothing();
    void aTieIsNone();
    void uncategorizedCountInTheTotal();
    void theSourceItselfIsNotCounted();
    void twoHostsCountATorrentOnceAndNameTheBusiestHost();
    void aBareHashHasNoGuess();
    void pseudoTrackersAreNoTracker();
    void hostsOfReadsAnnounceUrls();
};

void TestCategoryGuess::threeOfFourIsAGuess()
{
    const QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("b"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("c"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("d"), {kFilms}, QStringLiteral("series")),
                             row(QStringLiteral("e"), {kOther}, QStringLiteral("music"))};
    const auto guess = CategoryGuess::guess({kFilms}, QStringLiteral("z"), library);
    QVERIFY(guess.isValid());
    QCOMPARE(guess.category, QStringLiteral("films"));
    QCOMPARE(guess.matching, 3);
    QCOMPARE(guess.total, 4);
    QCOMPARE(guess.host, kFilms);
}

void TestCategoryGuess::underThreeIsNone()
{
    const QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("b"), {kFilms}, QStringLiteral("films"))};
    QVERIFY(!CategoryGuess::guess({kFilms}, QString(), library).isValid());
}

void TestCategoryGuess::underThreeInFourIsNone()
{
    // 5 of 7 is 71 %: under 3 in 4.
    QList<Row> library;
    for (int i = 0; i < 5; ++i)
        library.append(row(QString::number(i), {kFilms}, QStringLiteral("films")));
    library.append(row(QStringLiteral("x"), {kFilms}, QStringLiteral("series")));
    library.append(row(QStringLiteral("y"), {kFilms}, QStringLiteral("music")));
    QVERIFY(!CategoryGuess::guess({kFilms}, QString(), library).isValid());
    // One more film makes it 6 of 8: exactly 3 in 4.
    library.append(row(QStringLiteral("5"), {kFilms}, QStringLiteral("films")));
    const auto guess = CategoryGuess::guess({kFilms}, QString(), library);
    QCOMPARE(guess.category, QStringLiteral("films"));
    QCOMPARE(guess.matching, 6);
    QCOMPARE(guess.total, 8);
}

void TestCategoryGuess::aPublicTrackerThatCarriesEverythingGuessesNothing()
{
    const QString open = QStringLiteral("tracker.opentrackr.org");
    QList<Row> library;
    const QStringList categories{QStringLiteral("linux"),
                                 QStringLiteral("films"),
                                 QStringLiteral("music"),
                                 QStringLiteral("books")};
    for (int i = 0; i < 20; ++i)
        library.append(row(QString::number(i), {open}, categories.at(i % 4)));
    QVERIFY(!CategoryGuess::guess({open}, QString(), library).isValid());
}

void TestCategoryGuess::aTieIsNone()
{
    const QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("b"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("c"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("d"), {kFilms}, QStringLiteral("series")),
                             row(QStringLiteral("e"), {kFilms}, QStringLiteral("series")),
                             row(QStringLiteral("f"), {kFilms}, QStringLiteral("series"))};
    QVERIFY(!CategoryGuess::guess({kFilms}, QString(), library).isValid());
}

void TestCategoryGuess::uncategorizedCountInTheTotal()
{
    QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                       row(QStringLiteral("b"), {kFilms}, QStringLiteral("films")),
                       row(QStringLiteral("c"), {kFilms}, QStringLiteral("films")),
                       row(QStringLiteral("d"), {kFilms}, QString()),
                       row(QStringLiteral("e"), {kFilms}, QString())};
    // 3 of 5: the two with no category hold the guess back.
    QVERIFY(!CategoryGuess::guess({kFilms}, QString(), library).isValid());
    library.removeLast();
    const auto guess = CategoryGuess::guess({kFilms}, QString(), library);
    QCOMPARE(guess.matching, 3);
    QCOMPARE(guess.total, 4);
}

void TestCategoryGuess::theSourceItselfIsNotCounted()
{
    const QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("b"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("SELF"), {kFilms}, QStringLiteral("films"))};
    QVERIFY(!CategoryGuess::guess({kFilms}, QStringLiteral("self"), library).isValid());
    QVERIFY(CategoryGuess::guess({kFilms}, QStringLiteral("other"), library).isValid());
}

void TestCategoryGuess::twoHostsCountATorrentOnceAndNameTheBusiestHost()
{
    const QString udp = QStringLiteral("udp.films.example");
    // `a` announces to both (two rows, as TrackerModel lists it per host): one torrent.
    const QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("a"), {udp}, QStringLiteral("films")),
                             row(QStringLiteral("b"), {udp}, QStringLiteral("films")),
                             row(QStringLiteral("c"), {udp}, QStringLiteral("films")),
                             row(QStringLiteral("d"), {kFilms, udp}, QStringLiteral("series"))};
    const auto guess = CategoryGuess::guess({kFilms, udp}, QString(), library);
    QCOMPARE(guess.category, QStringLiteral("films"));
    QCOMPARE(guess.matching, 3);
    QCOMPARE(guess.total, 4);
    QCOMPARE(guess.host, udp); // three films there, one on kFilms
}

void TestCategoryGuess::aBareHashHasNoGuess()
{
    const QList<Row> library{row(QStringLiteral("a"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("b"), {kFilms}, QStringLiteral("films")),
                             row(QStringLiteral("c"), {kFilms}, QStringLiteral("films"))};
    QVERIFY(!CategoryGuess::guess({}, QString(), library).isValid());
    QVERIFY(CategoryGuess::hostsOf({}).isEmpty());
}

void TestCategoryGuess::pseudoTrackersAreNoTracker()
{
    // Every torrent "announces" to DHT: it says nothing about where one goes.
    QList<Row> library;
    for (int i = 0; i < 4; ++i)
        library.append(row(QString::number(i),
                           {QStringLiteral("DHT"), QStringLiteral("PeX")},
                           QStringLiteral("films")));
    library.append(
        row(QStringLiteral("t"), {QStringLiteral("trackerless")}, QStringLiteral("films")));
    QVERIFY(!CategoryGuess::guess({QStringLiteral("DHT"),
                                   QStringLiteral("PeX"),
                                   QStringLiteral("LSD"),
                                   QStringLiteral("trackerless")},
                                  QString(),
                                  library)
                 .isValid());
    QVERIFY(CategoryGuess::isPseudoHost(QStringLiteral("LSD")));
    QVERIFY(!CategoryGuess::isPseudoHost(kFilms));
}

void TestCategoryGuess::hostsOfReadsAnnounceUrls()
{
    QCOMPARE(CategoryGuess::hostsOf({QStringLiteral("udp://tracker.films.example:1337/announce"),
                                     QStringLiteral("http://tracker.films.example/a/announce"),
                                     QStringLiteral("** [DHT] **"),
                                     QString(),
                                     QStringLiteral("https://tracker.other.example/announce")}),
             (QStringList{kFilms, kOther}));
}

QTEST_GUILESS_MAIN(TestCategoryGuess)
#include "tst_categoryguess.moc"
