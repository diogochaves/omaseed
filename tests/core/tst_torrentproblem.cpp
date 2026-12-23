// docs/28 §2 and §5 (#54): qBittorrent's log lines taken apart, tied to their torrent and
// worded. The first lines are copied from the :8081 playground (qBittorrent 5.2.3,
// libtorrent 2.1.1) after `swarm.sh break error` and `break missing`.

#include "core/TorrentProblem.hpp"

#include <QTest>

using omaseed::core::ProblemLine;
using omaseed::core::Torrent;
using omaseed::core::TorrentProblem;
namespace ProblemMatch = omaseed::core::ProblemMatch;

namespace {

const QString kFileError = QStringLiteral(
    "File error alert. Torrent: \"unwritable-fixture.bin\". File: "
    "\"/home/chaves/.local/share/omaseed-test/downloads/swarm-readonly/unwritable-fixture.bin\". "
    "Reason: \"ad91d5 file_open "
    "(/home/chaves/.local/share/omaseed-test/downloads/swarm-readonly/unwritable-fixture.bin) "
    "error: Permission denied\"");

const QString kRestoreFailed = QStringLiteral(
    "Failed to restore torrent. Files were probably moved or storage isn't accessible. Torrent: "
    "\"tiny-notes.txt\". Reason: \"81f2da fast resume rejected. "
    "file_stat(/home/chaves/.local/share/omaseed-test/downloads/swarm/tiny-notes.txt): "
    "mismatching file size\"");

Torrent torrent(const QString &hash,
                const QString &name,
                const QString &savePath,
                const QString &v2 = QString())
{
    Torrent t;
    t.hash = hash;
    t.infohashV1 = hash;
    t.infohashV2 = v2;
    t.name = name;
    t.savePath = savePath;
    t.contentPath = savePath + QLatin1Char('/') + name;
    return t;
}

} // namespace

class TestTorrentProblem : public QObject
{
    Q_OBJECT

private slots:
    void parsesAFileError();
    void parsesARestoreFailure();
    void parsesATranslatedLine();
    void parsesNamesWithQuotes();
    void parsesLibtorrent20sNameHead();
    void parsesTheEnglishTorrentErroredLine();
    void ignoresOtherWarnings();
    void matchesByHashPrefixOverTheName();
    void aPrefixNobodyHasIsNotANamesakes();
    void prefixUsesV2WhenThereIsOne();
    void matchesByNameWithoutAPrefix();
    void twinsAreToldApartByTheFilePath();
    void twinsInOneFolderAreAmbiguous();
    void aLineForAGoneTorrentMatchesNothing();
    void wordsEachCause_data();
    void wordsEachCause();
    void anInvalidArgumentIsABadNameOnlyWhenTheNameIs();
    void namesTheDiskRejects_data();
    void namesTheDiskRejects();
    void wordsAMissingFilesLine();
    void unknownMessagesKeepQbittorrentsWords();
    void notLoggedSaysSo();
    void aStuckMoveIsFinishedAndStillInTheIncompleteFolder();
    void aStuckMoveSaysWhereAndWhy();
    void anEnginesTextIsTakenApart();
    void anEnginesFailedMoveIsItsOwnBlock();
    void delugesFailedMoveNeedsARecheck();
    void anEnginesErrorInPlaceReadsItsCause();
    void anEnginesTextItCantReadKeepsItsWords();
};

void TestTorrentProblem::parsesAFileError()
{
    const ProblemLine line = ProblemLine::parse(kFileError);
    QCOMPARE(line.kind, ProblemLine::Kind::FileError);
    QCOMPARE(line.hashPrefix, QStringLiteral("ad91d5"));
    QVERIFY(line.libtorrentName.isEmpty());
    QCOMPARE(line.operation, QStringLiteral("file_open"));
    QCOMPARE(line.file,
             QStringLiteral("/home/chaves/.local/share/omaseed-test/downloads/swarm-readonly/"
                            "unwritable-fixture.bin"));
    QCOMPARE(line.systemMessage, QStringLiteral("Permission denied"));
    QVERIFY(line.quoted.contains(QStringLiteral("unwritable-fixture.bin")));
}

void TestTorrentProblem::parsesARestoreFailure()
{
    const ProblemLine line = ProblemLine::parse(kRestoreFailed);
    QCOMPARE(line.kind, ProblemLine::Kind::RestoreFailed);
    QCOMPARE(line.hashPrefix, QStringLiteral("81f2da"));
    QCOMPARE(line.operation, QStringLiteral("file_stat"));
    QCOMPARE(
        line.file,
        QStringLiteral("/home/chaves/.local/share/omaseed-test/downloads/swarm/tiny-notes.txt"));
    QCOMPARE(line.systemMessage, QStringLiteral("mismatching file size"));
    QCOMPARE(line.quoted, QStringList{QStringLiteral("tiny-notes.txt")});
}

// qBittorrent translates its part; libtorrent's part stays English.
void TestTorrentProblem::parsesATranslatedLine()
{
    const ProblemLine line = ProblemLine::parse(
        QStringLiteral("Alerte d'erreur de fichier. Torrent : « x » ignored, Torrent : \"Film "
                       "(2026)\". Fichier : \"/m/Film (2026)/a.mkv\". Raison : \"0a1b2c file_write "
                       "(/m/Film (2026)/a.mkv) error: No space left on device\""));
    QCOMPARE(line.kind, ProblemLine::Kind::FileError);
    QCOMPARE(line.hashPrefix, QStringLiteral("0a1b2c"));
    QCOMPARE(line.file, QStringLiteral("/m/Film (2026)/a.mkv"));
    QCOMPARE(line.systemMessage, QStringLiteral("No space left on device"));
    QVERIFY(line.quoted.contains(QStringLiteral("Film (2026)")));
}

// #396: qBittorrent writes names as they are, their quotes too.
void TestTorrentProblem::parsesNamesWithQuotes()
{
    for (const QString &name : {QStringLiteral("say \"hi\".txt"),
                                QStringLiteral("12\" Mix"),
                                QStringLiteral("a \"b\""),
                                QStringLiteral("\"b\". c")}) {
        const ProblemLine file = ProblemLine::parse(
            QStringLiteral("File error alert. Torrent: \"%1\". File: \"/d/%1\". Reason: "
                           "\"ad91d5 file_open (/d/%1) error: Invalid argument\"")
                .arg(name));
        QCOMPARE(file.kind, ProblemLine::Kind::FileError);
        QCOMPARE(file.file, QStringLiteral("/d/") + name);
        QCOMPARE(file.systemMessage, QStringLiteral("Invalid argument"));
        QCOMPARE(file.quoted, QStringList({name, QStringLiteral("/d/") + name}));

        const ProblemLine move = ProblemLine::parse(
            QStringLiteral("Failed to move torrent. Torrent: \"%1\". Source: \"/d/%1\". "
                           "Destination: \"/e\". Reason: \"ad91d5 storage move failed. file_rename "
                           "(/d/%1/x): Permission denied\"")
                .arg(name));
        QCOMPARE(move.kind, ProblemLine::Kind::MoveFailed);
        QCOMPARE(move.source, QStringLiteral("/d/") + name);
        QCOMPARE(move.destination, QStringLiteral("/e"));
    }
}

void TestTorrentProblem::parsesLibtorrent20sNameHead()
{
    const ProblemLine line = ProblemLine::parse(QStringLiteral(
        "File error alert. Torrent: \"Open Movie Night\". File: \"/m/a.mkv\". "
        "Reason: \"Open Movie Night file_read (/m/a.mkv) error: Input/output error\""));
    QCOMPARE(line.kind, ProblemLine::Kind::FileError);
    QVERIFY(line.hashPrefix.isEmpty());
    QCOMPARE(line.libtorrentName, QStringLiteral("Open Movie Night"));
    QCOMPARE(line.operation, QStringLiteral("file_read"));
}

void TestTorrentProblem::parsesTheEnglishTorrentErroredLine()
{
    ProblemLine line = ProblemLine::parse(QStringLiteral(
        "Torrent errored. Torrent: \"x.iso\". Error: \"No such file or directory\""));
    QCOMPARE(line.kind, ProblemLine::Kind::TorrentErrored);
    QCOMPARE(line.quoted, QStringList{QStringLiteral("x.iso")});
    QCOMPARE(line.systemMessage, QStringLiteral("No such file or directory"));

    // Upload-only mode wraps the reason once more.
    line = ProblemLine::parse(QStringLiteral(
        "Torrent errored. Torrent: \"x.iso\". Error: \"Couldn't write to file. Reason: "
        "\"Read-only file system\". Torrent is now in \"upload only\" mode.\""));
    QCOMPARE(line.kind, ProblemLine::Kind::TorrentErrored);
    QCOMPARE(line.systemMessage, QStringLiteral("Read-only file system"));
}

void TestTorrentProblem::ignoresOtherWarnings()
{
    for (const QString &message :
         {QStringLiteral("Detected inconsistent data: invalid category. Torrent: \"a\". "
                         "Category: \"b\""),
          // A URL seed line is docs/32's (#55, tst_failurelines), never a reason for an error.
          QStringLiteral("WebUI: Now listening on IP: 127.0.0.1, port: 8081"),
          QString()}) {
        QCOMPARE(ProblemLine::parse(message).kind, ProblemLine::Kind::Unknown);
    }
}

void TestTorrentProblem::matchesByHashPrefixOverTheName()
{
    // Two torrents of the same name: the prefix alone says which.
    const QList<Torrent> torrents{
        torrent(QStringLiteral("ad91d5aa00"),
                QStringLiteral("unwritable-fixture.bin"),
                QStringLiteral("/a")),
        torrent(QStringLiteral("ffffff0000"),
                QStringLiteral("unwritable-fixture.bin"),
                QStringLiteral("/b")),
    };
    bool ambiguous = true;
    QCOMPARE(ProblemMatch::match(ProblemLine::parse(kFileError), torrents, &ambiguous),
             QStringList{QStringLiteral("ad91d5aa00")});
    QVERIFY(!ambiguous);
}

// #396: the line's own torrent isn't in error any more, or is gone. Its namesake got its error, and
// its folder and buttons with it.
void TestTorrentProblem::aPrefixNobodyHasIsNotANamesakes()
{
    const ProblemLine line = ProblemLine::parse(kFileError);
    QCOMPARE(line.hashPrefix, QStringLiteral("ad91d5"));
    const QList<Torrent> twin{torrent(QStringLiteral("ffffff0000"),
                                      QStringLiteral("unwritable-fixture.bin"),
                                      QStringLiteral("/b"))};
    QCOMPARE(ProblemMatch::match(line, twin, nullptr), QStringList());

    // libtorrent 2.0 prints a name there, which may be six hex characters.
    const ProblemLine named = ProblemLine::parse(
        QStringLiteral("File error alert. Torrent: \"facade\". File: \"/x/facade\". "
                       "Reason: \"facade file_open (/x/facade) error: Permission denied\""));
    const QList<Torrent> facade{
        torrent(QStringLiteral("1"), QStringLiteral("facade"), QStringLiteral("/x"))};
    QCOMPARE(ProblemMatch::match(named, facade, nullptr), QStringList{QStringLiteral("1")});
}

void TestTorrentProblem::prefixUsesV2WhenThereIsOne()
{
    // A hybrid: libtorrent prints the v2 hash's prefix, not the v1 the API keys it by.
    const QList<Torrent> torrents{
        torrent(QStringLiteral("88f8d6f9ae"),
                QStringLiteral("other-name"),
                QStringLiteral("/a"),
                QStringLiteral("ad91d5c42f9226")),
    };
    QCOMPARE(ProblemMatch::match(ProblemLine::parse(kFileError), torrents, nullptr),
             QStringList{QStringLiteral("88f8d6f9ae")});
}

void TestTorrentProblem::matchesByNameWithoutAPrefix()
{
    const ProblemLine line = ProblemLine::parse(
        QStringLiteral("File error alert. Torrent: \"b\". File: \"/x/b\". "
                       "Reason: \"b file_open (/x/b) error: Permission denied\""));
    const QList<Torrent> torrents{
        torrent(QStringLiteral("1"), QStringLiteral("a"), QStringLiteral("/x")),
        torrent(QStringLiteral("2"), QStringLiteral("b"), QStringLiteral("/x"))};
    QCOMPARE(ProblemMatch::match(line, torrents, nullptr), QStringList{QStringLiteral("2")});
}

void TestTorrentProblem::twinsAreToldApartByTheFilePath()
{
    const ProblemLine line = ProblemLine::parse(
        QStringLiteral("File error alert. Torrent: \"Album\". File: \"/music/b/Album/01.flac\". "
                       "Reason: \"Album file_read (/music/b/Album/01.flac) error: Input/output "
                       "error\""));
    const QList<Torrent> torrents{
        torrent(QStringLiteral("1"), QStringLiteral("Album"), QStringLiteral("/music/a")),
        torrent(QStringLiteral("2"), QStringLiteral("Album"), QStringLiteral("/music/b")),
    };
    bool ambiguous = true;
    QCOMPARE(ProblemMatch::match(line, torrents, &ambiguous), QStringList{QStringLiteral("2")});
    QVERIFY(!ambiguous);
}

void TestTorrentProblem::twinsInOneFolderAreAmbiguous()
{
    const ProblemLine line = ProblemLine::parse(
        QStringLiteral("File error alert. Torrent: \"Album\". File: \"/music/Album/01.flac\". "
                       "Reason: \"Album file_read (/music/Album/01.flac) error: Input/output "
                       "error\""));
    const QList<Torrent> torrents{
        torrent(QStringLiteral("1"), QStringLiteral("Album"), QStringLiteral("/music")),
        torrent(QStringLiteral("2"), QStringLiteral("Album"), QStringLiteral("/music")),
    };
    bool ambiguous = false;
    QCOMPARE(ProblemMatch::match(line, torrents, &ambiguous),
             (QStringList{QStringLiteral("1"), QStringLiteral("2")}));
    QVERIFY(ambiguous);
}

void TestTorrentProblem::aLineForAGoneTorrentMatchesNothing()
{
    const QList<Torrent> torrents{
        torrent(QStringLiteral("123456"), QStringLiteral("something else"), QStringLiteral("/a"))};
    QVERIFY(ProblemMatch::match(ProblemLine::parse(kFileError), torrents, nullptr).isEmpty());
}

void TestTorrentProblem::wordsEachCause_data()
{
    QTest::addColumn<QString>("operation");
    QTest::addColumn<QString>("message");
    QTest::addColumn<QString>("headline");
    QTest::addColumn<QString>("cause");
    QTest::addColumn<QStringList>("actions");

    const QStringList locationStart{QStringLiteral("location"), QStringLiteral("start")};
    QTest::newRow("no access") << "file_open" << "Permission denied"
                               << "Can't write to its save folder" << "no access" << locationStart;
    QTest::newRow("no read access") << "file_read" << "Permission denied" << "Can't read its files"
                                    << "no access" << locationStart;
    QTest::newRow("read-only") << "file_write" << "Read-only file system"
                               << "Its save folder is on a read-only disk" << "read-only"
                               << locationStart;
    QTest::newRow("full") << "file_write" << "No space left on device" << "The disk is full"
                          << "disk full" << locationStart;
    QTest::newRow("gone") << "file_open" << "No such file or directory"
                          << "A file or folder it needs is gone" << "missing"
                          << QStringList{QStringLiteral("location"), QStringLiteral("recheck")};
    QTest::newRow("read failed") << "file_read" << "Input/output error" << "The disk failed a read"
                                 << "disk error"
                                 << QStringList{QStringLiteral("recheck"), QStringLiteral("start")};
    QTest::newRow("write failed") << "file_write" << "Input/output error"
                                  << "The disk failed a write" << "disk error"
                                  << QStringList{QStringLiteral("recheck"),
                                                 QStringLiteral("start")};
    QTest::newRow("long name") << "file_open" << "File name too long"
                               << "A file name is too long for this disk" << "name too long"
                               << QStringList{QStringLiteral("rename"), QStringLiteral("start")};
    // #108: f.bin is a name every disk takes, so this EINVAL is not about the name.
    QTest::newRow("refused") << "file_open" << "Invalid argument"
                             << "The disk refused to open a file" << "can't open"
                             << QStringList{QStringLiteral("checkDisk"), QStringLiteral("start")};
}

void TestTorrentProblem::wordsEachCause()
{
    QFETCH(QString, operation);
    QFETCH(QString, message);
    QFETCH(QString, headline);
    QFETCH(QString, cause);
    QFETCH(QStringList, actions);

    const ProblemLine line = ProblemLine::parse(
        QStringLiteral("File error alert. Torrent: \"t\". File: \"/d/t/f.bin\". Reason: \"abcdef "
                       "%1 (/d/t/f.bin) error: %2\"")
            .arg(operation, message));
    const TorrentProblem problem = ProblemMatch::describe(line);
    QVERIFY(problem.found);
    QCOMPARE(problem.headline, headline);
    QCOMPARE(problem.cause, cause);
    QCOMPARE(problem.actions, actions);
    QCOMPARE(problem.folder, QStringLiteral("/d/t"));
    QVERIFY2(problem.detail.startsWith(message + QStringLiteral(", ")), qPrintable(problem.detail));
    QVERIFY(problem.detail.endsWith(QStringLiteral(" f.bin")));
}

// #108: qBittorrent's line for an EINVAL on file_open, the shape it logs, for a file whose name
// every disk takes (the volume's records were damaged) and for one whose name an NTFS or exFAT
// disk refuses. Only the second is a bad name.
void TestTorrentProblem::anInvalidArgumentIsABadNameOnlyWhenTheNameIs()
{
    const auto lineFor = [](const QString &folder, const QString &file) {
        const QString path = folder + QLatin1Char('/') + file;
        return QStringLiteral("File error alert. Torrent: \"%1\". File: \"%2\". Reason: \"3f9a1c "
                              "file_open (%2) error: Invalid argument\"")
            .arg(folder.mid(folder.lastIndexOf(QLatin1Char('/')) + 1), path);
    };

    const TorrentProblem valid = ProblemMatch::describe(ProblemLine::parse(
        lineFor(QStringLiteral("/media/disk/Some.Film.2017.2160p.BluRay.x265-GROUP"),
                QStringLiteral("Some.Film.2017.2160p.BluRay.x265-GROUP.mkv"))));
    QCOMPARE(valid.causeKey, QStringLiteral("openRefused"));
    QCOMPARE(valid.headline, QStringLiteral("The disk refused to open a file"));
    QCOMPARE(valid.cause, QStringLiteral("can't open"));
    QCOMPARE(
        valid.detail,
        QStringLiteral("Invalid argument, opening Some.Film.2017.2160p.BluRay.x265-GROUP.mkv"));
    QCOMPARE(valid.advice, QStringLiteral("The file or the disk may be damaged."));
    // Check the disk first; trying again second; renaming would not help.
    QCOMPARE(valid.actions, (QStringList{QStringLiteral("checkDisk"), QStringLiteral("start")}));
    QCOMPARE(valid.toMap().value(QStringLiteral("advice")).toString(), valid.advice);

    const TorrentProblem badName = ProblemMatch::describe(
        ProblemLine::parse(lineFor(QStringLiteral("/media/disk/Some Show: The Return (2017)"),
                                   QStringLiteral("Episode 1? Pilot.mkv"))));
    QCOMPARE(badName.causeKey, QStringLiteral("badName"));
    QCOMPARE(badName.headline, QStringLiteral("A file name isn't allowed on this disk"));
    QCOMPARE(badName.cause, QStringLiteral("bad name"));
    QVERIFY(badName.advice.isEmpty());
    QCOMPARE(badName.actions, (QStringList{QStringLiteral("rename"), QStringLiteral("start")}));
}

void TestTorrentProblem::namesTheDiskRejects_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("rejected");

    const QString ok;
    QTest::newRow("letters, digits, dots, dashes")
        << "/media/disk/Some.Film.2017.2160p/Some.Film-2017.mkv" << ok;
    QTest::newRow("spaces and brackets inside") << "/media/disk/A Film (2017) [x]/a b.mkv" << ok;
    QTest::newRow("accents") << "/media/disk/Ünïcødé/é.flac" << ok;
    QTest::newRow("a Windows drive") << "C:\\Downloads\\film.mkv" << ok;
    QTest::newRow("CONTACT is no device") << "/media/disk/CONTACT/console.txt" << ok;
    QTest::newRow("colon") << "/media/disk/Show: Part 1/e.mkv" << "Show: Part 1";
    QTest::newRow("question mark") << "/media/disk/s/What?.mkv" << "What?.mkv";
    QTest::newRow("star") << "/media/disk/s/a*b" << "a*b";
    QTest::newRow("angle brackets") << "/media/disk/s/<a>" << "<a>";
    QTest::newRow("quote") << "/media/disk/s/say \"hi\".txt" << "say \"hi\".txt";
    QTest::newRow("pipe") << "/media/disk/s/a|b" << "a|b";
    QTest::newRow("control character") << QStringLiteral("/media/disk/s/a\tb") << "a\tb";
    QTest::newRow("trailing dot") << "/media/disk/Dir./f.mkv" << "Dir.";
    QTest::newRow("trailing space") << "/media/disk/Dir /f.mkv" << "Dir ";
    QTest::newRow("reserved") << "/media/disk/s/NUL" << "NUL";
    QTest::newRow("reserved, any case, extension") << "/media/disk/s/con.txt" << "con.txt";
    QTest::newRow("reserved port") << "/media/disk/s/COM3.log" << "COM3.log";
    const QString longName = QString(256, QLatin1Char('a'));
    QTest::newRow("256 bytes") << "/media/disk/s/" + longName << longName;
    // 128 two-byte characters: 128 characters, 256 bytes.
    const QString wide = QString(128, QChar(0x00e9));
    QTest::newRow("256 bytes in UTF-8") << "/media/disk/s/" + wide << wide;
    QTest::newRow("255 bytes") << "/media/disk/s/" + QString(255, QLatin1Char('a')) << ok;
}

void TestTorrentProblem::namesTheDiskRejects()
{
    QFETCH(QString, path);
    QFETCH(QString, rejected);
    QCOMPARE(ProblemMatch::nameTheDiskRejects(path), rejected);
}

void TestTorrentProblem::wordsAMissingFilesLine()
{
    const TorrentProblem problem = ProblemMatch::describe(ProblemLine::parse(kRestoreFailed));
    QVERIFY(problem.missingFiles);
    QCOMPARE(problem.headline, QStringLiteral("Its files aren't where qBittorrent left them"));
    QCOMPARE(problem.detail,
             QStringLiteral("Moved, deleted or changed since qBittorrent last ran (mismatching "
                            "file size)"));
    QCOMPARE(problem.actions, (QStringList{QStringLiteral("location"), QStringLiteral("recheck")}));
}

void TestTorrentProblem::unknownMessagesKeepQbittorrentsWords()
{
    const TorrentProblem problem = ProblemMatch::describe(ProblemLine::parse(
        QStringLiteral("File error alert. Torrent: \"t\". File: \"/d/f\". Reason: \"abcdef "
                       "file_open (/d/f) error: too many open files\"")));
    QCOMPARE(problem.headline, QStringLiteral("Too many open files"));
    QCOMPARE(problem.cause, QStringLiteral("error"));
    QCOMPARE(problem.causeKey, QStringLiteral("other"));
    QCOMPARE(problem.actions, (QStringList{QStringLiteral("start"), QStringLiteral("recheck")}));
}

void TestTorrentProblem::notLoggedSaysSo()
{
    const TorrentProblem problem = ProblemMatch::notLogged(false);
    QVERIFY(!problem.found);
    QCOMPARE(problem.headline, QStringLiteral("qBittorrent didn't log a reason"));
    QCOMPARE(problem.cause, QStringLiteral("error"));
    QCOMPARE(ProblemMatch::notLogged(true).cause, QStringLiteral("missing files"));
}

namespace {

/// #117's half-move: finished into /mnt/media/Downloads, which was full; still under
/// /mnt/fast/incomplete, seeding.
Torrent stuckTorrent()
{
    Torrent t;
    t.hash = QStringLiteral("5e1d0c0000000000000000000000000000000000");
    t.infohashV1 = t.hash;
    t.name = QStringLiteral("Field Recordings Vol. 3");
    t.progress = 1.0;
    t.status = {omaseed::core::TorrentPhase::Seeding,
                omaseed::core::TorrentFlag::Stalled,
                QStringLiteral("stalledUP")};
    t.savePath = QStringLiteral("/mnt/media/Downloads");
    t.downloadPath = QStringLiteral("/mnt/fast/incomplete");
    t.contentPath = QStringLiteral("/mnt/fast/incomplete/Field Recordings Vol. 3");
    return t;
}

} // namespace

// docs/44 D13 (DECISIONS C17): progress 1, not moving, a download path, the content under it.
void TestTorrentProblem::aStuckMoveIsFinishedAndStillInTheIncompleteFolder()
{
    Torrent t = stuckTorrent();
    QVERIFY(ProblemMatch::isStuckMove(t));

    Torrent moved = t;
    moved.contentPath = QStringLiteral("/mnt/media/Downloads/Field Recordings Vol. 3");
    QVERIFY(!ProblemMatch::isStuckMove(moved));

    Torrent downloading = t;
    downloading.progress = 0.5;
    QVERIFY(!ProblemMatch::isStuckMove(downloading));

    Torrent moving = t;
    moving.status.phase = omaseed::core::TorrentPhase::Moving;
    QVERIFY(!ProblemMatch::isStuckMove(moving));

    Torrent noIncomplete = t;
    noIncomplete.downloadPath.clear();
    QVERIFY(!ProblemMatch::isStuckMove(noIncomplete));

    // The incomplete folder is its save folder: nowhere to go.
    Torrent same = t;
    same.savePath = t.downloadPath;
    QVERIFY(!ProblemMatch::isStuckMove(same));

    // A save folder under the incomplete one: the content under both has arrived.
    Torrent nested = t;
    nested.savePath = QStringLiteral("/mnt/fast/incomplete");
    nested.downloadPath = QStringLiteral("/mnt/fast");
    QVERIFY(!ProblemMatch::isStuckMove(nested));
}

void TestTorrentProblem::aStuckMoveSaysWhereAndWhy()
{
    // As qBittorrent 5.2.4 logs it (scripts/dev/stuck-walk.sh): the source is the incomplete
    // folder, and libtorrent's reason names a source file, not the full destination (#117).
    const ProblemLine line = ProblemLine::parse(QStringLiteral(
        "Failed to move torrent. Torrent: \"Field Recordings Vol. 3\". Source: "
        "\"/mnt/fast/incomplete\". Destination: \"/mnt/media/Downloads\". Reason: \"5e1d0c storage "
        "move failed. file_truncate (/mnt/fast/incomplete/Field Recordings Vol. 3/01.flac): No "
        "space left on device\""));
    QCOMPARE(line.kind, ProblemLine::Kind::MoveFailed);

    const TorrentProblem problem = ProblemMatch::describeStuckMove(stuckTorrent(), &line);
    QVERIFY(problem.found);
    QVERIFY(problem.stuckMove);
    QCOMPARE(problem.causeKey, QStringLiteral("stuckMove"));
    QCOMPARE(problem.cause, QStringLiteral("move failed"));
    QCOMPARE(problem.headline,
             QStringLiteral("Finished, but its files never reached /mnt/media/Downloads"));
    QCOMPARE(problem.detail,
             QStringLiteral("qBittorrent couldn't move them: No space left on device. It's "
                            "seeding from /mnt/fast/incomplete. Once there is room, a recheck "
                            "moves it there."));
    QVERIFY(problem.folder.isEmpty());
    QCOMPARE(problem.advice, QStringLiteral("Partial copies may be left in the destination."));
    // DECISIONS C28 (#158): a recheck is the retry, since a move to the same folder does nothing.
    QCOMPARE(problem.actions,
             QStringList({QStringLiteral("bothFolders"),
                          QStringLiteral("recheck"),
                          QStringLiteral("location")}));
    QCOMPARE(problem.destination, QStringLiteral("/mnt/media/Downloads"));
    QCOMPARE(problem.source, QStringLiteral("/mnt/fast/incomplete"));
    QCOMPARE(problem.toMap().value(QStringLiteral("stuckMove")).toBool(), true);

    // No line: it says where the files are and doesn't guess why.
    const TorrentProblem unlogged = ProblemMatch::describeStuckMove(stuckTorrent(), nullptr);
    QVERIFY(!unlogged.found);
    QCOMPARE(unlogged.detail,
             QStringLiteral("Its files are still in its incomplete folder. It's seeding from "
                            "/mnt/fast/incomplete. Once there is room, a recheck moves it "
                            "there."));
    QCOMPARE(unlogged.headline, problem.headline);
}

// DECISIONS C25 K24: an engine's own text, the system's words and a move's two folders, in any
// language for the folders (two quoted absolute paths).
void TestTorrentProblem::anEnginesTextIsTakenApart()
{
    using omaseed::core::ProblemMatch::readEngineText;
    const auto move = readEngineText(
        QStringLiteral("Couldn't move '/srv/films/Short: Film' to '/tmp/locked/dest': "
                       "Permission denied (13)"));
    QCOMPARE(move.message, QStringLiteral("Permission denied"));
    QCOMPARE(move.from, QStringLiteral("/srv/films/Short: Film"));
    QCOMPARE(move.to, QStringLiteral("/tmp/locked/dest"));
    QVERIFY(move.isMove());
    const auto german = readEngineText(
        QStringLiteral("Konnte '/a/b' nicht nach '/c/d' verschieben: Keine Berechtigung (13)"));
    QVERIFY(german.isMove());
    QCOMPARE(german.to, QStringLiteral("/c/d"));
    const auto plain = readEngineText(QStringLiteral("No space left on device (28)"));
    QCOMPARE(plain.message, QStringLiteral("No space left on device"));
    QVERIFY(!plain.isMove());
    QCOMPARE(
        readEngineText(QStringLiteral("Failed to move download folder: Permission denied")).message,
        QStringLiteral("Permission denied"));
}

// Board 47 §F `sf07` and `stk`: a failed move reads "Didn't move", the engine's words whole,
// where its files still are; "start it here" leads.
void TestTorrentProblem::anEnginesFailedMoveIsItsOwnBlock()
{
    Torrent t;
    t.hash = QStringLiteral("aa");
    t.savePath = QStringLiteral("/srv/films");
    t.errorMessage =
        QStringLiteral("Couldn't move '/srv/films' to '/tmp/locked/dest': Permission denied (13)");
    const QDateTime seen = QDateTime::fromSecsSinceEpoch(1'800'000'000);
    const TorrentProblem p = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), seen);
    QVERIFY(p.found);
    QCOMPARE(p.engine, QStringLiteral("Transmission"));
    QVERIFY(p.failedMove);
    QCOMPARE(p.headline, QStringLiteral("Didn't move"));
    QCOMPARE(p.detail, QStringLiteral("Transmission: “%1”").arg(t.errorMessage));
    QCOMPARE(p.causeKey, QStringLiteral("noAccess"));
    QCOMPARE(p.cause, QStringLiteral("no access"));
    QCOMPARE(p.source, QStringLiteral("/srv/films"));
    QCOMPARE(p.destination, QStringLiteral("/tmp/locked/dest"));
    QCOMPARE(p.note, QStringLiteral("Transmission stopped it · its files are still in /srv/films"));
    QCOMPARE(p.rowSentence,
             QStringLiteral("Transmission couldn't move it to /tmp/locked/dest · "
                            "it stopped the torrent"));
    QCOMPARE(p.actions, QStringList({QStringLiteral("startHere"), QStringLiteral("location")}));
    QCOMPARE(p.line, t.errorMessage);
    QCOMPARE(p.loggedAt, seen);
    const QVariantMap map = p.toMap();
    QCOMPARE(map.value(QStringLiteral("engine")).toString(), QStringLiteral("Transmission"));
    QVERIFY(map.value(QStringLiteral("failedMove")).toBool());

    // Done downloading, out of the incomplete folder: "when it finished", both folders.
    Torrent done = t;
    done.downloadPath = QStringLiteral("/srv/incomplete");
    done.errorMessage =
        QStringLiteral("Couldn't move '/srv/incomplete' to '/srv/films': Permission denied (13)");
    const TorrentProblem d = ProblemMatch::fromEngine(done, QStringLiteral("Transmission"), seen);
    QCOMPARE(d.headline, QStringLiteral("Didn't move when it finished"));
    QCOMPARE(d.note, QStringLiteral("Transmission stopped it · its files are in /srv/incomplete"));
    QCOMPARE(d.rowSentence,
             QStringLiteral("Transmission couldn't move it out of the incomplete "
                            "folder · it stopped the torrent"));
    QCOMPARE(d.actions,
             QStringList({QStringLiteral("startHere"),
                          QStringLiteral("bothFolders"),
                          QStringLiteral("location")}));
}

// Board 47 §F `sf07` and `unw` on Deluge (C25 K24): it paused the torrent; its failed move
// names no folder and only a recheck clears it, so recheck leads; an error in place resumes.
void TestTorrentProblem::delugesFailedMoveNeedsARecheck()
{
    using omaseed::core::ProblemMatch::EngineStop;
    Torrent t;
    t.hash = QStringLiteral("cc");
    t.savePath = QStringLiteral("/srv/films");
    t.errorMessage = QStringLiteral("Failed to move download folder: Permission denied");
    QVERIFY(ProblemMatch::readEngineText(t.errorMessage).isMove());
    const TorrentProblem p =
        ProblemMatch::fromEngine(t, QStringLiteral("Deluge"), {}, EngineStop::Pauses);
    QVERIFY(p.failedMove);
    QCOMPARE(p.headline, QStringLiteral("Didn't move"));
    QCOMPARE(p.detail,
             QStringLiteral("Deluge: “Failed to move download folder: Permission denied”"));
    QCOMPARE(p.cause, QStringLiteral("no access"));
    QCOMPARE(p.source, QStringLiteral("/srv/films"));
    QVERIFY(p.destination.isEmpty());
    QCOMPARE(p.note, QStringLiteral("Deluge paused it · only a recheck clears this error"));
    QCOMPARE(p.rowSentence,
             QStringLiteral("Deluge couldn't move its files · it paused the torrent"));
    QCOMPARE(p.actions, QStringList({QStringLiteral("recheck"), QStringLiteral("location")}));

    // An error in place: libtorrent's, which a resume clears, so retry leads.
    t.errorMessage = QStringLiteral("Permission denied");
    const TorrentProblem w =
        ProblemMatch::fromEngine(t, QStringLiteral("Deluge"), {}, EngineStop::Pauses);
    QVERIFY(!w.failedMove);
    QCOMPARE(w.headline, QStringLiteral("Deluge can't write to its save folder"));
    QCOMPARE(w.detail, QStringLiteral("Deluge says: “Permission denied”"));
    QCOMPARE(w.actions.constFirst(), QStringLiteral("start"));
    QCOMPARE(w.note, QStringLiteral("Deluge paused it · retry resumes it"));
    QCOMPARE(w.rowSentence,
             QStringLiteral("Deluge can't write to its save folder · it paused the torrent"));
}

// Board 47 §F `unw`: an error in place, its cause read, the engine's words quoted, its folder;
// starting it leads (C20's retry first, as K24 has it).
void TestTorrentProblem::anEnginesErrorInPlaceReadsItsCause()
{
    Torrent t;
    t.hash = QStringLiteral("bb");
    t.savePath = QStringLiteral("/home/sbx/Downloads/swarm-readonly/");
    t.errorMessage = QStringLiteral("Permission denied (13)");
    const TorrentProblem p = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QVERIFY(!p.failedMove);
    QCOMPARE(p.headline, QStringLiteral("Transmission can't write to its save folder"));
    QCOMPARE(p.detail, QStringLiteral("Transmission says: “Permission denied (13)”"));
    QCOMPARE(p.folder, QStringLiteral("/home/sbx/Downloads/swarm-readonly"));
    QCOMPARE(p.cause, QStringLiteral("no access"));
    QCOMPARE(p.actions,
             QStringList(
                 {QStringLiteral("start"), QStringLiteral("location"), QStringLiteral("folder")}));
    QCOMPARE(p.note, QStringLiteral("Transmission stopped it · retry starts it again"));
    QCOMPARE(p.rowSentence,
             QStringLiteral("Transmission can't write to its save folder · it "
                            "stopped the torrent"));

    t.errorMessage = QStringLiteral("No space left on device (28)");
    const TorrentProblem full = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QCOMPARE(full.headline, QStringLiteral("The disk is full"));
    QCOMPARE(full.cause, QStringLiteral("disk full"));
    QCOMPARE(full.rowSentence, QStringLiteral("the disk is full · it stopped the torrent"));
    QCOMPARE(full.actions.constFirst(), QStringLiteral("start"));

    // Files gone: starting can't help, so a recheck and a new place lead, and start is last.
    t.errorMessage = QStringLiteral("No such file or directory (2)");
    const TorrentProblem gone = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QCOMPARE(gone.actions.constLast(), QStringLiteral("start"));
    QCOMPARE(gone.note, QStringLiteral("Transmission stopped it · a recheck finds what is there"));

    // Transmission 4.1.3's own words when it starts a torrent whose files are gone.
    t.errorMessage = QStringLiteral(
        "No data found! Ensure your drives are connected or use \"Set Location\". To "
        "re-download, use \"Verify Local Data\" and start the torrent afterwards.");
    const TorrentProblem noData = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QCOMPARE(noData.headline, QStringLiteral("Its files aren't where Transmission left them"));
    QCOMPARE(noData.cause, QStringLiteral("missing files"));
    QCOMPARE(noData.actions,
             QStringList(
                 {QStringLiteral("location"), QStringLiteral("recheck"), QStringLiteral("start")}));
    QCOMPARE(
        noData.rowSentence,
        QStringLiteral("its files aren't where Transmission left them · it stopped the torrent"));

    // …and after a verify that found nothing (what `do recheck` leaves; the agent walk, #295).
    t.errorMessage = QStringLiteral(
        "Paused torrent as no data was found! Ensure your drives are connected or use \"Set "
        "Location\", then use \"Verify Local Data\" again. To re-download, start the torrent.");
    const TorrentProblem verified = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QCOMPARE(verified.causeKey, QStringLiteral("missingFiles"));
    QCOMPARE(verified.cause, QStringLiteral("missing files"));
    QCOMPARE(verified.headline, QStringLiteral("Its files aren't where Transmission left them"));
}

// A text in the daemon's language with no cause omaseed reads: the engine's words stay whole,
// the headline says it stopped it; no text at all says no more than that.
void TestTorrentProblem::anEnginesTextItCantReadKeepsItsWords()
{
    Torrent t;
    t.savePath = QStringLiteral("/srv/x");
    t.errorMessage = QStringLiteral("Datenträger nicht bereit (5)");
    const TorrentProblem p = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QCOMPARE(p.headline, QStringLiteral("Transmission stopped it with an error"));
    QCOMPARE(p.rowSentence, p.headline);
    QCOMPARE(p.cause, QStringLiteral("error"));
    QCOMPARE(p.causeKey, QStringLiteral("other"));
    QCOMPARE(p.detail, QStringLiteral("Transmission says: “Datenträger nicht bereit (5)”"));
    QCOMPARE(p.actions.constFirst(), QStringLiteral("start"));

    t.errorMessage.clear();
    const TorrentProblem none = ProblemMatch::fromEngine(t, QStringLiteral("Transmission"), {});
    QVERIFY(!none.found);
    QVERIFY(none.detail.isEmpty());
    QCOMPARE(none.headline, QStringLiteral("Transmission stopped it with an error"));
}

QTEST_GUILESS_MAIN(TestTorrentProblem)
#include "tst_torrentproblem.moc"
