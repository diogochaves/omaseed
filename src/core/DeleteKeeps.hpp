#pragma once

// DeleteKeeps — a delete with files that keeps what isn't its torrents' (DECISIONS C56 RF2,
// #346). An engine's delete with files may take a torrent's whole root folder (qBittorrent 5
// removed a subtitle copied back beside the film), so before a delete omaseed looks under each
// torrent's roots (FileOwnership::notOwnedInRoots). A torrent whose roots hold a file that
// isn't its own (no torrent's, or a torrent's outside the delete) is removed without its files,
// and omaseed deletes those files itself: only the paths of its file list, at this machine's
// paths, never a file another torrent still owns, then `rmdir`s the folders that leaves empty
// (C15 M17, EmptyFolders). Every other torrent goes to the engine's delete as before, and so
// does one whose folder this machine can't check (`unchecked`: unseen, a walk stopped at its
// cap, or its files in the incomplete folder). A file of its own that another torrent uses (#376,
// #397: straight in the save path too, or by another path to it) also keeps a torrent from the
// engine's delete; where omaseed can't delete the files itself, or a list it needs couldn't be
// read, the torrent is left alone and said (`left`). Pure Qt Core; check() and deleteOwn() read the
// disk, so the app runs them on a worker (FileOwnership::run).

#include "core/FileOwnership.hpp"

#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

namespace omaseed::core {

struct DeleteKeeps
{
    /// One torrent of the delete, as its roots were found.
    struct Torrent
    {
        QString hash;
        QString name;
        QList<FileOwnership::File> kept; ///< files under its roots that no torrent owns
        bool seen = true;                ///< this machine sees its save path
        bool capped = false;             ///< the walk stopped at its cap
        bool elsewhere = false;     ///< incomplete, its files in the incomplete folder (not walked)
        bool othersInRoots = false; ///< a torrent outside the delete has files under its roots
        bool sharesFiles = false;   ///< a torrent outside the delete uses a file of its own
        bool doubt = false;         ///< an unread list that could say so (FileOwnership::Use)
        bool filesKnown = true;     ///< the server gave its file list
        /// The other saved servers (by name) whose torrents, as last seen, use its files or
        /// have some under its roots: counted in the three above (C85 RC1).
        QStringList otherServers = {};
        /// A folder of this machine that didn't answer leaves in doubt who uses its files (C95
        /// DM1).
        FileOwnership::Unanswered unanswered = {};
        /// Its folder wasn't checked: what else is in it isn't known.
        bool unchecked() const { return !seen || capped || elsewhere; }
        /// Its folder holds what isn't its own: the engine mustn't delete its files.
        bool holdsOthers() const
        {
            return seen && !elsewhere && (!kept.isEmpty() || othersInRoots);
        }
        /// omaseed deletes its files itself (the engine removes the torrent only).
        bool keeping() const
        {
            return filesKnown && !left() && (holdsOthers() || (sharesFiles && !elsewhere));
        }
        /// It would be kept from the engine's delete but its own files aren't known, so omaseed
        /// can't delete them itself: it isn't removed at all (#346).
        bool unreadable() const { return doubt || (!filesKnown && holdsOthers()); }
        /// It isn't removed at all: unreadable, or another torrent uses its files and this
        /// machine can't see them to keep those and delete the rest (#376), or can't know that.
        /// Another server's files under its roots count too: the engine doesn't know them.
        bool left() const
        {
            return !unanswered.folder.isEmpty() || unreadable() ||
                   ((sharesFiles || !otherServers.isEmpty()) && !seen);
        }
        /// Why it was left, for a sentence: unansweredReason(), unreadableReason(), doubtReason()
        /// or sharedReason().
        QString leftReason() const
        {
            return !unanswered.folder.isEmpty() ? unansweredReason(unanswered)
                   : !unreadable()              ? sharedReason(otherServers)
                   : filesKnown                 ? doubtReason(otherServers)
                                                : unreadableReason();
        }
    };
    QList<Torrent> torrents; ///< in the delete's order
    /// Not "": the check couldn't be made (the server went away while lists were read), and
    /// nothing may be deleted. checkDelete's callers answer with it.
    QString failure;
    /// The library the check read (each list it needed known), for deleteOwn.
    QList<OwnershipTorrent> library;
    /// This machine's paths as the check took them (App::checkDelete), for deleteOwn too: taken
    /// again, a disk that reads as not seen by then has no paths to delete.
    FileOwnership::LocalFor localFor;

    /// Whether any torrent's folder wasn't checked.
    bool unchecked() const;
    /// The torrents omaseed deletes the files of itself, in the delete's order.
    QStringList keeping() const;
    /// The torrents left alone (Torrent::left).
    QStringList left() const;
    /// Why an unreadable torrent was left: "couldn't read its file list: nothing done".
    static QString unreadableReason();
    /// "couldn't read the file list of a torrent beside it: nothing done"; `servers`: "attic may
    /// use its files (open it once, and omaseed knows): nothing done".
    static QString doubtReason(const QStringList &servers = {});
    /// "another torrent uses its files: nothing done", or "a torrent on attic uses…".
    static QString sharedReason(const QStringList &servers = {});
    /// "/mnt/nas doesn't answer, so omaseed can't tell whether attic uses its files: nothing done".
    static QString unansweredReason(const FileOwnership::Unanswered &one);
    /// checkDelete's failure when the client goes away mid-read.
    static QString serverGoneReason();
    /// Every kept file, each once.
    QList<FileOwnership::File> kept() const;

    /// The check of `hashes` against `ownership` (built from `library`, every list
    /// missingFilesForDelete names already read, and the places readPlacesFor gave). `elsewhere`:
    /// the ones whose files are in the incomplete folder.
    static DeleteKeeps check(const FileOwnership &ownership,
                             const QList<OwnershipTorrent> &library,
                             const QStringList &hashes,
                             const QSet<QString> &elsewhere);

    /// What deleteOwn removed.
    struct Deleted
    {
        qint64 freed = 0;                      ///< allocated bytes of the files removed
        int files = 0;                         ///< files removed
        int folders = 0;                       ///< empty folders removed
        QSet<QString> paths;                   ///< this machine's paths of the files removed
        QList<QPair<QString, QString>> failed; ///< a file left, and why
    };
    /// Deletes the files of `hashes` (their lists in `library`) at this machine's paths: each
    /// file, the engine's working copy beside it ("x.!qB", "x.part") and qBittorrent's
    /// `.<hash>.parts` in the save path; never a path outside its save path, a folder, a
    /// symlink, nor a file a torrent outside `hashes` owns. A file (or working copy) whose size
    /// on disk isn't the size in its torrent's list isn't the torrent's: it stays, in `failed`.
    /// One already gone is no failure. Then the folders below each save path that leaves
    /// empty, `rmdir` only. A file that can't be deleted is in `failed` and the rest goes on; so is
    /// the content of a torrent whose save path `localFor` has no name for, or "/".
    /// Where the files really are is read again here (FilePlaces), as deleteSource does.
    static Deleted deleteOwn(const QList<OwnershipTorrent> &library,
                             const QStringList &hashes,
                             const FileOwnership::LocalFor &localFor);

    /// What deleteSource did: nothing when `refused` isn't "".
    struct SourceDeleted
    {
        QString refused;         ///< why nothing was deleted; "" when it ran
        bool unanswered = false; ///< `refused`: a folder here doesn't answer (C95 DM1)
        int files = 0;           ///< files removed
        qint64 bytes = 0;        ///< their sizes, as noted (the summary's "deleted from FROM")
        qint64 freed = 0;        ///< allocated bytes of the files removed
        int gone = 0;            ///< files of the list already gone from the disk: no failure
        int folders = 0;         ///< empty folders removed
        QSet<QString> paths;     ///< this machine's paths of the files removed
        QList<QPair<QString, QString>> stayed; ///< a file of the list left, and why
        int oneFile = 0;        ///< files left because FROM and TO are one folder under two names
        QStringList sharedWith; ///< torrents still owning files there (FT6: "NAME seeds it")
        QList<FileOwnership::File> kept; ///< files no torrent owns under its roots there (RF2)
    };
    /// DECISIONS C61 FT3, FT4, FT6: a copy already at the destination has passed its recheck,
    /// and the torrent's source copy goes. `files` is its list with each size noted when the
    /// move was checked; `sourceSave` the save path it left and `targetSave` the one it
    /// went to (the server's). A file goes only while its copy at `targetSave` stays without
    /// it (SecondCopy): never when both paths are one file under two names. Each file goes only if
    /// it is still a plain file at its noted size and no torrent of `library` (read again,
    /// FileOwnership built from it) owns that path at the source; a link, a changed size or an
    /// error stays, in `stayed`. Nothing of the engines' working copies. Then the folders left
    /// empty, up to `bounds` (a drive's mount point, the home folder) never past nor the bound
    /// itself, never one of `keep` (RF6). No trash. `waiting`: sharers in the same move whose own
    /// copies haven't passed yet; while there is one, nothing is deleted (`refused`). Reads the
    /// disk: on a worker.
    static SourceDeleted deleteSource(const QString &hash,
                                      const QString &sourceSave,
                                      const QString &targetSave,
                                      const QList<OwnershipFile> &files,
                                      const QList<OwnershipTorrent> &library,
                                      const FileOwnership::LocalFor &localFor,
                                      const QStringList &waiting,
                                      const QStringList &bounds,
                                      const QStringList &keep = {});
    /// deleteSource's refusal while sharers in the move are still checking.
    static QString waitingReason(const QStringList &names);
    /// deleteSource's refusal where this machine can't see the source folder.
    static QString unseenSourceReason();

    /// "1 file not in any torrent (x.srt, 112 KB)", "3 files not in any torrent (a.srt,
    /// b.nfo…, 1.2 MB)"; "" for none.
    static QString keptText(const QList<FileOwnership::File> &kept);
    /// The ask's sentence for `unchecked` torrents of the `of` deleted: "omaseed can't check its
    /// folder for other files: anything else in it goes too."
    static QString uncheckedText(int unchecked, int of);
};

} // namespace omaseed::core
