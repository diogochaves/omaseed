#pragma once

// MovePlan — the preflight of a folder's move, as data (board 42 §3, DECISIONS C15 M4–M9,
// M12, #96). Pure apart from the disk checks, which go through MoveDisk so the tests can say
// what the disk would.
//
// Given the library, the folder (`root`) and its new path, it works out, before anything is
// sent:
//
// - each torrent's target: the new path plus its save path below the folder (M4), and the
//   order they go in, smallest first (M12);
// - torrents from outside the folder whose files are all inside it (one with its root folder
//   named like the folder, or one added without a subfolder whose files all lie in it): they
//   move too, to the matching place (§9). One that spans the folder is not pulled in; it is
//   listed;
// - torrents inside the folder sharing data with each other move together anyway (§3 S1);
// - room (M5): bytes on disk (qBittorrent's `completed`) plus the loose files to carry, against
//   free space less the low-disk threshold, read through FreeSpaceProbe; the same drive needs
//   none;
// - writable (M6): checked here, as the owner of the folder's files, when this machine sees
//   the server's disks;
// - automatic management (M7): which torrents use it; setLocation turns it off for them;
// - a file already at a torrent's target (M8): qBittorrent would keep it and report the move
//   done, so that torrent is left out. Checked on this machine when
//   it sees the server's disks, else on the server through the folders qBittorrent listed
//   (ServerFolder, DECISIONS C16 L13, #102). Unless the whole torrent is there already
//   (DECISIONS C61 FT1): every wanted file at its path below the target at exactly its size,
//   read here, and the torrent complete at the source; then it uses that copy (UseCopy), with
//   no room and no wave, and anything less names the difference;
// - torrents already at the new path (counted, skipped) and what blocks the move as a whole
//   (the folder itself, a path inside it).
//
// With the server's default folder missing nothing tells whether this machine sees its disks. On
// an engine that replaces a file at the target, M8's check then runs on each destination shown
// to be the server's own (Input::checksTargets, DECISIONS C85 RC3).
//
// What it can't check without a local view it says it couldn't (Check::Unknown), never "fine".
//
// A selection (DECISIONS C16 L1, #103) is the other way in: `hashes` instead of a folder, and
// a target rule (L5, L11): into one folder, keep their places below their deepest common
// folder, or each to its own path (move back). The same checks follow.

#include "core/FreeSpace.hpp"
#include "core/LocateCheck.hpp"
#include "core/ServerFolder.hpp"
#include "core/SharedData.hpp"
#include "core/Torrent.hpp"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace omaseed::core {

/// The disk checks a plan makes on this machine. real() is the one the app uses.
struct MoveDisk
{
    enum class Access {
        Yes,
        No,
        Unknown,
    };

    /// Whether something (a file, a folder, a link) is at `localPath`.
    std::function<bool(const QString &localPath)> exists;
    /// #161: what is at `localPath`, for M8's line: its size (a folder's, its files'), -1 when
    /// it can't be read; `folder` says whether it is one.
    std::function<qint64(const QString &localPath, bool *folder)> sizeOf;
    /// Whether the owner of `ownerOf`'s files could create `localTarget` (or write in it):
    /// tested on its nearest existing parent, by that owner's permissions, and No on a
    /// read-only mount.
    std::function<Access(const QString &localTarget, const QString &ownerOf)> canWrite;
    /// DECISIONS C28 (#176): removes `localPath` only when it is still an empty regular file
    /// (not a folder, not a link). True when it went.
    std::function<bool(const QString &localPath)> removeEmpty;
    /// DECISIONS C61 FT1: the size of the regular file at `localPath`, nullopt when nothing
    /// (or a folder) is there. Without it a copy can't be compared (`cannot-compare`).
    LocateCheck::Stat stat;

    static MoveDisk real();
};

class MovePlan
{
public:
    enum class Check {
        Ok,      ///< green
        Warn,    ///< yellow: fine, but know it
        Block,   ///< red, about the whole move: the button is off
        Unknown, ///< can't tell here; the move is allowed
    };

    /// Where M8's check ran (C16 L13).
    enum class NamesCheck {
        Here,    ///< on this machine, which sees the server's disks (or every target, C85 RC3)
        Server,  ///< on the server: qBittorrent listed every target's folder
        Pending, ///< something it needs of the server is still to come: don't send yet
        Cannot,  ///< nowhere, for one target at least: not seen here, not listed there
    };

    enum class Blocker {
        None,
        NoPath,          ///< the field is empty
        SameFolder,      ///< "games is already there."
        InsideTheFolder, ///< "That is inside games."
        NothingToMove,
        NoRoom,
        AllThere, ///< a selection whose every torrent is already at its target
    };

    /// Where each torrent of a selection goes (C16 L5, L11).
    enum class Rule {
        KeepPlaces, ///< the new path plus its save path below the root (a folder's, C15 M4)
        OneFolder,  ///< every torrent to the new path
        EachOwn,    ///< each to its own path, from Input::targets (move back)
    };

    struct Item
    {
        enum class Kind {
            Move,         ///< in the folder, goes to `to`
            PulledIn,     ///< saved outside, all its files inside: goes to `to`
            LeftOut,      ///< M8: a file already at its target
            AlreadyThere, ///< already under the new path: skipped
            Spans,        ///< saved outside, some of its files inside: stays, listed
            MovedSince,   ///< move back: no longer where the move put it (`why`)
            IntoItself,   ///< its target lies inside its own content folder (`why`)
            /// DECISIONS C61 FT1: its whole copy is already at `to`, at its sizes: pointed
            /// there and rechecked, nothing copied (no room, no wave). The job does that only
            /// when the move's spec says `useCopies` (MoveJob::planJson); until the window and
            /// `do move` say so (#330's B1, C1), they leave it out in today's words.
            UseCopy,
        };
        /// DECISIONS C61 FT1: what M8 found when it compared the torrent's files with what
        /// is at its target. Set for LeftOut and UseCopy.
        enum class Found {
            None,          ///< no candidate (incomplete, none of it there): `exists-at-destination`
            Pending,       ///< a candidate whose file list isn't in yet (needFiles)
            Differs,       ///< every file there, some not at its size: `differs-at-destination`
            Partly,        ///< some of its files there: `partly-at-destination`
            CannotCompare, ///< the disk isn't seen here: `cannot-compare`
            Same,          ///< every file at its size: UseCopy
        };
        QString hash;
        QString name;
        QString from; ///< its save path now
        QString to;   ///< its target, empty when it doesn't move
        qint64 bytes = 0;
        /// #325: what it takes once it lands and finishes there: its size when that is more
        /// than what it has on disk (an incomplete torrent grows where it goes).
        qint64 fullBytes = 0;
        /// #426: of `bytes` and of `fullBytes`, what an item before this one counts already: files
        /// both have, which are on the disk once. 0 where the file lists don't show it.
        qint64 sharedBytes = 0;
        qint64 sharedFullBytes = 0;
        /// #388: it moves within its own drive, a rename; and the drive it goes to, by its
        /// mount point here ("" where this machine can't read it).
        bool rename = false;
        QString drive;
        Kind kind = Kind::Move;
        QString why; ///< for LeftOut and Spans: the path that decided it
        /// LeftOut (#161 a): what is at `why`. Its size, -1 unknown (the disks unseen).
        qint64 thereBytes = -1;
        bool thereIsFolder = false;
        /// Whose it is: a torrent of the library's name, or empty.
        QString thereOwner;
        /// False: can't tell whether a torrent owns it (a torrent without a subfolder whose
        /// files aren't known saves around it). True and no owner: no torrent owns it.
        bool thereOwnerKnown = false;
        bool autoTmm = false;
        QString category;
        /// It goes to another folder of its own when done (a download path apart from its
        /// save path: Deluge's move-when-done folder, qBittorrent's incomplete folder).
        bool whenDone = false;

        // ---- DECISIONS C61: a copy already there ----
        Found found = Found::None;
        int wantedFiles = 0; ///< Differs, Partly, Same: the files it wants (skipped ones not)
        /// Differs: the files there at their sizes; Partly: the files there at all.
        int foundFiles = 0;
        QString differs;          ///< Differs: the first file off, as the torrent lists it
        qint64 differsThere = -1; ///< its size at the target
        qint64 differsHere = -1;  ///< its size in the torrent (and at the source)
        /// UseCopy (FT3): the wanted files with their sizes, as noted now: the source copy is
        /// deleted file by file only while each is still at this size.
        QList<ContentFile> copyFiles;
        qint64 copyBytes = 0; ///< their sum
        /// FT6: the source copy stays, used by `sharedWith` (torrents outside the move, or in
        /// it but not using the copy there); no `splits-shared` for this torrent.
        bool keepSource = false;
        QStringList sharedWith; ///< by name
        /// C85 RC1: the other saved servers, by name, whose torrents use its files.
        QStringList otherServers;
    };

    /// One row of the sheet's "goes to" list: a save path and where it goes.
    struct PathRow
    {
        QString from;
        QString to;
        int count = 0;
    };

    struct Input
    {
        QList<Torrent> torrents; ///< the whole library
        QString root;            ///< the folder, as the server writes it
        QString newPath;         ///< its new path
        /// torrents/files names (relative to the save path) of torrents added without a
        /// subfolder, by hash. Those the plan needed and didn't get are in needFiles().
        QHash<QString, QStringList> files;
        /// #397: where a server path really is (FilePlaces), for torrents that share files by
        /// another path; null while it isn't read: by text alone.
        SharedData::PlaceOf placeOf;
        /// DECISIONS C61 FT1: file lists with sizes and progress, by hash: those of complete
        /// torrents with something at their target, and those that share data and move together
        /// (#426). Those the plan needed and didn't get are in needFiles() too (the same fetch
        /// fills both).
        QHash<QString, QList<ContentFile>> contents;
        /// False when no list can be read (no client: a demo, a test): a candidate is then
        /// left out in today's words instead of waiting for its list.
        bool readsContents = true;
        const FreeSpaceProbe *probe = nullptr;              ///< room, the local view, the drive
        qint64 lowDiskThreshold = 2LL * 1024 * 1024 * 1024; ///< Q16
        qint64 looseBytes = 0; ///< loose files to carry (M17), when the tick is on
        MoveDisk disk = MoveDisk::real();
        /// Folders qBittorrent listed, by folder as the server writes it: M8's check when this
        /// machine doesn't see the server's disks. Those the plan needed and didn't get are in
        /// needListings().
        QHash<QString, ServerFolder> serverFolders;
        /// False once the server answered that it can't list folders.
        bool serverLists = true;
        /// DECISIONS C85 RC3: this machine doesn't see the server's disks as a whole, and M8's
        /// check runs here on each target shown to be the server's folder: a complete torrent
        /// of the server's saved in it has its files here at their sizes, and the room read here
        /// is the server's own for it (`targetRoom`). A folder that isn't here, in one so shown,
        /// holds nothing. Any other is not seen: the names there can't be checked (Cannot).
        bool checksTargets = false;
        /// The room the server read for folders a moment ago: {bytes free, the folder it was read
        /// on}, -1 when it didn't say. Those the plan needed and didn't get are in needRoom().
        QHash<QString, QPair<qint64, QString>> targetRoom;

        /// C16 L1: a selection. Empty: the folder `root` and what is saved under it (C15). For
        /// a selection `root` may stay empty: KeepPlaces then uses their deepest common folder.
        QStringList hashes;
        Rule rule = Rule::KeepPlaces;
        /// EachOwn: each torrent's target, by hash (`newPath` is not used).
        QHash<QString, QString> targets;
        /// EachOwn: where each torrent should be now (where a move put it); one that isn't was
        /// moved since and is left out (L11).
        QHash<QString, QString> expectedAt;
        /// C85 RC1: by hash, the other saved servers with a torrent that uses its files where they
        /// are now (FileOwnership::usedElsewhere).
        QHash<QString, QStringList> usedElsewhere;
    };

    /// The deepest folder every one of `paths` lies in (itself included): "/" at worst, ""
    /// for none.
    static QString commonFolder(const QStringList &paths);

    static MovePlan make(const Input &input);

    QString root() const { return m_root; }
    QString newPath() const { return m_newPath; }
    bool isSelection() const { return m_selection; }
    Rule rule() const { return m_rule; }
    /// A selection's save paths, distinct (L5 offers its choice when there are two or more).
    QStringList savePaths() const { return m_savePaths; }
    /// A selection's torrents that share files with torrents outside it (they are not in the
    /// plan: the shared-data guard asks, #28).
    QStringList sharedOutside() const { return m_sharedOutside; }
    /// Every torrent the plan looked at, in the order it would send them.
    const QList<Item> &items() const { return m_items; }
    /// The hashes it sends, in order: smallest first (M12). The first goes alone (M6).
    QStringList toMove() const;
    const Item *item(const QString &hash) const;
    QList<PathRow> pathRows() const { return m_pathRows; }
    /// Hashes of torrents added without a subfolder whose file lists the plan needs.
    QStringList needFiles() const { return m_needFiles; }
    /// Folders on the server whose listings M8's check needs (when the disks aren't seen).
    QStringList needListings() const { return m_needListings; }
    /// Targets whose room the server must read before M8's check (Input::checksTargets).
    QStringList needRoom() const { return m_needRoom; }
    NamesCheck namesCheck() const { return m_namesCheck; }

    Blocker blocker() const { return m_blocker; }
    bool canMove() const { return m_blocker == Blocker::None; }

    // ---- room (M5) -------------------------------------------------------------------------
    Check room() const { return m_room; }
    qint64 bytesToMove() const { return m_bytesToMove; } ///< torrents and loose files
    qint64 torrentBytes() const { return m_torrentBytes; }
    /// What every item() has on disk, moving or not, a file several of them have once (#426).
    qint64 bytesOnDisk() const;
    /// Their size, for "1.64 TB in the torrents".
    qint64 sizeOfTorrents() const { return m_sizeOfTorrents; }
    /// Torrents with less on disk than their size.
    int partial() const { return m_partial; }
    qint64 bytesFree() const { return m_bytesFree; } ///< -1 unknown
    /// What is left on that drive after the move, -1 unknown.
    qint64 bytesFreeAfter() const { return m_bytesFreeAfter; }
    bool sameDrive() const { return m_sameDrive; } ///< a rename for each torrent
    QString drive() const { return m_drive; }      ///< the destination's mount point, if known
    /// A selection's destination drives, when it goes to more than one (moving back, keeping
    /// places across drives): each with what goes there and what it has free, the one with
    /// the least left after first. Empty for one drive, which drive() and bytesFree() tell.
    struct DriveRoom
    {
        QString drive;
        qint64 bytes = 0;
        qint64 bytesFree = -1;
    };
    QList<DriveRoom> drives() const { return m_drives; }
    /// #325: every destination drive (a rename's left out), with what lands there counted at
    /// full size: an incomplete torrent will grow to its size there. `drive` is the mount
    /// point, or the target folder when the drive isn't known by one; `bytesFree` -1 unknown.
    struct Landing
    {
        QString drive;
        qint64 bytes = 0;     ///< on disk now
        qint64 fullBytes = 0; ///< at full size
        qint64 bytesFree = -1;
        int growing = 0; ///< incomplete torrents among them
        QStringList hashes;
    };
    QList<Landing> landings() const { return m_landings; }
    /// What the person keeps free on every drive (Q16), as the plan was given it.
    qint64 lowDiskThreshold() const { return m_lowDiskThreshold; }
    bool freeReadHere() const { return m_freeReadHere; }
    /// The free space was read on the server for that folder (C25 K23), not its default
    /// drive's figure.
    bool freeReadOnServer() const { return m_freeReadOnServer; }

    // ---- the rest of the checks ------------------------------------------------------------
    Check writable() const { return m_writable; }
    /// M6, #131: what the writing check looked at, by the server's paths: the destination
    /// folder itself and, when it doesn't exist yet, the existing folder it will be made in.
    struct WriteCheck
    {
        QString folder;
        QString madeIn; ///< "" when the folder exists
        MoveDisk::Access access = MoveDisk::Access::Unknown;
    };
    /// Every destination checked, in order; writable() is their sum.
    QList<WriteCheck> writeChecks() const { return m_writeChecks; }
    bool seesDisks() const { return m_seesDisks; } ///< loose files and collisions can be checked
    /// Groups of moving torrents that share data among themselves (they move together).
    QList<QStringList> sharedInside() const { return m_sharedInside; }
    QStringList pulledIn() const { return hashesOf(Item::Kind::PulledIn); }
    QStringList movedSince() const { return hashesOf(Item::Kind::MovedSince); }
    QStringList intoItself() const { return hashesOf(Item::Kind::IntoItself); }
    QStringList spans() const { return hashesOf(Item::Kind::Spans); }
    /// M8's left out. DECISIONS C61: a copy already there is not (useCopy()).
    QStringList leftOut() const;
    /// DECISIONS C61 FT1: the torrents whose whole copy is already at their target.
    QStringList useCopy() const { return hashesOf(Item::Kind::UseCopy); }
    /// DECISIONS C28 (#176): a torrent left out by an empty file no torrent owns, seen here:
    /// the sheet offers "replace it", which deletes that file, then moves.
    static bool isReplaceable(const Item &item);
    /// The left-out targets (`why`, as the server writes them) that are replaceable.
    QStringList replaceable() const;
    QStringList alreadyThere() const { return hashesOf(Item::Kind::AlreadyThere); }
    /// Moving torrents with automatic management on (M7), and the categories they use.
    QStringList autoManaged() const;
    QStringList autoManagedCategories() const;
    /// Moving torrents that go to a folder of their own when done (Item::whenDone): on an
    /// engine whose move turns that off (Deluge), the sheet says so.
    QStringList movingWhenDone() const;

private:
    QStringList hashesOf(Item::Kind kind) const;
    void countSharedOnce(const Input &input);
    void roomForEach(const Input &input);
    void landingsFor(const Input &input);

    QString m_root;
    QString m_newPath;
    bool m_selection = false;
    Rule m_rule = Rule::KeepPlaces;
    QStringList m_savePaths;
    QStringList m_sharedOutside;
    QList<Item> m_items;
    QList<PathRow> m_pathRows;
    QStringList m_needFiles;
    QStringList m_needListings;
    QStringList m_needRoom;
    NamesCheck m_namesCheck = NamesCheck::Here;
    Blocker m_blocker = Blocker::None;
    Check m_room = Check::Unknown;
    qint64 m_bytesToMove = 0;
    qint64 m_torrentBytes = 0;
    qint64 m_sizeOfTorrents = 0;
    int m_partial = 0;
    qint64 m_bytesFree = -1;
    qint64 m_bytesFreeAfter = -1;
    bool m_sameDrive = false;
    QString m_drive;
    QList<DriveRoom> m_drives;
    QList<Landing> m_landings;
    qint64 m_lowDiskThreshold = 0;
    bool m_freeReadHere = false;
    bool m_freeReadOnServer = false;
    Check m_writable = Check::Unknown;
    QList<WriteCheck> m_writeChecks;
    bool m_seesDisks = false;
    QList<QStringList> m_sharedInside;
};

} // namespace omaseed::core
