#pragma once

// TransmissionTorrentsImport — a TorrentsBackup file laid onto a Transmission (docs/57 §2, §5;
// docs/DECISIONS.md C40 X4–X7 and C9; #88), in TorrentsImport's shape: the same plan, choice,
// start, cancel, progress, Outcome and journal (TorrentsImportPlan), so whoever drives an
// import needs to know the engine only to make one.
//
// The plan is TorrentsImportPlan's: new, already there by any of its hashes, a link, or left
// unfinished by an earlier run. A Transmission has nothing to create first: a label exists
// once a torrent carries it, so the plan's `categories` and `tags` stay empty.
//
// `start` then runs, one step at a time:
//   1. the session, for the unit its speed limits are in, and "Add .part to unfinished files"
//      (`rename_partial_files`): with `keepNames`, one that is on is turned off and the
//      journal says so before the first add (DECISIONS C64);
//   2. the torrents, `batch` (20) at a time and in the exported queue order: one torrent_add
//      each (it takes one), up to `kInFlight` on their way. Each is added paused with its
//      .torrent (`metainfo`, its piece layers put right first), its folder through the path
//      rows, its labels (C40 X4: LibraryCrossing's, the category first for a qBittorrent's
//      file), its file choices and sequential download. A `torrent_duplicate` answer is a
//      torrent already there. Then, per torrent, what the add ignores without a word
//      (torrent_set: speed, ratio and idle limits), and its names;
//   3. the queue: the unfinished ones go to the end one by one, in their exported order;
//   4. the check (C40 X6, C65). Every torrent added with its .torrent is asked to check
//      (torrent_verify) once its renames are in, whatever the Then choice: Transmission's own
//      check on a paused add hashes nothing when the files are older than a few seconds
//      (#363), so it never counts. A link is asked only with "check files". A torrent is settled
//      once it is no longer checking and was seen checking, or is complete, or after a few
//      polls with none of the import's torrents checking. It starts (torrent_start) when it
//      is complete and was started at export, and stays paused otherwise. "leave them
//      stopped" starts nothing; it waits only while the setting is held off, for the
//      checks to end;
//   5. C64: the setting held off goes back on once none of the run's torrents is checking
//      (left as it is when someone turned it on meanwhile). A run stopped or failed while
//      one is still checking leaves it off, and the journal keeps it: a later run, or
//      putBackPartialNames(), puts it back.
//
// Names (C40 X6). Transmission adds a torrent under the .torrent's own names, and
// torrent_rename_path gives one part of a path a new name: the top folder first, then
// folders and files below it. That reaches every name that keeps its depth. What it can't
// reach is left as it is and the torrent stays stopped, named in `Outcome::misplaced`: a
// multi-file torrent without its top folder (qBittorrent's "NoSubfolder": Transmission has no
// such layout), a single file put in a folder of its own ("Subfolder"), a file moved to
// another folder, two folders made one.
//
// Renames never replace a file on the target's disk (C9; #64, #67): where this machine sees
// the daemon's folders (`localPathFor`), a rename whose old and new names are both there is
// not sent (Transmission would answer success and point at the other file), the torrent's
// later renames are dropped with it, and it is never started; `Outcome::refused` names it.
// Elsewhere the renames are sent, but for names that chase each other (2 to 1, 3 to 2), which go
// only where the files are seen under their first ones (C96 TR1; `chaseOnDisk`): else none is sent.
// Both hold for the save path and, while the daemon has one, its incomplete folder.
//
// Links (C40 X7). A record with a magnet is added by it (`filename`), paused, with its folder,
// labels and limits, and counted apart. Its file choices and renames can't be set before its
// details are there, so the journal keeps them (`Journal::links`), beyond the run and the
// file: `finishLinks`, called at a later start or poll, does them for every link whose
// details arrived, asks for its check and starts it if it is complete and was started.
//
// Shapes (C62 XC1, XC2 b, XC4; #257). A plan made with the .torrents' shapes leaves out what
// Transmission refuses (v2-only, a padding that repeats a name): `Outcome::cantAdd` names
// them, nothing is sent or journalled for them. A torrent with BEP-47 padding counts its pad
// files as files on a Transmission, and qBittorrent and Deluge never write them: before its
// add, where this machine sees its folder, the pad files are written zero-filled (sparse)
// under its top folder as the record names it (PaddingFiles: never over anything), so its
// check passes (`Outcome::padded`). Where the folder is out of sight, or a pad file is there
// with something else in it, it is added and kept stopped, short (`Outcome::shortHybrids`).
//
// What a Transmission can't keep (a seeding-time limit, the limit's action, automatic
// management, an incomplete folder of its own) is not sent; `Outcome::losses` counts it as
// the sheet did beforehand (C40 X5).
//
// A journal (TorrentsImportPlan::Journal, one file per server) records each torrent between
// its add and its last step, so a run that fails (the daemon gone) or is stopped leaves what
// was added, and the next run of the same file finishes those and adds the rest. A .torrent
// the daemon refuses is not such a failure: it is named in `errors` and the run goes on.
// Each add is in the journal before it is sent (`Journal::sending`), so one whose answer never
// comes is finished too, when the torrent there is that add's (`isSentAdd`; #387).

#include "core/LibraryCrossing.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/TorrentsImportPlan.hpp"

#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

namespace omaseed::core {

class ApiError;
class TorrentFile;
class TransmissionEngine;
class TransmissionRpc;

class TransmissionTorrentsImport : public QObject
{
    Q_OBJECT

public:
    static constexpr int kBatch = TorrentsImportPlan::kBatch;
    /// torrent_add requests on their way at once.
    static constexpr int kInFlight = 4;

    using PathRow = TorrentsImportPlan::PathRow;
    using Journal = TorrentsImportPlan::Journal;
    using Here = TorrentsImportPlan::Here;
    using Plan = TorrentsImportPlan::Plan;
    using Options = TorrentsImportPlan::Options;
    using Outcome = TorrentsImportPlan::Outcome;

    // ---- the pure half ---------------------------------------------------------------------

    /// The plan for a Transmission: TorrentsImportPlan's, with nothing to create first. With
    /// the .torrents' `shapes` (TorrentShapes::read, by record id), what Transmission can't
    /// add leaves `add` for `cantAdd` (C62 XC1), and each other torrent with padding that
    /// keeps its top folder gets its `pads` (C62 XC2 b, XC4). Without them, as before.
    static Plan plan(const TorrentsBackup::Contents &contents,
                     const Here &here,
                     const Journal &journal = Journal(),
                     const LibraryCrossing::Shapes &shapes = {});
    /// `record`'s labels as a Transmission takes them (C40 X4): its own for a Transmission's
    /// file; for a qBittorrent's the category, then the tags; a Deluge's one label.
    /// Transmission refuses a comma in a label, so one goes as a space; no label twice.
    static QStringList labelsHere(const TorrentsManifest &manifest, const TorrentRecord &record);
    /// What a Transmission can't keep of the torrents `plan` sends or finishes (C40 X5).
    static QList<LibraryCrossing::Loss> losses(const TorrentsBackup::Contents &contents,
                                               const Plan &plan);

    /// torrent_add's params for `record`: paused, into `savePath`, with `labels`; its
    /// .torrent (`metainfo`) with its file choices (a record's priorities are qBittorrent's:
    /// 0 not wanted, 6 and 7 high, 2 low, 1 normal), or its link when `metainfo` is empty.
    static QJsonObject addParams(const TorrentRecord &record,
                                 const QString &savePath,
                                 const QStringList &labels,
                                 const QByteArray &metainfo);
    /// The file choices of `priorities`, one per entry of the daemon's list, as torrent_add and
    /// torrent_set take them: `files_unwanted`, `priority_high`, `priority_low`, only the lists
    /// with files in them.
    static QJsonObject fileChoices(const QList<int> &priorities);
    /// What torrent_set takes of `record` that torrent_add ignores: its speed limits in the
    /// daemon's unit (`speedBytes` bytes), its ratio and idle limits (-2 the session's: not
    /// sent; -1 none; else its own). Empty when the record has none of them.
    static QJsonObject limitParams(const TorrentRecord &record, qint64 speedBytes);

    /// One torrent_rename_path: `path` as the daemon names it now, `name` its last part's new
    /// name.
    struct RenameStep
    {
        QString path;
        QString name;
        bool operator==(const RenameStep &other) const = default;
    };
    /// The renames that take a torrent's files from `current` to `wanted` (the same files,
    /// in the same order), folders before what is in them. Nothing when
    /// torrent_rename_path can't do it: a file at another depth or in another folder, two
    /// folders made one, a name already another's.
    static std::optional<QList<RenameStep>> renameSteps(const QStringList &current,
                                                        const QStringList &wanted);
    /// `steps` have names that chase each other, and one would, or could, move another file of the
    /// torrent: the files already have their new names, or `localBase` (the torrent's folder here)
    /// isn't seen (C96 TR1).
    static bool chaseOnDisk(const QList<RenameStep> &steps, const QString &localBase);
    /// The names `record` wants its files to have, given the daemon's `current` ones:
    /// TorrentsBackup::namesUnder its layout with its renames laid on. `parsed` is its
    /// .torrent, or null for a link, whose names are then the daemon's with the record's
    /// renames (TorrentsImportPlan::namesWanted).
    static std::optional<QStringList>
    namesWanted(const TorrentRecord &record, const TorrentFile *parsed, const QStringList &current);

    /// How many links `journalPath`'s journal keeps for finishLinks().
    static int linksWaiting(const QString &journalPath);

    // ---- the run ---------------------------------------------------------------------------

    /// Talks to `engine`'s wire; null for none.
    explicit TransmissionTorrentsImport(TransmissionEngine *engine, QObject *parent = nullptr);
    ~TransmissionTorrentsImport() override;

    void start(const TorrentsBackup::Contents &contents, const Plan &plan, const Options &options);
    /// C40 X7: finishes the links an earlier import added (the journal at
    /// `options.journalPath`) whose details have arrived since: their file choices and
    /// renames, a check, and a start for one that is complete and was started. Those still
    /// without details stay in the journal (`Outcome::linksWaiting`); those no longer on the
    /// daemon leave it. `finished` is emitted as for a run, `Outcome::finished` counting the
    /// links done. Uses `options`' journalPath, localPathFor, check and pollMs.
    void finishLinks(const Options &options);
    /// DECISIONS C64: whether `journalPath`'s journal holds the daemon's "Add .part to
    /// unfinished files" off for an import that was cut off.
    static bool holdsPartialNames(const QString &journalPath);
    /// DECISIONS C64: puts back the setting `journalPath`'s journal holds off, once no torrent
    /// on the daemon is checking: on again (OffAndBack), or left when it is on already
    /// (ChangedMeanwhile); either way the journal lets it go. Still checking, or the daemon
    /// not answering: StillOff, the journal keeps it. `partialNamesPutBack` says which, after
    /// the call returns. Does nothing while a run is on or when the journal holds nothing.
    void putBackPartialNames(const QString &journalPath);
    /// Stops after the requests on their way. What was added stays; the journal keeps the rest.
    /// A held setting is put back first when none of the run's torrents is checking (C64).
    void cancel();
    bool isBusy() const { return m_busy || m_closing; }

Q_SIGNALS:
    /// `phase` "adding" or "checking"; `done` of `total`.
    void progress(const QString &phase, int done, int total);
    void finished(const omaseed::core::TorrentsImportPlan::Outcome &outcome);
    /// putBackPartialNames()'s answer: only `outcome.partialNames` is set.
    void partialNamesPutBack(const omaseed::core::TorrentsImportPlan::Outcome &outcome);

private:
    /// One torrent between its add and its last step.
    struct Item
    {
        TorrentRecord record;
        QString hash;             ///< the daemon's (its v1 info hash)
        QString savePath;         ///< through the rows
        QStringList current;      ///< a link's files as the daemon names them (finishLinks)
        bool link = false;        ///< added by its link: its journal entry is in `links`
        bool namesAsked = false;  ///< the record renames something, or has another layout
        bool keepStopped = false; ///< a rename refused or its names misplaced: never started
        bool refused = false;     ///< a rename was refused: the later ones are dropped
        bool padded = false;      ///< its padding was written before its add (C62 XC2 b)
        bool shortOfPads = false; ///< its padding couldn't be written: stays stopped, short
    };
    /// What the check needs of a torrent once its steps are done.
    struct Tracked
    {
        QString id; ///< the record's, as the journal knows it
        bool started = false;
        bool keepStopped = false;
        bool link = false;
    };

    using Step = std::function<void(std::function<void()>)>;

    void next();
    void addBatch();
    void pumpAdds();
    void sendAdd(int index);
    /// #387: `m_plan.finish` without the torrents an unanswered add doesn't make the import's.
    void confirmSent();
    /// C62 XC2 b: `item`'s padding written under its top folder as the record wants it, as
    /// this machine sees it; `keepStopped` and `shortOfPads` when it can't be.
    void writePads(Item &item, const QByteArray &metainfo) const;
    void followUps(int at);
    void applyNames(const std::shared_ptr<Item> &item, std::function<void()> then);
    void settleFollowUp(const Item &item);
    void track(const Item &item);
    void readLinks();
    void moveQueue();
    /// Asks `hashes`' checks again, those not running now.
    void askLostChecks(const QStringList &hashes, std::function<void()> then);
    /// The daemon may have started again since the last poll: `hashes`' checks are asked again,
    /// and what this poll read is not taken (true).
    bool checksLost(const QStringList &hashes);
    void startCheck();
    void poll();
    /// C64: "leave them stopped" with the setting held: waits for `m_settling`'s checks.
    void settle();
    /// The run's end (done, cancel, fail): the held setting put back first when it can be.
    void finish();
    using PartialNames = TorrentsImportPlan::PartialNames;
    /// C64: `hashes` (or every torrent, with `all`) not checking, then the setting back on.
    void putBack(const QStringList &hashes, bool all, std::function<void(PartialNames)> then);
    /// The same for this run's own hold; the run then ends.
    void putHoldBack();
    bool closing(int generation) const { return m_closing && generation == m_generation; }
    void done();
    void fail(const QString &error);
    /// A failed call: the daemon gone ends the run (true); anything else is `what`'s error.
    bool failed(const ApiError &error, const QString &what);
    void runSteps(QList<Step> steps, std::function<void()> then);
    bool live(int generation) const { return m_busy && generation == m_generation; }
    void saveJournal();
    void begin(const Options &options);
    Item itemFor(int index);
    void emitFinished();
    static QJsonObject linkEntry(const Item &item, const QString &stage);

    QPointer<TransmissionRpc> m_rpc;
    TorrentsBackup::Contents m_contents;
    Plan m_plan;
    Options m_options;
    Outcome m_outcome;
    Journal m_journal;
    std::unique_ptr<QFile> m_file;
    QList<int> m_order;  ///< plan.add + plan.magnets, queue order first
    QList<int> m_late;   ///< duplicates of an add an earlier run never heard back from (#387)
    QList<int> m_batch;  ///< record indexes of the batch on its way, not yet sent
    QList<Item> m_items; ///< the batch's torrents that were added: their steps are next
    QList<QPair<int, QString>> m_queued; ///< exported place and hash: to the queue's end, in order
    QHash<QString, Tracked> m_byHash;
    QStringList m_checking; ///< hashes the check waits for
    QSet<QString> m_seenChecking;
    QStringList m_runHashes; ///< every torrent this run added or finished (not links)
    QStringList m_settling;  ///< C64: unchecked ones whose own check is waited for
    /// The daemon's incomplete folder, "" while it is off; read before the first rename.
    std::optional<QString> m_incompleteDir;
    bool m_checksLost = false; ///< the daemon has another session id: a restart, maybe
    QTimer m_pollTimer;
    qint64 m_speedBytes = 1000;
    int m_step = 0;
    int m_next = 0;
    int m_inFlight = 0;
    int m_quietPolls = 0; ///< polls in a row with none of `m_checking` checking
    int m_checkTotal = 0;
    int m_generation = 0;
    bool m_busy = false;
    bool m_adding = false;
    bool m_linksOnly = false;  ///< a finishLinks() run
    bool m_holding = false;    ///< C64: the journal holds the setting off, this run puts it back
    bool m_holdAll = false;    ///< an earlier run's hold: waits for every torrent on the daemon
    bool m_turningOff = false; ///< the hold's session_set isn't answered yet
    bool m_settleOnly = false; ///< the poll timer runs settle()
    bool m_closing = false;    ///< putting the setting back, the run's own steps over
};

} // namespace omaseed::core
