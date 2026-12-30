// DECISIONS C56 RF2 (#346): DeleteKeeps on a real folder. check() names a file no torrent owns
// under a deleted torrent's root, and says a folder unseen; deleteOwn() removes only the
// torrent's own files (and the engine's working copies), never a file another torrent still
// owns nor one no torrent has, then the folders that leaves empty and no other.
#include "core/DeleteKeeps.hpp"
#include "core/LooseFiles.hpp"
#include "core/SharedData.hpp"
#include "core/SkippedOnDisk.hpp"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <unistd.h>

using omaseed::core::DeleteKeeps;
using omaseed::core::FileOwnership;
using omaseed::core::FilePlaces;
using omaseed::core::LooseFiles;
using omaseed::core::OwnershipFile;
using omaseed::core::OwnershipTorrent;
using omaseed::core::SharedData;
using omaseed::core::SharedDataRow;

namespace {

void write(const QString &path, qsizetype bytes)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(bytes, 'x'));
}

OwnershipTorrent torrent(const QString &hash,
                         const QString &name,
                         const QString &save,
                         const QList<OwnershipFile> &files)
{
    OwnershipTorrent t;
    t.hash = hash;
    t.name = name;
    t.savePath = save;
    t.contentPath = save + QLatin1Char('/') + name;
    t.files = files;
    t.filesKnown = true;
    for (const OwnershipFile &file : files)
        t.size += file.size;
    return t;
}

FileOwnership::LocalFor same()
{
    return [](const QString &path) { return path; };
}

/// Folders that say nothing until it goes, as those of a dead network mount.
class DeadFolders
{
public:
    explicit DeadFolders(const QStringList &folders)
    {
        FilePlaces::setBeforeFolder(
            [state = m_state, folders](const QString &folder) {
                if (state->passed || !folders.contains(folder))
                    return;
                ++state->asked;
                std::unique_lock<std::mutex> held(state->lock);
                state->wake.wait(held, [&] { return state->back; });
            },
            std::chrono::milliseconds(150));
    }
    ~DeadFolders()
    {
        comeBack();
        FilePlaces::setBeforeFolder({});
    }
    void comeBack()
    {
        const std::lock_guard<std::mutex> held(m_state->lock);
        m_state->back = true;
        m_state->wake.notify_all();
    }
    /// Whoever is in one stays there; the next ones get an answer.
    void answerTheNext() { m_state->passed = true; }
    int asked() const { return m_state->asked; }

private:
    struct State
    {
        std::mutex lock;
        std::condition_variable wake;
        bool back = false;
        std::atomic<int> asked{0};
        std::atomic<bool> passed{false};
    };
    std::shared_ptr<State> m_state = std::make_shared<State>();
};

/// A network share at `point`, among this machine's own mounts, until it goes.
class Share
{
public:
    explicit Share(const QString &point)
        : m_point(point)
    {
        mount(1000000);
    }
    ~Share() { FilePlaces::setMounts({}); }
    void mount(int id) { set({entry(id, QStringLiteral("nfs4"))}); }
    void unmount() { set({}); }
    /// The automount at `point`, `indirect` one of many names, with the share over it once `id`
    /// says so.
    void automount(bool indirect, int id = 0)
    {
        QList<omaseed::core::MountInfo::Entry> mounts{entry(999999, QStringLiteral("autofs"))};
        mounts.first().indirect = indirect;
        if (id > 0)
            mounts << entry(id, QStringLiteral("nfs4"));
        set(mounts);
    }

private:
    omaseed::core::MountInfo::Entry entry(int id, const QString &type) const
    {
        omaseed::core::MountInfo::Entry out;
        out.id = id;
        out.root = QStringLiteral("/");
        out.majMin = QStringLiteral("0:%1").arg(id);
        out.mountPoint = m_point;
        out.fsType = type;
        out.source = QStringLiteral("nas:/films");
        return out;
    }
    static void set(const QList<omaseed::core::MountInfo::Entry> &shares)
    {
        FilePlaces::setMounts([shares]() { return omaseed::core::MountInfo::read() + shares; });
    }
    QString m_point;
};

/// `one`, as omaseed keeps another saved server's.
OwnershipTorrent on(const QString &server, OwnershipTorrent one)
{
    one.hash = server + QLatin1Char('/') + one.hash;
    one.otherServer = server;
    one.files.clear();
    one.filesKnown = false;
    return one;
}

} // namespace

class TestDeleteKeeps : public QObject
{
    Q_OBJECT

private slots:
    void aFileNoTorrentHasIsKept();
    void anotherTorrentsFileIsNeverTouched();
    void anUnseenFolderIsUnchecked();
    void nothingElseIsTheEnginesDelete();
    void anUnreadableListIsLeftAlone();
    void aFileOfAnotherSizeStays();
    void aFileAlreadyGoneIsNoFailure();
    void aLinkInTheFolderStays();
    void aSourceCopyGoesWhenItsSizesHold();
    void aSourceFileOfAnotherSizeStays();
    void aSourceLinkStays();
    void aSourceFileNoTorrentHasIsKept();
    void anOutsideSharerKeepsTheSource();
    void aSharerInTheMoveStillCheckingDeletesNothing();
    void sourceFoldersGoUpToTheBoundNotPast();
    void anUnseenSourceDeletesNothing();
    void theSameFolderUnderAnotherNameDeletesNothing();
    void aPoolAndItsDriveAreOneFile();
    void aHardLinkedCopyGoes();
    void aCopyGoneFromTheTargetKeepsTheSource();
    void aSharerThroughAnotherPathKeepsItsFiles_data();
    void aSharerThroughAnotherPathKeepsItsFiles();
    void aSharerThroughAnotherPathKeepsTheSource_data();
    void aSharerThroughAnotherPathKeepsTheSource();
    void aTorrentThatStaysKeepsItsFilesFromTheRest();
    void aBigDeletePlacesEachFileOnce();
    void aSharerThroughEachOfTwoPoolsKeepsItsFile_data();
    void aSharerThroughEachOfTwoPoolsKeepsItsFile();
    void aHardLinkOfAnotherTorrentGoes();
    void aLooseFileAnotherTorrentUsesIsKept();
    void aThirdTorrentsFileStaysInAChain();
    void aTorrentAboutToUseTheFilesKeepsThem_data();
    void aTorrentAboutToUseTheFilesKeepsThem();
    void aFolderThatDoesntAnswerKeepsWhatItMayShare();
    void ownFolderThatDoesntAnswerIsLeftAlone();
    void aLinkToADeadDiskLeavesTheRest();
    void aFolderThatCantBeToldIsSaid();
    void linksIntoADeadShareCostOneWait();
    void aShareMountedAgainIsAsked();
    void allOfAnUnmountedShareIsUnknown();
    void anAutomountHoldsOnlyWhatWasAsked();
    void anAutomountOfOneShareIsThatShare_data();
    void anAutomountOfOneShareIsThatShare();
    void nothingUnansweredIsLooseOrFree();
};

// The film's folder holds a subtitle no torrent has: kept, named; the film, its part file and
// its sample folder go, the sample folder (emptied) too, the film's folder stays.
void TestDeleteKeeps::aFileNoTorrentHasIsKept()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Film/film.mkv"), 1000);
    write(save + QStringLiteral("/Film/Sample/sample.mkv.part"), 10);
    write(save + QStringLiteral("/Film/film.srt"), 112);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"),
                QStringLiteral("Film"),
                save,
                {{QStringLiteral("Film/film.mkv"), 1000, 1000},
                 {QStringLiteral("Film/Sample/sample.mkv"), 10, 0}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QCOMPARE(check.torrents.size(), 1);
    QCOMPARE(check.torrents.first().kept.size(), 1);
    QCOMPARE(check.torrents.first().kept.first().path, save + QStringLiteral("/Film/film.srt"));
    QVERIFY(!check.unchecked());
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("a")});
    QVERIFY(DeleteKeeps::keptText(check.kept())
                .startsWith(QStringLiteral("1 file not in any torrent (film.srt, ")));

    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(check.library, check.keeping(), same());
    QCOMPARE(deleted.files, 2);
    QCOMPARE(deleted.folders, 1);
    QVERIFY(deleted.failed.isEmpty());
    QVERIFY(!QFile::exists(save + QStringLiteral("/Film/film.mkv")));
    QVERIFY(!QFileInfo::exists(save + QStringLiteral("/Film/Sample")));
    QVERIFY(QFile::exists(save + QStringLiteral("/Film/film.srt")));
    QVERIFY(QFileInfo(save + QStringLiteral("/Film")).isDir());
}

// A cross-seed of one file of the pack, outside the delete: its file stays, and the pack goes
// to omaseed's own delete (the engine's would take the folder with it).
void TestDeleteKeeps::anotherTorrentsFileIsNeverTouched()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Pack/a.bin"), 100);
    write(save + QStringLiteral("/Pack/b.bin"), 100);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("pack"),
                                                  QStringLiteral("Pack"),
                                                  save,
                                                  {{QStringLiteral("Pack/a.bin"), 100, 100},
                                                   {QStringLiteral("Pack/b.bin"), 100, 100}}),
                                          torrent(QStringLiteral("cross"),
                                                  QStringLiteral("b.bin"),
                                                  save + QStringLiteral("/Pack"),
                                                  {{QStringLiteral("b.bin"), 100, 100}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("pack")}, {});
    QVERIFY(check.torrents.first().kept.isEmpty());
    QVERIFY(check.torrents.first().othersInRoots);
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("pack")});
    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(check.library, check.keeping(), same());
    QCOMPARE(deleted.files, 1);
    QVERIFY(!QFile::exists(save + QStringLiteral("/Pack/a.bin")));
    QVERIFY(QFile::exists(save + QStringLiteral("/Pack/b.bin")));
}

void TestDeleteKeeps::anUnseenFolderIsUnchecked()
{
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Film"),
                                                  QStringLiteral("/srv/unseen"),
                                                  {{QStringLiteral("Film/film.mkv"), 1, 1}})};
    const FileOwnership ownership(library, [](const QString &) { return QString(); });
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QVERIFY(check.unchecked());
    QVERIFY(check.keeping().isEmpty());
}

void TestDeleteKeeps::nothingElseIsTheEnginesDelete()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Film/film.mkv"), 10);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Film"),
                                                  save,
                                                  {{QStringLiteral("Film/film.mkv"), 10, 10}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QVERIFY(!check.unchecked());
    QVERIFY(check.keeping().isEmpty());
    // In the incomplete folder: not checked, the engine's.
    const DeleteKeeps elsewhere =
        DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {QStringLiteral("a")});
    QVERIFY(elsewhere.unchecked());
    QVERIFY(elsewhere.keeping().isEmpty());
}

// #346: a cross-seed lives in the pack's folder, and the pack's own list couldn't be read: the
// engine mustn't take the folder, and omaseed can't tell its files, so it isn't removed at all.
void TestDeleteKeeps::anUnreadableListIsLeftAlone()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Pack/a.bin"), 100);
    write(save + QStringLiteral("/Pack/b.bin"), 100);
    OwnershipTorrent pack = torrent(QStringLiteral("pack"), QStringLiteral("Pack"), save, {});
    pack.filesKnown = false;
    const QList<OwnershipTorrent> library{pack,
                                          torrent(QStringLiteral("cross"),
                                                  QStringLiteral("b.bin"),
                                                  save + QStringLiteral("/Pack"),
                                                  {{QStringLiteral("b.bin"), 100, 100}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("pack")}, {});
    QVERIFY(check.torrents.first().othersInRoots);
    QVERIFY(check.keeping().isEmpty());
    QCOMPARE(check.left(), QStringList{QStringLiteral("pack")});
    QCOMPARE(DeleteKeeps::unreadableReason(),
             QStringLiteral("couldn't read its file list: nothing done"));
    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(check.library, {QStringLiteral("pack")}, same());
    QCOMPARE(deleted.files, 0);
    QVERIFY(QFile::exists(save + QStringLiteral("/Pack/a.bin")));
    QVERIFY(QFile::exists(save + QStringLiteral("/Pack/b.bin")));
}

// #346: a file whose size isn't the one in the torrent's list isn't the torrent's (a wrong
// guess at this machine's path): it stays, said in failed.
void TestDeleteKeeps::aFileOfAnotherSizeStays()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Film/film.mkv"), 999);
    write(save + QStringLiteral("/Film/extra.mkv"), 50);
    write(save + QStringLiteral("/Film/film.srt"), 112);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Film"),
                                                  save,
                                                  {{QStringLiteral("Film/film.mkv"), 1000, 1000},
                                                   {QStringLiteral("Film/extra.mkv"), 50, 20}})};
    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(library, {QStringLiteral("a")}, same());
    QCOMPARE(deleted.files, 1); // extra.mkv: its size is the list's, partial or not
    QCOMPARE(deleted.failed.size(), 1);
    QCOMPARE(deleted.failed.first().first, save + QStringLiteral("/Film/film.mkv"));
    QCOMPARE(deleted.failed.first().second,
             QStringLiteral("not deleted: its size isn't the torrent's"));
    QVERIFY(QFile::exists(save + QStringLiteral("/Film/film.mkv")));
    QVERIFY(!QFile::exists(save + QStringLiteral("/Film/extra.mkv")));
}

// #346: a file of the list already gone from the disk is no failure.
void TestDeleteKeeps::aFileAlreadyGoneIsNoFailure()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Pack/a.bin"), 10);
    const QList<OwnershipTorrent> library{torrent(
        QStringLiteral("a"),
        QStringLiteral("Pack"),
        save,
        {{QStringLiteral("Pack/a.bin"), 10, 10}, {QStringLiteral("Pack/gone.bin"), 10, 10}})};
    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(library, {QStringLiteral("a")}, same());
    QCOMPARE(deleted.files, 1);
    QVERIFY(deleted.failed.isEmpty());
}

// #346: a link in the folder, even at one of the torrent's paths, is kept from the engine and
// never unlinked; what it points at is untouched.
void TestDeleteKeeps::aLinkInTheFolderStays()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Pack/a.bin"), 10);
    write(save + QStringLiteral("/far/b.bin"), 20);
    QVERIFY(QFile::link(save + QStringLiteral("/far/b.bin"), save + QStringLiteral("/Pack/b.bin")));
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"),
                QStringLiteral("Pack"),
                save,
                {{QStringLiteral("Pack/a.bin"), 10, 10}, {QStringLiteral("Pack/b.bin"), 20, 20}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QCOMPARE(check.kept().size(), 1);
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("a")});
    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(check.library, check.keeping(), same());
    QCOMPARE(deleted.files, 1);
    QVERIFY(deleted.failed.isEmpty());
    QVERIFY(!QFile::exists(save + QStringLiteral("/Pack/a.bin")));
    QVERIFY(QFileInfo(save + QStringLiteral("/Pack/b.bin")).isSymLink());
    QVERIFY(QFile::exists(save + QStringLiteral("/far/b.bin")));
}

// DECISIONS C61 FT3: the torrent now at the destination, its source copy at its noted sizes.
namespace {

const QString kDest = QStringLiteral("/far/away");

QList<OwnershipFile> pack()
{
    return {{QStringLiteral("Pack/a.bin"), 10, 10},
            {QStringLiteral("Pack/sub/b.bin"), 20, 20},
            {QStringLiteral("Pack/gone.bin"), 5, 5}};
}

/// The checked copy, in a folder of its own beside the test's (removed with it).
QString target(const QTemporaryDir &dir)
{
    const QString to = dir.path() + QStringLiteral("/.copy");
    write(to + QStringLiteral("/Pack/a.bin"), 10);
    write(to + QStringLiteral("/Pack/sub/b.bin"), 20);
    return to;
}

} // namespace

// FT3: every listed file at its noted size goes, one already gone is counted gone (not
// failed), the folders it leaves empty go, the source save path stays when its bound is it.
void TestDeleteKeeps::aSourceCopyGoesWhenItsSizesHold()
{
    QTemporaryDir dir;
    const QString source = dir.path();
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    write(source + QStringLiteral("/Pack/sub/b.bin"), 20);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {source});
    QVERIFY(deleted.refused.isEmpty());
    QCOMPARE(deleted.files, 2);
    QCOMPARE(deleted.bytes, 30);
    QCOMPARE(deleted.gone, 1);
    QVERIFY(deleted.stayed.isEmpty());
    QVERIFY(deleted.kept.isEmpty());
    QVERIFY(deleted.sharedWith.isEmpty());
    QCOMPARE(deleted.folders, 2);
    QVERIFY(!QFileInfo::exists(source + QStringLiteral("/Pack")));
    QVERIFY(QFileInfo::exists(source));
}

// FT3: a file whose size changed since the move was checked isn't the copy that was checked:
// it stays, said, and so does its folder.
void TestDeleteKeeps::aSourceFileOfAnotherSizeStays()
{
    QTemporaryDir dir;
    const QString source = dir.path();
    write(source + QStringLiteral("/Pack/a.bin"), 11);
    write(source + QStringLiteral("/Pack/sub/b.bin"), 20);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {source});
    QCOMPARE(deleted.files, 1);
    QCOMPARE(deleted.bytes, 20);
    QCOMPARE(deleted.stayed.size(), 1);
    QCOMPARE(deleted.stayed.first().first, source + QStringLiteral("/Pack/a.bin"));
    QCOMPARE(deleted.stayed.first().second,
             QStringLiteral("not deleted: its size changed since the move was checked"));
    QVERIFY(deleted.kept.isEmpty()); // the torrent's own file, said in stayed, not as kept
    QVERIFY(QFile::exists(source + QStringLiteral("/Pack/a.bin")));
    QVERIFY(!QFileInfo::exists(source + QStringLiteral("/Pack/sub")));
}

// FT3: a link at one of its paths is never unlinked, nor what it points at.
void TestDeleteKeeps::aSourceLinkStays()
{
    QTemporaryDir dir;
    const QString source = dir.path() + QStringLiteral("/src");
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    write(dir.path() + QStringLiteral("/elsewhere/b.bin"), 20);
    QVERIFY(QDir().mkpath(source + QStringLiteral("/Pack/sub")));
    QVERIFY(QFile::link(dir.path() + QStringLiteral("/elsewhere/b.bin"),
                        source + QStringLiteral("/Pack/sub/b.bin")));
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {dir.path()});
    QCOMPARE(deleted.files, 1);
    QCOMPARE(deleted.stayed.size(), 1);
    QCOMPARE(deleted.stayed.first().second, QStringLiteral("not deleted: a link"));
    QVERIFY(deleted.kept.isEmpty()); // the link is said in stayed, not as kept
    QVERIFY(QFileInfo(source + QStringLiteral("/Pack/sub/b.bin")).isSymLink());
    QVERIFY(QFile::exists(dir.path() + QStringLiteral("/elsewhere/b.bin")));
}

// RF2: a file no torrent has under its folder stays and is named; its folder stays with it.
void TestDeleteKeeps::aSourceFileNoTorrentHasIsKept()
{
    QTemporaryDir dir;
    const QString source = dir.path();
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    write(source + QStringLiteral("/Pack/sub/b.bin"), 20);
    write(source + QStringLiteral("/Pack/notes.txt"), 7);
    write(source + QStringLiteral("/Other/x.bin"), 3); // not under its roots: never looked at
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {source});
    QCOMPARE(deleted.files, 2);
    QCOMPARE(deleted.kept.size(), 1);
    QCOMPARE(deleted.kept.first().path, source + QStringLiteral("/Pack/notes.txt"));
    QVERIFY(DeleteKeeps::keptText(deleted.kept)
                .startsWith(QStringLiteral("1 file not in any torrent (notes.txt, ")));
    QVERIFY(QFile::exists(source + QStringLiteral("/Pack/notes.txt")));
    QVERIFY(QFile::exists(source + QStringLiteral("/Other/x.bin")));
    QVERIFY(!QFileInfo::exists(source + QStringLiteral("/Pack/sub")));
}

// FT6: a torrent outside the move still at the source owns one of its paths: that file stays
// and the sharer is named; the rest goes.
void TestDeleteKeeps::anOutsideSharerKeepsTheSource()
{
    QTemporaryDir dir;
    const QString source = dir.path();
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    write(source + QStringLiteral("/Pack/sub/b.bin"), 20);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack()),
        torrent(QStringLiteral("b"),
                QStringLiteral("Pack (repack)"),
                source,
                {{QStringLiteral("Pack/a.bin"), 10, 10}})};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {source});
    QCOMPARE(deleted.files, 1);
    QCOMPARE(deleted.sharedWith, QStringList{QStringLiteral("Pack (repack)")});
    QVERIFY(deleted.stayed.isEmpty());
    QVERIFY(deleted.kept.isEmpty());
    QVERIFY(QFile::exists(source + QStringLiteral("/Pack/a.bin")));
    QVERIFY(!QFile::exists(source + QStringLiteral("/Pack/sub/b.bin")));
}

// FT6: a sharer in the same move still checking: the source goes only once all have passed.
void TestDeleteKeeps::aSharerInTheMoveStillCheckingDeletesNothing()
{
    QTemporaryDir dir;
    const QString source = dir.path();
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    write(source + QStringLiteral("/Pack/sub/b.bin"), 20);
    // Both point at the destination already; b's recheck hasn't passed.
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack()),
        torrent(QStringLiteral("b"),
                QStringLiteral("Pack (repack)"),
                kDest,
                {{QStringLiteral("Pack/a.bin"), 10, 10}})};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(QStringLiteral("a"),
                                                                         source,
                                                                         target(dir),
                                                                         pack(),
                                                                         library,
                                                                         same(),
                                                                         {QStringLiteral("b")},
                                                                         {source});
    QCOMPARE(deleted.refused,
             QStringLiteral("waiting for Pack (repack) to check: nothing deleted yet"));
    QCOMPARE(deleted.files, 0);
    QCOMPARE(deleted.folders, 0);
    QVERIFY(QFile::exists(source + QStringLiteral("/Pack/a.bin")));
    QVERIFY(QFile::exists(source + QStringLiteral("/Pack/sub/b.bin")));
}

// RF6: the folders left empty go up to the deepest bound above them, never the bound itself
// nor past it, never one of `keep`.
void TestDeleteKeeps::sourceFoldersGoUpToTheBoundNotPast()
{
    QTemporaryDir dir;
    const QString bound = dir.path() + QStringLiteral("/home");
    const QString source = bound + QStringLiteral("/library/Torrents");
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    write(source + QStringLiteral("/Pack/sub/b.bin"), 20);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {dir.path(), bound});
    QCOMPARE(deleted.folders, 4); // sub, Pack, Torrents, library
    QVERIFY(!QFileInfo::exists(bound + QStringLiteral("/library")));
    QVERIFY(QFileInfo::exists(bound));

    // With a folder to keep (a default save path), the sweep stops below it.
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, target(dir), pack(), library, same(), {}, {bound}, {source});
    QCOMPARE(deleted.files, 1);
    QCOMPARE(deleted.folders, 1); // Pack
    QVERIFY(QFileInfo::exists(source));
}

// FT3 at this machine's paths: a source this machine can't see deletes nothing.
void TestDeleteKeeps::anUnseenSourceDeletesNothing()
{
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    const DeleteKeeps::SourceDeleted deleted =
        DeleteKeeps::deleteSource(QStringLiteral("a"),
                                  QStringLiteral("/server/only"),
                                  kDest,
                                  pack(),
                                  library,
                                  [](const QString &) { return QString(); },
                                  {},
                                  {QStringLiteral("/server")});
    QCOMPARE(deleted.refused, DeleteKeeps::unseenSourceReason());
    QCOMPARE(deleted.files, 0);
}

// The "copy" at the destination is the source itself, the folder reached by another name: the
// one file stays, said (#373).
void TestDeleteKeeps::theSameFolderUnderAnotherNameDeletesNothing()
{
    QTemporaryDir dir;
    const QString real = dir.path() + QStringLiteral("/real");
    const QString alias = dir.path() + QStringLiteral("/alias");
    write(real + QStringLiteral("/Pack/a.bin"), 10);
    write(real + QStringLiteral("/Pack/sub/b.bin"), 20);
    QVERIFY(QFile::link(real, alias));
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), real, pack())};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), alias, real, pack(), library, same(), {}, {dir.path()});
    QCOMPARE(deleted.files, 0);
    QCOMPARE(deleted.bytes, 0);
    QCOMPARE(deleted.oneFile, 2);
    QCOMPARE(deleted.stayed.size(), 2);
    QVERIFY(QFile::exists(real + QStringLiteral("/Pack/a.bin")));
    QVERIFY(QFile::exists(real + QStringLiteral("/Pack/sub/b.bin")));
}

// A pool and the drive under it give one file two devices: neither path's file is a copy (#373).
void TestDeleteKeeps::aPoolAndItsDriveAreOneFile()
{
    const QString root = qEnvironmentVariable("OMASEED_TEST_POOL_FS");
    if (root.isEmpty())
        QSKIP("needs OMASEED_TEST_POOL_FS (ctest's tst_deletekeeps_pool sets one up)");
    const QString drive = root + QStringLiteral("/drive");
    const QString pool = root + QStringLiteral("/pool");
    const qint64 size = QFileInfo(drive + QStringLiteral("/a.bin")).size();
    const QList<OwnershipFile> files{{QStringLiteral("a.bin"), size, size}};
    for (const auto &[from, to] : {std::pair(drive, pool), std::pair(pool, drive)}) {
        const QList<OwnershipTorrent> library{
            torrent(QStringLiteral("a"), QStringLiteral("a.bin"), to, files)};
        const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
            QStringLiteral("a"), from, to, files, library, same(), {}, {root});
        QCOMPARE(deleted.files, 0);
        QCOMPARE(deleted.oneFile, 1);
        // Listed, not stat'd: a pool may go on answering for a file that has gone.
        QCOMPARE(QDir(drive).entryList(QDir::Files | QDir::Hidden),
                 QStringList{QStringLiteral("a.bin")});
    }
}

// Two hard links are two names that can go one at a time: the source's goes, the data stays.
void TestDeleteKeeps::aHardLinkedCopyGoes()
{
    QTemporaryDir dir;
    const QString source = dir.path() + QStringLiteral("/src");
    const QString to = dir.path() + QStringLiteral("/dst");
    write(source + QStringLiteral("/a.bin"), 10);
    QVERIFY(QDir().mkpath(to));
    QCOMPARE(::link(QFile::encodeName(source + QStringLiteral("/a.bin")).constData(),
                    QFile::encodeName(to + QStringLiteral("/a.bin")).constData()),
             0);
    const QList<OwnershipFile> files{{QStringLiteral("a.bin"), 10, 10}};
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("a.bin"), to, files)};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, to, files, library, same(), {}, {dir.path()});
    QCOMPARE(deleted.files, 1);
    QCOMPARE(deleted.oneFile, 0);
    QVERIFY(!QFile::exists(source + QStringLiteral("/a.bin")));
    QCOMPARE(QFileInfo(to + QStringLiteral("/a.bin")).size(), 10);
}

// The copy went between its recheck and the delete: the source is the only one left, and stays.
void TestDeleteKeeps::aCopyGoneFromTheTargetKeepsTheSource()
{
    QTemporaryDir dir;
    const QString source = dir.path() + QStringLiteral("/src");
    write(source + QStringLiteral("/Pack/a.bin"), 10);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), kDest, pack())};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), source, kDest, pack(), library, same(), {}, {dir.path()});
    QCOMPARE(deleted.files, 0);
    QCOMPARE(deleted.stayed.size(), 1);
    QVERIFY(QFile::exists(source + QStringLiteral("/Pack/a.bin")));
}

namespace {

/// Two folders holding the same files under two names, by the kind of alias; false: skip.
struct Alias
{
    QString one;
    QString two;
};

void aliasRows()
{
    QTest::addColumn<QString>("kind");
    for (const char *kind : {"symlink", "bind", "pool", "drive"})
        QTest::newRow(kind) << QString::fromLatin1(kind);
}

/// "" folders when this kind needs run-pool-fs.sh's namespace and it isn't there.
Alias aliasOf(const QString &kind, const QTemporaryDir &dir)
{
    if (kind == QLatin1String("symlink")) {
        QDir().mkpath(dir.path() + QStringLiteral("/data"));
        QFile::link(dir.path() + QStringLiteral("/data"), dir.path() + QStringLiteral("/alias"));
        return {dir.path() + QStringLiteral("/data"), dir.path() + QStringLiteral("/alias")};
    }
    const QString root = qEnvironmentVariable("OMASEED_TEST_POOL_FS");
    if (root.isEmpty())
        return {};
    if (kind == QLatin1String("bind"))
        return {root + QStringLiteral("/drive"), root + QStringLiteral("/bound")};
    if (kind == QLatin1String("pool"))
        return {root + QStringLiteral("/drive"), root + QStringLiteral("/pool")};
    return {root + QStringLiteral("/pool"), root + QStringLiteral("/drive")};
}

} // namespace

// #397: two torrents on the same files, each saved by its own path to them. Deleting one leaves
// the other's file, and takes the file only it has.
void TestDeleteKeeps::aSharerThroughAnotherPathKeepsItsFiles_data()
{
    aliasRows();
}

void TestDeleteKeeps::aSharerThroughAnotherPathKeepsItsFiles()
{
    QFETCH(QString, kind);
    QTemporaryDir dir;
    const Alias at = aliasOf(kind, dir);
    if (at.one.isEmpty())
        QSKIP("needs OMASEED_TEST_POOL_FS (ctest's tst_deletekeeps_pool sets one up)");
    const QString name =
        QStringLiteral("/films-") + kind; // one folder a row: an overlay caches names
    const QString films = at.one + name;
    write(films + QStringLiteral("/Pack/a.bin"), 100);
    write(films + QStringLiteral("/Pack/b.bin"), 100);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Pack"),
                                                  films,
                                                  {{QStringLiteral("Pack/a.bin"), 100, 100},
                                                   {QStringLiteral("Pack/b.bin"), 100, 100}}),
                                          torrent(QStringLiteral("b"),
                                                  QStringLiteral("Pack"),
                                                  at.two + name,
                                                  {{QStringLiteral("Pack/a.bin"), 100, 100}})};
    // The checks before it: the window's question, the delete's own, and the loose files' walk.
    const QStringList one{QStringLiteral("a")};
    const FilePlaces places = FileOwnership(library, same()).readPlacesFor(one);
    const auto placeOf = [&places](const QString &path) { return places.key(path); };
    QList<SharedDataRow> rows;
    for (const OwnershipTorrent &t : library)
        rows << SharedDataRow{t.hash, t.savePath, t.contentPath, t.size};
    QCOMPARE(SharedData::find(one, rows, {}, placeOf).outside, QStringList{QStringLiteral("b")});
    const FileOwnership ownership(library, same(), places);
    QCOMPARE(DeleteKeeps::check(ownership, library, one, {}).keeping(), one);
    const LooseFiles::Result loose = LooseFiles::scan(films,
                                                      {library.last().contentPath},
                                                      QDateTime::currentDateTime().addDays(1),
                                                      std::chrono::minutes(15),
                                                      {},
                                                      places);
    QCOMPARE(loose.files.size(), 0);

    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(library, {QStringLiteral("a")}, same());
    QVERIFY2(QFile::exists(films + QStringLiteral("/Pack/a.bin")), "the other torrent's file went");
    QCOMPARE(deleted.files, 1);
    QVERIFY(!QFile::exists(films + QStringLiteral("/Pack/b.bin")));
    QDir(films).removeRecursively();
}

// #397, C61 FT6: a move's source copy another torrent uses through another path stays, named.
void TestDeleteKeeps::aSharerThroughAnotherPathKeepsTheSource_data()
{
    aliasRows();
}

void TestDeleteKeeps::aSharerThroughAnotherPathKeepsTheSource()
{
    QFETCH(QString, kind);
    QTemporaryDir dir;
    const Alias at = aliasOf(kind, dir);
    if (at.one.isEmpty())
        QSKIP("needs OMASEED_TEST_POOL_FS (ctest's tst_deletekeeps_pool sets one up)");
    const QString name =
        QStringLiteral("/moved-") + kind; // one folder a row: an overlay caches names
    const QString films = at.one + name;
    const QString to = dir.path() + QStringLiteral("/dst");
    write(films + QStringLiteral("/a.bin"), 100);
    write(to + QStringLiteral("/a.bin"), 100);
    const QList<OwnershipFile> files{{QStringLiteral("a.bin"), 100, 100}};
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("a.bin"), to, files),
        torrent(QStringLiteral("b"), QStringLiteral("a.bin"), at.two + name, files)};
    const DeleteKeeps::SourceDeleted deleted = DeleteKeeps::deleteSource(
        QStringLiteral("a"), films, to, files, library, same(), {}, {at.one});
    QVERIFY2(QFile::exists(films + QStringLiteral("/a.bin")), "the other torrent's file went");
    QCOMPARE(deleted.files, 0);
    QCOMPARE(deleted.sharedWith, QStringList{QStringLiteral("a.bin")});
    QDir(films).removeRecursively();
}

// #376: a torrent of the delete that is left alone is still there, so one of the same delete that
// shares its files can't take them either, nor one that shares with that one.
void TestDeleteKeeps::aTorrentThatStaysKeepsItsFilesFromTheRest()
{
    const QString save = QStringLiteral("/srv/films"); // not seen from here
    const auto one = [&save](const char *hash, const QStringList &names) {
        QList<OwnershipFile> files;
        for (const QString &name : names)
            files.append({name, 100, 100});
        OwnershipTorrent t =
            torrent(QString::fromLatin1(hash), QStringLiteral("Loose"), save, files);
        t.contentPath = save;
        return t;
    };
    const QString x = QStringLiteral("x.bin");
    const QString y = QStringLiteral("y.bin");
    const QString z = QStringLiteral("z.bin");
    const QList<OwnershipTorrent> library{one("outside", {x}),
                                          one("last", {z}),
                                          one("next", {y, z}),
                                          one("first", {x, y}),
                                          one("alone", {QStringLiteral("own.bin")})};
    const FileOwnership ownership(library, {});
    const DeleteKeeps check = DeleteKeeps::check(ownership,
                                                 library,
                                                 {QStringLiteral("last"),
                                                  QStringLiteral("next"),
                                                  QStringLiteral("first"),
                                                  QStringLiteral("alone")},
                                                 {});
    QCOMPARE(
        check.left(),
        QStringList({QStringLiteral("last"), QStringLiteral("next"), QStringLiteral("first")}));
}

// #397: where a file is costs a few lookups, so each is worked out a few times at most, not once
// for each torrent of the delete (37 million times for 1,000 of 3,500, half a minute).
void TestDeleteKeeps::aBigDeletePlacesEachFileOnce()
{
    const int torrents = 200;
    const int perTorrent = 5;
    QTemporaryDir dir;
    QList<OwnershipTorrent> library;
    QStringList hashes;
    for (int i = 0; i < torrents; ++i) {
        const QString name = QStringLiteral("Pack %1").arg(i);
        QList<OwnershipFile> files;
        for (int f = 0; f < perTorrent; ++f)
            files.append({QStringLiteral("%1/%2.bin").arg(name).arg(f), 100, 100});
        library << torrent(
            QString::number(i), name, dir.path() + QStringLiteral("/%1").arg(i % 20), files);
        if (i * 7 < torrents * 2)
            hashes << library.constLast().hash;
    }
    qint64 asked = 0;
    const FileOwnership ownership(
        library,
        [&asked](const QString &path) {
            ++asked;
            return path;
        },
        FileOwnership(library, same()).readPlacesFor(hashes));
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, hashes, {});
    QVERIFY(check.keeping().isEmpty() && check.left().isEmpty());
    QVERIFY2(asked <= 5 * torrents * perTorrent, qPrintable(QString::number(asked)));
}

void TestDeleteKeeps::aSharerThroughEachOfTwoPoolsKeepsItsFile_data()
{
    // Under OMASEED_TEST_POOL_FS: the deleted torrent's save folder, and the two others'.
    QTest::addColumn<QStringList>("saves");
    const auto row = [](const char *name, const QStringList &saves) {
        QTest::newRow(name) << saves;
    };
    row("a drive in two pools",
        {QStringLiteral("drive/two"), QStringLiteral("pool/two"), QStringLiteral("other/two")});
    row("a pool, its drive and another pool",
        {QStringLiteral("other/by"), QStringLiteral("drive/by"), QStringLiteral("pool/by")});
    // The drive goes by the one pool, and its folder by the other, whichever is seen first.
    row("a pool of a folder of it",
        {QStringLiteral("drive/inner/in"),
         QStringLiteral("pool/inner/in"),
         QStringLiteral("inner/in")});
    row("a pool of the save folder itself",
        {QStringLiteral("drive/inner"), QStringLiteral("pool/inner"), QStringLiteral("inner")});
}

// #397: a drive in two pools, and a torrent through each: both keep what they use.
void TestDeleteKeeps::aSharerThroughEachOfTwoPoolsKeepsItsFile()
{
    QFETCH(QStringList, saves);
    const QString root = qEnvironmentVariable("OMASEED_TEST_POOL_FS");
    if (root.isEmpty())
        QSKIP("needs OMASEED_TEST_POOL_FS (ctest's tst_deletekeeps_pool sets one up)");
    for (QString &save : saves)
        save.prepend(root + QLatin1Char('/'));
    // Written on the drive itself: a second pool is read only.
    QString drive = saves.constFirst();
    drive.replace(root + QStringLiteral("/other"), root + QStringLiteral("/drive"));
    const QStringList names{QStringLiteral("Pack/one.bin"),
                            QStringLiteral("Pack/two.bin"),
                            QStringLiteral("Pack/own.bin")};
    QList<OwnershipFile> files;
    for (const QString &name : names) {
        write(drive + QLatin1Char('/') + name, 100);
        files.append({name, 100, 100});
    }
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Pack"), saves.at(0), files),
        torrent(QStringLiteral("b"), QStringLiteral("Pack"), saves.at(1), {files.at(0)}),
        torrent(QStringLiteral("c"), QStringLiteral("Pack"), saves.at(2), {files.at(1)})};
    const FilePlaces places = FileOwnership(library, same()).readPlacesFor({QStringLiteral("a")});
    const FileOwnership ownership(library, same(), places);
    QCOMPARE(DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {}).keeping(),
             QStringList{QStringLiteral("a")});
    DeleteKeeps::deleteOwn(library, {QStringLiteral("a")}, same());
    QVERIFY(QFile::exists(drive + QStringLiteral("/Pack/one.bin")));
    QVERIFY(QFile::exists(drive + QStringLiteral("/Pack/two.bin")));
    for (const QString &save : std::as_const(saves))
        QCOMPARE(places.key(save + QStringLiteral("/Pack/one.bin")),
                 places.key(saves.constFirst() + QStringLiteral("/Pack/one.bin")));
    QDir(drive + QStringLiteral("/Pack")).removeRecursively();
}

// Two hard links in two folders are two files to a delete: one torrent's goes, the other's stays.
void TestDeleteKeeps::aHardLinkOfAnotherTorrentGoes()
{
    QTemporaryDir dir;
    const QString one = dir.path() + QStringLiteral("/one");
    const QString two = dir.path() + QStringLiteral("/two");
    write(one + QStringLiteral("/a.bin"), 100);
    QVERIFY(QDir().mkpath(two));
    QCOMPARE(::link(QFile::encodeName(one + QStringLiteral("/a.bin")).constData(),
                    QFile::encodeName(two + QStringLiteral("/a.bin")).constData()),
             0);
    const QList<OwnershipFile> files{{QStringLiteral("a.bin"), 100, 100}};
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("a.bin"), one, files),
        torrent(QStringLiteral("b"), QStringLiteral("a.bin"), two, files)};
    QCOMPARE(DeleteKeeps::deleteOwn(library, {QStringLiteral("a")}, same()).files, 1);
    QVERIFY(!QFile::exists(one + QStringLiteral("/a.bin")));
    QVERIFY(QFile::exists(two + QStringLiteral("/a.bin")));
}

// #376: files straight in the save path are under no root; one another torrent uses keeps the
// torrent from the engine's delete all the same, and so does a neighbour whose list is unknown.
void TestDeleteKeeps::aLooseFileAnotherTorrentUsesIsKept()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/a.bin"), 100);
    write(save + QStringLiteral("/b.bin"), 100);
    OwnershipTorrent loose =
        torrent(QStringLiteral("loose"),
                QStringLiteral("Loose"),
                save,
                {{QStringLiteral("a.bin"), 100, 100}, {QStringLiteral("b.bin"), 100, 100}});
    loose.contentPath = save;
    const QList<OwnershipTorrent> library{loose,
                                          torrent(QStringLiteral("cross"),
                                                  QStringLiteral("a.bin"),
                                                  save,
                                                  {{QStringLiteral("a.bin"), 100, 100}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("loose")}, {});
    QVERIFY(check.left().isEmpty());
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("loose")});
    QCOMPARE(DeleteKeeps::deleteOwn(library, check.keeping(), same()).files, 1);
    QVERIFY(QFile::exists(save + QStringLiteral("/a.bin")));

    // Its list unread: it may use either, so nothing is done, and the reason says so.
    QList<OwnershipTorrent> unread = library;
    unread[1].filesKnown = false;
    unread[1].files.clear();
    unread[1].contentPath = save;
    const FileOwnership unsure(unread, same());
    QCOMPARE(unsure.missingFilesForDelete({QStringLiteral("loose")}),
             QStringList{QStringLiteral("cross")});
    const DeleteKeeps doubt = DeleteKeeps::check(unsure, unread, {QStringLiteral("loose")}, {});
    QCOMPARE(doubt.left(), QStringList{QStringLiteral("loose")});
    QCOMPARE(doubt.torrents.first().leftReason(), DeleteKeeps::doubtReason());

    // Where omaseed can't see the disks it can't keep one file and delete the other.
    const FileOwnership unseen(library, [](const QString &) { return QString(); });
    const DeleteKeeps blind = DeleteKeeps::check(unseen, library, {QStringLiteral("loose")}, {});
    QCOMPARE(blind.left(), QStringList{QStringLiteral("loose")});
    QCOMPARE(blind.torrents.first().leftReason(), DeleteKeeps::sharedReason());
}

// #389: single A shares A.mkv with the loose pack C, which shares D.mkv with single D. "Delete the
// files and that torrent too" takes A and C; D was never named, so D.mkv stays.
void TestDeleteKeeps::aThirdTorrentsFileStaysInAChain()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    const OwnershipFile a{QStringLiteral("A.mkv"), 100, 100};
    const OwnershipFile d{QStringLiteral("D.mkv"), 100, 100};
    write(save + QStringLiteral("/A.mkv"), 100);
    write(save + QStringLiteral("/D.mkv"), 100);
    OwnershipTorrent pack =
        torrent(QStringLiteral("c"), QStringLiteral("Loose pack"), save, {a, d});
    pack.contentPath = save;
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("A.mkv"), save, {a}),
        pack,
        torrent(QStringLiteral("d"), QStringLiteral("D.mkv"), save, {d})};
    const QStringList both{QStringLiteral("a"), QStringLiteral("c")};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, both, {});
    QVERIFY(check.left().isEmpty());
    // The pack isn't the engine's to delete; A.mkv alone is.
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("c")});
    DeleteKeeps::deleteOwn(library, check.keeping(), same());
    QVERIFY2(QFile::exists(save + QStringLiteral("/D.mkv")), "the third torrent's file went");

    // Where omaseed can't see the disks, the pack is left alone and said, and so is A: its file is
    // the pack's too.
    const FileOwnership unseen(library, [](const QString &) { return QString(); });
    const DeleteKeeps blind = DeleteKeeps::check(unseen, library, both, {});
    QCOMPARE(blind.left(), both);
    QCOMPARE(blind.torrents.last().leftReason(), DeleteKeeps::sharedReason());
}

// #402: the second of a pair still says /from, and is about to be pointed at the files the first
// took to /to. A delete of the first keeps them, and so does a move that deletes its source there;
// with its list unread, it is left alone.
void TestDeleteKeeps::aTorrentAboutToUseTheFilesKeepsThem_data()
{
    QTest::addColumn<bool>("known");
    QTest::newRow("its list read") << true;
    QTest::newRow("its list unread") << false;
}

void TestDeleteKeeps::aTorrentAboutToUseTheFilesKeepsThem()
{
    QFETCH(const bool, known);
    QTemporaryDir dir;
    const QString to = dir.filePath(QStringLiteral("to"));
    const QString from = dir.filePath(QStringLiteral("from"));
    const QString far = dir.filePath(QStringLiteral("far"));
    const QString song = QStringLiteral("Album/1.flac");
    write(to + QLatin1Char('/') + song, 100);
    write(far + QLatin1Char('/') + song, 100);
    const QList<OwnershipFile> files{{song, 100, 100}};
    OwnershipTorrent second = torrent(
        QStringLiteral("b"), QStringLiteral("Album"), from, known ? files : QList<OwnershipFile>());
    second.filesKnown = known;
    second.alsoAt = {to};
    QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"), QStringLiteral("Album"), to, files), second};
    const FileOwnership ownership(library, same());
    const QStringList first{QStringLiteral("a")};
    QCOMPARE(ownership.sharesWith(first.constFirst()), QStringList{QStringLiteral("b")});
    QCOMPARE(ownership.missingFilesForDelete(first),
             known ? QStringList() : QStringList{QStringLiteral("b")});
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, first, {});
    QVERIFY(check.left().isEmpty());
    QCOMPARE(check.keeping(), first); // never the engine's delete
    DeleteKeeps::deleteOwn(library, first, same());
    QVERIFY(QFile::exists(to + QLatin1Char('/') + song));

    // The first used a copy in /far and its source, in /to, would go.
    library[0].savePath = far;
    library[0].contentPath = far + QStringLiteral("/Album");
    const DeleteKeeps::SourceDeleted source =
        DeleteKeeps::deleteSource(first.constFirst(), to, far, files, library, same(), {}, {}, {});
    QCOMPARE(source.files, 0);
    QCOMPARE(source.sharedWith, QStringList{QStringLiteral("Album")});
    QVERIFY(QFile::exists(to + QLatin1Char('/') + song));
}

// C95 DM1: another saved server's folder is on a network mount that is gone, where every look waits
// for ever. What its torrents could share by their names stays, and is said; the rest is deleted.
void TestDeleteKeeps::aFolderThatDoesntAnswerKeepsWhatItMayShare()
{
    QTemporaryDir dir;
    const QString save = dir.filePath(QStringLiteral("films"));
    const QString dead = dir.filePath(QStringLiteral("nas"));
    const QString film = save + QStringLiteral("/Film/film.mkv");
    write(film, 100);
    write(save + QStringLiteral("/Other/other.mkv"), 100);
    write(dead + QStringLiteral("/readme"), 1);
    const QString a = QStringLiteral("a");
    const QString b = QStringLiteral("b");
    const QList<OwnershipFile> files{{QStringLiteral("Film/film.mkv"), 100, 100}};
    const QList<OwnershipTorrent> library{
        torrent(a, QStringLiteral("Film"), save, files),
        torrent(b, QStringLiteral("Other"), save, {{QStringLiteral("Other/other.mkv"), 100, 100}}),
        on(QStringLiteral("attic"), torrent(a, QStringLiteral("Film"), dead, {})),
        on(QStringLiteral("attic"), torrent(b, QStringLiteral("Song"), dead, {}))};
    DeadFolders folders({dead});
    QElapsedTimer timer;
    timer.start();
    const auto checked = [&] {
        const FilePlaces places = FileOwnership(library, same()).readPlacesFor({a, b});
        return DeleteKeeps::check(FileOwnership(library, same(), places), library, {a, b}, {});
    };
    DeleteKeeps check = checked();
    QVERIFY2(timer.elapsed() < 3000, "a dead folder was waited for");
    QCOMPARE(check.left(), QStringList{a});
    QCOMPARE(check.torrents.first().leftReason(),
             dead + QStringLiteral(" doesn't answer, so omaseed can't tell whether a torrent on "
                                   "attic uses its files: nothing done"));
    QVERIFY(check.keeping().isEmpty()); // b is the engine's to delete, as ever
    // The confirm and the delete itself look again: the folder isn't asked twice meanwhile.
    QCOMPARE(checked().left(), QStringList{a});
    QCOMPARE(folders.asked(), 1);

    // Gone between the check and omaseed's own delete, or a move's of its source copy.
    const DeleteKeeps::Deleted own = DeleteKeeps::deleteOwn(library, {a}, same());
    QCOMPARE(own.files, 0);
    QCOMPARE(own.failed.size(), 1);
    QList<OwnershipTorrent> moved = library;
    moved[0].savePath = dir.filePath(QStringLiteral("far"));
    moved[0].contentPath = moved.at(0).savePath + QStringLiteral("/Film");
    write(moved.at(0).contentPath + QStringLiteral("/film.mkv"), 100);
    const DeleteKeeps::SourceDeleted source =
        DeleteKeeps::deleteSource(a, save, moved.at(0).savePath, files, moved, same(), {}, {}, {});
    QCOMPARE(source.files, 0);
    QVERIFY(source.unanswered);
    QVERIFY(QFile::exists(film));

    // It answers again: another folder than this one, as it turns out.
    folders.comeBack();
    QTRY_VERIFY(checked().left().isEmpty());
}

void TestDeleteKeeps::ownFolderThatDoesntAnswerIsLeftAlone()
{
    QTemporaryDir dir;
    const QString save = dir.filePath(QStringLiteral("films"));
    const QString dead = dir.filePath(QStringLiteral("nas"));
    write(save + QStringLiteral("/Other/other.mkv"), 100);
    write(dead + QStringLiteral("/Film/film.mkv"), 100);
    const QStringList both{QStringLiteral("a"), QStringLiteral("b")};
    const QList<OwnershipTorrent> library{torrent(both.at(0),
                                                  QStringLiteral("Film"),
                                                  dead,
                                                  {{QStringLiteral("Film/film.mkv"), 100, 100}}),
                                          torrent(both.at(1),
                                                  QStringLiteral("Other"),
                                                  save,
                                                  {{QStringLiteral("Other/other.mkv"), 100, 100}})};
    const DeadFolders folders({dead});
    const FilePlaces places = FileOwnership(library, same()).readPlacesFor(both);
    const DeleteKeeps check =
        DeleteKeeps::check(FileOwnership(library, same(), places), library, both, {});
    QCOMPARE(check.left(), QStringList{both.at(0)});
    QCOMPARE(check.torrents.first().leftReason(),
             dead + QStringLiteral(" doesn't answer: nothing done"));
}

// Its torrent is gone from the server by then: files left behind and not said read as deleted.
void TestDeleteKeeps::aFolderThatCantBeToldIsSaid()
{
    QTemporaryDir dir;
    write(dir.filePath(QStringLiteral("Film/film.mkv")), 100);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Film"),
                                                  dir.path(),
                                                  {{QStringLiteral("Film/film.mkv"), 100, 100}})};
    for (const QString &save : {QString(), QStringLiteral("/")}) {
        const DeleteKeeps::Deleted own = DeleteKeeps::deleteOwn(
            library, {QStringLiteral("a")}, [&save](const QString &) { return save; });
        QCOMPARE(own.files, 0);
        QCOMPARE(own.failed.size(), 1);
        QCOMPARE(own.failed.first().first, dir.filePath(QStringLiteral("Film")));
    }
}

// A link in the save folder that leads to it is the only thing there that says nothing.
void TestDeleteKeeps::aLinkToADeadDiskLeavesTheRest()
{
    QTemporaryDir dir;
    const QString save = dir.filePath(QStringLiteral("films"));
    write(save + QStringLiteral("/Film/film.mkv"), 100);
    write(dir.filePath(QStringLiteral("nas/readme")), 1);
    const QString link = save + QStringLiteral("/nas");
    QVERIFY(QFile::link(dir.filePath(QStringLiteral("nas")), link));
    const DeadFolders folders({link});
    const FilePlaces places = FilePlaces::read({save});
    QCOMPARE(places.unanswered(), QSet<QString>{link});
    QCOMPARE(places.unansweredFolder(save + QStringLiteral("/Film/film.mkv")), QString());
    QCOMPARE(places.unansweredFolder(link + QStringLiteral("/Film")), link);
}

// #423: each cost the whole wait and a thread of its own.
void TestDeleteKeeps::linksIntoADeadShareCostOneWait()
{
    QTemporaryDir dir;
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    const QString save = root + QStringLiteral("/films");
    const QString nas = root + QStringLiteral("/nas");
    write(save + QStringLiteral("/Film/film.mkv"), 100);
    write(root + QStringLiteral("/disk/readme"), 1);
    QVERIFY(QDir().mkpath(nas));
    // Some straight into it, some through another link, by a relative path.
    QVERIFY(QFile::link(QStringLiteral("disk/../nas"), root + QStringLiteral("/alias")));
    QSet<QString> links;
    for (int i = 0; i < 20; ++i) {
        write(nas + QStringLiteral("/%1/readme").arg(i), 1);
        const QString link = save + QStringLiteral("/link-%1").arg(i);
        QVERIFY(QFile::link(i % 2 == 0 ? nas + QStringLiteral("/%1").arg(i)
                                       : QStringLiteral("../alias/%1").arg(i),
                            link));
        links << link;
    }
    const QString healthy = save + QStringLiteral("/disk");
    QVERIFY(QFile::link(root + QStringLiteral("/disk"), healthy));
    const Share share(nas);
    const DeadFolders folders(links.values());
    const FilePlaces places = FilePlaces::read({save});
    QCOMPARE(places.unanswered(), links);
    QCOMPARE(folders.asked(), 1);
    QCOMPARE(places.unansweredFolder(healthy + QStringLiteral("/readme")), QString());
    // The share itself is known not to answer by then.
    QCOMPARE(FilePlaces::read({nas}).unanswered(), QSet<QString>{nas});
}

// #423: it stayed unanswered until omaseed started again.
void TestDeleteKeeps::aShareMountedAgainIsAsked()
{
    QTemporaryDir dir;
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    const QString nas = root + QStringLiteral("/nas");
    const QString link = root + QStringLiteral("/link");
    write(nas + QStringLiteral("/Film/film.mkv"), 100);
    QVERIFY(QFile::link(nas, link));
    Share share(nas);
    DeadFolders folders({link});
    const QSet<QString> both{nas, link};
    QCOMPARE(FilePlaces::read({link, nas}).unanswered(), both);
    folders.answerTheNext();
    QCOMPARE(FilePlaces::read({link, nas}).unanswered(), both);
    // Gone, with nothing in its place: where its files are is still not known.
    share.unmount();
    QCOMPARE(FilePlaces::read({link}).unanswered(), QSet<QString>{link});
    share.mount(1000001);
    QCOMPARE(FilePlaces::read({link, nas}).unanswered(), QSet<QString>());
    QCOMPARE(folders.asked(), 1);
}

// C96 DM5: unmounted while a thread waits in it, every folder in it is still not known.
void TestDeleteKeeps::allOfAnUnmountedShareIsUnknown()
{
    QTemporaryDir dir;
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    const QString nas = root + QStringLiteral("/nas");
    const QString one = root + QStringLiteral("/one");
    const QString two = root + QStringLiteral("/two");
    const QString beside = root + QStringLiteral("/nas2");
    write(nas + QStringLiteral("/1/readme"), 1);
    write(nas + QStringLiteral("/2/readme"), 1);
    write(beside + QStringLiteral("/readme"), 1);
    QVERIFY(QFile::link(nas + QStringLiteral("/1"), one));
    QVERIFY(QFile::link(nas + QStringLiteral("/2"), two));
    Share share(nas);
    DeadFolders folders({one});
    QCOMPARE(FilePlaces::read({one}).unanswered(), QSet<QString>{one});
    folders.answerTheNext();
    share.unmount();
    const QString inside = nas + QStringLiteral("/2");
    const FilePlaces places = FilePlaces::read({one, two, nas, inside, beside});
    QCOMPARE(places.unanswered(), (QSet<QString>{one, two, nas, inside}));
    share.mount(1000001);
    QCOMPARE(FilePlaces::read({one, two, nas, inside}).unanswered(), QSet<QString>());
}

// Each name in an autofs map is a share of its own: one that isn't there says nothing of the rest.
void TestDeleteKeeps::anAutomountHoldsOnlyWhatWasAsked()
{
    QTemporaryDir dir;
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    const QString map = root + QStringLiteral("/net");
    const QString off = map + QStringLiteral("/a");
    const QString on = map + QStringLiteral("/b");
    write(off + QStringLiteral("/readme"), 1);
    write(on + QStringLiteral("/readme"), 1);
    Share share(map);
    share.automount(true);
    DeadFolders folders({off});
    QCOMPARE(FilePlaces::read({off, on}).unanswered(), QSet<QString>{off});
    folders.answerTheNext();
    QCOMPARE(FilePlaces::read({off, on}).unanswered(), QSet<QString>{off});
}

// C96 DM5: an fstab line with x-systemd.automount. Its server off, or its dead share unmounted,
// every link into it is unknown after one wait.
void TestDeleteKeeps::anAutomountOfOneShareIsThatShare_data()
{
    QTest::addColumn<int>("mounted");
    QTest::newRow("not mounted yet") << 0;
    QTest::newRow("mounted, then unmounted") << 1000000;
}

void TestDeleteKeeps::anAutomountOfOneShareIsThatShare()
{
    QFETCH(int, mounted);
    QTemporaryDir dir;
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    const QString nas = root + QStringLiteral("/nas");
    const QString one = root + QStringLiteral("/one");
    const QString two = root + QStringLiteral("/two");
    write(nas + QStringLiteral("/1/readme"), 1);
    write(nas + QStringLiteral("/2/readme"), 1);
    QVERIFY(QFile::link(nas + QStringLiteral("/1"), one));
    QVERIFY(QFile::link(nas + QStringLiteral("/2"), two));
    const QSet<QString> all{one, two, nas};
    Share share(nas);
    share.automount(false, mounted);
    DeadFolders folders({one, two});
    QCOMPARE(FilePlaces::read({one, two, nas}).unanswered(), all);
    QCOMPARE(folders.asked(), 1);
    folders.answerTheNext();
    share.automount(false);
    QCOMPARE(FilePlaces::read({one, two, nas}).unanswered(), all);
    share.automount(false, 1000001);
    QCOMPARE(FilePlaces::read({one, two, nas}).unanswered(), QSet<QString>());
}

// The other two that take files: a folder move's loose files, and "Free the space…".
void TestDeleteKeeps::nothingUnansweredIsLooseOrFree()
{
    QTemporaryDir dir;
    const QString save = dir.filePath(QStringLiteral("films"));
    const QString dead = dir.filePath(QStringLiteral("nas"));
    write(save + QStringLiteral("/Film/film.mkv"), 100);
    write(save + QStringLiteral("/note.txt"), 100);
    write(dead + QStringLiteral("/readme"), 1);
    const DeadFolders folders({dead});
    const FilePlaces places = FilePlaces::read({save, dead});
    const QString theirs = dead + QStringLiteral("/Film");
    const LooseFiles::Result loose = LooseFiles::scan(save,
                                                      {theirs},
                                                      QDateTime::currentDateTimeUtc().addDays(1),
                                                      std::chrono::minutes(15),
                                                      {},
                                                      places);
    QCOMPARE(loose.loose, 1); // note.txt
    QCOMPARE(loose.unknown, 1);

    omaseed::core::SkippedReading reading;
    omaseed::core::SkippedFile file;
    file.localPath = save + QStringLiteral("/Film/film.mkv");
    file.allocated = 100;
    reading.files = {file};
    using omaseed::core::FreeItem;
    const auto verdict = [&](const QString &other) {
        const omaseed::core::FreePlan plan = omaseed::core::SkippedOnDisk::plan(
            reading, omaseed::core::HashVersion::V1, save, {other}, {}, places);
        return plan.items.isEmpty() ? FreeItem::Verdict::Open : plan.items.first().verdict;
    };
    QCOMPARE(verdict(theirs), FreeItem::Verdict::Shared);
    QCOMPARE(verdict(dead + QStringLiteral("/Song")), FreeItem::Verdict::Delete);
}

QTEST_GUILESS_MAIN(TestDeleteKeeps)
#include "tst_deletekeeps.moc"
