#pragma once

// OtherLibraries — where each saved server's torrents have their files, as last seen (DECISIONS
// C85 RC1, #400). omaseed knows the torrents of the server it is on; two saved servers may save in
// the same folders, and a file only the other one uses must count as used. So each server's
// content paths are kept in `~/.config/omaseed/libraries/<server id>.json` (0600), and users()
// gives the other servers' torrents to whatever asks who uses a file (FileOwnership,
// app::fileUsers).
//
// - Kept: the save folders, and in each the top names of the torrents' content; for a torrent with
// no
//   folder of its own (its content is its save folder) its file list, by its hash. Both ends
//   of a move under way, and both places of a download in an incomplete folder. No tracker, no
//   torrent's name.
// - `here`: this machine's paths, through that server's own path map, once its disks were seen here
//   (FreeSpaceProbe). `there`: as the server writes them, where they weren't. A folder first named
//   while disks seen before aren't seen is in both: the server may have moved out of sight. Only
//   `here` is ever an owner: a folder of another machine says nothing of one here. unsure() says
//   when that can't be told.
// - One server saved under two addresses (a name and an IP, a proxy, a VPN) is no other user of its
//   own files: isOneDaemon() tells by its newest torrents' added times, kept beside the paths. In
//   any doubt they are two (C95 DM2): that keeps files, where one by mistake deletes somebody's.
// - It is the last known list. A torrent gone since only keeps a file that could have gone; one
// added
//   since by another program isn't known. `at` is when it was read.
// - Another address, engine, daemon or path map is another server: its list isn't used (address()).
// - A file is written only when what is in it changed, off the main thread; App decides when.
//
// Main thread only; users() gives plain data, safe to hand to a worker.

#include "core/FileOwnership.hpp"
#include "core/Server.hpp"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <functional>
#include <optional>
#include <utility>

namespace omaseed::core {

class FreeSpaceProbe;
class TorrentModel;
struct Torrent;

class OtherLibraries
{
public:
    /// A torrent whose content is its save folder itself.
    struct Rootless
    {
        QStringList here;  ///< the folders, on this machine
        QStringList there; ///< those not seen here
        QStringList files; ///< under each of them
        bool listed = false;

        bool operator==(const Rootless &other) const = default;
    };

    struct Library
    {
        QString address; ///< address() of the server it was read from
        QDateTime at;
        bool seesDisks = false;           ///< that server's disks were seen here once
        QMap<QString, QStringList> here;  ///< folder → the contents in it, below it
        QMap<QString, QStringList> there; ///< as the server names it, where that isn't sure
        QMap<QString, Rootless> rootless; ///< by hash
        /// When the kSample newest torrents were added (seconds, that server's clock), by hash.
        QMap<QString, qint64> added;
        /// The kSample newest it had in an earlier list and has no more: one daemon's older list at
        /// another address may still have them.
        QMap<QString, qint64> gone;

        bool sameFiles(const Library &other) const;
    };

    /// A saved server that may have files here, and nothing says whether.
    struct Unsure
    {
        enum class Why {
            NoList, ///< never read at this address, or a torrent's file list wasn't yet
            Unseen, ///< it has content of these names, in folders this machine can't place
        };
        QString id;
        QString name;
        Why why = Why::NoList;
        QDateTime at; ///< its list's; invalid without one
    };

    /// What a sentence calls one of its torrents, whose own name isn't kept: "a torrent on attic".
    static QString torrentOn(const QString &server);
    /// "attic", "attic and loft", "a, b and c".
    static QString namesText(const QStringList &names);
    /// The one line that says `servers` can't be ruled out, and how to know where opening them once
    /// would tell; "" for none.
    static QString unsureText(const QList<Unsure> &servers);
    /// `servers` with those only a look at the files leaves in doubt: `noList`, a torrent there has
    /// no file list yet; `unseen`, its folder doesn't answer. Each server once.
    static QList<Unsure>
    withDoubts(QList<Unsure> servers, const QStringList &noList, const QStringList &unseen);

    explicit OtherLibraries(QString folder = defaultFolder());
    ~OtherLibraries();
    OtherLibraries(const OtherLibraries &) = delete;
    OtherLibraries &operator=(const OtherLibraries &) = delete;

    static QString defaultFolder();
    QString pathFor(const QString &id) const;

    /// What tells one server from another in its file: its address, engine and daemon, and its path
    /// map while maps are on. Not its name nor its login.
    static QString address(const Server &server, bool mapEnabled);
    /// Whether two saved entries are one server, by two names of this computer or by the same one:
    /// it isn't another user of its own files.
    static bool isSameServer(const Server &a, const Server &b);

    /// Whether its content is its save folder (or its incomplete folder) itself: only its file list
    /// says what in it is its own.
    static bool isRootless(const Torrent &torrent);

    static constexpr int kSample = 256;
    /// Torrents added in as many different seconds must agree before two lists are one daemon's.
    static constexpr int kProof = 8;
    /// Whether two lists were read from one daemon: kProof torrents of both were added at the same
    /// second there, and no torrent of either says otherwise. qBittorrent's added_on,
    /// Transmission's added_date and Deluge's time_added are each the daemon's own, set once. False
    /// in any doubt. A profile copied to a second daemon reads as one until either has a torrent of
    /// its own.
    static bool isOneDaemon(const Library &a, const Library &b);

    /// Tells when a server's whole list last came in, by its id (invalid: not known): an unchanged
    /// one isn't written again, so its file may be dated long before.
    void setLastAnswer(std::function<QDateTime(const QString &id)> lastAnswer)
    {
        m_lastAnswer = std::move(lastAnswer);
    }

    /// `torrents` as they are now. `alsoAt`: MoveJob::filesAlsoAt. `lists`: the file lists of
    /// the rootless ones read so far, by hash; one not there keeps `before`'s. `before`: the
    /// list there was (find()): disks it saw stay seen, whatever `probe` reads now.
    static Library read(const TorrentModel *torrents,
                        const QHash<QString, QStringList> &alsoAt,
                        const FreeSpaceProbe &probe,
                        const Server &server,
                        bool mapEnabled,
                        const QHash<QString, QStringList> &lists,
                        const Library *before,
                        const QDateTime &at);

    /// The list of `server`, or nullptr without one for it as it is saved now.
    const Library *find(const Server &server, bool mapEnabled);
    /// `library` is the server's now; written only when it changed.
    void keep(const QString &id, const Library &library);
    /// The server was removed: its list and its file go.
    void forget(const QString &id);

    /// The torrents of every server of `saved` but `current`, where they are on this machine: each
    /// with a `hash` of its own, never one of the current server's, and `otherServer` its server's
    /// name.
    QList<OwnershipTorrent>
    users(const Server &current, const QList<Server> &saved, bool mapEnabled);

    /// Whether this machine sees a server's disks: `SeenBefore`, once at this address but not now.
    enum class Disks { Unseen, SeenBefore, Seen };

    /// The servers of `saved` that may use `paths` (the current server's, as it writes them: the
    /// content of what is deleted, the folder moved and the loose files in it) though users()
    /// can't say so. `disks`: the current server's; unless they are seen now, its paths may be
    /// another machine's, and names alone are compared. A server on another machine, with nothing
    /// of it here, is never one. `here`: `paths` as this machine
    /// names them, where it sees those disks; a torrent there with no folder of its own nor a list
    /// yet may use any of them.
    QList<Unsure> unsure(const Server &current,
                         Disks disks,
                         const QList<Server> &saved,
                         bool mapEnabled,
                         const QStringList &paths,
                         const QStringList &here = {});

    /// Waits for the files being written.
    void waitForWrites() { m_writer.waitForDone(); }

private:
    /// Two saved entries of one server: by their addresses, else by their lists where those could
    /// lead to one (another host, on the same port or through a proxy's).
    bool isOneServer(const Server &a, const Server &b, bool mapEnabled);

    /// nullopt once looked for and not there.
    QHash<QString, std::optional<Library>> m_libraries;
    std::function<QDateTime(const QString &)> m_lastAnswer;
    QString m_folder;
    QThreadPool m_writer; ///< one thread: one server's files are written in order
};

} // namespace omaseed::core
