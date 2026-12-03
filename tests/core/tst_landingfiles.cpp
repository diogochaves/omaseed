// DECISIONS C56 RF5 (#341): where a move's torrents land, file by file, and which pairs meet on
// one file across a plan's lines.

#include "core/LandingFiles.hpp"

#include <QTest>

using omaseed::core::LandingFiles;
using Landing = omaseed::core::LandingFiles::Landing;

namespace {

Landing landing(const char *hash, int line, const char *to, const char *save, const char *content)
{
    Landing out;
    out.hash = QString::fromUtf8(hash);
    out.name = out.hash;
    out.line = line;
    out.to = QString::fromUtf8(to);
    out.source = {out.hash, QString::fromUtf8(save), QString::fromUtf8(content), 100};
    return out;
}

QStringList list(std::initializer_list<const char *> items)
{
    QStringList out;
    for (const char *item : items)
        out.append(QString::fromUtf8(item));
    return out;
}

} // namespace

class TestLandingFiles : public QObject
{
    Q_OBJECT

private slots:
    void destinationContent();
    void convergingFoldersClash();
    void filesAreWaitedFor();
    void sharersAtTheSourceDontClash();
    void differentFilesDontClash();
    void noRootTorrentsCompareFiles();
    void oneTorrentTwiceDoesntClash();
};

void TestLandingFiles::destinationContent()
{
    QCOMPARE(LandingFiles::destinationContent(landing("a", 0, "/m", "/d", "/d/Pack")),
             QStringLiteral("/m/Pack"));
    QCOMPARE(LandingFiles::destinationContent(landing("a", 0, "/m/", "/d/", "/d/x/one.cbz")),
             QStringLiteral("/m/x/one.cbz"));
    // No root folder: the files sit in the folder itself.
    QCOMPARE(LandingFiles::destinationContent(landing("a", 0, "/m", "/d", "/d")),
             QStringLiteral("/m"));
    // In a temporary folder: only its files can tell.
    QCOMPARE(LandingFiles::destinationContent(landing("a", 0, "/m", "/d", "/tmp/Pack")),
             QStringLiteral("/m"));
    QCOMPARE(LandingFiles::destinationOf(landing("a", 0, "/m/", "/d", "/d/Pack"),
                                         QStringLiteral("Pack/one.cbz")),
             QStringLiteral("/m/Pack/one.cbz"));
}

// #341's case: a pair's folder moved to MANGA, a one-file torrent into that folder.
void TestLandingFiles::convergingFoldersClash()
{
    const QList<Landing> landings{
        landing("pair", 0, "/iw/MANGA", "/nvme/a", "/nvme/a/Emanon (Digital)"),
        landing("one", 3, "/iw/MANGA/Emanon (Digital)", "/sn/b", "/sn/b/Emanon v01.cbz")};
    const QHash<QString, QStringList> files{
        {QStringLiteral("pair"),
         list({"Emanon (Digital)/Emanon v01.cbz", "Emanon (Digital)/Emanon v02.cbz"})},
        {QStringLiteral("one"), list({"Emanon v01.cbz"})}};
    const LandingFiles::Result result = LandingFiles::find(landings, files);
    QVERIFY(result.needFiles.isEmpty());
    QCOMPARE(result.clashes.size(), 1);
    QCOMPARE(result.clashes.first().a, 0);
    QCOMPARE(result.clashes.first().b, 1);
    QCOMPARE(result.clashes.first().path,
             QStringLiteral("/iw/MANGA/Emanon (Digital)/Emanon v01.cbz"));
}

void TestLandingFiles::filesAreWaitedFor()
{
    const QList<Landing> landings{landing("a", 0, "/m", "/d1", "/d1/Pack"),
                                  landing("b", 1, "/m", "/d2", "/d2/Pack"),
                                  landing("c", 1, "/m", "/d2", "/d2/Other")};
    LandingFiles::Result result = LandingFiles::find(landings, {});
    QVERIFY(result.clashes.isEmpty());
    QCOMPARE(result.needFiles, list({"a", "b"})); // c lands apart: its list isn't needed
    result = LandingFiles::find(
        landings,
        {{QStringLiteral("a"), list({"Pack/1"})}, {QStringLiteral("b"), list({"Pack/1"})}});
    QVERIFY(result.needFiles.isEmpty());
    QCOMPARE(result.clashes.size(), 1);
    QCOMPARE(result.clashes.first().path, QStringLiteral("/m/Pack/1"));
}

// C55 SF1: twins on one folder move together; one copy lands.
void TestLandingFiles::sharersAtTheSourceDontClash()
{
    const QList<Landing> landings{landing("a", 0, "/m", "/d", "/d/Pack"),
                                  landing("b", 0, "/m", "/d", "/d/Pack"),
                                  landing("c", 1, "/m", "/d/Pack", "/d/Pack/1")};
    const QHash<QString, QStringList> files{{QStringLiteral("a"), list({"Pack/1"})},
                                            {QStringLiteral("b"), list({"Pack/1"})},
                                            {QStringLiteral("c"), list({"1"})}};
    const LandingFiles::Result result = LandingFiles::find(landings, files);
    QVERIFY(result.needFiles.isEmpty());
    QVERIFY(result.clashes.isEmpty());
}

void TestLandingFiles::differentFilesDontClash()
{
    const QList<Landing> landings{landing("a", 0, "/m", "/d1", "/d1/Pack"),
                                  landing("b", 1, "/m", "/d2", "/d2/Pack")};
    const QHash<QString, QStringList> files{{QStringLiteral("a"), list({"Pack/1"})},
                                            {QStringLiteral("b"), list({"Pack/2"})}};
    QVERIFY(LandingFiles::find(landings, files).clashes.isEmpty());
}

void TestLandingFiles::noRootTorrentsCompareFiles()
{
    // Two no-root torrents from different folders into one: their loose files meet.
    const QList<Landing> landings{landing("a", 0, "/m", "/d1", "/d1"),
                                  landing("b", 1, "/m", "/d2", "/d2"),
                                  landing("c", 2, "/m", "/d3", "/d3/Folder")};
    const QHash<QString, QStringList> files{{QStringLiteral("a"), list({"x.mkv", "y.mkv"})},
                                            {QStringLiteral("b"), list({"y.mkv"})},
                                            {QStringLiteral("c"), list({"Folder/z"})}};
    const LandingFiles::Result result = LandingFiles::find(landings, files);
    QCOMPARE(result.clashes.size(), 1);
    QCOMPARE(result.clashes.first().a, 0);
    QCOMPARE(result.clashes.first().b, 1);
    QCOMPARE(result.clashes.first().path, QStringLiteral("/m/y.mkv"));
}

void TestLandingFiles::oneTorrentTwiceDoesntClash()
{
    const QList<Landing> landings{landing("a", 0, "/m", "/d", "/d/Pack"),
                                  landing("a", 2, "/m", "/d", "/d/Pack")};
    const LandingFiles::Result result =
        LandingFiles::find(landings, {{QStringLiteral("a"), list({"Pack/1"})}});
    QVERIFY(result.clashes.isEmpty());
    QVERIFY(result.needFiles.isEmpty());
}

QTEST_GUILESS_MAIN(TestLandingFiles)
#include "tst_landingfiles.moc"
