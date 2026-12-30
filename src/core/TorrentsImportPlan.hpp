#pragma once

// TorrentsImportPlan — the half of a torrents import that no engine owns (docs/24 §5, §7;
// docs/DECISIONS.md C9, C40 X6; #33, #88): what the sheet shows before anything changes, the
// journal a run keeps, and the choice and the result every engine's importer shares, so
// whoever drives an import needs to know the engine only to make one.
//
//   * `plan`: each torrent is new (added), already on the server by any of its hashes (skipped,
//     D8 a), a magnet without metadata (added as a link), or one an earlier run added and did
//     not finish (the journal says so: finished, not skipped, §7 "running it again"). The
//     names the sent torrents use and the server lacks are listed where the engine creates
//     them first (a qBittorrent's categories and tags); `grouping` says each record's.
//   * Save paths go through "from → to" rows (D7 a): the longest `from` a path starts with, at a
//     folder boundary, is replaced by its `to`; a path no row covers is kept as it is, and
//     `uncovered` counts those for the sheet's "!" line. `prefill` makes the first rows from
//     the path maps omaseed already has (DECISIONS C9).
//   * `Journal`, one file per server, records each torrent between its add and its last step
//     (§7), and the links still waiting for their details (C40 X7).
//
// The importers: TorrentsImport (a qBittorrent), TransmissionTorrentsImport,
// DelugeTorrentsImport.

#include "core/LibraryCrossing.hpp"
#include "core/PathMap.hpp"
#include "core/RenameRun.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentsBackup.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMetaType>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace omaseed::core {

class TorrentFile;

class TorrentsImportPlan
{
public:
    static constexpr int kBatch = 20;

    // ---- save paths (D7 a) -----------------------------------------------------------------

    struct PathRow
    {
        QString from;
        QString to;
        QString source; ///< the server whose path map made the row; empty for one typed in
        bool operator==(const PathRow &other) const = default;
    };
    /// `path` with the longest row `from` it starts with (at a folder boundary) replaced by
    /// that row's `to`; unchanged when no row with both ends filled covers it.
    static QString mapPath(const QString &path, const QList<PathRow> &rows);
    static bool covers(const QList<PathRow> &rows, const QString &path);
    /// The rows the sheet starts with: the exporting server's path map (when omaseed knows that
    /// server: `source`), each remote folder to where the target sees that same folder, and
    /// the target's own map read backwards, for a file whose paths are this machine's. Only
    /// rows that change a path some torrent has.
    static QList<PathRow> prefill(const TorrentsBackup::Contents &contents,
                                  const std::optional<PathMap> &source,
                                  const QString &sourceName,
                                  const PathMap &target,
                                  const QString &targetName);
    /// Where the one row starts when `prefill` makes none (C62 XC5): the file's default save
    /// path when some record's save path is under it (at a folder boundary); otherwise the
    /// save path most records have, read exactly (not a parent they share), a tie going to
    /// the first in file order. The default when the file has no record.
    static QString firstRowFrom(const TorrentsBackup::Contents &contents);

    // ---- the journal (§7) ------------------------------------------------------------------

    struct Journal
    {
        QString key;                    ///< which export it is about (`keyFor`)
        QHash<QString, QString> stages; ///< id -> "added" (steps left), "check" or "hold"
        /// Links added and still waiting for their details (C40 X7), by id: what is left to
        /// do once they arrive, kept here as the file may be gone by then. They outlive the
        /// run and its `key`. Only an importer that finishes links later writes any.
        QHash<QString, QJsonObject> links = {};
        /// When omaseed turned a Transmission's "Add .part to unfinished files"
        /// (`rename_partial_files`) off for an import, so it is put back on later (DECISIONS
        /// C64); invalid when it holds nothing off. Written `"partialNames": {"was": true,
        /// "at": ISO-8601 UTC}` before the import's first add, and it outlives a run that was
        /// cut off while files were still being checked.
        QDateTime partialNamesOff = {};
        /// Adds sent and not answered yet, by id, and when (#387): written before they are sent,
        /// so one the server takes while the run stops, fails or crashes is not lost. Each is
        /// taken out by its answer. What is left names torrents that may be the import's:
        /// `isSentAdd` says.
        QHash<QString, QDateTime> sending = {};
        /// When an earlier run sent an add this run sends again, by id; not written.
        QHash<QString, QDateTime> earlier = {};

        /// This run is about to send `id`'s add.
        void send(const QString &id, const QDateTime &at);
        /// That add put nothing there: never sent, or a duplicate. An earlier run's, if it was
        /// never answered, is the question again (true): the torrent may be that one's.
        bool unsend(const QString &id);

        static QString keyFor(const TorrentsManifest &manifest);
        /// `$XDG_DATA_HOME/omaseed/imports/<server id>.json`.
        static QString pathFor(const QString &serverId);
        /// An empty journal when there is none (or it is damaged).
        static Journal load(const QString &path);
        /// Writes it, or removes the file when nothing is left in it (a held
        /// `partialNamesOff` alone is something).
        bool save(const QString &path) const;
    };

    // ---- the plan --------------------------------------------------------------------------

    /// What the server has now.
    struct Here
    {
        QSet<QString> ids; ///< every torrent id, v1 and v2 hash, lower case
        QStringList categories;
        QStringList tags;
    };
    struct Plan
    {
        QList<int> add;     ///< record indexes: new, with metadata
        QList<int> magnets; ///< new links without metadata
        /// Here, left unfinished by an earlier run of this file. One whose add was never answered
        /// is among them until the run has looked at it (`isSentAdd`).
        QList<int> finish;
        QList<int> skipped; ///< here already (D8 a)
        qint64 addBytes = 0;
        qint64 skippedBytes = 0;
        QStringList categories; ///< to create first
        QStringList tags;       ///< to create first
        /// Record indexes a Transmission can't add (v2-only, a padding that repeats a name):
        /// taken out of `add`, never sent, never journalled (C62 XC1). Only when the plan
        /// was made with the .torrents' shapes.
        QList<int> cantAdd;
        /// The pad files to write before each add, by record id (C62 XC2 b): a torrent with
        /// BEP-47 padding that keeps its top folder. Only when made with the shapes.
        QHash<QString, QList<TorrentFileEntry>> pads;

        int count() const { return int(add.size() + magnets.size() + finish.size()); }
    };
    /// One record's grouping as the target takes it.
    using GroupingOf = std::function<LibraryCrossing::Grouping(const TorrentRecord &)>;
    /// `grouping` names what the sent torrents use, for `categories` and `tags` (what `here`
    /// lacks); none for an engine with nothing to create first.
    static Plan plan(const TorrentsBackup::Contents &contents,
                     const Here &here,
                     const Journal &journal,
                     const GroupingOf &grouping = {});
    /// Whether a torrent on the server is the add sent at `sent` to `folder`, never answered
    /// (`Journal::sending`; DECISIONS C74 IM2): it was added then (`addedOn`, the server's epoch
    /// seconds) and is in that folder (`savePath`). Otherwise it is the person's.
    static bool isSentAdd(const QDateTime &sent,
                          const QString &folder,
                          qint64 addedOn,
                          const QString &savePath);
    /// How many of the torrents the plan sends keep their save path because no row covers it.
    static int uncovered(const TorrentsBackup::Contents &contents,
                         const Plan &plan,
                         const QList<PathRow> &rows);
    /// `record`'s incomplete folder as this server takes it: "" for none, and for one no row covers
    /// while some row maps (the other machine's folder; #393, DECISIONS C74 IM8).
    static QString incompleteFolder(const TorrentRecord &record, const QList<PathRow> &rows);
    /// How many of the torrents the plan sends lose their incomplete folder that way.
    static int incompleteFoldersLeftOut(const TorrentsBackup::Contents &contents,
                                        const Plan &plan,
                                        const QList<PathRow> &rows);

    /// A rename from `from` to `to` (relative to `localBase`, the torrent's folder as this
    /// machine sees it) would replace a file that is there: both names are on disk. An empty
    /// `localBase` sees nothing and allows it.
    static bool
    renameWouldReplace(const QString &localBase, const QString &from, const QString &to);

    /// `renamed`'s names chase each other or trade places (01 to 02, 02 to 03): one starts from the
    /// name another gives (#410). On disk that name may well be the other's file.
    static bool chained(const QList<TorrentRecord::Rename> &renamed);

    /// What of `renamed` to send a qBittorrent that has the files as `current` (by index), in the
    /// order to send it, or why not: `refused` when some would, or could, move another file or put
    /// one over it. Those stay out, and so does what waits for their names. `localBase` as for
    /// renameWouldReplace(); `blind`: none may go, whatever is seen. `unfinished`: the ending the
    /// server may have given a file it hasn't whole, which a rename moves too (Transmission's
    /// .part).
    struct NamesToSend
    {
        RenameRun::Moves moves;
        bool refused = false;
    };
    static NamesToSend namesToSend(const QList<TorrentRecord::Rename> &renamed,
                                   const QStringList &current,
                                   const QString &localBase,
                                   bool blind,
                                   const QString &unfinished = QString());

    /// #410: a `record` with chained names, its files already under the new ones, is given a layout
    /// (with or without the torrent's own folder) under which no name it starts from is on disk,
    /// and its renames from there, one for each file: none then moves a file, and names that trade
    /// places go too (research/410-names-already-there). Before its add; the same again for a later
    /// run of it. False, and nothing changes, when no name chases another, when the files are there
    /// under the .torrent's own names, when a name it would start from is taken, or when one of
    /// `localBases` (its folder and its incomplete one, as this machine sees them) isn't seen.
    static bool
    startApart(TorrentRecord &record, const QByteArray &torrent, const QStringList &localBases);

    /// `record` as its .torrent (`torrent`) can take it, before anything of it is sent (#383).
    /// An older omaseed's export from a Deluge or a Transmission paired the padding they list
    /// with the files: its priorities are brought back to one per file, and its renames, once
    /// one is to a padding's name, are all dropped, as each is another entry's name. Priorities
    /// that fit neither count are dropped too. What is lost is appended to `said`, a line each.
    static void fit(TorrentRecord &record, const QByteArray &torrent, QStringList *said);

    /// A link's `record.priorities` in the daemon's numbers, once its files are there (their
    /// names, `current`): empty when it has none, or when they fit neither its files nor its
    /// list, which `said` then says.
    static QList<int>
    linkPriorities(const TorrentRecord &record, const QStringList &current, QStringList *said);

    /// The names `record` wants its files to have, given the daemon's `current` ones:
    /// TorrentsBackup::namesUnder its layout with its renames laid on. `parsed` is its
    /// .torrent, or null for a link, whose names are then the daemon's with the record's
    /// renames (nothing when its layout isn't the .torrent's own, or when `current` is of
    /// another length than the .torrent's). Padding the daemon lists goes with the files' top
    /// folder and keeps the rest of its name.
    static std::optional<QStringList>
    namesWanted(const TorrentRecord &record, const TorrentFile *parsed, const QStringList &current);

    // ---- the run ---------------------------------------------------------------------------

    struct Options
    {
        QList<PathRow> rows;
        bool check = true; ///< D6 a; false: "leave them stopped"
        QString journalPath;
        /// The folder on this machine for a server path, "" where it can't see it (App's
        /// FreeSpaceProbe::localPathFor).
        std::function<QString(const QString &)> localPathFor;
        int batch = kBatch;
        int pollMs = 2000;
        /// DECISIONS C64: a Transmission's "Add .part to unfinished files" is turned off
        /// before the first add and back on once none of the import's torrents is checking,
        /// so the files of those that end short keep the names the source engine knows.
        bool keepNames = false;
        /// Starts a torrent the run stopped for its own steps and that a person had running (a
        /// Deluge's link, #409): App's CheckedStart, which waits for a Pause Torrents to end.
        /// None: the run starts it.
        std::function<void(const QString &hash)> startAgain;
        /// One the run stopped, and a person had running, stays stopped: its check read `percent`.
        /// App's CheckedStart, which says so.
        std::function<void(const QString &hash, int percent)> staysStopped;
    };
    /// What became of a Transmission's "Add .part to unfinished files" (DECISIONS C64).
    enum class PartialNames {
        Untouched,        ///< not asked, already off, or not a Transmission
        OffAndBack,       ///< off during the import, on again
        StillOff,         ///< the import stopped while files were checked: the journal keeps it
        ChangedMeanwhile, ///< turned on again by someone else during the import: left so
        NotTurnedOff,     ///< the daemon refused to turn it off (`partialNamesWhy`); went on
    };
    struct Outcome
    {
        int added = 0;    ///< with metadata
        int magnets = 0;  ///< links
        int finished = 0; ///< from an earlier run
        int started = 0;
        int leftStopped = 0; ///< checked, and not complete (or kept stopped)
        int categories = 0;  ///< created
        int tags = 0;        ///< created
        int keptManual = 0;  ///< exported under automatic management, kept manual here
        QStringList refused; ///< torrents whose renames would have replaced a file on disk
        /// Torrents whose files are not where the file says, because the target can't name
        /// them so (a Transmission keeps a torrent's top folder): added, left stopped.
        QStringList misplaced;
        /// Torrents a Transmission can't add, never sent (C62 XC1), by name.
        QStringList cantAdd;
        /// Torrents whose padding omaseed wrote before their add (C62 XC2 b), by name.
        QStringList padded;
        /// Torrents with padding omaseed couldn't write (their folder not seen here, or a
        /// pad file already there with something else in it): added, left stopped and short
        /// (C62 XC2 b), by name.
        QStringList shortHybrids;
        int linksWaiting = 0; ///< links whose details have not arrived yet (C40 X7)
        /// Torrents whose label could not be set: Deluge's Label plugin is off (C40 X6).
        int labelsNotSet = 0;
        /// What the target can't keep of the torrents sent (C40 X5), for the result to repeat.
        QList<LibraryCrossing::Loss> losses;
        /// DECISIONS C64: the setting, and the torrents this run sent that end their check
        /// short and so would be named .part (unfinished at export, not saved without their
        /// top folder, or short of their padding; never a link), counted whatever the setting.
        PartialNames partialNames = PartialNames::Untouched;
        int shortNamed = 0;
        QString partialNamesWhy; ///< the daemon's answer, for NotTurnedOff
        QStringList errors;
        bool cancelled = false;
        bool complete = false; ///< every step ran
    };
};

} // namespace omaseed::core

Q_DECLARE_METATYPE(omaseed::core::TorrentsImportPlan::Outcome)
