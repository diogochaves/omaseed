#pragma once

// TorrentFilterModel — the rail and the search box, as a proxy over TorrentModel.
//
// The five filters (status group, category, tag, tracker host, free text) are ANDed. The
// category, tag and tracker filters are three-valued: unset means "any", and a set-but-empty
// string means "the torrents with none" — the rail's `none` row (spec §1).
//
// Two more narrow it for a folder's move (board 42, DECISIONS C15 M1, M10): `folder`, a save
// path, keeps the torrents saved there or below it ("" is any); `onlyHashes`, when not empty,
// keeps those torrents only (a move's "show").
//
// A tracker row lists every torrent that has any announce URL on that host — the same
// membership TrackerModel counts for the rail, and what qBittorrent's own WebUI filters on
// — not only the torrents whose current tracker is on it. The trackerless row lists the
// torrents with no tracker at all (`trackers_count == 0`, qBittorrent 5's rule and the one
// FilterCounts counts with); one whose trackers all fail stays under its hosts only.
// Without a TrackerModel attached (tests), a host row falls back to the current tracker's
// host.
//
// Sorting is a total order: the chosen role first, then name, then hash. Without the
// tie-break, two rows with the same speed would swap places on every 1.5 s poll.
//
// The sort is dynamic, and Qt re-sorts per dataChanged(): a poll that moves the sorted value
// of scattered rows (sorted by speed, many torrents busy) would re-sort, and send the table a
// layoutChanged(), once per run of changed rows. TorrentModel brackets a poll's runs, so when
// they reorder rows across more than one run, the proxy holds the dynamic sort through them
// and sorts once after (#48). A poll that leaves the order alone goes through Qt as before.
// Most rows tie on a live value (idle at 0 B/s), so the name tie-break reads a cached rank
// instead of collating two names per comparison.
//
// `holdOrder` (#51 D9) holds the row order while the pointer is over the table's rows, so a
// live re-sort never moves a row between a look and a click. The sort stays dynamic (rows
// still enter and leave the filter, and values still change): lessThan() reads each row's
// place when the hold began, by hash, so Qt's own re-sort finds nothing out of place. A
// torrent new to the library (an add) takes its sorted place among the held rows at once,
// right after the last held row the live order puts before it (DECISIONS C20, #124: never at
// the end first); one already in the library that newly matches the filter goes below the
// held ones. A poll's bracket above composes with it: its one sort reads the held places
// too. Letting go sorts once, like the bracket. An explicit change (sort role or order,
// filter text, a rail scope) applies at once: the rows sort afresh and the hold starts again
// from there.
//
// The rail's five questions (DECISIONS C24 H2, board 46) are the first filter: `question`
// keeps the torrents that answer one, AnyQuestion all of them (the library). They are
// disjoint, in this order: needs you (in error, missing files, or a problem or failure in the
// log), landed today (complete, finished since local midnight), resting (stopped), then giving
// back (complete) or arriving (not yet). "Today" is a LocalDay's; at its midnight the rows
// are filtered again.
//
// Every state the rail used to list stays in the text (C24 H2): `is:stalled` keeps the
// stalled torrents, `is:` taking the StatusFilter rows' words (isWords()) or a prefix only one
// of them has. Several are ANDed. An empty or shared prefix narrows nothing yet, so the list
// does not empty while one is typed; a word no state starts with stays a word of the query.
//
// `seeds:` (DECISIONS C58 SB7) names swarm healths: `well`, `thin`, `alone`, `nocount`,
// `unknown`, `incomplete` (seedsWords()), each SpaceSums::healthOf() at kSpaceThinBelow, as
// Space paints it. Several make a set a row is in one of (a torrent has one health); the set
// ANDs with `is:` and the rest. Only a whole word narrows: a part of one (`seeds:al`) narrows
// nothing yet, and a word none starts with stays a word of the query.
//
// The text is matched by words (DECISIONS C22, #125, through SearchWords): a torrent shows
// when every word of the query appears in its name, category or tags, folded the same way
// (`.`, `_`, `-` and spaces are one space), or when the query is a prefix of its hash, as
// typed. While a query is typed the rows are ranked before the sort role: the whole query as
// a phrase in the name first, then its words in order, then in any order. A hash prefix
// ranks with the phrases. Clearing the query brings the plain sort back.
//
// The rows display groups the library under the five questions (DECISIONS C24 H3, board 46)
// and space by folder (board 51 D12 a, C32): `groupBy` puts each group's rows in one run, the
// questions in the rail's order with the sort above inside each, the folders (save paths) the
// largest first with their torrents the largest first, whatever the sort (size is space's
// order: the map is laid out from it).
// `groups` lists the runs, each with its title, first row, count and short line
// (ScopeSentence::groupLine()). A torrent whose group changes (a download lands, an error
// comes) always ends in one sort, so a ListView's section heads never go stale, and its new
// group is taken even under a held order (#51 D9). The proxy answers a row's question and
// group, and the rows display's words (core/RowWords), as roles of its own; whenever a source
// role of a row changes, a second dataChanged names those roles too.

#include "core/FolderModel.hpp"
#include "core/RowWords.hpp"
#include "core/ScopeSentence.hpp"
#include "core/SearchWords.hpp"
#include "core/Torrent.hpp"

#include <QCollator>
#include <QHash>
#include <QItemSelectionModel>
#include <QPointer>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QString>
#include <QVariant>

#include <functional>
#include <optional>

namespace omaseed::core {

class LocalDay;
class TorrentModel;
class TrackerModel;

class TorrentFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(StatusFilter statusFilter READ statusFilter WRITE setStatusFilter NOTIFY
                   statusFilterChanged)
    Q_PROPERTY(Question question READ question WRITE setQuestion NOTIFY questionChanged)
    Q_PROPERTY(QVariant category READ category WRITE setCategory RESET clearCategory NOTIFY
                   categoryChanged)
    Q_PROPERTY(QVariant tag READ tag WRITE setTag RESET clearTag NOTIFY tagChanged)
    Q_PROPERTY(
        QVariant tracker READ tracker WRITE setTracker RESET clearTracker NOTIFY trackerChanged)
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)
    Q_PROPERTY(QStringList onlyHashes READ onlyHashes WRITE setOnlyHashes NOTIFY onlyHashesChanged)
    Q_PROPERTY(int sortRole READ sortRole WRITE setSortRole NOTIFY sortRoleChanged)
    Q_PROPERTY(
        QString sortRoleName READ sortRoleName WRITE setSortByRoleName NOTIFY sortRoleChanged)
    Q_PROPERTY(Qt::SortOrder sortOrder READ sortOrder WRITE setSortOrder NOTIFY sortOrderChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool holdOrder READ holdOrder WRITE setHoldOrder NOTIFY holdOrderChanged)
    Q_PROPERTY(GroupBy groupBy READ groupBy WRITE setGroupBy NOTIFY groupByChanged)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(QStringList groupOrder READ groupOrder WRITE setGroupOrder NOTIFY groupOrderChanged)
    Q_PROPERTY(
        QStringList hiddenGroups READ hiddenGroups WRITE setHiddenGroups NOTIFY hiddenGroupsChanged)
    Q_PROPERTY(SpaceBy spaceBy READ spaceBy WRITE setSpaceBy NOTIFY spaceByChanged)
    Q_PROPERTY(int spaceThinBelow READ spaceThinBelow CONSTANT)

public:
    /// The rail's status rows (spec §1 Fig. 1), All first.
    enum StatusFilter {
        All,
        Downloading,
        Seeding,
        Completed,
        Stopped,
        Active,
        Stalled,
        Checking,
        Errored,
    };
    Q_ENUM(StatusFilter)

    /// DECISIONS C24 H2: the rail's questions, in its order; AnyQuestion is the library.
    enum Question {
        AnyQuestion,
        NeedsYou,
        Arriving,
        LandedToday,
        GivingBack,
        Resting,
    };
    Q_ENUM(Question)

    /// DECISIONS C24 H3: the rows display groups by question, space by folder (C32 D12 a),
    /// the table not at all.
    enum GroupBy {
        NoGroups,
        ByQuestion,
        BySpace,
    };
    Q_ENUM(GroupBy)

    /// DECISIONS C58 SB1: what Space groups by, the folder (save path), the drive under it
    /// (setDriveOf(); a folder with none known is `elsewhere`) or the tracker (C52 S3's host,
    /// core/SpaceSums::trackerOf, with the rail's TrackerModel). Only BySpace reads it.
    enum SpaceBy {
        SpaceByFolder,
        SpaceByDrive,
        SpaceByTracker,
    };
    Q_ENUM(SpaceBy)

    /// The roles the proxy answers itself, past TorrentModel's.
    enum Role {
        QuestionRole = Qt::UserRole + 500, ///< the Question the row answers, an int
        GroupRole,                         ///< its group's key under groupBy ("" for none)
        RowFactRole,                       ///< RowWords::fact
        RowCaptionRole,                    ///< RowWords::caption
        RowCaptionAlertRole,               ///< RowWords::captionAlert, a bool
        RowSentenceRole,                   ///< RowWords::sentence
        RowMetaRole,                       ///< RowWords::meta
        RowFixRole,                        ///< RowWords::fix
        RowFixActionRole,                  ///< RowWords::fixAction
        MonogramRole,                      ///< RowWords::monogram of the name
        /// Its swarm's health (DECISIONS C58 SB5): SpaceSums::healthOf() at kSpaceThinBelow,
        /// "wellSeeded", "thin", "alone", "notCounted", "unknown" or "incomplete".
        SpaceHealthRole,
        SpaceFactRole, ///< RowWords::spaceFact for that health, Space's health paint
    };
    Q_ENUM(Role)

    explicit TorrentFilterModel(QObject *parent = nullptr);

    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    StatusFilter statusFilter() const { return m_statusFilter; }
    void setStatusFilter(StatusFilter filter);

    Question question() const { return m_question; }
    void setQuestion(Question question);

    /// Where "today" comes from, for LandedToday; not owned. Without one, the system clock
    /// at each pass, and nothing re-filters at midnight.
    void setDay(LocalDay *day);

    /// The question `torrent` answers. `logged`: the log holds a problem or a failure for it
    /// (TorrentModel::hasLoggedTrouble()); `dayStartMSecs`: local midnight, today.
    static Question questionOf(const Torrent &torrent, bool logged, qint64 dayStartMSecs);
    /// The words `is:` takes: the StatusFilter rows', All's aside.
    static QStringList isWords();
    /// The StatusFilter `word` names, whole or by a prefix only it has (case-insensitive);
    /// All when none or several do.
    static StatusFilter statusFilterForWord(QStringView word);
    /// The words `seeds:` takes, in SpaceSums::healths()' order (C58 SB7).
    static QStringList seedsWords();
    /// The health (SpaceSums::healths()) `word` names, whole and case-insensitive; "" when none.
    Q_INVOKABLE static QString healthOfSeedsWord(const QString &word);
    /// The `seeds:` word for a health ("wellSeeded" → "well"); "" for none.
    Q_INVOKABLE static QString seedsWordOfHealth(const QString &health);
    /// C58 SB6: where a drive group goes in the rail. The deepest row `isRow` knows (a heading
    /// or a folder) at or above every one of `folders` (the drive's save paths, as the server
    /// writes them) and under "/"; "" when there is none.
    static QString drivePlaceOf(const QStringList &folders,
                                const std::function<bool(const QString &)> &isRow);
    /// drivePlaceOf() for Space's group `key` (SpaceByDrive), its rows' save paths against the
    /// rail's `folders`; "" when the rail has no place for it.
    Q_INVOKABLE QString drivePlace(const QString &key, omaseed::core::FolderModel *folders) const;

    QVariant category() const;
    void setCategory(const QVariant &category);
    Q_INVOKABLE void clearCategory();

    QVariant tag() const;
    void setTag(const QVariant &tag);
    Q_INVOKABLE void clearTag();

    QVariant tracker() const;
    void setTracker(const QVariant &tracker);
    Q_INVOKABLE void clearTracker();

    /// The rail's tracker rows, whose membership the tracker filter follows.
    void setTrackerModel(TrackerModel *model);

    QString text() const { return m_text; }
    void setText(const QString &text);

    QString folder() const { return m_folder; }
    void setFolder(const QString &folder);

    QStringList onlyHashes() const { return m_onlyHashes; }
    void setOnlyHashes(const QStringList &hashes);

    int sortRole() const { return m_sortRole; }
    void setSortRole(int role);
    QString sortRoleName() const;
    Q_INVOKABLE void setSortByRoleName(const QString &roleName);

    Qt::SortOrder sortOrder() const { return m_sortOrder; }
    void setSortOrder(Qt::SortOrder order);

    int count() const { return rowCount(); }

    /// While true, the rows keep the order they had when it was set (see the header).
    bool holdOrder() const { return m_holdOrder; }
    void setHoldOrder(bool hold);

    GroupBy groupBy() const { return m_groupBy; }
    void setGroupBy(GroupBy groupBy);

    /// DECISIONS C49 LY5 a: the rows display's groups in the layout's order (`rows.order`,
    /// LayoutBlocks::rowsGroups()' names: `landed` is LandedToday, #288 build call 2). Only
    /// ByQuestion reads it; a group it leaves out keeps the questions' order after those
    /// named, and an empty list is that order.
    QStringList groupOrder() const { return m_groupOrder; }
    void setGroupOrder(const QStringList &order);
    /// C49 LY4 a: the groups the layout hides (`rows.hidden`, the same names). Under
    /// ByQuestion, while no question is picked, their rows are left out of the rows display
    /// only: the table never groups, and the counts, the scope's facts and the rail read the
    /// library, not this. Needs you is never hidden (the guard).
    QStringList hiddenGroups() const { return m_hiddenGroups; }
    void setHiddenGroups(const QStringList &hidden);
    /// The Question a layout's group name stands for, AnyQuestion for none.
    static Question questionOfGroup(const QString &name);

    SpaceBy spaceBy() const { return m_spaceBy; }
    void setSpaceBy(SpaceBy spaceBy);
    /// C58 SB8, C52 S2: each folder's drive (its mount point), by the folder as
    /// SharedData::normalize() writes the server's save path; a folder missing from it groups
    /// as elsewhereKey() under SpaceByDrive. Re-sorts when it changes what is shown.
    void setDriveOf(const QHash<QString, QString> &driveOf);
    QHash<QString, QString> driveOf() const { return m_driveOf; }
    /// The drive key of a folder this machine can't see: "elsewhere" (AgentSpace kElsewhere).
    static QString elsewhereKey();

    /// The server's engine by name ("Transmission"), who the rows' sentences name (C25 K24);
    /// "" is qBittorrent.
    QString engineName() const { return m_engineName; }
    void setEngineName(const QString &name);
    /// The groups in the rows' order, `[{key, title, first, count, line, question, bytes}]`;
    /// empty while nothing groups. `question` is the group's Question (ByQuestion) or
    /// AnyQuestion; `bytes` its torrents' size (ScopeFacts::bytes). BySpace adds what Space
    /// lays out (C58 SB11, #314), flat lists made once per poll: `drawn` (the rows of its
    /// torrents at or over kSpaceSmallShare of `bytes`, in order), `drawnSizes` (their sizes),
    /// `drawnBytes` (their sum), `small` (the other rows), `health`, the bytes and counts
    /// by swarm health (core/SpaceSums: `{wellSeeded: {count, bytes}, …}`), `by` ("folder",
    /// "drive", "tracker") and `private` (by tracker: every torrent on it is, C58 SB9).
    QVariantList groups() const { return m_groups; }
    /// Under this share of its group a torrent is a chip, not a block (C32 D12); mirrors
    /// Theme.spaceSmallShare, which Space uses for the groups themselves.
    static constexpr double kSpaceSmallShare = 0.01;
    /// A group's largest this many are blocks even under that share, unless one is under the
    /// share of the group's largest (C58 SB2 b, assumed, #352).
    static constexpr int kSpaceAlwaysDrawn = 8;
    /// Thin ends here (C58 SB4: fixed, as `omaseed space`'s default, AgentWords).
    static constexpr int kSpaceThinBelow = 10;
    int spaceThinBelow() const { return kSpaceThinBelow; }
    /// The key GroupRole gives a question: "needsYou", "arriving", "landedToday",
    /// "givingBack", "resting"; "" for AnyQuestion.
    static QString questionKey(int question);

    /// What the rail's scope holds, for the title bar's sentence (core/ScopeSentence): every
    /// filter but the words (the text and its `is:`), so the sentence names the place and the
    /// filter tool counts what the words leave of it. One pass over the library.
    ScopeFacts scopeFacts() const;

    /// The proxy row showing `hash`, or -1.
    Q_INVOKABLE int rowOfHash(const QString &hash) const;
    /// The question `hash` answers now, whatever the filters (AnyQuestion when the library
    /// lacks it): the outcome strip's "show" names where its torrents went (DECISIONS C30 F9).
    Q_INVOKABLE int questionOfHash(const QString &hash) const;
    /// The row's words for `hash` (RowWords, as the rows display says them), whatever the
    /// filters: the details' head says the same fact and sentence (DECISIONS C24 H6). Empty
    /// words when the library lacks it.
    RowWords wordsOfHash(const QString &hash) const;
    /// `hash` is in the rail's scope, the filter's words aside (inScope()): a row the words
    /// alone hide. False when the library lacks it.
    Q_INVOKABLE bool hashInScope(const QString &hash) const;
    /// The hash on proxy row `row`, or an empty string.
    Q_INVOKABLE QString hashAt(int row) const;
    /// Selects rows `from` to `to` (either order, clamped) in `selection`, a selection model
    /// over this proxy, as one range: one selectionChanged instead of one per row. The table's
    /// per-row loop froze the window for seconds on a 3,450-torrent library (ctrl+a), long
    /// enough for Hyprland's "not responding". Added to what is selected, or with `replace`
    /// in its place (a shift+click), still in one selectionChanged.
    Q_INVOKABLE void
    selectRows(QItemSelectionModel *selection, int from, int to, bool replace = false) const;

    /// The flag a StatusFilter stands for; StatusGroup::NoGroup for All.
    static StatusGroup groupFor(StatusFilter filter);

    void setSourceModel(QAbstractItemModel *model) override;

protected:
    /// The rail's filters alone (status, question, a move's hashes, folder, category, tag,
    /// tracker): what scopeFacts() counts, and filterAcceptsRow() narrows by the words.
    bool inScope(const Torrent &torrent, const TorrentModel &source, qint64 dayStart) const;
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

Q_SIGNALS:
    void statusFilterChanged();
    void questionChanged();
    void categoryChanged();
    void tagChanged();
    void trackerChanged();
    void textChanged();
    void folderChanged();
    void onlyHashesChanged();
    void sortRoleChanged();
    void sortOrderChanged();
    void countChanged();
    void holdOrderChanged();
    void groupByChanged();
    void groupsChanged();
    void groupOrderChanged();
    void hiddenGroupsChanged();
    void spaceByChanged();

private:
    void refilter();
    void resort();
    /// An explicit filter change (text, status, category, tag, tracker): a re-filter, and
    /// while the order is held, a fresh sort first and a new hold after.
    void applyFilterChange();
    /// Every row sorted once, now: one layoutChanged.
    void sortNow();
    /// Notes every shown row's place, by hash, for the held order, and every torrent the
    /// library holds, so a later one is known as new.
    void freezeOrder();
    /// Lets go of the held order (the places, the new rows' slots, the library then).
    void dropHeldOrder();
    /// Source row `sourceRow`'s place in the held order: its own when it was shown at the
    /// hold, a slot after the held row it follows in the live order when it is new to the
    /// library (C20), and below every held row when it only newly matches the filter.
    double heldPlace(int sourceRow) const;
    /// The live order, as lessThan() reads it without a hold (ascending).
    bool liveLessThan(const QModelIndex &left, const QModelIndex &right) const;
    /// Reloads m_trackerHashes for the current tracker filter; true when it changed.
    bool reloadTrackerHashes();
    /// Whether the tracker filter goes by TrackerModel membership rather than the host of
    /// the current tracker.
    bool usesTrackerMembership() const;
    /// TorrentModel::runsAboutToBeAnnounced(): holds the dynamic sort when the runs would
    /// re-sort more than once.
    void holdSortFor(const QList<int> &rows, const QList<int> &roles);
    /// TorrentModel::runsAnnounced(): one sort, and a re-filter if a held row's filter moved.
    void releaseSort();
    /// Whether source row `sourceRow`, mapped, no longer sits between its proxy neighbours.
    bool outOfOrder(int sourceRow) const;
    /// Source row `sourceRow`'s place in the name-then-hash order, built on first use after
    /// rows came, went or were renamed.
    int nameRank(int sourceRow) const;
    /// Source row `sourceRow`'s SearchWords::Rank against the query, cached per row.
    int matchRank(int sourceRow) const;
    /// -1, 0 or 1: `left` against `right`, two values of the sort role.
    int compareValues(const QVariant &left, const QVariant &right) const;
    /// Source row `sourceRow`'s group key under m_groupBy.
    QString groupKeyOf(const Torrent &torrent, int question) const;
    /// <0, 0 or >0: `left`'s group before, with or after `right`'s (two source indexes).
    int compareGroups(const QModelIndex &left, const QModelIndex &right) const;
    /// Re-reads the groups from the rows: m_groups (signalled when it changed) and each shown
    /// torrent's key in m_groupOf.
    void rebuildGroups();
    /// rebuildGroups() if rows came or went since the last one. Never from the proxy's own
    /// rowsInserted or rowsRemoved: it may sort, and Qt is then still in its loop (#375).
    void rebuildPendingGroups();
    /// BySpace's order: each group's bytes among the rows shown.
    QHash<QString, qint64> spaceBytesShown() const;
    /// A torrent's BySpace key under m_spaceBy: its folder, its drive or its tracker's host.
    QString spaceKeyOf(const Torrent &torrent) const;
    /// C52 S3's host for a torrent's current tracker URL, parsed once per URL.
    QString hostOfUrl(const QString &url) const;
    /// SpaceByTracker: m_hostFallback again from the rail's TrackerModel; true when it changed.
    bool reloadHostFallback();
    /// BySpace's keys may have moved for every row (a new grouping, drives, trackers): one
    /// sort with the new sizes, then the groups.
    void regroupSpace();
    /// Source rows `first` to `last` changed: a shown torrent whose group moved asks for a
    /// sort, now or when the poll's runs end.
    void noteGroupChanges(int first, int last);
    /// Every row's question, group and words may have changed (a day, a problem).
    void regroupAll();
    void dropNameRanks()
    {
        m_nameRanks.clear();
        m_matchRanks.clear();
    }

    /// Whether a row's question decides whether it shows: a picked question, or groups the
    /// layout hides (setHiddenGroups()).
    bool filtersByQuestion() const { return m_question != AnyQuestion || hidesGroups(); }
    bool hidesGroups() const
    {
        return m_groupBy == ByQuestion && m_question == AnyQuestion && !m_hiddenQuestions.isEmpty();
    }
    /// A question's place among the groups (setGroupOrder()).
    int groupRank(Question question) const;

    StatusFilter m_statusFilter = All;
    Question m_question = AnyQuestion;
    QStringList m_groupOrder;
    QStringList m_hiddenGroups;
    /// m_groupOrder as each Question's place, by the Question's value; empty is the enum's.
    QList<int> m_questionRanks;
    QSet<int> m_hiddenQuestions;
    QPointer<LocalDay> m_day;
    /// The text's `is:` words, as groups a row must all be in.
    StatusGroups m_isGroups;
    /// The text's `seeds:` words, as the healths a row must be one of (C58 SB7); empty is any.
    QSet<QString> m_seedsHealths;
    /// The text without its `is:` words: what the name, category, tags and hash meet.
    QString m_queryText;
    /// Local midnight in ms since the epoch, for one filter pass (m_day's, or the clock's).
    qint64 dayStartMSecs() const;
    /// The words of source row `at`, which answers `question`.
    RowWords wordsAt(const TorrentModel &source, const QModelIndex &at, int question) const;
    std::optional<QString> m_category;
    std::optional<QString> m_tag;
    std::optional<QString> m_tracker;
    QPointer<TrackerModel> m_trackerModel;
    QSet<QString> m_trackerHashes; ///< the filtered host's torrents, from m_trackerModel
    QString m_text;
    /// m_text, folded.
    SearchWords::Query m_query;
    QString m_folder; ///< normalised; "" is any
    QStringList m_onlyHashes;
    QSet<QString> m_onlyHashSet;
    int m_sortRole = 0; ///< resolved to TorrentModel::NameRole on the first setSourceModel
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    QCollator m_collator;
    QList<double> m_heldKeys;       ///< the sort role by source row, in releaseSort()
    mutable QList<int> m_nameRanks; ///< by source row; empty until a tie-break needs it
    /// By source row, -1 not yet known; used while a query is typed.
    mutable QList<qint8> m_matchRanks;
    QList<QMetaObject::Connection> m_sourceConnections;
    QHash<QString, int> m_heldPlaces; ///< the held order: proxy row by hash, while holdOrder
    QSet<QString> m_heldLibrary;      ///< every torrent in the library when the hold began
    mutable QHash<QString, double> m_heldSlots; ///< new torrents' places, found on first use
    bool m_holdOrder = false;
    GroupBy m_groupBy = NoGroups;
    QString m_engineName;
    QVariantList m_groups;
    QHash<QString, QString> m_groupOf; ///< each shown torrent's group key, by hash
    /// BySpace: each folder's bytes among the rows shown, as the last rebuildGroups() found
    /// them; compareGroups() orders the folders by them.
    QHash<QString, qint64> m_spaceBytes;
    bool m_spaceResorting = false; ///< rebuildGroups() is sorting for new folder sizes
    SpaceBy m_spaceBy = SpaceByFolder;
    QHash<QString, QString> m_driveOf; ///< SpaceByDrive: normalised folder → drive root
    /// SpaceByTracker: C52 S3's fallback host by hash (SpaceSums::fallbackHosts), for a
    /// torrent with no current tracker.
    QHash<QString, QString> m_hostFallback;
    mutable QHash<QString, QString> m_hostOfUrl; ///< hostOfUrl()'s answers
    bool m_inRuns = false; ///< between runsAboutToBeAnnounced and runsAnnounced
    bool m_regroupPending = false;
    bool m_rebuildPending = false; ///< rows came or went since the last rebuildGroups()
    bool m_sortHeld = false;
    bool m_refilterAfterHold = false;
};

} // namespace omaseed::core
