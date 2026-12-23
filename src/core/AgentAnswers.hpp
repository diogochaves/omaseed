#pragma once

// AgentAnswers — what the running omaseed answers an agent's word (DECISIONS C45 V4, V6, V8):
// the envelope, the options a method takes, the match of `--server`, and each read's JSON,
// made from plain input structs that app::AgentService fills from App's models. Pure Qt
// Core, so `tst_agentanswers` pins every field.
//
// - Every answer starts v, command, at, omaseed (C45 V4); times are AgentWords::isoUtc's
//   (UTC, seconds, Z; null when unknown), bytes are integers, lists are always there, ids are
//   never translated.
// - Every free text an answer carries (a problem's words, a server's reason) goes through
//   AnnounceMask::maskText (C45 V7): a tracker's passkey never leaves in an answer.
// - Addresses are host:port only. Nothing here reads a username, a URL or a secret.

#include "core/MoveHistory.hpp"
#include "core/MoveJob.hpp"
#include "core/engines/TorrentStatus.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace omaseed::core::AgentAnswers {

/// What a method was asked, with the defaults filled in (C45 V10, V11).
struct Options
{
    QString server;       ///< "" for the server omaseed is on
    QString level;        ///< log: normal, info, warning or critical
    int lines = 0;        ///< log: the last N
    qint64 since = -1;    ///< log: from this id on; -1 not given
    QString torrent;      ///< log: a hash or a prefix, lower case
    int landed = 0;       ///< moves: the last N that landed
    QString by;           ///< space: drive, folder or tracker (C52)
    QString then;         ///< space: the second level, or "none"
    int seeders = 0;      ///< space: well seeded from this many seeders on
    QString group;        ///< space: the first-level group whose torrents are listed; "" none
    int top = 0;          ///< space: that group's first N torrents
    QStringList torrents; ///< files: hashes or prefixes, lower case (C56 RF1)
    QString under;        ///< files: a folder as the server writes it; "" none
};

/// The options JSON a method was called with, read for `command`, or the usage words.
struct ParsedOptions
{
    Options options;
    QString usage; ///< "" when the options are good
};

/// `json` is the Agent interface's options argument (C45 V3): an object, all keys optional,
/// "" taken as {}. An unknown key, a key `command` doesn't take or a wrong type is usage, in
/// AgentWords::doesNotTake's words.
ParsedOptions parseOptions(const QString &command, const QString &json);

/// A saved server, for `--server` (C45 V6).
struct ServerRef
{
    QString id;
    QString name;
};

/// The server `--server NAME` names: its id, or a failure's code and words.
struct ServerMatch
{
    QString id;
    QString code; ///< "" matched; "unknown-server"
    QString message;
};

/// C45 V6: the id (exact, braces optional), then the name (exact), then the one name that
/// matches ignoring case. None, or more than one by case, is `unknown-server`.
ServerMatch matchServer(const QList<ServerRef> &servers, const QString &query);

/// C45 V6's not-current words: "omaseed is on CURRENT, not NAME. WORD reads only the server
/// omaseed is on."
QString notCurrentWords(const QString &current, const QString &name, const QString &word);

/// The current server's trouble in ErrorWords' words (C12), as the window's notice says it.
struct Problem
{
    QString headline;
    QString line;
    int retryIn = 0; ///< seconds until the next try; 0 none
};

/// The server omaseed is on (C45 V8): every read's `server`.
struct Server
{
    QString id;
    QString name;
    QString engine;  ///< "qbittorrent" | "transmission" | "deluge"
    QString version; ///< "5.3.0", "" before a contact
    QString address; ///< host:port
    bool reachable = false;
    QString connection; ///< "connected" | "firewalled" | "disconnected"
    std::optional<Problem> problem;
};

/// Another server, or the current one, as the bar's menu lists them (BarMenu::serversJson).
struct ListedServer
{
    QString id;
    QString name;
    QString engine;
    bool current = false;
    QString state;  ///< ok · down · refused · first-sync · unknown
    int count = -1; ///< the torrents last seen; -1 never
    QDateTime seen; ///< invalid: never
    QString reason;
};

/// The move running now (MoveController::job), for status.
struct MoveNow
{
    QString title;
    QString to;
    int there = 0;
    int of = 0;
};

/// The current server's queueing (C54 QD4); a value its engine lacks or didn't send is empty
/// (null in the JSON).
struct QueueingNow
{
    bool on = false;
    std::optional<int> downloads; ///< -1: no limit
    std::optional<int> uploads;
    std::optional<int> torrents;
    std::optional<bool> ignoreSlow;
};

/// What omaseed has on a drive (C60 BZ8's counts): its active torrents by kind.
struct DriveTorrents
{
    int downloading = 0;
    int checking = 0;
    int moving = 0;
    int uploading = 0;
};

/// One drive under an active torrent omaseed sees (C60 BZ8's `drives[]`).
struct DriveNow
{
    QString folder;
    QString kind = QStringLiteral("unknown"); ///< hdd · ssd · unknown
    std::optional<int> busy;                  ///< % over the last 30 s; null before two reads
    qint64 writesPerSecond = 0;
    double mbPerSecond = 0;
    bool saturated = false; ///< BZ2, hard disks only
    DriveTorrents torrents;
};

/// One way out of a saturated drive (C60 BZ8 `ways[]`): "queueing" with the downloads at once
/// it suggests, "stop-downloads" with the torrents it would stop.
struct SlowWayNow
{
    QString way;
    int count = 0;
    /// stop-downloads: the torrents the window's "show the N" lists (BZ8 b.), every one; the
    /// answer gives the first kWayHashes and says `more`.
    QStringList hashes;
};

/// BZ8 b.: the most hashes a stop-downloads way lists.
inline constexpr qsizetype kWayHashes = 50;

/// The saturated drive and why (C60 BZ8 `whySlow`), the window's words.
struct WhySlowNow
{
    QString folder;
    int busy = 0;
    QString sentence;
    DriveTorrents torrents;
    bool somethingElse = false; ///< omaseed's torrents write little of what it does (BZ5)
    QList<SlowWayNow> ways;
};

/// Everything status says (C45 V8, design 11).
struct StatusInput
{
    QDateTime at;
    QString omaseed; ///< this omaseed's version
    bool windowShown = false;
    Server server;
    qint64 down = 0; ///< bytes per second
    qint64 up = 0;
    QString altPick = QStringLiteral("off"); ///< off · turtle · burst
    int all = 0;
    int needsYou = 0;
    int arriving = 0;
    int landedToday = 0;
    int givingBack = 0;
    int resting = 0;
    int movesRunning = 0;
    int movesQueued = 0;
    std::optional<MoveNow> moveNow;
    int paused = 0;                      ///< the torrents a Pause Torrents holds (C36 M10)
    std::optional<QueueingNow> queueing; ///< empty while the server is out of reach (null)
    QList<ListedServer> servers;
    QList<DriveNow> drives;            ///< C60 BZ8
    std::optional<WhySlowNow> whySlow; ///< C60 BZ8: null while no drive is saturated
};

/// One log line tied to a torrent (ProblemLog::linesNaming), for errors.
struct LogLine
{
    qint64 id = 0;
    QDateTime at;
    int level = 4; ///< qBittorrent's: 1 normal, 2 info, 4 warning, 8 critical
    QString message;
};

/// One torrent the rail says needs you (C45 V9, design 12), as AgentService reads it.
struct ErrorTorrent
{
    QString hash;
    QString name;
    bool problem = false; ///< a red problem shows (ProblemLog::problem); false: a failure only
    bool stuckMove = false;
    bool missingFiles = false;
    QString problemCause; ///< TorrentProblem::causeKey
    QString failureLine;  ///< TorrentFailure::line, read for a cause when there is no problem
    QString fact;         ///< RowWords' (wordsOfHash)
    QString sentence;
    QString fixWords;
    QString fixAction; ///< RowWords::fixAction: "problem:start", "failure:location", ""
    QDateTime since;   ///< the problem's or the failure's loggedAt
    TorrentPhase phase = TorrentPhase::Unknown;
    QString savePath;
    QList<LogLine> log; ///< newest last; dropped on an engine without a log
    /// A torrent in missing files whose save path is on a drive that isn't mounted: the
    /// drive's folder (LocateCheck::unmountedDrive, #300); "" otherwise.
    QString unmountedDrive;
};

/// Everything errors says (C45 V9).
struct ErrorsInput
{
    QDateTime at;
    QString omaseed;
    Server server;
    QList<ErrorTorrent> torrents;
    int dismissed = 0; ///< torrents whose failure was dismissed in the window
};

/// "stuck-move", "missing-files", "error" or "failure" (design 12). Missing files on every
/// engine: the missing phase, or a problem whose files are missing (qBittorrent's flag, or an
/// engine error matched to the missingFiles or missing cause, #299).
QString kindOf(const ErrorTorrent &torrent);
/// The problem's causeKey, or for a failure the cause its line gives
/// (ProblemMatch::describe), "" when there is none.
QString causeOf(const ErrorTorrent &torrent);
/// What `omaseed do` would run for a fix id of RowWords::fixWords (C45 V9, V15).
struct FixDo
{
    QString action; ///< "retry", "start-here", "move", "recheck"; "" for none
    QStringList needs;
};
FixDo fixDo(const QString &fixAction);
/// The lower-case name of a phase: "errored", "stopped", "seeding"…
QString phaseName(TorrentPhase phase);

/// A torrent in the library, as a log line names it (C3 D13): its name and hash prefix.
struct LogTorrent
{
    QString hash;
    QString name;
    QString prefix; ///< ProblemMatch::hashPrefix
};

/// `--torrent`'s match against the library (C45 V10): the whole hash, or a prefix of 8 or
/// more that only one torrent's hash starts with.
struct TorrentMatch
{
    LogTorrent torrent;
    QString code; ///< "" matched; "ambiguous" or "unknown-torrent"
    QString message;
};

/// None matching is `unknown-torrent` ("No torrent HASH on NAME."); a prefix shorter than 8,
/// or one that more than one hash starts with, is `ambiguous` (docs/62's words).
TorrentMatch
matchTorrent(const QList<LogTorrent> &library, const QString &query, const QString &serverName);

/// matchTorrent's answers for many queries against one library (#323): the hashes sorted once,
/// so each query is a binary search instead of a walk over the library. A plan of 1,370 against
/// 3,473 torrents walked it once per torrent, at its check and again as it ran.
class TorrentIndex
{
public:
    explicit TorrentIndex(QList<LogTorrent> library);

    /// matchTorrent(library, query, serverName), the same answer.
    TorrentMatch match(const QString &query, const QString &serverName) const;

private:
    QList<LogTorrent> m_library;
    QList<std::pair<QString, qsizetype>> m_sorted; ///< each hash in lower case, its row
};

/// qBittorrent's level for its word (normal 1, info 2, warning 4, critical 8); 0 unknown.
int levelOf(const QString &name);

/// The torrent `message` names by C3 D13's rule, as the log face says it (ServerLog): the one
/// whose hash prefix and a space start a quoted part, else the first quoted part that is a
/// torrent's name; "" for none, and for one whose hash is no torrent's here. With two of the same
/// name and no prefix, the first in `library`.
QString torrentNamedIn(const QString &message, const QList<LogTorrent> &library);

/// Everything log says (C45 V10, design 13).
struct LogInput
{
    QDateTime at;
    QString omaseed;
    Server server;
    Options options;                   ///< level, lines, since; `torrent` is the match below
    std::optional<LogTorrent> torrent; ///< `--torrent`'s, matched
    QList<LogLine> log;                ///< the one read, oldest first, as qBittorrent numbered it
    QList<LogTorrent> library;         ///< for each line's `torrent`
};

/// log's one JSON object (design 13): the lines of the level and worse, about the torrent,
/// from `since` on, the last `lines` of them. `restarted` when `since` is past the newest
/// line + 1 (qBittorrent numbers from 0 again after a restart): the lines then come from its
/// first. `next` is the newest id + 1, or `since` when the log is empty.
QByteArray log(const LogInput &input);

/// #325 (C56 RF7): a move paused for room (T3), as its band says it: the torrent that waits
/// (none when the engine found the drive full), the drive's room, and the window's choices
/// as the `do` words that take them.
struct RoomPause
{
    QString hash; ///< "" when the engine said "No space left on device"
    QString name;
    qint64 needs = 0;    ///< the waiting torrent's bytes
    QString drive;       ///< the destination
    qint64 free = -1;    ///< free there now, -1 unknown
    qint64 keep = 0;     ///< what the person keeps free (Settings' low-disk threshold)
    QStringList choices; ///< move-resume, move-end
};

/// A move under way (C45 V11, design 14), as MoveJob says it.
struct RunningMove
{
    QString id; ///< "j-" + its start's unix seconds in base 36
    QString kind;
    QString title;
    QString to;
    QDateTime started;
    QString state;     ///< running · pausing · paused · ending · carrying
    QString pausedFor; ///< "" (null) · by-you · quit · first-failed · refused · no-space ·
                       ///< nearly-full · stuck
    QString headline;  ///< the band's (the current server's job only)
    QString line;
    int of = 0;
    int there = 0;
    int failed = 0;
    int leftOut = 0;
    qint64 bytesOf = 0;
    qint64 bytesThere = 0;
    QString nowHash; ///< the one moving now, "" for none
    QString nowName;
    QStringList queued;            ///< the titles waiting behind it
    std::optional<RoomPause> room; ///< paused for room (nearly-full, no-space) only
};

/// One torrent a landed move took: its save path before and after.
struct MovedTorrent
{
    QString hash;
    QString name;
    QString from;
    QString to;
    /// DECISIONS C61 FT8: it used the copy already at `to` (moves says `used: copy`): its
    /// check there and what became of its copy at `from`.
    struct UsedCopy
    {
        int checkedPercent = 100;
        int filesDeleted = -1;    ///< -1 while the delete hasn't answered, or nothing went
        qint64 bytesDeleted = -1; ///< as filesDeleted
        int kept = 0;             ///< RF2: files no torrent owns left beside them
        QStringList sharedWith;   ///< FT6: its copy at `from` stays for them
        bool keptAsAsked = false; ///< FT4: kept, as the move said (the tick, --keep-source)
    };
    std::optional<UsedCopy> usedCopy;
};

/// What a move back would do now (MoveHistory::check, C18 D7).
struct MoveBack
{
    int goBack = 0;
    int movedAgain = 0;
    int movedOutside = 0;
    int gone = 0;
    /// The later moves that moved them again, newest first: id and when each landed.
    QList<std::pair<QString, QDateTime>> movedAgainBy;
};

/// A move that landed (MoveHistory's record).
struct LandedMove
{
    QString id;
    QString kind;
    QString title;
    QString to; ///< "" when each kept its place below a new root
    QDateTime started;
    QDateTime finished;
    QList<MovedTorrent> torrents; ///< by name
    std::optional<MoveBack> back; ///< null for another server's (its library isn't here)
    int foldersRemoved = 0;       ///< C56 RF6: empty folders it removed at its source
};

/// MoveJob::State's word; "" for Idle, Done and Ended (not under way).
QString moveStateName(MoveJob::State state);
/// MoveJob::PauseReason's word; "" for None.
QString pausedForName(MoveJob::PauseReason reason);
/// A running move's id: "j-" + `started`'s unix seconds in base 36.
QString runningMoveId(const QDateTime &started);
/// `job` as moves says it, with the band's `headline` and `line` ("" when there is no band).
RunningMove runningOf(const MoveJob &job, const QString &headline, const QString &line);
/// The last `count` records of `history`, newest first; each one's move back from
/// MoveHistory::check against `savePaths` (the library's save path by hash), or null without.
QList<LandedMove>
landedOf(const MoveHistory &history, int count, const QHash<QString, QString> *savePaths);

/// Everything moves says (C45 V11, design 14).
struct MovesInput
{
    QDateTime at;
    QString omaseed;
    Server server;
    QList<RunningMove> running;
    QList<LandedMove> landed;
    int kept = 0; ///< how many records the history holds
};

/// moves' one JSON object: `server`, `running[]`, `landed[]`, `kept`.
QByteArray moves(const MovesInput &input);

/// The envelope's first four fields (C45 V4), for an answer's own fields to follow.
QList<std::pair<QString, QJsonValue>>
envelope(const QString &command, const QDateTime &at, const QString &omaseed);

/// `server` as every read carries it: problem null while it answers, its words masked.
QJsonObject serverJson(const Server &server);
/// The servers' list: `seen` ISO (null for never), every reason masked.
QJsonArray serversJson(const QList<ListedServer> &servers);

/// status's one JSON object.
QByteArray status(const StatusInput &input);

/// errors' one JSON object (C45 V9): `server`, `torrents[]`, `dismissed`. A torrent's `log`
/// is [] unless the server runs qBittorrent; at most 3 lines.
QByteArray errors(const ErrorsInput &input);

} // namespace omaseed::core::AgentAnswers
