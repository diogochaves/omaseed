#pragma once

// TorrentModel — one row per torrent, keyed by hash, in arrival order.
//
// An engine's sync sends every torrent once and then only the torrents (and inside them only
// the fields) that moved, as TorrentPatches (SyncDelta). applyPartial() therefore never
// resets: it merges, emits one dataChanged() per contiguous run of touched rows, and only
// removes what the delta names.
//
// Rows are appended in the order they arrive and never reordered — qBittorrent's full update
// comes out of a JSON object, which iterates by key, so its rows are in hash order; sorting
// belongs to TorrentFilterModel, so a sort change costs nothing here and row indices stay
// stable for the views that remember a cursor.

#include "core/Torrent.hpp"
#include "core/engines/TorrentPatch.hpp"

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <limits>
#include <optional>

namespace omaseed::core {

class TorrentModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        HashRole = Qt::UserRole + 1,
        NameRole,
        CategoryRole,
        TagsRole,
        TagsTextRole,
        SizeRole,
        SizeTextRole,
        TotalSizeRole,
        ProgressRole,
        ProgressTextRole,
        ProgressPercentRole,
        StateRole,
        StateTextRole,
        StateColorRoleRole, ///< the Theme colour role name, e.g. "stateDownloading"
        StatusGroupsRole,
        DlspeedRole,
        DlspeedTextRole,
        UpspeedRole,
        UpspeedTextRole,
        EtaRole,
        EtaTextRole,
        EtaLongTextRole,
        NumSeedsRole,
        NumCompleteRole,
        NumLeechsRole,
        NumIncompleteRole,
        SeedsPeersTextRole,
        RatioRole,
        RatioTextRole,
        SavePathRole,
        ContentPathRole,
        AddedOnRole,
        AddedOnTextRole,
        CompletionOnRole,
        CompletionOnTextRole,
        TrackerRole,
        TrackerHostRole,
        TrackersCountRole,
        HasTrackerErrorRole,
        IsPrivateRole,
        PriorityRole,
        SeqDlRole,
        FirstLastPiecePrioRole,
        DlLimitRole,
        UpLimitRole,
        RatioLimitRole,
        SeedingTimeLimitRole,
        InactiveSeedingTimeLimitRole,
        ShareLimitActionRole,
        AvailabilityRole,
        AmountLeftRole,
        CompletedRole,
        DownloadedRole,
        UploadedRole,
        TimeActiveRole,
        TimeActiveTextRole,
        SeedingTimeRole,
        SeedingTimeTextRole,
        InfohashV1Role,
        InfohashV2Role,
        /// The table's Hash column, never blank (#404): the v1 hash, else the v2 one, else the
        /// engine's id, as `Y` copies (Q14). Deluge's list says neither hash.
        HashTextRole,
        MagnetUriRole,
        // The table's optional columns (docs/10 §4): a display text for fields that only
        // had a raw role, the raw role still being what the header sorts by.
        TotalSizeTextRole,
        DownloadedTextRole,
        UploadedTextRole,
        AmountLeftTextRole,
        AvailabilityTextRole,
        DlLimitTextRole,
        UpLimitTextRole,
        PriorityTextRole,
        SeedsTextRole,        ///< "21 (1 204)": connected, then the swarm
        PeersTextRole,        ///< "42 (88)"
        AddedOnShortTextRole, ///< "today 10:41", without `AddedOnTextRole`'s "added"
        LastActivityRole,
        LastActivityTextRole,
        TorrentRole, ///< the whole value, for code that wants more than one field
        // docs/28 (#54): why an errored torrent is in error, from qBittorrent's log. Not in
        // maindata: ProblemLog sets them with setProblem().
        ProblemRole,     ///< TorrentProblem::toMap(), or an empty map
        StatusCauseRole, ///< the Status column's short cause ("no access"), or empty
        // docs/32 (#55): a move, rename or part file that failed while the torrent kept
        // working. ProblemLog sets it with setFailure().
        FailureRole, ///< TorrentFailure::toMap(), or an empty map
        // DECISIONS C20 (#142): in error and stopped (setErrorStops()).
        ErrorStoppedRole,
        /// docs/44 D13: its problem is a stuck move (a working torrent whose status cell
        /// reads "move failed" in the error colour).
        StuckMoveRole,
        /// C25 K24: in error, and the engine, asked, said it isn't stopped (Deluge after a
        /// resume: `paused` false, still Error). setErrorStops()'s `asked` less its stops.
        ErrorRunningRole,
    };
    Q_ENUM(Role)

    explicit TorrentModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_rows.size()); }

    /// -1 when the hash is not in the model.
    Q_INVOKABLE int indexOfHash(const QString &hash) const;
    /// A default-constructed Torrent when the hash is unknown.
    const Torrent &torrent(const QString &hash) const;
    const Torrent &torrentAt(int row) const;
    QStringList hashes() const;

    /// Replaces everything with `torrents` (a full delta's).
    void applyFullUpdate(const QList<TorrentPatch> &torrents);
    /// Merges a partial delta: new hashes are appended, known ones merged field by field, and
    /// the hashes in `removed` dropped.
    void applyPartial(const QList<TorrentPatch> &torrents, const QStringList &removed = {});
    void clear();

    /// docs/28: what ProblemLog worked out for `hash` from the server's log (TorrentProblem::
    /// toMap()); an empty map takes it away. Emits dataChanged() for ProblemRole and
    /// StatusCauseRole on that row only, then problemsChanged(). A removed torrent, a full
    /// update and clear() drop every problem with the rows.
    void setProblem(const QString &hash, const QVariantMap &problem);
    QVariantMap problem(const QString &hash) const { return m_problems.value(hash); }
    /// docs/32: the failure ProblemLog shows for `hash` (TorrentFailure::toMap()), the same
    /// way: dataChanged() for FailureRole, then problemsChanged(); dropped with the row.
    void setFailure(const QString &hash, const QVariantMap &failure);
    QVariantMap failure(const QString &hash) const { return m_failures.value(hash); }
    /// DECISIONS C24 H2: what the log says about `hash` makes it need you: a problem (an
    /// error's cause, a stuck move) or a failure that left it working.
    bool hasLoggedTrouble(const QString &hash) const
    {
        return m_problems.contains(hash) || m_failures.contains(hash);
    }

    /// docs/DECISIONS.md C20 (#107, #142): the errored torrents that are stopped. qBittorrent
    /// ranks the error above the stop and reports `state: error` either way; its `stopped`
    /// filter is what tells, and SyncEngine reads it after each sync while a torrent is in
    /// error. maindata never carries it, so a full update keeps it. While one of them is in
    /// error, its Status column reads "stopped" (StatusCauseRole) in the error colour
    /// (ErrorStoppedRole). Emits dataChanged() on the rows that changed, then
    /// problemsChanged(). `asked` is the errored torrents the engine was asked about: those
    /// of them not stopped run in error (ErrorRunningRole).
    void setErrorStops(const QSet<QString> &hashes, const QSet<QString> &asked = {});
    /// Whether `hash` is in error and in the set setErrorStops() was given.
    bool isErrorStopped(const QString &hash) const;
    /// C25 K24 (board 47 §F): the engine pauses a torrent in error (Deluge), so the Status
    /// column says "paused" where it says "stopped". Off until told.
    void setErrorPauses(bool pauses);

    /// DECISIONS C88 PE1: an error, a check and a move hide whether a torrent is stopped. On
    /// qBittorrent the `stopped` filter tells it of one in error, but a recheck of a stopped
    /// torrent takes it off that filter for as long as it checks, and for good when it ends in
    /// error (research/415-point-in-error, `askederror`). So what each read before is kept: true
    /// stopped, false running, nothing when it was never seen. setErrorStops() and noteStopped()
    /// say it too; a start sent (noteStarted) forgets it.
    std::optional<bool> stoppedUnder(const QString &hash) const;
    void noteStopped(const QStringList &hashes);
    void noteStarted(const QStringList &hashes);
    /// The torrents kept as stopped under what they read, to be given back after a restart
    /// (setStopsUnder, in the place of all that is kept).
    QSet<QString> stopsUnder() const;
    void setStopsUnder(const QStringList &hashes);
    /// Whether `phase` hides a stop.
    static bool hidesStop(TorrentPhase phase);

    /// What the last applyFullUpdate(), applyPartial() or clear() did (#36), so code that keeps
    /// its own state per torrent can follow the rows a poll touched instead of walking the
    /// library. An idle poll leaves both lists empty.
    struct Change
    {
        bool full = false;   ///< every row was replaced (a full update, or clear())
        QStringList changed; ///< merged with a changed field, or added; empty when `full`
        QStringList removed; ///< dropped by the delta
        quint64 since = 0;   ///< revision() before it
    };
    const Change &lastChange() const { return m_lastChange; }
    /// Goes up by one with every `updated()`: a cheap "did anything change" for a cache.
    quint64 revision() const { return m_revision; }
    /// Whether lastChange() is all that changed since `revision`, a revision() taken earlier:
    /// a partial apply that started there. Otherwise (a full update, a clear(), or a change
    /// the caller missed) the caller walks the whole library again.
    bool lastChangeFollows(quint64 revision) const
    {
        return !m_lastChange.full && m_lastChange.since == revision;
    }

    /// The roles that change when `field` changes, derived roles included.
    static QList<int> rolesForField(TorrentField field);
    /// What EtaRole gives for "no estimate": past every real one, so it sorts last.
    static constexpr qint64 kNoEstimateSortKey = std::numeric_limits<qint64>::max();

    /// The texts that say "today" or "yesterday", which a new day changes with no poll.
    static QList<int> dayRelativeRoles();
    /// Milliseconds from `now` to just after the next local midnight.
    static qint64 msecsToNextMidnight(const QDateTime &now);
    /// One dataChanged over every row for dayRelativeRoles(); the midnight timer calls it.
    void refreshDayRelativeTexts();

Q_SIGNALS:
    void countChanged();
    /// Emitted once per applyPartial/applyFullUpdate that touched anything, after all the
    /// model signals, so FilterCounts and views recompute once instead of per row.
    void updated();
    /// Brackets the dataChanged() runs of one applyPartial() (#48). `rows` are every touched
    /// row, ascending, already holding their new values; `roles` are every role they changed,
    /// never widened to "all" as a wide run's dataChanged() is. A sorting proxy can hold its
    /// per-run re-sort through the runs and sort once at runsAnnounced(), instead of once per
    /// run.
    void runsAboutToBeAnnounced(const QList<int> &rows, const QList<int> &roles);
    void runsAnnounced();
    /// setProblem() changed what a row says about its error.
    void problemsChanged();

private:
    void emitRunsFor(const QList<QPair<int, QList<int>>> &touched);
    /// Drops rows first..last and moves the index of every row above them, between a
    /// beginRemoveRows() and its endRemoveRows().
    void removeRun(int first, int last);
    /// Row `now` read `before` until this update (nothing for a new row): stoppedUnder().
    void keepStopUnder(const Torrent &now, std::optional<TorrentPhase> before);
    void scheduleMidnight();

    QList<Torrent> m_rows;
    QHash<QString, int> m_indexByHash;
    QHash<QString, QVariantMap> m_problems; ///< docs/28: by hash, only errored torrents
    QHash<QString, QVariantMap> m_failures; ///< docs/32: by hash, only those with a failure
    QSet<QString> m_errorStops;             ///< C20: the errored torrents that are stopped
    QSet<QString> m_errorAsked;             ///< K24: the errored torrents the engine was asked of
    bool m_errorPauses = false;             ///< C25 K24: their word is "paused"
    QHash<QString, bool> m_stopUnder;       ///< C88 PE1: stoppedUnder(), by hash
    Change m_lastChange;
    quint64 m_revision = 0;
    QTimer *m_midnight = nullptr; ///< fires once a day, just after local midnight
};

} // namespace omaseed::core
