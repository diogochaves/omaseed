#pragma once

// FileOwnership — which torrent owns which file on disk, and what no torrent owns (DECISIONS
// C56 RF1, #327). `omaseed files` reads it; a delete that keeps files no torrent owns (RF2,
// #346) asks it what under its torrents' roots is not theirs. Not #63's TorrentExtras (a
// torrent's own NFO and samples): "not owned" is a file no torrent in the library lists.
//
// - A torrent's files are its file list (the engine's torrents/files names: relative to its
//   save path, renamed ones as renamed), each with its size and the bytes done.
// - Its roots are the folders directly in its save path that hold its files: its root folder,
//   the subfolder a renamed single file sits in, each top folder of one added without a
//   subfolder. A file directly in the save path is under no root; the save path itself is never
//   walked for a torrent (the other torrents' and the person's files live there).
// - sharesWith: board 26's rule (SharedData::find), from the server's paths.
// - Not owned: a walk of folders on this machine (C14 E11: `localFor` is the probe's
//   localPathFor, "" where this machine can't see the server's disks, and then `seen` is
//   false). Every torrent whose content could lie in a walked folder must have its file list
//   known (missingFilesFor); a torrent whose list is still unknown owns everything under its
//   content path, so nothing is ever called not owned on a guess. The engine's own files
//   count as the torrent's: `*.!qB` and `*.part` beside a file it owns, qBittorrent's
//   `.*.parts`. Links are listed as files (never followed). The walk stops after `cap` files
//   and says so (`capped`).
//
// Paths in and out are the server's, as it writes them ('/' separated, no trailing '/'): a
// walked file is said under the server folder it was found in. Pure Qt Core.
//
// A torrent uses its files wherever they are or are about to be (OwnershipTorrent::alsoAt): asked
// who uses a file, every such place counts. One owner too many keeps a file; one too few loses it.
//
// Paths are compared as text and, once readPlaces() ran, by where they really are (FilePlaces,
// #397): a file another torrent reaches by another path is owned.
//
// A walk reads up to `cap` files from disk, so the app never runs one on its main thread (#327:
// a large folder froze the window, as #314 and #323 did): it calls the *Async forms, or run(),
// which work on a copy in QThreadPool's global pool and answer on the main thread. A
// FileOwnership is plain data, safe to copy to a worker; its `localFor` must then be safe to call
// there too (a snapshot of the probe, never a QObject or a model).

#include "core/FilePlaces.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QMap>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <functional>
#include <optional>
#include <utility>

namespace omaseed::core {

/// One file of a torrent, as its engine lists it.
struct OwnershipFile
{
    QString path;    ///< relative to the save path, '/' separated
    qint64 size = 0; ///< bytes
    qint64 done = 0; ///< bytes downloaded (size × progress)
};

/// One torrent of the library.
struct OwnershipTorrent
{
    QString hash;
    QString name;
    QString savePath;    ///< as the server writes it
    QString contentPath; ///< as the server writes it; "" falls back to savePath/name
    qint64 size = 0;     ///< bytes of the selected files (SharedData's sums)
    QList<OwnershipFile> files;
    bool filesKnown = false; ///< `files` is the engine's list (it may be empty)
    /// The save paths where its files are besides `savePath`, or are about to be: a move under way,
    /// a torrent still to be pointed at the files another took (MoveJob::filesAlsoAt). A file there
    /// is used by it. Its own files and roots (filesOf, rootsOf) stay those of `savePath`.
    QStringList alsoAt;
    /// Not "": a torrent of another saved server, by that server's name, from the list omaseed
    /// last had of it (core::OtherLibraries, C85 RC1). It uses its files as any other does, but its
    /// paths are this machine's, compared by place alone; its `hash` is a key of its own, never a
    /// torrent's here (the same torrent may be on both); and there is nobody to ask for its files.
    QString otherServer = {};
};

class FileOwnership
{
public:
    /// The folder on this machine for a server folder, "" when this machine can't see it.
    using LocalFor = std::function<QString(const QString &serverPath)>;

    /// How many files a walk looks at before it stops.
    static constexpr int kWalkCap = 100000;

    /// A file and where it is.
    struct File
    {
        QString path; ///< the server's absolute path
        qint64 size = 0;
        qint64 done = 0;
    };

    /// What a walk found.
    struct Walk
    {
        QList<File> notOwned; ///< files no torrent owns, by path (done is 0)
        bool seen = true;     ///< false: a folder this machine can't see (nothing walked there)
        bool capped = false;  ///< true: stopped after `cap` files; more may be there
    };

    /// `nameFor`: what a server folder is called on this machine, to compare it with another
    /// server's files where `localFor` doesn't trust it to open (this server's disks were seen
    /// once and aren't right now; C85 RC1). `localFor` when not given.
    FileOwnership(const QList<OwnershipTorrent> &library,
                  LocalFor localFor,
                  FilePlaces places = {},
                  LocalFor nameFor = {});

    /// Where the library's folders really are, with `folders` (server paths) compared besides.
    /// `atStake`: the files (server paths) a delete or a move may take, looked for across a pool.
    /// `localFor`: the constructor's `nameFor`, where there is one.
    /// Reads the disk: on a worker. Empty where this machine can't see the server's disks.
    static FilePlaces readPlaces(const QList<OwnershipTorrent> &library,
                                 const LocalFor &localFor,
                                 const QStringList &folders,
                                 const QStringList &atStake);
    /// The same for a delete of `hashes`: their files, as far as their lists are known.
    FilePlaces readPlacesFor(const QStringList &hashes) const;
    /// Where a server path is, to compare (FilePlaces::key); "" where this machine can't see it.
    QString placeOf(const QString &serverPath) const;

    /// Whether `hash` is in the library.
    bool contains(const QString &hash) const { return m_index.contains(hash); }
    /// The content path the server says, or savePath/name when it says none.
    QString contentPath(const QString &hash) const;
    /// Each of its files with its absolute (server) path, in the engine's order; empty while
    /// its list is unknown.
    QList<File> filesOf(const QString &hash) const;
    /// Its roots (see above), server paths, sorted; from its content path while its list is
    /// unknown (the parent of a single file in a subfolder can't be told then).
    QStringList rootsOf(const QString &hash) const;
    /// The torrents whose files overlap its own (board 26), in library order; none of another
    /// server's (otherServersUsing).
    QStringList sharesWith(const QString &hash) const;
    /// The torrents whose file lists sharesWith needs to settle a pair and doesn't have
    /// (SharedData's NeedsFiles: one added without a subfolder beside it).
    QStringList missingFilesToShare(const QString &hash) const;

    /// The torrents whose file lists a walk of `folders` (server paths) needs and doesn't
    /// have, in library order: those whose content path lies under one of them, holds one, or
    /// whose save path lies under one.
    QStringList missingFilesFor(const QStringList &folders) const;

    /// missingFilesFor the roots of `hashes`, and the torrents whose content holds one of
    /// their files outside a root (#376): what a delete of `hashes` needs.
    QStringList missingFilesForDelete(const QStringList &hashes) const;

    /// The torrents a delete leaves, to look up what they use: each one's files placed once,
    /// however many torrents go. Paths by text and by place.
    struct Outside
    {
        QSet<QString> files;   ///< every file of a known list
        QSet<QString> holders; ///< those, unknown lists' content paths, and every folder above
        QSet<QString> whole;   ///< content paths of unknown lists, a folder or file of its own
        QSet<QString> loose;   ///< the same with no folder of its own: the save path
    };
    void addOutside(const QString &hash, Outside *outside) const;

    /// How the torrents outside a delete use the files of `hash` (one of it).
    struct Use
    {
        bool used = false;  ///< one of its files is another torrent's too
        bool doubt = false; ///< a torrent whose list is unknown, with no folder of its own, may
                            ///< use them; or its own list is unknown and another is beside it
    };
    Use usedOutside(const QString &hash, const Outside &outside) const;
    /// The other servers, by name, with a torrent that uses a file of each of `hashes`, or may, or
    /// has files under its roots. A hash none uses is left out.
    QHash<QString, QStringList> otherServersUsing(const QStringList &hashes) const;
    /// The files of `hashes` themselves that other servers' torrents use, or may.
    struct Elsewhere
    {
        QHash<QString, QStringList> servers; ///< by hash, the servers' names; none left out
        QHash<QString, QStringList> maybe;   ///< servers whose torrent there has no list yet
        qint64 bytes = 0; ///< those files' sizes, each once, as far as their lists are known
    };
    Elsewhere usedElsewhere(const QStringList &hashes) const;
    /// A folder that didn't answer (FilePlaces), and with it whether a file is shared.
    struct Unanswered
    {
        QString folder; ///< this machine's; "" for none
        bool own = false;
        QString server = {}; ///< the other saved server's with a torrent there; "" for this one's
    };
    /// The one that leaves in doubt who uses the files of `hash`: its own, or that of a torrent not
    /// in `deleting` whose files could be the same by their names.
    Unanswered unansweredFor(const QString &hash, const QSet<QString> &deleting) const;
    /// The other servers' names of those, by hash.
    QHash<QString, QStringList> unansweredElsewhere(const QStringList &hashes) const;
    /// Whether one of them has files at or under the server path `path`, or may: its list is
    /// unknown and its content path holds `path`.
    bool isOutsideAt(const QString &path, const Outside &outside) const;
    /// Whether `hash` uses the file at the server path `path`, or may (its list is unknown and
    /// its content path holds it).
    bool uses(const QString &hash, const QString &path) const;
    /// Whether the server path `path` is `folder` or under it, by text or by place.
    bool isAt(const QString &path, const QString &folder) const;

    /// What no torrent owns under `folders` (server paths), each walked once. A symlink there
    /// (to a file or a folder) is never followed and never owned.
    Walk notOwnedUnder(const QStringList &folders, int cap = kWalkCap) const;
    /// What no torrent owns under the roots of `hashes`: what a delete of them would leave
    /// (RF2). Ask missingFilesFor(rootsOf each) first. Not `seen` when this machine can't see
    /// one's save path, even with no root to walk.
    Walk notOwnedInRoots(const QStringList &hashes, int cap = kWalkCap) const;

    /// What an async walk answers with, on the main thread.
    using WalkDone = std::function<void(const Walk &)>;
    /// notOwnedUnder off the main thread: `done` runs on the main thread afterwards, unless
    /// `context` (a main-thread object) is gone by then.
    void notOwnedUnderAsync(const QStringList &folders,
                            QObject *context,
                            WalkDone done,
                            int cap = kWalkCap) const;
    /// notOwnedInRoots off the main thread, as notOwnedUnderAsync. A delete's ask (RF2) calls
    /// it after missingFilesFor (which reads no disk, so it stays a plain call).
    void notOwnedInRootsAsync(const QStringList &hashes,
                              QObject *context,
                              WalkDone done,
                              int cap = kWalkCap) const;

    /// `work` on a copy of `ownership` in QThreadPool's global pool, then `done` with what it
    /// returned on the main thread, unless `context` (a main-thread object) is gone by then.
    /// `work` may walk, stat and build an answer; it must touch nothing but its arguments.
    template<typename Result>
    static void run(FileOwnership ownership,
                    std::function<Result(const FileOwnership &)> work,
                    QObject *context,
                    std::function<void(Result)> done)
    {
        QPointer<QObject> guard(context);
        QThreadPool::globalInstance()->start([ownership = std::move(ownership),
                                              work = std::move(work),
                                              guard,
                                              done = std::move(done)]() mutable {
            Result result = work(ownership);
            // Posted to the application object, which lives on the main thread: `guard` is
            // read there only, so a context deleted meanwhile drops the answer safely.
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [guard, done = std::move(done), result = std::move(result)]() mutable {
                    if (!guard.isNull())
                        done(std::move(result));
                },
                Qt::QueuedConnection);
        });
    }

    /// Whether the file at `local` (this machine's path) is a torrent's: one of its files, an
    /// engine's working copy of one ("x.mkv.!qB", "x.mkv.part"), qBittorrent's `.*.parts`, or
    /// anything under the content path of a torrent whose list is unknown.
    bool owns(const QString &local) const;

private:
    const OwnershipTorrent *find(const QString &hash) const;
    /// A place where a torrent's files are, or are about to be: its save path first.
    struct Spot
    {
        QString save;
        QString content;
    };
    /// usedOutside for the one file at the server path `path`.
    Use fileUsedOutside(const QString &path, const Outside &outside) const;
    /// What each other server's torrents use, by its name.
    QMap<QString, Outside> otherServers() const;
    /// Its files' paths, as named on this machine: its content's where its list isn't known.
    QStringList namesOf(const OwnershipTorrent &torrent) const;
    /// Every torrent with a folder that didn't answer: that folder, and its files.
    struct Lost
    {
        qsizetype row = 0; ///< in m_library
        QString folder;
        QStringList paths; ///< empty: any file there may be its
    };
    const QList<Lost> &lost() const;
    static QList<Spot> spotsOf(const OwnershipTorrent &torrent);
    static QList<File> filesAt(const OwnershipTorrent &torrent, const QString &save);
    /// SharedData::find for `hash` alone, with every known file list.
    QStringList sharing(const QString &hash, bool needed) const;
    QString localOf(const QString &serverPath) const;
    /// localOf and placeOf for a path of `torrent`, which another server's has on this machine.
    QString localOf(const OwnershipTorrent &torrent, const QString &path) const;
    QString placeOf(const OwnershipTorrent &torrent, const QString &path) const;
    void buildOwned() const;

    QList<OwnershipTorrent> m_library;
    QHash<QString, qsizetype> m_index;
    LocalFor m_localFor;
    LocalFor m_nameFor;
    FilePlaces m_places;
    mutable QHash<QString, QString> m_localCache;
    mutable std::optional<QList<Lost>> m_lost;
    mutable bool m_ownedBuilt = false;
    mutable QSet<QString> m_owned;      ///< local paths of every known file, and their places
    mutable QSet<QString> m_ownedWhole; ///< local content paths of unknown lists, and their places
};

} // namespace omaseed::core
