// DECISIONS C56 RF1 (#327): FileOwnership, which torrent owns which file and what no torrent
// owns, on a real folder: a renamed file, a single-file torrent in a subfolder, a foreign file
// in a torrent folder, a shared pair (#327's "Done when"), and the walk's edges.

#include "core/FileOwnership.hpp"

#include <QDir>
#include <QFile>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

#include <memory>

using omaseed::core::FileOwnership;
using omaseed::core::OwnershipFile;
using omaseed::core::OwnershipTorrent;

namespace {

void write(const QString &path, qsizetype bytes)
{
    QDir().mkpath(path.left(path.lastIndexOf(QLatin1Char('/'))));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(bytes, 'x'));
}

QStringList pathsOf(const QList<FileOwnership::File> &files)
{
    QStringList paths;
    for (const FileOwnership::File &file : files)
        paths.append(file.path);
    return paths;
}

OwnershipTorrent torrent(const QString &hash,
                         const QString &name,
                         const QString &save,
                         const QString &content,
                         const QList<OwnershipFile> &files)
{
    OwnershipTorrent t;
    t.hash = hash;
    t.name = name;
    t.savePath = save;
    t.contentPath = content;
    t.files = files;
    t.filesKnown = true;
    for (const OwnershipFile &file : files)
        t.size += file.size;
    return t;
}

} // namespace

class TestFileOwnership : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void renamedFileIsOwned();
    void singleFileInASubfolder();
    void foreignFileInATorrentFolder();
    void sharedPair();
    void enginesOwnFilesCount();
    void unknownListOwnsItsContent();
    void unseenFolder();
    void pathMapSaysServerPaths();
    void capStopsTheWalk();
    void noRootTorrentsRoots();
    void asyncWalkLeavesTheMainThread();
    void asyncAnswerDroppedWithItsContext();
    void aLinkIsNeverOwnedNorFollowed();

private:
    QString at(const QString &relative) const
    {
        return m_dir->path() + QLatin1Char('/') + relative;
    }
    static QString identity(const QString &path) { return path; }

    std::unique_ptr<QTemporaryDir> m_dir;
};

void TestFileOwnership::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
}

void TestFileOwnership::renamedFileIsOwned()
{
    // Renamed in the client: the file list has the new name, the disk too; the content path
    // is the root folder, not save/name.
    write(at(QStringLiteral("dl/Show S01/e01 renamed.mkv")), 10);
    write(at(QStringLiteral("dl/Show S01/e02.mkv")), 20);
    const QString save = at(QStringLiteral("dl"));
    const FileOwnership ownership({torrent(QStringLiteral("aaaa"),
                                           QStringLiteral("Show.S01.1080p"),
                                           save,
                                           at(QStringLiteral("dl/Show S01")),
                                           {{QStringLiteral("Show S01/e01 renamed.mkv"), 10, 10},
                                            {QStringLiteral("Show S01/e02.mkv"), 20, 5}})},
                                  identity);
    QCOMPARE(ownership.contentPath(QStringLiteral("aaaa")), at(QStringLiteral("dl/Show S01")));
    const QList<FileOwnership::File> files = ownership.filesOf(QStringLiteral("aaaa"));
    QCOMPARE(pathsOf(files),
             QStringList({at(QStringLiteral("dl/Show S01/e01 renamed.mkv")),
                          at(QStringLiteral("dl/Show S01/e02.mkv"))}));
    QCOMPARE(files.at(1).size, 20);
    QCOMPARE(files.at(1).done, 5);
    QCOMPARE(ownership.rootsOf(QStringLiteral("aaaa")),
             QStringList({at(QStringLiteral("dl/Show S01"))}));
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("aaaa")});
    QVERIFY(walk.seen);
    QVERIFY(!walk.capped);
    QVERIFY(walk.notOwned.isEmpty());
}

void TestFileOwnership::singleFileInASubfolder()
{
    // One file, put in a folder named differently from the torrent: its root is that folder,
    // and a subtitle beside it is no torrent's.
    write(at(QStringLiteral("dl/Film (2020)/film.mkv")), 30);
    write(at(QStringLiteral("dl/Film (2020)/film.en.srt")), 3);
    write(at(QStringLiteral("dl/other.iso")), 7); // in the save path: under no root
    const FileOwnership ownership({torrent(QStringLiteral("bbbb"),
                                           QStringLiteral("Film.2020.mkv"),
                                           at(QStringLiteral("dl")),
                                           at(QStringLiteral("dl/Film (2020)/film.mkv")),
                                           {{QStringLiteral("Film (2020)/film.mkv"), 30, 30}})},
                                  identity);
    QCOMPARE(ownership.rootsOf(QStringLiteral("bbbb")),
             QStringList({at(QStringLiteral("dl/Film (2020)"))}));
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("bbbb")});
    QCOMPARE(pathsOf(walk.notOwned),
             QStringList({at(QStringLiteral("dl/Film (2020)/film.en.srt"))}));
    QCOMPARE(walk.notOwned.first().size, 3);

    // Under the save path itself (files --under): the loose ISO too.
    const FileOwnership::Walk under = ownership.notOwnedUnder({at(QStringLiteral("dl"))});
    QCOMPARE(pathsOf(under.notOwned),
             QStringList({at(QStringLiteral("dl/Film (2020)/film.en.srt")),
                          at(QStringLiteral("dl/other.iso"))}));
}

void TestFileOwnership::foreignFileInATorrentFolder()
{
    write(at(QStringLiteral("dl/Album/01.flac")), 40);
    write(at(QStringLiteral("dl/Album/cover.jpg")), 4);
    write(at(QStringLiteral("dl/Album/scans/back.png")), 5);
    write(at(QStringLiteral("dl/Album/.hidden")), 1);
    const FileOwnership ownership({torrent(QStringLiteral("cccc"),
                                           QStringLiteral("Album"),
                                           at(QStringLiteral("dl")),
                                           at(QStringLiteral("dl/Album")),
                                           {{QStringLiteral("Album/01.flac"), 40, 40}})},
                                  identity);
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("cccc")});
    QCOMPARE(pathsOf(walk.notOwned),
             QStringList({at(QStringLiteral("dl/Album/.hidden")),
                          at(QStringLiteral("dl/Album/cover.jpg")),
                          at(QStringLiteral("dl/Album/scans/back.png"))}));
    QVERIFY(ownership.sharesWith(QStringLiteral("cccc")).isEmpty());
}

void TestFileOwnership::sharedPair()
{
    // One release on two trackers: the same content path. Each shares with the other, and a
    // file only the second lists is owned for the first's root.
    write(at(QStringLiteral("dl/Release/a.mkv")), 10);
    write(at(QStringLiteral("dl/Release/a.nfo")), 1);
    write(at(QStringLiteral("dl/Release/stray.txt")), 2);
    const QString save = at(QStringLiteral("dl"));
    const QString content = at(QStringLiteral("dl/Release"));
    const FileOwnership ownership({torrent(QStringLiteral("dddd"),
                                           QStringLiteral("Release"),
                                           save,
                                           content,
                                           {{QStringLiteral("Release/a.mkv"), 10, 10}}),
                                   torrent(QStringLiteral("eeee"),
                                           QStringLiteral("Release"),
                                           save,
                                           content,
                                           {{QStringLiteral("Release/a.mkv"), 10, 10},
                                            {QStringLiteral("Release/a.nfo"), 1, 1}}),
                                   torrent(QStringLiteral("ffff"),
                                           QStringLiteral("Else"),
                                           save,
                                           at(QStringLiteral("dl/Else")),
                                           {{QStringLiteral("Else/b.mkv"), 1, 1}})},
                                  identity);
    QCOMPARE(ownership.sharesWith(QStringLiteral("dddd")), QStringList({QStringLiteral("eeee")}));
    QCOMPARE(ownership.sharesWith(QStringLiteral("eeee")), QStringList({QStringLiteral("dddd")}));
    QVERIFY(ownership.sharesWith(QStringLiteral("ffff")).isEmpty());
    QCOMPARE(pathsOf(ownership.notOwnedInRoots({QStringLiteral("dddd")}).notOwned),
             QStringList({at(QStringLiteral("dl/Release/stray.txt"))}));
}

void TestFileOwnership::enginesOwnFilesCount()
{
    write(at(QStringLiteral("dl/Pack/a.bin.!qB")), 3);
    write(at(QStringLiteral("dl/Pack/b.bin.part")), 3);
    write(at(QStringLiteral("dl/Pack/.0123abcd.parts")), 3);
    write(at(QStringLiteral("dl/Pack/c.bin.!qB")), 3); // c isn't the torrent's
    const FileOwnership ownership(
        {torrent(QStringLiteral("abab"),
                 QStringLiteral("Pack"),
                 at(QStringLiteral("dl")),
                 at(QStringLiteral("dl/Pack")),
                 {{QStringLiteral("Pack/a.bin"), 3, 0}, {QStringLiteral("Pack/b.bin"), 3, 0}})},
        identity);
    QCOMPARE(pathsOf(ownership.notOwnedInRoots({QStringLiteral("abab")}).notOwned),
             QStringList({at(QStringLiteral("dl/Pack/c.bin.!qB"))}));
}

void TestFileOwnership::unknownListOwnsItsContent()
{
    write(at(QStringLiteral("dl/Known/k.mkv")), 1);
    write(at(QStringLiteral("dl/Known/extra.txt")), 1);
    write(at(QStringLiteral("dl/Unknown/u.mkv")), 1);
    write(at(QStringLiteral("dl/Unknown/maybe.txt")), 1);
    OwnershipTorrent unknown;
    unknown.hash = QStringLiteral("9999");
    unknown.name = QStringLiteral("Unknown");
    unknown.savePath = at(QStringLiteral("dl"));
    const FileOwnership ownership({torrent(QStringLiteral("8888"),
                                           QStringLiteral("Known"),
                                           at(QStringLiteral("dl")),
                                           at(QStringLiteral("dl/Known")),
                                           {{QStringLiteral("Known/k.mkv"), 1, 1}}),
                                   unknown},
                                  identity);
    // savePath/name when the server gives no content path; its roots from there.
    QCOMPARE(ownership.contentPath(QStringLiteral("9999")), at(QStringLiteral("dl/Unknown")));
    QCOMPARE(ownership.rootsOf(QStringLiteral("9999")),
             QStringList({at(QStringLiteral("dl/Unknown"))}));
    QCOMPARE(ownership.missingFilesFor({at(QStringLiteral("dl"))}),
             QStringList({QStringLiteral("9999")}));
    QCOMPARE(ownership.missingFilesFor({at(QStringLiteral("dl/Unknown"))}),
             QStringList({QStringLiteral("9999")}));
    QVERIFY(ownership.missingFilesFor({at(QStringLiteral("elsewhere"))}).isEmpty());
    // Never called not owned on a guess: its whole content path counts as its.
    QCOMPARE(pathsOf(ownership.notOwnedUnder({at(QStringLiteral("dl"))}).notOwned),
             QStringList({at(QStringLiteral("dl/Known/extra.txt"))}));
}

void TestFileOwnership::unseenFolder()
{
    const FileOwnership ownership({torrent(QStringLiteral("1111"),
                                           QStringLiteral("Far"),
                                           QStringLiteral("/far"),
                                           QStringLiteral("/far/Far"),
                                           {{QStringLiteral("Far/x"), 1, 1}})},
                                  [](const QString &) { return QString(); });
    QCOMPARE(pathsOf(ownership.filesOf(QStringLiteral("1111"))),
             QStringList({QStringLiteral("/far/Far/x")}));
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("1111")});
    QVERIFY(!walk.seen);
    QVERIFY(walk.notOwned.isEmpty());
}

void TestFileOwnership::pathMapSaysServerPaths()
{
    // A container's /downloads is this machine's folder: walked there, said as the server's.
    write(at(QStringLiteral("box/T/own.mkv")), 2);
    write(at(QStringLiteral("box/T/sample.mkv")), 6);
    const QString local = at(QStringLiteral("box"));
    const FileOwnership ownership({torrent(QStringLiteral("2222"),
                                           QStringLiteral("T"),
                                           QStringLiteral("/downloads/"),
                                           QStringLiteral("/downloads/T"),
                                           {{QStringLiteral("T/own.mkv"), 2, 2}})},
                                  [local](const QString &path) {
                                      return path.startsWith(QLatin1String("/downloads"))
                                                 ? local + path.mid(10)
                                                 : QString();
                                  });
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("2222")});
    QVERIFY(walk.seen);
    QCOMPARE(pathsOf(walk.notOwned), QStringList({QStringLiteral("/downloads/T/sample.mkv")}));
    QCOMPARE(walk.notOwned.first().size, 6);
}

void TestFileOwnership::capStopsTheWalk()
{
    for (int i = 0; i < 5; ++i)
        write(at(QStringLiteral("dl/Many/f%1").arg(i)), 1);
    const FileOwnership ownership({torrent(QStringLiteral("3333"),
                                           QStringLiteral("Many"),
                                           at(QStringLiteral("dl")),
                                           at(QStringLiteral("dl/Many")),
                                           {{QStringLiteral("Many/f0"), 1, 1}})},
                                  identity);
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("3333")}, 3);
    QVERIFY(walk.capped);
    QVERIFY(walk.notOwned.size() <= 3);
    QVERIFY(!ownership.notOwnedInRoots({QStringLiteral("3333")}).capped);
}

void TestFileOwnership::noRootTorrentsRoots()
{
    // Added without a subfolder: its top folders are its roots, a loose file under none; the
    // save path is never walked for it.
    write(at(QStringLiteral("dl/a/1")), 1);
    write(at(QStringLiteral("dl/b/2")), 1);
    write(at(QStringLiteral("dl/b/foreign")), 1);
    write(at(QStringLiteral("dl/top")), 1);
    write(at(QStringLiteral("dl/someone-elses")), 1);
    const QString save = at(QStringLiteral("dl"));
    const FileOwnership ownership({torrent(QStringLiteral("4444"),
                                           QStringLiteral("NoRoot"),
                                           save,
                                           save,
                                           {{QStringLiteral("a/1"), 1, 1},
                                            {QStringLiteral("b/2"), 1, 1},
                                            {QStringLiteral("top"), 1, 1}})},
                                  identity);
    QCOMPARE(ownership.rootsOf(QStringLiteral("4444")),
             QStringList({at(QStringLiteral("dl/a")), at(QStringLiteral("dl/b"))}));
    QCOMPARE(pathsOf(ownership.notOwnedInRoots({QStringLiteral("4444")}).notOwned),
             QStringList({at(QStringLiteral("dl/b/foreign"))}));

    // Another added the same way in the same save path: its list settles whether they share.
    OwnershipTorrent beside;
    beside.hash = QStringLiteral("5555");
    beside.name = QStringLiteral("Beside");
    beside.savePath = save;
    beside.contentPath = save;
    const FileOwnership pair(
        {torrent(QStringLiteral("4444"),
                 QStringLiteral("NoRoot"),
                 save,
                 save,
                 {{QStringLiteral("a/1"), 1, 1}, {QStringLiteral("top"), 1, 1}}),
         beside},
        identity);
    QCOMPARE(pair.missingFilesToShare(QStringLiteral("4444")),
             QStringList({QStringLiteral("5555")}));
    QVERIFY(pair.sharesWith(QStringLiteral("4444")).isEmpty());
    beside.files = {{QStringLiteral("top"), 1, 1}};
    beside.filesKnown = true;
    const FileOwnership known(
        {torrent(QStringLiteral("4444"),
                 QStringLiteral("NoRoot"),
                 save,
                 save,
                 {{QStringLiteral("a/1"), 1, 1}, {QStringLiteral("top"), 1, 1}}),
         beside},
        identity);
    QVERIFY(known.missingFilesToShare(QStringLiteral("4444")).isEmpty());
    QCOMPARE(known.sharesWith(QStringLiteral("4444")), QStringList({QStringLiteral("5555")}));
}

// #327: a walk never holds the main thread. Its localFor waits for the main thread to let it
// go: a walk on the main thread would never be let go (the wait times out and says so), while
// one on a worker finishes, the main loop runs a timer meanwhile, and the answer comes back on
// the main thread.
void TestFileOwnership::asyncWalkLeavesTheMainThread()
{
    write(at(QStringLiteral("dl/T/a.mkv")), 3);
    write(at(QStringLiteral("dl/T/extra.srt")), 2);
    auto gate = std::make_shared<QSemaphore>();
    auto letGo = std::make_shared<bool>(true);
    auto walkedOn = std::make_shared<QThread *>(nullptr);
    const FileOwnership ownership({torrent(QStringLiteral("6666"),
                                           QStringLiteral("T"),
                                           at(QStringLiteral("dl")),
                                           at(QStringLiteral("dl/T")),
                                           {{QStringLiteral("T/a.mkv"), 3, 3}})},
                                  [gate, letGo, walkedOn](const QString &path) {
                                      if (*walkedOn == nullptr) {
                                          *walkedOn = QThread::currentThread();
                                          *letGo = gate->tryAcquire(1, 5000);
                                      }
                                      return path;
                                  });
    QObject context;
    bool answered = false;
    QThread *answeredOn = nullptr;
    FileOwnership::Walk walk;
    ownership.notOwnedInRootsAsync(
        {QStringLiteral("6666")}, &context, [&](const FileOwnership::Walk &found) {
            answered = true;
            answeredOn = QThread::currentThread();
            walk = found;
        });
    QVERIFY(!answered);
    bool ticked = false;
    QTimer::singleShot(0, &context, [&]() { ticked = true; });
    QTRY_VERIFY(ticked);
    gate->release();
    QTRY_VERIFY(answered);
    QVERIFY(*letGo);
    QVERIFY(*walkedOn != QThread::currentThread());
    QCOMPARE(answeredOn, QThread::currentThread());
    QCOMPARE(pathsOf(walk.notOwned), QStringList({at(QStringLiteral("dl/T/extra.srt"))}));
}

// A context gone before the walk ends drops its answer (an agent's request whose service quit).
void TestFileOwnership::asyncAnswerDroppedWithItsContext()
{
    write(at(QStringLiteral("dl/f")), 1);
    const FileOwnership ownership({}, identity);
    bool answered = false;
    auto context = std::make_unique<QObject>();
    ownership.notOwnedUnderAsync({at(QStringLiteral("dl"))},
                                 context.get(),
                                 [&](const FileOwnership::Walk &) { answered = true; });
    context.reset();
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QTest::qWait(50);
    QVERIFY(!answered);

    QObject alive;
    ownership.notOwnedUnderAsync(
        {at(QStringLiteral("dl"))}, &alive, [&](const FileOwnership::Walk &walk) {
            answered = walk.notOwned.size() == 1;
        });
    QTRY_VERIFY(answered);
}

// #346: a symlink in a root, to a file or a folder, is never a torrent's, even at the path of
// one of its files, and a linked folder isn't walked: what it points at is no delete's.
void TestFileOwnership::aLinkIsNeverOwnedNorFollowed()
{
    write(at(QStringLiteral("dl/Pack/a.bin")), 10);
    write(at(QStringLiteral("elsewhere/b.bin")), 20);
    write(at(QStringLiteral("elsewhere/inside/c.bin")), 30);
    QVERIFY(
        QFile::link(at(QStringLiteral("elsewhere/b.bin")), at(QStringLiteral("dl/Pack/b.bin"))));
    QVERIFY(
        QFile::link(at(QStringLiteral("elsewhere/inside")), at(QStringLiteral("dl/Pack/inside"))));
    QVERIFY(QFile::link(at(QStringLiteral("nowhere")), at(QStringLiteral("dl/Pack/broken"))));
    const FileOwnership ownership(
        {torrent(QStringLiteral("aaaa"),
                 QStringLiteral("Pack"),
                 at(QStringLiteral("dl")),
                 at(QStringLiteral("dl/Pack")),
                 {{QStringLiteral("Pack/a.bin"), 10, 10}, {QStringLiteral("Pack/b.bin"), 20, 20}})},
        identity);
    const FileOwnership::Walk walk = ownership.notOwnedInRoots({QStringLiteral("aaaa")});
    QVERIFY(walk.seen);
    QCOMPARE(pathsOf(walk.notOwned),
             QStringList({at(QStringLiteral("dl/Pack/b.bin")),
                          at(QStringLiteral("dl/Pack/broken")),
                          at(QStringLiteral("dl/Pack/inside"))}));
}

QTEST_GUILESS_MAIN(TestFileOwnership)
#include "tst_fileownership.moc"
