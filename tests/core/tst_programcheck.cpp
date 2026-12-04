// DECISIONS C57 AX2–AX4: the program check, from file lists in memory only (C63: nothing on
// disk). It speaks for a video's or an album's torrent with a program at any depth, in AX3's
// words, and never for a game, an app or a disc image.

#include "core/FileKinds.hpp"
#include "core/ProgramCheck.hpp"

#include <QTest>

using omaseed::core::TorrentFileEntry;
namespace FileKinds = omaseed::core::FileKinds;
namespace ProgramCheck = omaseed::core::ProgramCheck;

namespace {

constexpr qint64 kMiB = 1024 * 1024;

/// The check as the panes run it: kinds from FileKinds, every file ticked unless `skipped`.
ProgramCheck::Result run(const QList<TorrentFileEntry> &files, const QList<int> &skipped = {})
{
    QList<bool> wanted;
    for (int at = 0; at < int(files.size()); ++at)
        wanted.append(!skipped.contains(at));
    return ProgramCheck::check(files, FileKinds::classify(files), wanted);
}

} // namespace

class TestProgramCheck : public QObject
{
    Q_OBJECT

private slots:
    void aVideoWithACodecPackSpeaks();
    void musicWithTwoProgramsSpeaksInItsOwnWords();
    void threeOrMoreNameTwoAndCountTheRest();
    void aGameOrADiscImageIsSilent();
    void aOneFileProgramIsSilent();
    void aTieForTheBiggestKindIsSilent();
    void aDeepShellScriptCounts();
    void skippedSaysSoWithUndo();
    void partlySkippedNamesWhatIsStillTicked();
    void extensionsIgnoreCase();
    void theLiteralRowJsAndShAreProgramsHtmlIsNot();
    void theMapCarriesEveryField();
};

void TestProgramCheck::aVideoWithACodecPackSpeaks()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("Night Train (1959).mkv"), 1400 * kMiB},
        {QStringLiteral("Codec/codec_pack.exe"), 1468006},
        {QStringLiteral("Subs/en.srt"), 40000},
    });
    QVERIFY(result.speaks);
    QCOMPARE(result.content, QStringLiteral("video"));
    QCOMPARE(result.programs,
             QList<ProgramCheck::Program>({{1, QStringLiteral("Codec/codec_pack.exe"), 1468006}}));
    QCOMPARE(result.bytes, 1468006);
    QCOMPARE(result.headline,
             QStringLiteral("A video with a program inside: Codec/codec_pack.exe, 1.40 MB."));
    QCOMPARE(result.detail,
             QStringLiteral("A video plays without one. A program in a video's torrent is how most "
                            "torrent malware arrives."));
    QCOMPARE(result.action, QStringLiteral("skip it"));
    QVERIFY(!result.skipped);
    QVERIFY(result.skippedLine.isEmpty());
    QVERIFY(result.undo.isEmpty());
}

void TestProgramCheck::musicWithTwoProgramsSpeaksInItsOwnWords()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("01 Rain.flac"), 40 * kMiB},
        {QStringLiteral("02 Wind.flac"), 38 * kMiB},
        {QStringLiteral("setup.exe"), 2 * kMiB},
        {QStringLiteral("player.lnk"), kMiB},
    });
    QVERIFY(result.speaks);
    QCOMPARE(result.content, QStringLiteral("audio"));
    QCOMPARE(result.programs.size(), 2);
    QCOMPARE(result.headline,
             QStringLiteral("Music with 2 programs inside: setup.exe and player.lnk, 3.00 MB."));
    QCOMPARE(result.detail,
             QStringLiteral("Music plays without them. A program in an album's torrent is how "
                            "most torrent malware arrives."));
    QCOMPARE(result.action, QStringLiteral("skip them"));

    const ProgramCheck::Result one =
        run({{QStringLiteral("01 Rain.flac"), 40 * kMiB}, {QStringLiteral("player.lnk"), 1024}});
    QCOMPARE(one.headline, QStringLiteral("Music with a program inside: player.lnk, 1 KB."));
    QCOMPARE(one.action, QStringLiteral("skip it"));
}

void TestProgramCheck::threeOrMoreNameTwoAndCountTheRest()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("Film.mp4"), 700 * kMiB},
        {QStringLiteral("a.exe"), kMiB},
        {QStringLiteral("Tools/b.bat"), kMiB},
        {QStringLiteral("Tools/c.vbs"), kMiB},
        {QStringLiteral("Tools/d.msi"), kMiB},
    });
    QVERIFY(result.speaks);
    QCOMPARE(result.headline,
             QStringLiteral("A video with 4 programs inside: a.exe, Tools/b.bat and 2 more, "
                            "4.00 MB."));
    QCOMPARE(result.action, QStringLiteral("skip them"));
}

void TestProgramCheck::aGameOrADiscImageIsSilent()
{
    // A game: programs and data are biggest, an intro video beside them.
    const ProgramCheck::Result game = run({
        {QStringLiteral("Game/game.exe"), 900 * kMiB},
        {QStringLiteral("Game/intro.mkv"), 200 * kMiB},
    });
    QVERIFY(!game.speaks);
    QCOMPARE(game.programs.size(), 1); // still a programs chip, plain
    QVERIFY(game.headline.isEmpty());
    QVERIFY(game.content.isEmpty());

    // A disc image is biggest: silent, whatever program sits beside it.
    const ProgramCheck::Result disc = run({
        {QStringLiteral("App.iso"), 4000 * kMiB},
        {QStringLiteral("trailer.mp4"), 100 * kMiB},
        {QStringLiteral("crack/setup.exe"), kMiB},
    });
    QVERIFY(!disc.speaks);
    QVERIFY(disc.headline.isEmpty());
}

void TestProgramCheck::aOneFileProgramIsSilent()
{
    const ProgramCheck::Result result = run({{QStringLiteral("installer.exe"), 50 * kMiB}});
    QVERIFY(!result.speaks);
    QCOMPARE(result.programs.size(), 1);
}

void TestProgramCheck::aTieForTheBiggestKindIsSilent()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("a.mkv"), 100 * kMiB},
        {QStringLiteral("a.flac"), 50 * kMiB},
        {QStringLiteral("b.flac"), 50 * kMiB},
        {QStringLiteral("x.exe"), kMiB},
    });
    QVERIFY(!result.speaks);
}

void TestProgramCheck::aDeepShellScriptCounts()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("Season 1/E01.mkv"), 500 * kMiB},
        {QStringLiteral("Season 1/Bonus/Tools/Linux/play.sh"), 2048},
    });
    QVERIFY(result.speaks);
    QCOMPARE(result.headline,
             QStringLiteral("A video with a program inside: Season 1/Bonus/Tools/Linux/play.sh, "
                            "2 KB."));
}

void TestProgramCheck::skippedSaysSoWithUndo()
{
    const QList<TorrentFileEntry> film{
        {QStringLiteral("Night Train (1959).mkv"), 1400 * kMiB},
        {QStringLiteral("Codec/codec_pack.exe"), 1468006},
    };
    const ProgramCheck::Result one = run(film, {1});
    QVERIFY(one.speaks);
    QVERIFY(one.skipped);
    QVERIFY(one.headline.isEmpty());
    QVERIFY(one.action.isEmpty());
    QCOMPARE(one.skippedLine, QStringLiteral("Skipped codec_pack.exe."));
    QCOMPARE(one.skippedDetail,
             QStringLiteral("It won't download, so this torrent won't seed whole."));
    QCOMPARE(one.undo, QStringLiteral("undo"));
    QCOMPARE(one.bytes, 1468006);

    const ProgramCheck::Result several = run(
        {
            {QStringLiteral("01 Rain.flac"), 40 * kMiB},
            {QStringLiteral("setup.exe"), kMiB},
            {QStringLiteral("player.lnk"), kMiB},
        },
        {1, 2});
    QVERIFY(several.skipped);
    QCOMPARE(several.skippedLine, QStringLiteral("Skipped 2 programs."));
    QCOMPARE(several.skippedDetail,
             QStringLiteral("They won't download, so this torrent won't seed whole."));
}

void TestProgramCheck::partlySkippedNamesWhatIsStillTicked()
{
    const ProgramCheck::Result result = run(
        {
            {QStringLiteral("Film.mkv"), 700 * kMiB},
            {QStringLiteral("a.exe"), kMiB},
            {QStringLiteral("b.exe"), 2 * kMiB},
        },
        {1});
    QVERIFY(result.speaks);
    QVERIFY(!result.skipped);
    QCOMPARE(result.programs.size(), 2);
    QCOMPARE(result.bytes, 2 * kMiB);
    QCOMPARE(result.headline, QStringLiteral("A video with a program inside: b.exe, 2.00 MB."));
}

void TestProgramCheck::extensionsIgnoreCase()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("Film.MKV"), 700 * kMiB},
        {QStringLiteral("SETUP.EXE"), kMiB},
        {QStringLiteral("Run.AppImage"), kMiB},
    });
    QVERIFY(result.speaks);
    QCOMPARE(result.programs.size(), 2);
}

void TestProgramCheck::theLiteralRowJsAndShAreProgramsHtmlIsNot()
{
    // C57 AX2 names its row literally, so `.js` and `.sh` count as programs even where they are
    // a web page's script or a harmless helper; `.html` is not in the row and stays an extra
    // (an advert at the top level, TorrentExtras).
    const QList<TorrentFileEntry> files{
        {QStringLiteral("Film.mkv"), 700 * kMiB},
        {QStringLiteral("index.html"), 1024},
        {QStringLiteral("Site/app.js"), 1024},
        {QStringLiteral("tools/fix.sh"), 1024},
    };
    const QList<FileKinds::Kind> kinds = FileKinds::classify(files);
    QCOMPARE(kinds.at(1), FileKinds::Kind::Extras);
    QCOMPARE(kinds.at(2), FileKinds::Kind::Programs);
    QCOMPARE(kinds.at(3), FileKinds::Kind::Programs);
    const ProgramCheck::Result result = run(files);
    QVERIFY(result.speaks);
    QCOMPARE(result.programs.size(), 2);
    QCOMPARE(result.programs.at(0).path, QStringLiteral("Site/app.js"));
}

void TestProgramCheck::theMapCarriesEveryField()
{
    const ProgramCheck::Result result = run({
        {QStringLiteral("Film.mkv"), 700 * kMiB},
        {QStringLiteral("Codec/codec_pack.exe"), kMiB},
    });
    const QVariantMap map = result.toMap();
    for (const char *key : {"speaks",
                            "content",
                            "programs",
                            "bytes",
                            "headline",
                            "detail",
                            "action",
                            "skipped",
                            "skippedLine",
                            "skippedDetail",
                            "undo"})
        QVERIFY2(map.contains(QLatin1String(key)), key);
    const QVariantMap program = map.value(QStringLiteral("programs")).toList().at(0).toMap();
    QCOMPARE(program.value(QStringLiteral("index")).toInt(), 1);
    QCOMPARE(program.value(QStringLiteral("path")).toString(),
             QStringLiteral("Codec/codec_pack.exe"));
    QCOMPARE(program.value(QStringLiteral("size")).toLongLong(), kMiB);
    QVERIFY(map.value(QStringLiteral("speaks")).toBool());

    // Nothing at all: silent, no programs.
    const QVariantMap none = ProgramCheck::Result().toMap();
    QVERIFY(!none.value(QStringLiteral("speaks")).toBool());
    QVERIFY(none.value(QStringLiteral("programs")).toList().isEmpty());
}

QTEST_MAIN(TestProgramCheck)
#include "tst_programcheck.moc"
