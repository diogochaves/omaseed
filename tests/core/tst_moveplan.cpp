#include "core/MoveJob.hpp"
#include "core/MovePlan.hpp"

#include <QJsonArray>

#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

using omaseed::core::ContentFile;
using omaseed::core::FreeSpaceProbe;
using omaseed::core::MoveDisk;
using omaseed::core::MovePlan;
using omaseed::core::PathMap;
using omaseed::core::ServerFolder;
using omaseed::core::StorageReading;
using omaseed::core::Torrent;

namespace {

constexpr qint64 kGiB = 1024LL * 1024 * 1024;

Torrent torrent(const QString &name,
                const QString &savePath,
                qint64 completed,
                const QString &content = QString(),
                qint64 size = 0)
{
    static int serial = 0;
    Torrent t;
    t.hash = QStringLiteral("%1").arg(++serial, 40, 16, QLatin1Char('0'));
    t.name = name;
    t.savePath = savePath;
    t.contentPath = content.isEmpty() ? savePath + QLatin1Char('/') + name : content;
    t.completed = completed;
    t.size = size > 0 ? size : completed;
    return t;
}

void touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
}

/// A file of `size` bytes (sparse: only its length is read).
void fill(const QString &path, qint64 size)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.resize(size));
}

/// A finished torrent's file list, every file complete.
QList<ContentFile> listOf(const QList<QPair<QString, qint64>> &files)
{
    QList<ContentFile> out;
    for (const auto &[path, size] : files) {
        ContentFile file;
        file.path = path;
        file.size = size;
        file.progress = 1.0;
        out << file;
    }
    return out;
}

/// Each file of `files` written below `folder` at its size.
void lay(const QString &folder, const QList<ContentFile> &files)
{
    for (const ContentFile &file : files)
        fill(folder + QLatin1Char('/') + file.path, file.size);
}

} // namespace

// Board 42 §3 and §9 (DECISIONS C15 M4–M8, M12): the preflight.
class TestMovePlan : public QObject
{
    Q_OBJECT

    QTemporaryDir m_tmp;
    QString m_archive; ///< the source drive
    QString m_fast;    ///< the destination drive
    qint64 m_fastFree = 100 * kGiB;
    FreeSpaceProbe m_probe;

    /// Two drives under the temporary folder, as this machine sees the server's disks.
    void setUpProbe()
    {
        m_probe = FreeSpaceProbe([this](const QString &path) {
            StorageReading reading;
            reading.valid = true;
            reading.exists = QFileInfo::exists(path);
            if (path.startsWith(m_fast)) {
                reading.bytesFree = m_fastFree;
                reading.rootPath = m_fast;
            } else {
                reading.bytesFree = 500 * kGiB;
                reading.rootPath = m_archive;
            }
            reading.bytesTotal = 1000 * kGiB;
            return reading;
        });
        m_probe.setServer(m_archive, 500 * kGiB, PathMap(), false);
        QVERIFY(m_probe.seesServerDisks());
    }

    MovePlan::Input input(const QList<Torrent> &torrents, const QString &newPath)
    {
        MovePlan::Input in;
        in.torrents = torrents;
        in.root = m_archive + QStringLiteral("/games");
        in.newPath = newPath;
        in.probe = &m_probe;
        return in;
    }

private slots:
    void init()
    {
        QVERIFY(m_tmp.isValid());
        m_archive = m_tmp.filePath(QStringLiteral("archive"));
        m_fast = m_tmp.filePath(QStringLiteral("fast"));
        QDir().mkpath(m_archive + QStringLiteral("/games/handheld"));
        QDir().mkpath(m_fast);
        m_fastFree = 100 * kGiB;
        setUpProbe();
    }

    void cleanup()
    {
        QDir(m_archive).removeRecursively();
        QDir(m_fast).removeRecursively();
    }

    void keepsTheStructureSmallestFirst()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent big = torrent(QStringLiteral("Retro Collection"), games, 40 * kGiB);
        const Torrent small =
            torrent(QStringLiteral("Tiny Platformers"), games + "/handheld", kGiB);
        const Torrent mid = torrent(QStringLiteral("Open Arena"), games, 2 * kGiB);
        const Torrent elsewhere = torrent(QStringLiteral("Film"), m_archive + "/films", kGiB);
        const MovePlan plan =
            MovePlan::make(input({big, small, mid, elsewhere}, m_fast + QStringLiteral("/games")));
        QVERIFY(plan.canMove());
        QCOMPARE(plan.toMove(), QStringList({small.hash, mid.hash, big.hash}));
        QCOMPARE(plan.item(small.hash)->to, m_fast + QStringLiteral("/games/handheld"));
        QCOMPARE(plan.item(big.hash)->to, m_fast + QStringLiteral("/games"));
        QVERIFY(plan.item(elsewhere.hash) == nullptr);
        QCOMPARE(plan.pathRows().size(), 2);
        QCOMPARE(plan.pathRows().at(0).from, games);
        QCOMPARE(plan.pathRows().at(0).count, 2);
        QCOMPARE(plan.pathRows().at(1).to, m_fast + QStringLiteral("/games/handheld"));
        QCOMPARE(plan.torrentBytes(), 43 * kGiB);
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QCOMPARE(plan.bytesFree(), 100 * kGiB);
        QCOMPARE(plan.drive(), m_fast);
        QVERIFY(plan.freeReadHere());
        QVERIFY(!plan.sameDrive());
        QCOMPARE(plan.writable(), MovePlan::Check::Ok);
    }

    void bytesOnDiskNotTorrentSize()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent partial =
            torrent(QStringLiteral("Freeware Classics"), games, 4 * kGiB, QString(), 200 * kGiB);
        const MovePlan plan = MovePlan::make(input({partial}, m_fast + QStringLiteral("/games")));
        QCOMPARE(plan.torrentBytes(), 4 * kGiB);
        QCOMPARE(plan.sizeOfTorrents(), 200 * kGiB);
        QCOMPARE(plan.partial(), 1);
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
    }

    void roomBlocksBelowTheThreshold()
    {
        m_fastFree = 12 * kGiB;
        const QString games = m_archive + QStringLiteral("/games");
        MovePlan::Input in =
            input({torrent(QStringLiteral("a"), games, 9 * kGiB)}, m_fast + QStringLiteral("/g"));
        in.looseBytes = 2 * kGiB; // 11 GiB to move leaves 1 GiB, under 2 GiB
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.room(), MovePlan::Check::Block);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);
        QCOMPARE(plan.bytesToMove(), 11 * kGiB);
        QCOMPARE(plan.bytesFreeAfter(), kGiB);
    }

    void roomUnknownWithoutAView()
    {
        const QString games = m_archive + QStringLiteral("/games");
        MovePlan::Input in =
            input({torrent(QStringLiteral("a"), games, kGiB)}, QStringLiteral("/volume2/games"));
        FreeSpaceProbe remote([](const QString &) { return StorageReading(); });
        remote.setServer(QStringLiteral("/downloads"), 50 * kGiB, PathMap(), false);
        in.probe = &remote;
        const MovePlan plan = MovePlan::make(in);
        QVERIFY(!plan.seesDisks());
        QCOMPARE(plan.room(), MovePlan::Check::Unknown);
        QCOMPARE(plan.writable(), MovePlan::Check::Unknown);
        QVERIFY(plan.canMove());
    }

    // #102, C16 L13: without a view of the disks, M8's check runs on what the server lists.
    void withoutAViewTheServerListsTheTargets()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent clash = torrent(QStringLiteral("Clash"), games, 5);
        const Torrent fine =
            torrent(QStringLiteral("Fine"), games + QStringLiteral("/handheld"), 6);
        MovePlan::Input in = input({clash, fine}, QStringLiteral("/volume2/games"));
        FreeSpaceProbe remote([](const QString &) { return StorageReading(); });
        remote.setServer(QStringLiteral("/downloads"), 50 * kGiB, PathMap(), false);
        in.probe = &remote;
        in.disk.exists = [](const QString &) {
            QTest::qFail("the local disk was asked", __FILE__, __LINE__);
            return true;
        };

        // Nothing listed yet: the plan asks for both targets' folders and waits.
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Pending);
        QCOMPARE(plan.needListings(),
                 QStringList({QStringLiteral("/volume2/games"),
                              QStringLiteral("/volume2/games/handheld")}));
        QVERIFY(plan.leftOut().isEmpty());

        ServerFolder listed;
        listed.state = ServerFolder::State::Listed;
        listed.names = {QStringLiteral("Clash"), QStringLiteral("handheld")};
        ServerFolder missing;
        missing.state = ServerFolder::State::Missing;
        in.serverFolders.insert(QStringLiteral("/volume2/games"), listed);
        in.serverFolders.insert(QStringLiteral("/volume2/games/handheld"), missing);
        plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Server);
        QVERIFY(plan.needListings().isEmpty());
        QCOMPARE(plan.leftOut(), QStringList({clash.hash}));
        QCOMPARE(plan.item(clash.hash)->why, QStringLiteral("/volume2/games/Clash"));
        QCOMPARE(plan.toMove(), QStringList({fine.hash}));
    }

    void withoutAViewAServerThatCantListCantTell()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent one = torrent(QStringLiteral("One"), games, 5);
        MovePlan::Input in = input({one}, QStringLiteral("/volume2/games"));
        FreeSpaceProbe remote([](const QString &) { return StorageReading(); });
        remote.setServer(QStringLiteral("/downloads"), 50 * kGiB, PathMap(), false);
        in.probe = &remote;

        // A qBittorrent without the endpoint: said once, then nothing is asked.
        in.serverLists = false;
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Cannot);
        QVERIFY(plan.needListings().isEmpty());
        QCOMPARE(plan.toMove(), QStringList({one.hash}));

        // A listing that didn't come back: can't tell, and the move is still allowed (M5's
        // "unknown" rule), with the line that says so.
        in.serverLists = true;
        in.serverFolders.insert(QStringLiteral("/volume2/games"), ServerFolder());
        plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Cannot);
        QVERIFY(plan.canMove());

        ServerFolder unsupported;
        unsupported.state = ServerFolder::State::Unsupported;
        in.serverFolders.insert(QStringLiteral("/volume2/games"), unsupported);
        QCOMPARE(MovePlan::make(in).namesCheck(), MovePlan::NamesCheck::Cannot);
    }

    void withAViewTheServerIsNotAsked()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const MovePlan plan = MovePlan::make(
            input({torrent(QStringLiteral("a"), games, 1)}, m_fast + QStringLiteral("/games")));
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Here);
        QVERIFY(plan.needListings().isEmpty());
    }

    void sameDriveNeedsNoRoom()
    {
        m_fastFree = 0;
        const QString games = m_archive + QStringLiteral("/games");
        const MovePlan plan = MovePlan::make(
            input({torrent(QStringLiteral("a"), games, 900 * kGiB)}, m_archive + "/old-games"));
        QVERIFY(plan.sameDrive());
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QVERIFY(plan.canMove());
    }

    void blockers()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const QList<Torrent> one{torrent(QStringLiteral("a"), games, 1)};
        QCOMPARE(MovePlan::make(input(one, QString())).blocker(), MovePlan::Blocker::NoPath);
        QCOMPARE(MovePlan::make(input(one, games + "/")).blocker(), MovePlan::Blocker::SameFolder);
        QCOMPARE(MovePlan::make(input(one, games + "/new")).blocker(),
                 MovePlan::Blocker::InsideTheFolder);
        QCOMPARE(MovePlan::make(input({}, m_fast + "/games")).blocker(),
                 MovePlan::Blocker::NothingToMove);
    }

    void aFileAtTheTargetLeavesTheTorrentOut()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent clash = torrent(QStringLiteral("Clash"), games, 5);
        const Torrent fine = torrent(QStringLiteral("Fine"), games, 6);
        touch(m_fast + QStringLiteral("/games/Clash"));
        const MovePlan plan =
            MovePlan::make(input({clash, fine}, m_fast + QStringLiteral("/games")));
        QCOMPARE(plan.leftOut(), QStringList({clash.hash}));
        QCOMPARE(plan.item(clash.hash)->why, m_fast + QStringLiteral("/games/Clash"));
        QCOMPARE(plan.toMove(), QStringList({fine.hash}));
        QCOMPARE(plan.torrentBytes(), qint64(6));
    }

    void whatIsAtTheTargetIsSaid()
    {
        // #161 (a): the size of what is there, and whether a torrent owns it.
        const QString games = m_archive + QStringLiteral("/games");
        const QString to = m_fast + QStringLiteral("/movies");
        const Torrent film = torrent(QStringLiteral("Feature.mkv"), games, 5);
        const Torrent pack = torrent(QStringLiteral("Pack"), games, 6);
        touch(to + QStringLiteral("/Feature.mkv")); // empty: an earlier copy's leftover
        {
            QFile big(to + QStringLiteral("/Pack/disc.iso"));
            QDir().mkpath(to + QStringLiteral("/Pack"));
            QVERIFY(big.open(QIODevice::WriteOnly));
            big.write(QByteArray(3000, 'x'));
        }
        MovePlan plan = MovePlan::make(input({film, pack}, to));
        QCOMPARE(plan.leftOut(), QStringList({film.hash, pack.hash}));
        const MovePlan::Item *empty = plan.item(film.hash);
        QCOMPARE(empty->thereBytes, qint64(0));
        QVERIFY(!empty->thereIsFolder);
        QVERIFY(empty->thereOwnerKnown);
        QVERIFY(empty->thereOwner.isEmpty());
        const MovePlan::Item *folder = plan.item(pack.hash);
        QCOMPARE(folder->thereBytes, qint64(3000));
        QVERIFY(folder->thereIsFolder);

        // A torrent already saved there owns its file.
        const Torrent owner = torrent(QStringLiteral("Feature.mkv"), to, 7);
        plan = MovePlan::make(input({film, owner}, to));
        QCOMPARE(plan.leftOut(), QStringList({film.hash}));
        QCOMPARE(plan.item(film.hash)->thereOwner, QStringLiteral("Feature.mkv"));
        QVERIFY(plan.item(film.hash)->thereOwnerKnown);

        // One added without a subfolder saved there might: its files are asked for first.
        const Torrent loose = torrent(QStringLiteral("Extras"), to, 8, to);
        MovePlan::Input in = input({film, loose}, to);
        plan = MovePlan::make(in);
        QVERIFY(!plan.item(film.hash)->thereOwnerKnown);
        QVERIFY(plan.needFiles().contains(loose.hash));
        in.files.insert(loose.hash, {QStringLiteral("Feature.mkv")});
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(film.hash)->thereOwner, QStringLiteral("Extras"));
        in.files.insert(loose.hash, {QStringLiteral("trailer.mkv")});
        plan = MovePlan::make(in);
        QVERIFY(plan.item(film.hash)->thereOwnerKnown);
        QVERIFY(plan.item(film.hash)->thereOwner.isEmpty());
    }

    void anEmptyFileNoTorrentOwnsCanBeReplaced()
    {
        // DECISIONS C28 (#176): only an empty file, owned by no torrent, seen here.
        const QString games = m_archive + QStringLiteral("/games");
        const QString to = m_fast + QStringLiteral("/movies");
        const Torrent film = torrent(QStringLiteral("Feature.mkv"), games, 5);
        const Torrent full = torrent(QStringLiteral("Trailer.mkv"), games, 6);
        const Torrent pack = torrent(QStringLiteral("Pack"), games, 7);
        touch(to + QStringLiteral("/Feature.mkv"));
        {
            QFile big(to + QStringLiteral("/Trailer.mkv"));
            QVERIFY(big.open(QIODevice::WriteOnly));
            big.write(QByteArray(10, 'x'));
        }
        QDir().mkpath(to + QStringLiteral("/Pack")); // an empty folder is not a file
        MovePlan plan = MovePlan::make(input({film, full, pack}, to));
        QCOMPARE(plan.leftOut().size(), 3);
        QCOMPARE(plan.replaceable(), QStringList({to + QStringLiteral("/Feature.mkv")}));
        QVERIFY(MovePlan::isReplaceable(*plan.item(film.hash)));
        QVERIFY(!MovePlan::isReplaceable(*plan.item(full.hash)));
        QVERIFY(!MovePlan::isReplaceable(*plan.item(pack.hash)));

        // A torrent saved there owns it: not a leftover.
        const Torrent owner = torrent(QStringLiteral("Feature.mkv"), to, 8);
        plan = MovePlan::make(input({film, owner}, to));
        QVERIFY(plan.replaceable().isEmpty());

        // Whose it is not known yet (a no-subfolder torrent's files not in): not offered.
        const Torrent loose = torrent(QStringLiteral("Extras"), to, 9, to);
        plan = MovePlan::make(input({film, loose}, to));
        QVERIFY(plan.replaceable().isEmpty());

        // The real disk removes only an empty regular file, never through a link.
        const MoveDisk disk = MoveDisk::real();
        const QString empty = to + QStringLiteral("/Feature.mkv");
        const QString link = to + QStringLiteral("/link.mkv");
        touch(m_fast + QStringLiteral("/target.mkv"));
        QVERIFY(QFile::link(m_fast + QStringLiteral("/target.mkv"), link));
        QVERIFY(!disk.removeEmpty(link));
        QVERIFY(QFileInfo(link).isSymLink());
        QVERIFY(!disk.removeEmpty(to + QStringLiteral("/Trailer.mkv")));
        QVERIFY(QFileInfo::exists(to + QStringLiteral("/Trailer.mkv")));
        QVERIFY(!disk.removeEmpty(to + QStringLiteral("/Pack")));
        QVERIFY(QFileInfo(to + QStringLiteral("/Pack")).isDir());
        QVERIFY(disk.removeEmpty(empty));
        QVERIFY(!QFileInfo::exists(empty));
        QVERIFY(!disk.removeEmpty(empty)); // gone already
        // Once it is gone the torrent moves.
        plan = MovePlan::make(input({film}, to));
        QVERIFY(plan.leftOut().isEmpty());
        QCOMPARE(plan.toMove(), QStringList({film.hash}));
    }

    void aNoSubfolderTorrentIsCheckedFileByFile()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent loose = torrent(QStringLiteral("Manuals"), games, 5, games);
        MovePlan::Input in = input({loose}, m_fast + QStringLiteral("/games"));
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.needFiles(), QStringList({loose.hash}));
        QCOMPARE(plan.toMove(), QStringList({loose.hash}));

        touch(m_fast + QStringLiteral("/games/manual-2.pdf"));
        in.files.insert(loose.hash,
                        {QStringLiteral("manual-1.pdf"), QStringLiteral("manual-2.pdf")});
        plan = MovePlan::make(in);
        QVERIFY(plan.needFiles().isEmpty());
        QCOMPARE(plan.leftOut(), QStringList({loose.hash}));
    }

    void pulledInFromAbove()
    {
        // §9: a torrent saved one level up whose root folder is the folder itself.
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent rootFolder = torrent(QStringLiteral("games"), m_archive, 3, games);
        const Torrent inside = torrent(QStringLiteral("x"), games, 1);
        MovePlan plan = MovePlan::make(input({rootFolder, inside}, m_fast + "/games"));
        QCOMPARE(plan.pulledIn(), QStringList({rootFolder.hash}));
        QCOMPARE(plan.item(rootFolder.hash)->to, m_fast);
        QCOMPARE(plan.toMove().size(), 2);

        // Renaming the folder would rename that torrent's content: it stays, listed.
        plan = MovePlan::make(input({rootFolder, inside}, m_fast + "/play"));
        QCOMPARE(plan.spans(), QStringList({rootFolder.hash}));
        QCOMPARE(plan.toMove(), QStringList({inside.hash}));
    }

    void noSubfolderFromAbove()
    {
        // "Game Manuals, added without a subfolder": saved at the drive's top, files in games.
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent manuals = torrent(QStringLiteral("Game Manuals"), m_archive, 3, m_archive);
        const Torrent spanning = torrent(QStringLiteral("Mixed"), m_archive, 3, m_archive);
        const Torrent inside = torrent(QStringLiteral("x"), games, 1);
        MovePlan::Input in = input({manuals, spanning, inside}, m_fast + QStringLiteral("/games"));
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.needFiles(), QStringList({manuals.hash, spanning.hash}));

        in.files.insert(manuals.hash,
                        {QStringLiteral("games/a.pdf"), QStringLiteral("games/b.pdf")});
        in.files.insert(spanning.hash,
                        {QStringLiteral("games/c.pdf"), QStringLiteral("other.pdf")});
        plan = MovePlan::make(in);
        QCOMPARE(plan.pulledIn(), QStringList({manuals.hash}));
        QCOMPARE(plan.item(manuals.hash)->to, m_fast);
        QCOMPARE(plan.spans(), QStringList({spanning.hash}));
    }

    void alreadyThereIsSkipped()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent moved = torrent(QStringLiteral("landed"), m_fast + "/games", 7);
        const Torrent rest = torrent(QStringLiteral("rest"), games, 8);
        const MovePlan plan = MovePlan::make(input({moved, rest}, m_fast + "/games"));
        QCOMPARE(plan.alreadyThere(), QStringList({moved.hash}));
        QCOMPARE(plan.toMove(), QStringList({rest.hash}));
    }

    // #426: a file that torrents moving together share is on the disk once.
    void aSharedFileCountsOnce()
    {
        const QString films = m_archive + QStringLiteral("/films");
        const Torrent a = torrent(QStringLiteral("Film.mkv"), films, 60 * kGiB);
        const Torrent b = torrent(QStringLiteral("Film.mkv"), films, 60 * kGiB);
        MovePlan::Input in = selection({a, b}, {a.hash, b.hash}, m_fast, MovePlan::Rule::OneFolder);
        // Until the lists are in, both count whole, and the lists are asked for.
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.needFiles().size(), 2);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);
        for (const Torrent &one : {a, b})
            in.contents.insert(one.hash, listOf({{QStringLiteral("Film.mkv"), 60 * kGiB}}));
        plan = MovePlan::make(in);
        QVERIFY(plan.needFiles().isEmpty());
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
        QCOMPARE(plan.bytesOnDisk(), 60 * kGiB);
        QCOMPARE(plan.torrentBytes(), 60 * kGiB);
        QCOMPARE(plan.bytesFreeAfter(), 40 * kGiB);
        QCOMPARE(plan.landings().constFirst().bytes, 60 * kGiB);
        QCOMPARE(plan.landings().constFirst().fullBytes, 60 * kGiB);

        // A folder's move counts them so too.
        in = input({a, b}, m_fast + QStringLiteral("/films"));
        in.root = films;
        for (const Torrent &one : {a, b})
            in.contents.insert(one.hash, listOf({{QStringLiteral("Film.mkv"), 60 * kGiB}}));
        plan = MovePlan::make(in);
        QCOMPARE(plan.torrentBytes(), 60 * kGiB);
        QCOMPARE(plan.bytesToMove(), 60 * kGiB);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
    }

    // #426: what only one of them has, has in part or skips always counts.
    void aPartlySharedPackNeverCountsLess()
    {
        const QString shows = m_archive + QStringLiteral("/shows");
        const Torrent a = torrent(QStringLiteral("Pack"), shows, 30 * kGiB);
        const Torrent b = torrent(QStringLiteral("Pack"), shows, 25 * kGiB, {}, 40 * kGiB);
        MovePlan::Input in = selection({a, b}, {a.hash, b.hash}, m_fast, MovePlan::Rule::OneFolder);
        const QString one = QStringLiteral("Pack/1.mkv");
        const QString two = QStringLiteral("Pack/2.mkv");
        in.contents.insert(a.hash, listOf({{one, 10 * kGiB}, {two, 20 * kGiB}}));
        QList<ContentFile> files =
            listOf({{one, 10 * kGiB}, {two, 20 * kGiB}, {QStringLiteral("Pack/3.mkv"), 10 * kGiB}});
        files[1].progress = 0.75; // 15 of its 20 GiB
        files[2].progress = 0.0;
        in.contents.insert(b.hash, files);
        MovePlan plan = MovePlan::make(in);
        // 1.mkv once; 2.mkv whole for one and its 15 GiB for the other.
        QCOMPARE(plan.torrentBytes(), 45 * kGiB);
        // Grown: 1 and 2 once, and 3.
        QCOMPARE(plan.landings().constFirst().fullBytes, 40 * kGiB);

        // A skipped file isn't in its torrent's count, so nothing is taken off for it.
        files[0].priority = 0;
        in.contents.insert(b.hash, files);
        plan = MovePlan::make(in);
        QCOMPARE(plan.torrentBytes(), 55 * kGiB);

        // A list that says more than the torrent has (read before a recheck) shares nothing.
        in.contents.insert(b.hash, listOf({{one, 10 * kGiB}, {two, 20 * kGiB}}));
        plan = MovePlan::make(in);
        QCOMPARE(plan.torrentBytes(), 55 * kGiB);
    }

    void sharedDataMovesTogether()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent a = torrent(QStringLiteral("Pack"), games, 5);
        Torrent b = torrent(QStringLiteral("Pack"), games, 5); // a cross-seed over the same folder
        const MovePlan plan = MovePlan::make(input({a, b}, m_fast + "/games"));
        QCOMPARE(plan.sharedInside().size(), 1);
        QCOMPARE(plan.toMove().size(), 2);
    }

    void automaticManagementIsListed()
    {
        const QString games = m_archive + QStringLiteral("/games");
        Torrent a = torrent(QStringLiteral("a"), games, 1);
        a.autoTmm = true;
        a.category = QStringLiteral("games");
        Torrent b = torrent(QStringLiteral("b"), games, 2);
        const MovePlan plan = MovePlan::make(input({a, b}, m_fast + "/games"));
        QCOMPARE(plan.autoManaged(), QStringList({a.hash}));
        QCOMPARE(plan.autoManagedCategories(), QStringList({QStringLiteral("games")}));
    }

    void unwritableIsAWarning()
    {
        if (::geteuid() == 0)
            QSKIP("root writes everywhere");
        const QString games = m_archive + QStringLiteral("/games");
        QFile::setPermissions(m_fast, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        const MovePlan plan =
            MovePlan::make(input({torrent(QStringLiteral("a"), games, 1)}, m_fast + "/games"));
        QFile::setPermissions(
            m_fast, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QCOMPARE(plan.writable(), MovePlan::Check::Warn);
        QVERIFY(plan.canMove()); // the first torrent, alone, has the last word (M6)
        // #131: the check names the destination, and the folder it would be made in.
        QCOMPARE(plan.writeChecks().size(), 1);
        QCOMPARE(plan.writeChecks().constFirst().folder, m_fast + QStringLiteral("/games"));
        QCOMPARE(plan.writeChecks().constFirst().madeIn, m_fast);
        QCOMPARE(plan.writeChecks().constFirst().access, MoveDisk::Access::No);
    }

    // #131: a destination that exists and can't be written, under a parent that can: the check
    // looks at the destination itself and names it, with nothing to be made.
    void unwritableNamesTheDestination()
    {
        if (::geteuid() == 0)
            QSKIP("root writes everywhere");
        const QString games = m_archive + QStringLiteral("/games");
        const QString dest = m_fast + QStringLiteral("/locked/dest");
        QVERIFY(QDir().mkpath(dest));
        QFile::setPermissions(dest, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        const MovePlan plan = MovePlan::make(input({torrent(QStringLiteral("a"), games, 1)}, dest));
        QFile::setPermissions(
            dest, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QCOMPARE(plan.writable(), MovePlan::Check::Warn);
        QCOMPARE(plan.writeChecks().size(), 1);
        QCOMPARE(plan.writeChecks().constFirst().folder, dest);
        QVERIFY(plan.writeChecks().constFirst().madeIn.isEmpty());
    }

    void diskCheckAsAnotherOwner()
    {
        // A fake disk: the owner of the folder's files can't write there.
        const QString games = m_archive + QStringLiteral("/games");
        MovePlan::Input in = input({torrent(QStringLiteral("a"), games, 1)}, m_fast + "/games");
        QString askedTarget;
        QString askedOwner;
        in.disk.canWrite = [&](const QString &target, const QString &owner) {
            askedTarget = target;
            askedOwner = owner;
            return MoveDisk::Access::No;
        };
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.writable(), MovePlan::Check::Warn);
        QCOMPARE(askedTarget, m_fast + QStringLiteral("/games"));
        QCOMPARE(askedOwner, games);
    }

    // ---- a selection (DECISIONS C16 L1, L5, L11; #103) -------------------------------------

    MovePlan::Input selection(const QList<Torrent> &torrents,
                              const QStringList &hashes,
                              const QString &newPath,
                              MovePlan::Rule rule)
    {
        MovePlan::Input in = input(torrents, newPath);
        in.root.clear();
        in.hashes = hashes;
        in.rule = rule;
        return in;
    }

    void theCommonFolder()
    {
        QCOMPARE(MovePlan::commonFolder({}), QString());
        QCOMPARE(MovePlan::commonFolder({QStringLiteral("/a/b/")}), QStringLiteral("/a/b"));
        QCOMPARE(MovePlan::commonFolder({QStringLiteral("/a/b"), QStringLiteral("/a/b/c")}),
                 QStringLiteral("/a/b"));
        QCOMPARE(MovePlan::commonFolder({QStringLiteral("/a/bc"), QStringLiteral("/a/b")}),
                 QStringLiteral("/a"));
        QCOMPARE(MovePlan::commonFolder({QStringLiteral("/srv/x"), QStringLiteral("/mnt/y")}),
                 QStringLiteral("/"));
    }

    void aSelectionIntoOneFolder()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent a = torrent(QStringLiteral("Open Arena"), games, 2 * kGiB);
        const Torrent b = torrent(QStringLiteral("Tiny"), games + "/handheld", kGiB);
        const Torrent there = torrent(QStringLiteral("Done"), m_fast + "/games", kGiB);
        const Torrent other = torrent(QStringLiteral("Not chosen"), games, kGiB);
        const MovePlan plan = MovePlan::make(selection({a, b, there, other},
                                                       {a.hash, b.hash, there.hash},
                                                       m_fast + QStringLiteral("/games"),
                                                       MovePlan::Rule::OneFolder));
        QVERIFY(plan.isSelection());
        QVERIFY(plan.canMove());
        QCOMPARE(plan.toMove(), QStringList({b.hash, a.hash}));
        QCOMPARE(plan.item(b.hash)->to, m_fast + QStringLiteral("/games"));
        QCOMPARE(plan.alreadyThere(), QStringList({there.hash}));
        QVERIFY(plan.item(other.hash) == nullptr);
        QCOMPARE(plan.savePaths().size(), 3);
        QCOMPARE(plan.pathRows().size(), 2);
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QCOMPARE(plan.bytesFreeAfter(), 97 * kGiB);
        QCOMPARE(plan.writable(), MovePlan::Check::Ok);

        // Every one already there: nothing to send, and the button says why.
        const MovePlan none = MovePlan::make(selection(
            {there}, {there.hash}, m_fast + QStringLiteral("/games"), MovePlan::Rule::OneFolder));
        QCOMPARE(none.blocker(), MovePlan::Blocker::AllThere);
        QCOMPARE(MovePlan::make(selection({a}, {a.hash}, QString(), MovePlan::Rule::OneFolder))
                     .blocker(),
                 MovePlan::Blocker::NoPath);
    }

    void aSelectionKeepsItsPlacesBelowTheCommonFolder()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent a = torrent(QStringLiteral("Open Arena"), games, 3);
        const Torrent b = torrent(QStringLiteral("Tiny"), games + "/handheld", 2);
        const Torrent c = torrent(QStringLiteral("Film"), m_archive + "/films", 1);
        const MovePlan plan = MovePlan::make(selection(
            {a, b, c}, {a.hash, b.hash, c.hash}, m_fast + "/all", MovePlan::Rule::KeepPlaces));
        QCOMPARE(plan.root(), m_archive);
        QCOMPARE(plan.item(a.hash)->to, m_fast + QStringLiteral("/all/games"));
        QCOMPARE(plan.item(b.hash)->to, m_fast + QStringLiteral("/all/games/handheld"));
        QCOMPARE(plan.item(c.hash)->to, m_fast + QStringLiteral("/all/films"));
        QCOMPARE(plan.toMove(), QStringList({c.hash, b.hash, a.hash}));

        // Into a folder below the common one is fine; into a torrent's own folder is not.
        const MovePlan inside = MovePlan::make(selection(
            {a, b}, {a.hash, b.hash}, games + "/Open Arena/sub", MovePlan::Rule::OneFolder));
        QCOMPARE(inside.intoItself(), QStringList({a.hash}));
        QCOMPARE(inside.item(a.hash)->why, games + QStringLiteral("/Open Arena"));
        QCOMPARE(inside.toMove(), QStringList({b.hash}));
    }

    void moveBackSendsEachToItsOwnPlace()
    {
        const Torrent a = torrent(QStringLiteral("Open Arena"), m_fast + "/films", 3);
        const Torrent b = torrent(QStringLiteral("Tiny"), m_fast + "/films", 2);
        const Torrent moved = torrent(QStringLiteral("Moved since"), m_archive + "/other", 1);
        MovePlan::Input in = selection(
            {a, b, moved}, {a.hash, b.hash, moved.hash}, QString(), MovePlan::Rule::EachOwn);
        in.targets = {{a.hash, m_archive + "/games"},
                      {b.hash, m_archive + "/games/handheld"},
                      {moved.hash, m_archive + "/films"}};
        in.expectedAt = {{a.hash, m_fast + "/films"},
                         {b.hash, m_fast + "/films/"},
                         {moved.hash, m_fast + "/films"}};
        const MovePlan plan = MovePlan::make(in);
        QVERIFY(plan.canMove());
        QCOMPARE(plan.toMove(), QStringList({b.hash, a.hash}));
        QCOMPARE(plan.item(a.hash)->to, m_archive + QStringLiteral("/games"));
        QCOMPARE(plan.item(b.hash)->to, m_archive + QStringLiteral("/games/handheld"));
        QCOMPARE(plan.movedSince(), QStringList({moved.hash}));
        QCOMPARE(plan.item(moved.hash)->why, m_archive + QStringLiteral("/other"));
        QCOMPARE(plan.pathRows().size(), 2);
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QCOMPARE(plan.drive(), m_archive);
    }

    void theDefaultSavePathIsOnADriveToo()
    {
        // #388: the server answers for its default folder with a figure of its own; the move is
        // still a rename when this machine sees both ends on one drive.
        m_probe = FreeSpaceProbe([this](const QString &) {
            StorageReading reading;
            reading.valid = true;
            reading.exists = true;
            reading.rootPath = m_archive;
            reading.bytesFree = 50 * kGiB;
            reading.bytesTotal = 1000 * kGiB;
            return reading;
        });
        const QString games = m_archive + QStringLiteral("/games");
        m_probe.setServer(games, 50 * kGiB, PathMap(), false);
        const Torrent big = torrent(QStringLiteral("Big"), games, 60 * kGiB);
        const Torrent other = torrent(QStringLiteral("Other"), m_archive + "/old", 60 * kGiB);
        // From it: a selection, and the folder itself.
        MovePlan plan = MovePlan::make(
            selection({big}, {big.hash}, m_archive + "/films", MovePlan::Rule::OneFolder));
        QVERIFY(plan.sameDrive());
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
        plan = MovePlan::make(input({big}, m_archive + "/films"));
        QVERIFY(plan.sameDrive());
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
        // To it.
        plan = MovePlan::make(selection({other}, {other.hash}, games, MovePlan::Rule::OneFolder));
        QVERIFY(plan.sameDrive());
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
    }

    void aSelectionToTheDefaultSavePathIsCheckedForRoom()
    {
        // #388: its drive had no name, and was then passed over.
        const Torrent big = torrent(QStringLiteral("Big"), m_archive + "/games", 98 * kGiB);
        const Torrent more = torrent(QStringLiteral("More"), m_archive + "/games", kGiB);
        m_probe.setServer(m_fast, 100 * kGiB, PathMap(), false);
        QVERIFY(m_probe.seesServerDisks());
        MovePlan plan = MovePlan::make(
            selection({big, more}, {big.hash, more.hash}, m_fast, MovePlan::Rule::OneFolder));
        QCOMPARE(plan.room(), MovePlan::Check::Block); // 1 GiB left, under the 2 GiB kept free
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);
        QCOMPARE(plan.bytesFreeAfter(), kGiB);
        QCOMPARE(plan.drive(), m_fast);

        // With another folder of the same drive: one drive, one sum.
        MovePlan::Input in =
            selection({big, more}, {big.hash, more.hash}, QString(), MovePlan::Rule::EachOwn);
        in.targets = {{big.hash, m_fast}, {more.hash, m_fast + "/more"}};
        plan = MovePlan::make(in);
        QVERIFY(plan.drives().isEmpty());
        QCOMPARE(plan.bytesFreeAfter(), kGiB);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);

        // A server whose disks aren't seen: its own figure, its default folder's name.
        FreeSpaceProbe remote([](const QString &) { return StorageReading(); });
        remote.setServer(QStringLiteral("/downloads"), 50 * kGiB, PathMap(), false);
        const Torrent far = torrent(QStringLiteral("Far"), QStringLiteral("/other"), 60 * kGiB);
        in = selection({far}, {far.hash}, QStringLiteral("/downloads"), MovePlan::Rule::OneFolder);
        in.probe = &remote;
        plan = MovePlan::make(in);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);
        QCOMPARE(plan.drive(), QStringLiteral("/downloads"));
        // Within that folder it is most likely a rename: can't tell, never a block.
        const Torrent near =
            torrent(QStringLiteral("Near"), QStringLiteral("/downloads/a"), 60 * kGiB);
        in = selection(
            {near}, {near.hash}, QStringLiteral("/downloads/b"), MovePlan::Rule::OneFolder);
        in.probe = &remote;
        plan = MovePlan::make(in);
        QCOMPARE(plan.room(), MovePlan::Check::Unknown);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
    }

    void aSubvolumeIsAnotherDrive()
    {
        // #240: a btrfs subvolume under the archive's mount point has its own device, so a move
        // into it copies: room is read and counted, as for another drive.
        const QString far = m_archive + QStringLiteral("/far");
        m_probe = FreeSpaceProbe([this, far](const QString &path) {
            StorageReading reading;
            reading.valid = true;
            reading.exists = QFileInfo::exists(path);
            reading.rootPath = m_archive;
            reading.device = path.startsWith(far) ? 2 : 1;
            reading.bytesFree = 50 * kGiB;
            reading.bytesTotal = 1000 * kGiB;
            return reading;
        });
        m_probe.setServer(m_archive, 50 * kGiB, PathMap(), false);
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent big = torrent(QStringLiteral("Retro Collection"), games, 60 * kGiB);
        MovePlan plan = MovePlan::make(input({big}, far + QStringLiteral("/x")));
        QVERIFY(!plan.sameDrive());
        QCOMPARE(plan.room(), MovePlan::Check::Block);
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);

        plan = MovePlan::make(
            selection({big}, {big.hash}, far + QStringLiteral("/x"), MovePlan::Rule::OneFolder));
        QVERIFY(!plan.sameDrive());
        QCOMPARE(plan.room(), MovePlan::Check::Block);

        // Within one subvolume it is still a rename.
        plan = MovePlan::make(input({big}, m_archive + QStringLiteral("/old-games")));
        QVERIFY(plan.sameDrive());
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
    }

    void aSelectionCountsRoomPerDrive()
    {
        // One torrent is renamed on the fast drive (no room needed); the other comes across.
        m_fastFree = 10 * kGiB;
        const Torrent near = torrent(QStringLiteral("Near"), m_fast + "/old", 50 * kGiB);
        const Torrent far = torrent(QStringLiteral("Far"), m_archive + "/games", 9 * kGiB);
        MovePlan plan = MovePlan::make(selection(
            {near, far}, {near.hash, far.hash}, m_fast + "/new", MovePlan::Rule::OneFolder));
        QVERIFY(!plan.sameDrive());
        QCOMPARE(plan.room(), MovePlan::Check::Block); // 1 GiB left, under the 2 GiB kept free
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NoRoom);
        QCOMPARE(plan.bytesFreeAfter(), kGiB);
        QCOMPARE(plan.bytesToMove(), 59 * kGiB);

        plan = MovePlan::make(
            selection({near}, {near.hash}, m_fast + "/new", MovePlan::Rule::OneFolder));
        QVERIFY(plan.sameDrive());
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
    }

    void moveBackToTwoDrivesNamesBoth()
    {
        // #105: back from a third drive to the fast one and the archive; each is read for room,
        // and the one with the least left after comes first.
        QDir().mkpath(m_tmp.filePath(QStringLiteral("usb")));
        const QString usb = m_tmp.filePath(QStringLiteral("usb"));
        m_probe = FreeSpaceProbe([this, usb](const QString &path) {
            StorageReading reading;
            reading.valid = true;
            reading.exists = QFileInfo::exists(path);
            reading.rootPath = path.startsWith(m_fast) ? m_fast
                               : path.startsWith(usb)  ? usb
                                                       : m_archive;
            reading.bytesFree = path.startsWith(m_fast) ? 10 * kGiB : 500 * kGiB;
            reading.bytesTotal = 1000 * kGiB;
            return reading;
        });
        m_probe.setServer(m_archive, 500 * kGiB, PathMap(), false);
        const Torrent a = torrent(QStringLiteral("Open Arena"), usb + "/films", 3 * kGiB);
        const Torrent b = torrent(QStringLiteral("Tiny"), usb + "/films", 2 * kGiB);
        MovePlan::Input in =
            selection({a, b}, {a.hash, b.hash}, QString(), MovePlan::Rule::EachOwn);
        in.targets = {{a.hash, m_archive + "/games"}, {b.hash, m_fast + "/films"}};
        const MovePlan plan = MovePlan::make(in);
        QVERIFY(plan.canMove());
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QCOMPARE(plan.drives().size(), 2);
        QCOMPARE(plan.drives().at(0).drive, m_fast);
        QCOMPARE(plan.drives().at(0).bytes, 2 * kGiB);
        QCOMPARE(plan.drives().at(0).bytesFree, 10 * kGiB);
        QCOMPARE(plan.drives().at(1).drive, m_archive);
        QCOMPARE(plan.drives().at(1).bytes, 3 * kGiB);
        QCOMPARE(plan.drive(), m_fast);

        // One drive: drive() says it all.
        in.targets = {{a.hash, m_archive + "/games"}, {b.hash, m_archive + "/films"}};
        QVERIFY(MovePlan::make(in).drives().isEmpty());
    }

    void landingsCountIncompleteTorrentsAtFullSize()
    {
        // #325: what lands on each drive at full size, one drive or several; a rename is not
        // a landing. M5's room still counts what is on disk.
        QDir().mkpath(m_tmp.filePath(QStringLiteral("usb")));
        const QString usb = m_tmp.filePath(QStringLiteral("usb"));
        m_probe = FreeSpaceProbe([this, usb](const QString &path) {
            StorageReading reading;
            reading.valid = true;
            reading.exists = QFileInfo::exists(path);
            reading.rootPath = path.startsWith(m_fast) ? m_fast
                               : path.startsWith(usb)  ? usb
                                                       : m_archive;
            reading.device = path.startsWith(m_fast) ? 1 : path.startsWith(usb) ? 2 : 3;
            reading.bytesFree = path.startsWith(m_fast) ? 10 * kGiB : 500 * kGiB;
            reading.bytesTotal = 1000 * kGiB;
            return reading;
        });
        m_probe.setServer(m_archive, 500 * kGiB, PathMap(), false);
        const Torrent partial =
            torrent(QStringLiteral("Half"), usb + "/films", 1 * kGiB, QString(), 8 * kGiB);
        const Torrent whole = torrent(QStringLiteral("Whole"), usb + "/films", 2 * kGiB);
        const Torrent near = torrent(QStringLiteral("Near"), m_fast + "/old", 3 * kGiB);
        MovePlan::Input in = selection({partial, whole, near},
                                       {partial.hash, whole.hash, near.hash},
                                       m_fast + "/films",
                                       MovePlan::Rule::OneFolder);
        in.lowDiskThreshold = 2 * kGiB;
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.room(), MovePlan::Check::Ok); // 3 GiB on disk, 10 GiB free
        QCOMPARE(plan.lowDiskThreshold(), 2 * kGiB);
        QCOMPARE(plan.landings().size(), 1);
        const MovePlan::Landing landing = plan.landings().constFirst();
        QCOMPARE(landing.drive, m_fast);
        QCOMPARE(landing.bytes, 3 * kGiB);
        QCOMPARE(landing.fullBytes, 10 * kGiB);
        QCOMPARE(landing.growing, 1);
        QCOMPARE(landing.bytesFree, 10 * kGiB);
        QCOMPARE(QSet<QString>(landing.hashes.cbegin(), landing.hashes.cend()),
                 (QSet<QString>{partial.hash, whole.hash}));

        // Each to its own: two drives, two landings.
        in = selection(
            {partial, whole}, {partial.hash, whole.hash}, QString(), MovePlan::Rule::EachOwn);
        in.targets = {{partial.hash, m_archive + "/films"}, {whole.hash, m_fast + "/films"}};
        QCOMPARE(MovePlan::make(in).landings().size(), 2);
    }

    void aSelectionLeavesItsOutsideSharersToTheGuard()
    {
        const QString games = m_archive + QStringLiteral("/games");
        const Torrent a = torrent(QStringLiteral("Pack"), games, 5);
        const Torrent b = torrent(QStringLiteral("Pack"), games, 5); // a cross-seed
        const MovePlan plan = MovePlan::make(
            selection({a, b}, {a.hash}, m_fast + "/games", MovePlan::Rule::OneFolder));
        QCOMPARE(plan.toMove(), QStringList({a.hash}));
        QCOMPARE(plan.sharedOutside(), QStringList({b.hash}));
        QVERIFY(plan.spans().isEmpty());
    }

    // DECISIONS C85 RC3 (#412): the default folder is missing, so this machine doesn't know that it
    // sees the server's disks. A target is checked here only when it is shown to be the server's:
    // a torrent saved in it has its files here at their sizes, and the room is the server's own.
    void aTargetShownToBeTheServersIsCheckedHere()
    {
        const QString films = m_fast + QStringLiteral("/films");
        const QList<ContentFile> files =
            listOf({{QStringLiteral("Album/one.bin"), 700}, {QStringLiteral("Album/two.bin"), 40}});
        lay(films, files);
        Torrent album = torrent(QStringLiteral("Album"), films, 740);
        album.progress = 1.0;
        album.status.phase = omaseed::core::TorrentPhase::Seeding;
        const Torrent mover = torrent(QStringLiteral("Mover"), m_archive, 300);
        m_probe.setServer(QStringLiteral("/mnt/gone"), -1, PathMap(), false);
        QVERIFY(!m_probe.seesServerDisks());

        MovePlan::Input in = input({album, mover}, films);
        in.hashes = {mover.hash};
        in.rule = MovePlan::Rule::OneFolder;
        in.serverLists = false;
        in.checksTargets = true;
        const auto names = [&in]() { return MovePlan::make(in).namesCheck(); };
        using Names = MovePlan::NamesCheck;

        // It waits for the server's figure and the list, and asks for both at once.
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), Names::Pending);
        QCOMPARE(plan.needRoom(), QStringList{films});
        QCOMPARE(plan.needFiles(), QStringList{album.hash});
        in.targetRoom.insert(films, {m_fastFree, films});
        QCOMPARE(names(), Names::Pending);
        in.contents.insert(album.hash, files);
        plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), Names::Here);
        QVERIFY(!plan.seesDisks());
        QCOMPARE(plan.toMove(), QStringList{mover.hash});

        // A name already there leaves the torrent out.
        touch(films + QStringLiteral("/Mover"));
        plan = MovePlan::make(in);
        QCOMPARE(plan.leftOut(), QStringList{mover.hash});
        QCOMPARE(plan.item(mover.hash)->why, films + QStringLiteral("/Mover"));
        QVERIFY(plan.replaceable().isEmpty()); // nothing is deleted on the strength of this

        // Each proof alone isn't enough: another drive's room, a figure of the parent's (the
        // server has no such folder), none at all.
        const auto unseen = [&]() {
            const MovePlan blind = MovePlan::make(in);
            return blind.namesCheck() == Names::Cannot && blind.toMove() == QStringList{mover.hash};
        };
        in.targetRoom.insert(films, {m_fastFree + 50 * kGiB, films});
        QVERIFY(unseen());
        in.targetRoom.insert(films, {m_fastFree, m_fast});
        QVERIFY(unseen());
        in.targetRoom.insert(films, {-1, QString()});
        QVERIFY(unseen());
        in.targetRoom.insert(films, {m_fastFree, films});
        QCOMPARE(names(), Names::Here);
        // A file off its size, a list the server didn't give, a torrent in error.
        fill(films + QStringLiteral("/Album/two.bin"), 41);
        QVERIFY(unseen());
        fill(films + QStringLiteral("/Album/two.bin"), 40);
        in.contents.insert(album.hash, {});
        QVERIFY(unseen());
        in.contents.insert(album.hash, files);
        QCOMPARE(names(), Names::Here);
        in.torrents[0].status.phase = omaseed::core::TorrentPhase::Errored;
        QVERIFY(unseen());
        // No torrent of the server's there.
        in.torrents.removeFirst();
        QVERIFY(unseen());
    }

    void aNewFolderInATargetSeenHoldsNothing()
    {
        const QString films = m_fast + QStringLiteral("/films");
        const QList<ContentFile> files = listOf({{QStringLiteral("Album/one.bin"), 700}});
        lay(films, files);
        Torrent album = torrent(QStringLiteral("Album"), films, 700);
        album.progress = 1.0;
        album.status.phase = omaseed::core::TorrentPhase::Seeding;
        const Torrent mover = torrent(QStringLiteral("Mover"), m_archive, 300);
        m_probe.setServer(QStringLiteral("/mnt/gone"), -1, PathMap(), false);
        MovePlan::Input in = input({album, mover}, films + QStringLiteral("/a/b"));
        in.hashes = {mover.hash};
        in.rule = MovePlan::Rule::OneFolder;
        in.serverLists = false;
        in.checksTargets = true;
        in.targetRoom.insert(films, {m_fastFree, films});
        in.contents.insert(album.hash, files);
        QCOMPARE(MovePlan::make(in).namesCheck(), MovePlan::NamesCheck::Here);

        // The server has a torrent in it: a drive not mounted here.
        in.torrents << torrent(QStringLiteral("Far"), films + QStringLiteral("/a/b/c"), 5);
        QCOMPARE(MovePlan::make(in).namesCheck(), MovePlan::NamesCheck::Cannot);
        in.torrents.removeLast();
        // It is here, and nothing shows that it is the server's.
        QVERIFY(QDir().mkpath(films + QStringLiteral("/a/b")));
        QCOMPARE(MovePlan::make(in).namesCheck(), MovePlan::NamesCheck::Cannot);
    }

    void withoutAViewASelectionAsksTheServerToo()
    {
        // #102 for a selection: the target's folder is listed on the server.
        const Torrent a = torrent(QStringLiteral("Clash"), QStringLiteral("/srv/games"), 5);
        MovePlan::Input in =
            selection({a}, {a.hash}, QStringLiteral("/volume2/games"), MovePlan::Rule::OneFolder);
        FreeSpaceProbe remote([](const QString &) { return StorageReading(); });
        remote.setServer(QStringLiteral("/downloads"), 50 * kGiB, PathMap(), false);
        in.probe = &remote;
        MovePlan plan = MovePlan::make(in);
        QVERIFY(!plan.seesDisks());
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Pending);
        QCOMPARE(plan.needListings(), QStringList({QStringLiteral("/volume2/games")}));
        ServerFolder listed;
        listed.state = ServerFolder::State::Listed;
        listed.names = {QStringLiteral("Clash")};
        in.serverFolders.insert(QStringLiteral("/volume2/games"), listed);
        plan = MovePlan::make(in);
        QCOMPARE(plan.namesCheck(), MovePlan::NamesCheck::Server);
        QCOMPARE(plan.leftOut(), QStringList({a.hash}));
        QCOMPARE(plan.blocker(), MovePlan::Blocker::NothingToMove);
    }

    // ---- DECISIONS C61: a copy already there (board 72, #330) ---------------------------

    /// A finished torrent "Album" in games, its two files laid at the source.
    Torrent album(QList<ContentFile> *files)
    {
        const QString games = m_archive + QStringLiteral("/games");
        Torrent t = torrent(QStringLiteral("Album"), games, 300);
        t.progress = 1.0;
        *files = listOf(
            {{QStringLiteral("Album/01.flac"), 100}, {QStringLiteral("Album/02.flac"), 200}});
        lay(games, *files);
        return t;
    }

    void aWholeCopyThereIsUsed()
    {
        // FT1: every file at its path below the target at its size; FT2: no room, no wave.
        QList<ContentFile> files;
        const Torrent copy = album(&files);
        const Torrent fine = torrent(QStringLiteral("Fine"), m_archive + "/games", 6);
        lay(m_fast + QStringLiteral("/games"), files);
        MovePlan::Input in = input({copy, fine}, m_fast + QStringLiteral("/games"));

        // Its list isn't in yet: asked for, and left out meanwhile.
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.needFiles(), QStringList({copy.hash}));
        QCOMPARE(plan.item(copy.hash)->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::Pending);
        // No list to be had (no client): today's line, nothing to wait for.
        in.readsContents = false;
        plan = MovePlan::make(in);
        QVERIFY(plan.needFiles().isEmpty());
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::None);
        in.readsContents = true;

        in.contents.insert(copy.hash, files);
        plan = MovePlan::make(in);
        QVERIFY(plan.needFiles().isEmpty());
        const MovePlan::Item *item = plan.item(copy.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::UseCopy);
        QCOMPARE(item->found, MovePlan::Item::Found::Same);
        QCOMPARE(item->to, m_fast + QStringLiteral("/games"));
        QCOMPARE(item->wantedFiles, 2);
        QCOMPARE(item->copyFiles, files); // FT3: the sizes noted
        QCOMPARE(item->copyBytes, qint64(300));
        QVERIFY(!item->keepSource);
        QCOMPARE(plan.useCopy(), QStringList({copy.hash}));
        QCOMPARE(plan.toMove(), QStringList({fine.hash}));
        QVERIFY(plan.leftOut().isEmpty());
        QVERIFY(plan.canMove());
        // The job leaves it out unless the move's spec says it uses copies (DECISIONS C61:
        // the window and `do move` say so in #330's B1, C1) ...
        const auto itemOf = [&](const QJsonObject &spec) {
            const QJsonArray items = omaseed::core::MoveJob::planJson(plan, false, 0, spec)
                                         .value(QStringLiteral("items"))
                                         .toArray();
            for (const QJsonValue &one : items) {
                if (one.toObject().value(QStringLiteral("hash")).toString() == copy.hash)
                    return one.toObject();
            }
            return QJsonObject();
        };
        QCOMPARE(itemOf({}).value(QStringLiteral("kind")).toString(), QStringLiteral("leftOut"));
        QVERIFY(!itemOf({}).contains(QStringLiteral("copyFiles")));
        // ... and then it carries FT3's noted sizes.
        const QJsonObject used = itemOf({{QStringLiteral("useCopies"), true}});
        QCOMPARE(used.value(QStringLiteral("kind")).toString(), QStringLiteral("useCopy"));
        QCOMPARE(used.value(QStringLiteral("copyBytes")).toInteger(), qint64(300));
        const QJsonArray noted = used.value(QStringLiteral("copyFiles")).toArray();
        QCOMPARE(noted.size(), 2);
        QCOMPARE(noted.at(1).toObject().value(QStringLiteral("path")).toString(),
                 QStringLiteral("Album/02.flac"));
        QCOMPARE(noted.at(1).toObject().value(QStringLiteral("size")).toInteger(), qint64(200));
    }

    void aCopysPaddingIsWantedOnlyWhereItIsOnDisk()
    {
        // #404: Deluge lists a torrent's padding and never writes it; Transmission writes it.
        QList<ContentFile> files;
        const Torrent copy = album(&files);
        const QString games = m_archive + QStringLiteral("/games");
        const QString fast = m_fast + QStringLiteral("/games");
        ContentFile padding = files.constFirst();
        padding.path = QStringLiteral("Album/.pad/28");
        padding.size = 28;
        padding.progress = 0.0; // never read as "not complete after all"
        QList<ContentFile> listed = files;
        listed.insert(1, padding);
        lay(fast, files);
        MovePlan::Input in = input({copy}, fast);
        in.contents.insert(copy.hash, listed);
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::Same);
        QCOMPARE(plan.item(copy.hash)->wantedFiles, 2);
        QCOMPARE(plan.item(copy.hash)->copyFiles, files);
        QCOMPARE(plan.item(copy.hash)->copyBytes, qint64(300));

        // On disk at the source: the check reads it, so a copy without it isn't whole, and one
        // with it takes it along when the source goes.
        lay(games, {padding});
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::Partly);
        lay(fast, {padding});
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::Same);
        QCOMPARE(plan.item(copy.hash)->copyFiles.size(), 3);
        QVERIFY(plan.item(copy.hash)->copyFiles.contains(padding));
    }

    void copiesAloneStillMove()
    {
        // FT2 (#330's B1): nothing to copy, but a copy to point at and check: it moves.
        QList<ContentFile> files;
        const Torrent copy = album(&files);
        lay(m_fast + QStringLiteral("/games"), files);
        MovePlan::Input in = input({copy}, m_fast + QStringLiteral("/games"));
        in.contents.insert(copy.hash, files);
        const MovePlan plan = MovePlan::make(in);
        QVERIFY(plan.toMove().isEmpty());
        QCOMPARE(plan.useCopy(), QStringList({copy.hash}));
        QCOMPARE(plan.blocker(), MovePlan::Blocker::None);
        QVERIFY(plan.canMove());
    }

    void aKeptSourceMakesMoveBackUseIt()
    {
        // DECISIONS C61 FT8 (#330's B2): a copy used with its source copy kept (FT4's tick
        // off) goes back as an ordinary move back (C16 L11), and finds that kept copy at its
        // old place: the move back is itself this case, nothing copied.
        QList<ContentFile> files;
        const QString games = m_archive + QStringLiteral("/games");
        const QString fast = m_fast + QStringLiteral("/games");
        Torrent copy = torrent(QStringLiteral("Album"), fast, 300);
        copy.progress = 1.0;
        files = listOf(
            {{QStringLiteral("Album/01.flac"), 100}, {QStringLiteral("Album/02.flac"), 200}});
        lay(fast, files);  // where the move put it, on the copy it found
        lay(games, files); // the source copy, kept
        const Torrent other = torrent(QStringLiteral("Fine"), fast, 6);
        MovePlan::Input in =
            selection({copy, other}, {copy.hash, other.hash}, QString(), MovePlan::Rule::EachOwn);
        in.targets = {{copy.hash, games}, {other.hash, games}};
        in.expectedAt = {{copy.hash, fast}, {other.hash, fast}};
        in.contents.insert(copy.hash, files);
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->kind, MovePlan::Item::Kind::UseCopy);
        QCOMPARE(plan.item(copy.hash)->to, games);
        QCOMPARE(plan.useCopy(), QStringList({copy.hash}));
        QCOMPARE(plan.toMove(), QStringList({other.hash}));
        QVERIFY(plan.canMove());

        // Deleted after its check (the tick on): an ordinary move back, the data copied.
        QDir(games + QStringLiteral("/Album")).removeRecursively();
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->kind, MovePlan::Item::Kind::Move);
        QCOMPARE(plan.toMove(), QStringList({other.hash, copy.hash}));
    }

    void aCopyNeedsNoRoom()
    {
        // FT2, C56 RF7: a copy there counts nothing against the drive.
        QList<ContentFile> files;
        Torrent copy = album(&files);
        copy.completed = 50 * kGiB; // what the engine says; nothing of it is copied
        copy.size = copy.completed;
        const Torrent fine = torrent(QStringLiteral("Fine"), m_archive + "/games", kGiB);
        lay(m_fast + QStringLiteral("/games"), files);
        m_fastFree = 4 * kGiB; // room for Fine (1 GiB + the 2 GiB kept), never for 50 GiB
        MovePlan::Input in = input({copy, fine}, m_fast + QStringLiteral("/games"));
        in.contents.insert(copy.hash, files);
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.useCopy(), QStringList({copy.hash}));
        QCOMPARE(plan.room(), MovePlan::Check::Ok);
        QCOMPARE(plan.bytesToMove(), kGiB);
        QCOMPARE(plan.landings().size(), 1);
        QCOMPARE(plan.landings().constFirst().hashes, QStringList({fine.hash}));
        QCOMPARE(plan.landings().constFirst().fullBytes, kGiB);

        // A selection reads room per drive: the same.
        MovePlan::Input picked = selection(
            {copy, fine}, {copy.hash, fine.hash}, m_fast + "/games", MovePlan::Rule::OneFolder);
        picked.contents.insert(copy.hash, files);
        const MovePlan chosen = MovePlan::make(picked);
        QCOMPARE(chosen.useCopy(), QStringList({copy.hash}));
        QCOMPARE(chosen.room(), MovePlan::Check::Ok);
        QCOMPARE(chosen.bytesFreeAfter(), 3 * kGiB);

        // Only copies: nothing to send, and nothing blocked by room.
        MovePlan::Input alone = input({copy}, m_fast + QStringLiteral("/games"));
        alone.contents.insert(copy.hash, files);
        const MovePlan only = MovePlan::make(alone);
        QCOMPARE(only.room(), MovePlan::Check::Ok);
        QCOMPARE(only.bytesToMove(), qint64(0));
        QVERIFY(only.landings().isEmpty());
    }

    void aFileOffItsSizeDiffers()
    {
        // FT1: "1 of 2 at their sizes; "02.flac" is 150 B there, 200 B here".
        QList<ContentFile> files;
        const Torrent copy = album(&files);
        const QString to = m_fast + QStringLiteral("/games");
        lay(to, files);
        fill(to + QStringLiteral("/Album/02.flac"), 150);
        MovePlan::Input in = input({copy}, to);
        in.contents.insert(copy.hash, files);
        const MovePlan plan = MovePlan::make(in);
        const MovePlan::Item *item = plan.item(copy.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(item->found, MovePlan::Item::Found::Differs);
        QCOMPARE(item->foundFiles, 1);
        QCOMPARE(item->wantedFiles, 2);
        QCOMPARE(item->differs, QStringLiteral("Album/02.flac"));
        QCOMPARE(item->differsThere, qint64(150));
        QCOMPARE(item->differsHere, qint64(200));
        QVERIFY(item->copyFiles.isEmpty());
        QVERIFY(plan.useCopy().isEmpty());
    }

    void anEmptyLeftoverIsNoCopy()
    {
        // #330's gate: an empty file no torrent owns at the target is C28's leftover to
        // replace (#161), never a copy that differs; a copy candidate needs real content.
        const QString games = m_archive + QStringLiteral("/games");
        const QString to = m_fast + QStringLiteral("/games");
        Torrent big = torrent(QStringLiteral("Big Neighbour 1.bin"), games, 400);
        big.progress = 1.0;
        const QList<ContentFile> files = listOf({{QStringLiteral("Big Neighbour 1.bin"), 400}});
        lay(games, files);
        touch(to + QStringLiteral("/Big Neighbour 1.bin"));
        MovePlan::Input in = input({big}, to);
        in.contents.insert(big.hash, files);
        MovePlan plan = MovePlan::make(in);
        const MovePlan::Item *item = plan.item(big.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(item->found, MovePlan::Item::Found::None);
        QVERIFY(item->differs.isEmpty());
        QVERIFY(MovePlan::isReplaceable(*item));
        QCOMPARE(plan.replaceable(), QStringList({to + QStringLiteral("/Big Neighbour 1.bin")}));

        // A pack whose files are there only as empty leftovers: no candidate either.
        Torrent pack = torrent(QStringLiteral("Pack"), games, 200);
        pack.progress = 1.0;
        const QList<ContentFile> packed =
            listOf({{QStringLiteral("Pack/1.bin"), 100}, {QStringLiteral("Pack/2.bin"), 100}});
        lay(games, packed);
        touch(to + QStringLiteral("/Pack/1.bin"));
        in = input({pack}, to);
        in.contents.insert(pack.hash, packed);
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(pack.hash)->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(plan.item(pack.hash)->found, MovePlan::Item::Found::None);
    }

    void anotherTorrentsFileIsNoCopy()
    {
        // #330's gate: the file at the target another torrent owns, at another size, is that
        // torrent's (#161's line names it), not a copy of this one that differs.
        const QString games = m_archive + QStringLiteral("/games");
        const QString to = m_fast + QStringLiteral("/games");
        Torrent twin = torrent(QStringLiteral("Neighbour.bin"), games, 800);
        twin.progress = 1.0;
        const QList<ContentFile> files = listOf({{QStringLiteral("Neighbour.bin"), 800}});
        lay(games, files);
        Torrent owner = torrent(QStringLiteral("Neighbour.bin"), to, 480);
        owner.progress = 1.0;
        fill(to + QStringLiteral("/Neighbour.bin"), 480);
        MovePlan::Input in = input({twin, owner}, to);
        in.contents.insert(twin.hash, files);
        const MovePlan plan = MovePlan::make(in);
        const MovePlan::Item *item = plan.item(twin.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(item->found, MovePlan::Item::Found::None);
        QVERIFY(item->differs.isEmpty());
        QCOMPARE(item->thereOwner, QStringLiteral("Neighbour.bin"));
    }

    void someFilesThereArePartly()
    {
        // FT1: "3 of its 9 files are there".
        const QString games = m_archive + QStringLiteral("/games");
        const QString to = m_fast + QStringLiteral("/games");
        Torrent pack = torrent(QStringLiteral("Pack"), games, 900);
        pack.progress = 1.0;
        QList<QPair<QString, qint64>> names;
        for (int i = 1; i <= 9; ++i)
            names << qMakePair(QStringLiteral("Pack/%1.bin").arg(i), qint64(100));
        const QList<ContentFile> files = listOf(names);
        lay(games, files);
        lay(to, files.mid(0, 3));
        MovePlan::Input in = input({pack}, to);
        in.contents.insert(pack.hash, files);
        const MovePlan plan = MovePlan::make(in);
        const MovePlan::Item *item = plan.item(pack.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(item->found, MovePlan::Item::Found::Partly);
        QCOMPARE(item->foundFiles, 3);
        QCOMPARE(item->wantedFiles, 9);

        // Its folder there with none of its files: no candidate, today's line.
        QDir(to + QStringLiteral("/Pack")).removeRecursively();
        touch(to + QStringLiteral("/Pack/other.txt"));
        const MovePlan none = MovePlan::make(in);
        QCOMPARE(none.item(pack.hash)->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(none.item(pack.hash)->found, MovePlan::Item::Found::None);
    }

    void anUnseenDiskCannotCompare()
    {
        // FT1: the server's listing has names, no sizes.
        const QString games = m_archive + QStringLiteral("/games");
        Torrent copy = torrent(QStringLiteral("Album"), games, 300);
        copy.progress = 1.0;
        MovePlan::Input in = input({copy}, QStringLiteral("/volume2/games"));
        FreeSpaceProbe remote([](const QString &) { return StorageReading(); });
        remote.setServer(QStringLiteral("/downloads"), 50 * kGiB, PathMap(), false);
        in.probe = &remote;
        ServerFolder listed;
        listed.state = ServerFolder::State::Listed;
        listed.names = {QStringLiteral("Album")};
        in.serverFolders.insert(QStringLiteral("/volume2/games"), listed);
        const MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::CannotCompare);
        QVERIFY(plan.needFiles().isEmpty()); // no list is read for it

        // Seen here, but no way to read sizes: the same.
        QList<ContentFile> files;
        const Torrent seen = album(&files);
        lay(m_fast + QStringLiteral("/games"), files);
        MovePlan::Input local = input({seen}, m_fast + QStringLiteral("/games"));
        local.contents.insert(seen.hash, files);
        local.disk.stat = nullptr;
        QCOMPARE(MovePlan::make(local).item(seen.hash)->found,
                 MovePlan::Item::Found::CannotCompare);
    }

    void aSkippedFileIsNotRequired()
    {
        // FT1 (C50 GT2): a skipped file is needed neither there nor at the source.
        QList<ContentFile> files;
        const Torrent copy = album(&files);
        lay(m_fast + QStringLiteral("/games"), files);
        ContentFile skipped;
        skipped.path = QStringLiteral("Album/bonus.flac");
        skipped.size = 500;
        skipped.progress = 0.0;
        skipped.priority = 0;
        MovePlan::Input in = input({copy}, m_fast + QStringLiteral("/games"));
        in.contents.insert(copy.hash, files + QList<ContentFile>{skipped});
        const MovePlan plan = MovePlan::make(in);
        const MovePlan::Item *item = plan.item(copy.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::UseCopy);
        QCOMPARE(item->wantedFiles, 2);
        QCOMPARE(item->copyFiles, files);
    }

    void anIncompleteSourceKeepsTodaysLine()
    {
        // FT1: the case is for finished data; the source must be whole at its sizes.
        QList<ContentFile> files;
        Torrent copy = album(&files);
        lay(m_fast + QStringLiteral("/games"), files);
        MovePlan::Input in = input({copy}, m_fast + QStringLiteral("/games"));
        in.contents.insert(copy.hash, files);

        in.torrents[0].progress = 0.5;
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::None);
        QVERIFY(plan.needFiles().isEmpty()); // an incomplete one's list isn't read

        // Finished by the engine's count, a file of it not: the same.
        in.torrents[0].progress = 1.0;
        QList<ContentFile> half = files;
        half[1].progress = 0.5;
        in.contents.insert(copy.hash, half);
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::None);

        // Complete, but a file at the source isn't at its size any more.
        in.contents.insert(copy.hash, files);
        fill(m_archive + QStringLiteral("/games/Album/01.flac"), 10);
        plan = MovePlan::make(in);
        QCOMPARE(plan.item(copy.hash)->kind, MovePlan::Item::Kind::LeftOut);
        QCOMPARE(plan.item(copy.hash)->found, MovePlan::Item::Found::None);
    }

    void aSharerOutsideKeepsTheSource()
    {
        // FT6: a torrent outside the move uses the source copy: it stays, said by its name;
        // no splits-shared.
        QList<ContentFile> files;
        Torrent a = album(&files);
        Torrent b = torrent(QStringLiteral("Album"), m_archive + "/games", 300); // a cross-seed
        b.name = QStringLiteral("Album (other tracker)");
        lay(m_fast + QStringLiteral("/games"), files);
        MovePlan::Input in =
            selection({a, b}, {a.hash}, m_fast + "/games", MovePlan::Rule::OneFolder);
        in.contents.insert(a.hash, files);
        const MovePlan plan = MovePlan::make(in);
        const MovePlan::Item *item = plan.item(a.hash);
        QCOMPARE(item->kind, MovePlan::Item::Kind::UseCopy);
        QVERIFY(item->keepSource);
        QCOMPARE(item->sharedWith, QStringList({b.name}));
    }

    void sharersInTheMoveFreeItTogether()
    {
        // FT6: sharers in the same move each find the copy; the source goes when all pass.
        QList<ContentFile> files;
        Torrent a = album(&files);
        Torrent b = torrent(QStringLiteral("Album"), m_archive + "/games", 300);
        b.progress = 1.0;
        lay(m_fast + QStringLiteral("/games"), files);
        MovePlan::Input in = input({a, b}, m_fast + QStringLiteral("/games"));
        in.contents.insert(a.hash, files);
        in.contents.insert(b.hash, files);
        MovePlan plan = MovePlan::make(in);
        QCOMPARE(plan.sharedInside().size(), 1);
        QCOMPARE(plan.useCopy().size(), 2);
        QVERIFY(!plan.item(a.hash)->keepSource);
        QVERIFY(!plan.item(b.hash)->keepSource);

        // One of them doesn't use the copy (unfinished): the other keeps the source for it.
        in.torrents[1].progress = 0.5;
        plan = MovePlan::make(in);
        QCOMPARE(plan.useCopy(), QStringList({a.hash}));
        QVERIFY(plan.item(a.hash)->keepSource);
        QCOMPARE(plan.item(a.hash)->sharedWith, QStringList({b.name}));
    }
};

QTEST_GUILESS_MAIN(TestMovePlan)

#include "tst_moveplan.moc"
