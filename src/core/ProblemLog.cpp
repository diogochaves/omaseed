#include "core/ProblemLog.hpp"

#include "core/ServerLog.hpp"
#include "core/SharedData.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/EngineClient.hpp"

#include <QCryptographicHash>
#include <QDebug>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>

namespace omaseed::core {

namespace {

/// Enough for every line about a torrent's files in a busy session: qBittorrent logs one per
/// torrent per error, not one per piece.
constexpr qsizetype kMaxLines = 2000;

bool isErroredState(TorrentPhase phase)
{
    return phase == TorrentPhase::Errored || phase == TorrentPhase::Missing;
}

/// DECISIONS C39: a torrent that has worked: downloading or seeding, stalled either way.
/// Starting, checking and queued don't count.
bool isWorkingState(const TorrentStatus &status)
{
    return (status.phase == TorrentPhase::Downloading || status.phase == TorrentPhase::Seeding) &&
           !status.has(TorrentFlag::Queued);
}

bool isCheckingState(TorrentPhase phase)
{
    return phase == TorrentPhase::Checking || phase == TorrentPhase::Loading;
}

/// How soon after a check an error counts as the check's (C17 D3): a big torrent's check runs
/// long, and the polls may not see it at all.
constexpr qint64 kAfterCheckSeconds = 600;
/// How late a torrent's state may say what its log line did, the two clocks apart by a little too.
constexpr qint64 kStateLagSeconds = 60;

/// The hash libtorrent prints the prefix of: v2 when there is one, otherwise v1.
QString printedHash(const Torrent &torrent)
{
    if (!torrent.infohashV2.isEmpty())
        return torrent.infohashV2;
    if (!torrent.infohashV1.isEmpty())
        return torrent.infohashV1;
    return torrent.hash;
}

bool samePath(const QString &a, const QString &b)
{
    return !a.isEmpty() && !b.isEmpty() && SharedData::normalize(a) == SharedData::normalize(b);
}

QString baseName(const QString &path)
{
    const QString p = SharedData::normalize(path);
    return p.mid(p.lastIndexOf(QLatin1Char('/')) + 1);
}

QString folderOf(const QString &path)
{
    const QString p = SharedData::normalize(path);
    const qsizetype slash = p.lastIndexOf(QLatin1Char('/'));
    return slash > 0 ? p.left(slash) : QString();
}

/// A rename done twice is logged within a refresh of qBittorrent's (1.5 s as it comes) of the one
/// that worked; the server's clock and this one may be apart by a little too (C96 RT1).
constexpr qint64 kDoubledSeconds = 10;

/// What dismissed() puts before the key of a rename done twice.
const QLatin1String kDoubled("renamed ");

bool isStanding(ProblemLine::Kind kind)
{
    return kind == ProblemLine::Kind::MoveFailed || kind == ProblemLine::Kind::RenameFailed ||
           kind == ProblemLine::Kind::PartfileFailed;
}

} // namespace

ProblemLog::ProblemLog(QObject *parent)
    : QObject(parent)
{}

void ProblemLog::setClient(EngineClient *client)
{
    if (m_client == client)
        return;
    if (!m_client.isNull())
        disconnect(m_client, &EngineClient::renameTaken, this, &ProblemLog::noteRenameTaken);
    m_client = client;
    if (client != nullptr)
        connect(client, &EngineClient::renameTaken, this, &ProblemLog::noteRenameTaken);
    m_seenFirstSync = false;
    m_errored.clear();
    m_erroredSince.clear();
    m_workedUntil.clear();
    m_newlyErrored.clear();
    m_startedIn.clear();
    m_stuck.clear();
    // Another server: nothing of this one's failures applies there. The caller hands the next
    // server's dismissals over with setDismissed(); no dismissedChanged(), which would write
    // this server's (empty) list under the next one's name.
    m_failures.clear();
    m_dismissed.clear();
    m_dismissedTorrents.clear();
    m_settled.clear();
    m_doubled.clear();
    m_given.clear();
    m_candidates.clear();
    m_renameStanding.clear();
    m_files.clear();
    m_filesAsked.clear();
    m_renamed.clear();
    m_watches.clear();
    m_jobHashes.clear();
    m_jobTold.clear();
    const bool hadLogLines = !m_webSeedLines.isEmpty() || !m_exportFailure.isEmpty();
    m_webSeedLines.clear();
    m_exportFailure.clear();
    reset();
    if (hadLogLines)
        Q_EMIT logLinesChanged();
}

void ProblemLog::setEngine(const QString &name, bool hasLog, ProblemMatch::EngineStop stop)
{
    const QString engine = name.isEmpty() ? QStringLiteral("qBittorrent") : name;
    if (engine == m_engineName && hasLog == m_hasLog && stop == m_stop)
        return;
    m_engineName = engine;
    m_hasLog = hasLog;
    m_stop = stop;
    reset();
    // What was shown came from the other source: worded again from this one.
    for (auto it = m_problems.cbegin(); it != m_problems.cend(); ++it) {
        if (!m_torrents.isNull())
            m_torrents->setProblem(it.key(), {});
    }
    m_problems.clear();
    if (!m_hasLog)
        publishFromEngine();
    publishStuck();
}

void ProblemLog::setTorrents(TorrentModel *torrents)
{
    m_torrents = torrents;
}

void ProblemLog::reset()
{
    m_lines.clear();
    m_lastId = -1;
    m_workedUntil.clear(); // ids that may mean other lines now
    m_readOnce = false;
    m_sinceRead.invalidate();
    // A read still on its way asked for ids that may mean nothing now: it is dropped, and
    // the next one starts from the top.
    ++m_generation;
    m_reading = false;
    // C45 V9: a read readNow() waited for is dropped with it: its callers hear now.
    callBackReadNow(true);
}

void ProblemLog::onSynced(bool fullUpdate, bool mayRead)
{
    if (m_torrents.isNull())
        return;
    if (fullUpdate) {
        // The model dropped every problem with its rows, and the server may have restarted:
        // its log, and its ids, start again. updateFailures() below, with no line left, takes
        // every failure away until the log is read again.
        m_problems.clear();
        reset();
    }
    updateErrored(fullUpdate);
    m_polled = {m_lastId, QDateTime::currentDateTimeUtc()};
    if (fullUpdate)
        publishStuck(); // the model dropped them with its rows
    m_seenFirstSync = true;

    endWatches();
    if (fullUpdate || failureTouched())
        updateFailures();

    // C25 K24: an engine with no log says why in the torrent itself.
    if (!m_hasLog) {
        publishFromEngine();
        return;
    }
    if (!mayRead)
        return;
    const auto since =
        m_sinceRead.isValid() ? m_sinceRead.durationElapsed() : std::chrono::nanoseconds::max();
    // D2: every poll while omaseed waits for an answer; C15 M15: and while a move job runs.
    bool due = !m_watches.isEmpty() || !m_jobHashes.isEmpty();
    if (!m_errored.isEmpty() && (!m_readOnce || since >= m_interval))
        due = true;
    // docs/44 D13: once for a stuck move's reason; after that, the 15 s reads find a new one.
    if (!m_stuck.isEmpty() && !m_readOnce)
        due = true;
    if (m_visible && since >= m_idleInterval)
        due = true;
    if (due)
        read();
}

void ProblemLog::updateErrored(bool fullUpdate)
{
    const TorrentModel::Change &change = m_torrents->lastChange();
    QStringList look;
    if (fullUpdate || change.full) {
        look = m_torrents->hashes();
        look += QStringList(m_errored.cbegin(), m_errored.cend());
    } else {
        look = change.changed + change.removed;
    }

    bool changed = false;
    bool stuckChanged = false;
    for (const QString &hash : std::as_const(look)) {
        const bool known = m_torrents->indexOfHash(hash) >= 0;
        const TorrentPhase phase =
            known ? m_torrents->torrent(hash).status.phase : TorrentPhase::Unknown;
        const bool errored = known && isErroredState(phase);
        // C39: a torrent omaseed started that works again (or is gone) is news if it errs.
        if (!known || isWorkingState(m_torrents->torrent(hash).status))
            m_startedIn.remove(hash);
        if (known && isCheckingState(phase))
            m_checkedAt.insert(hash, QDateTime::currentDateTimeUtc());
        // docs/44 D13: an error says more than a stuck move, so an errored torrent is never
        // stuck here. Board 47 §F (C25 K24): seeding on from the incomplete folder is
        // libtorrent's way under qBittorrent; Transmission's failed move at done is an
        // ordinary error, and its content reads from the incomplete folder until it moves
        // (C28's recheck advice is qBittorrent's), so an engine without the log has none.
        const bool stuck =
            m_hasLog && known && !errored && ProblemMatch::isStuckMove(m_torrents->torrent(hash));
        if (stuck && !m_stuck.contains(hash)) {
            m_stuck.insert(hash);
            stuckChanged = true;
        } else if (!stuck && m_stuck.remove(hash)) {
            stuckChanged = true;
            if (!errored) {
                m_problems.remove(hash);
                if (known)
                    m_torrents->setProblem(hash, {});
            }
        }
        if (errored && !m_errored.contains(hash)) {
            m_errored.insert(hash);
            m_erroredSince.insert(hash, QDateTime::currentDateTime());
            changed = true;
            const QDateTime checked = m_checkedAt.value(hash);
            if (checked.isValid() &&
                checked.secsTo(QDateTime::currentDateTimeUtc()) <= kAfterCheckSeconds)
                m_erroredAfterCheck.insert(hash);
            // A notice only for an error that happened while watching (D4 a), never for the
            // library as the first sync finds it, and not for missing files, which the start
            // of a server finds by the dozen.
            if (m_seenFirstSync && !fullUpdate && phase == TorrentPhase::Errored)
                m_newlyErrored.insert(hash);
            if (m_seenFirstSync && !fullUpdate)
                m_workedUntil.insert(hash, m_polled);
        } else if (!errored && m_errored.remove(hash)) {
            changed = true;
            m_erroredSince.remove(hash);
            m_workedUntil.remove(hash);
            m_erroredAfterCheck.remove(hash);
            m_newlyErrored.remove(hash);
            m_problems.remove(hash);
            if (known)
                m_torrents->setProblem(hash, {});
        }
    }
    if (changed || stuckChanged)
        m_readOnce = false;
    if (stuckChanged) {
        publishStuck();
        updateFailures();
    }
}

void ProblemLog::read()
{
    if (m_reading || m_client.isNull() || !m_hasLog)
        return;
    m_reading = true;
    m_readNowInFlight.append(std::exchange(m_readNow, {}));
    const quint64 serial = ++m_issued;
    const quint64 generation = m_generation;
    const bool fromStart = m_lastId < 0;
    m_client->log(m_lastId, true)
        ->then(this, [this, serial, generation, fromStart](const Result<QList<LogEntry>> &result) {
            if (generation != m_generation)
                return;
            m_reading = false;
            m_sinceRead.start();
            if (!result.isError()) {
                applyRead(result.value(), serial, fromStart);
                checkFiles();
            }
            callBackReadNow(false);
        });
}

void ProblemLog::readNow(QObject *context, std::function<void()> done)
{
    if (m_client.isNull() || !m_hasLog) {
        if (context != nullptr && done)
            done();
        return;
    }
    m_readNow.append({context, std::move(done)});
    if (!m_reading)
        read();
}

void ProblemLog::callBackReadNow(bool queued)
{
    QList<ReadNow> waiting = std::exchange(m_readNowInFlight, {});
    if (queued) // a reset(): no read is on its way, nor will one start for them
        waiting.append(std::exchange(m_readNow, {}));
    for (const ReadNow &call : waiting) {
        if (call.context.isNull() || !call.done)
            continue;
        if (queued)
            QMetaObject::invokeMethod(call.context.data(), call.done, Qt::QueuedConnection);
        else
            call.done();
    }
    // Those who asked while that read was on its way get one of their own.
    if (!queued && !m_readNow.isEmpty())
        read();
}

QList<LogEntry> ProblemLog::linesNaming(const QString &name, const QString &prefix, int max) const
{
    QList<LogEntry> lines;
    for (auto it = m_lines.crbegin(); it != m_lines.crend() && lines.size() < max; ++it) {
        if (ServerLog::names(it->message, name, prefix))
            lines.prepend({it->id, it->at.toSecsSinceEpoch(), it->level, it->message});
    }
    return lines;
}

QStringList ProblemLog::dismissedTorrents() const
{
    return m_dismissedTorrents;
}

void ProblemLog::applyEntries(const QList<LogEntry> &entries)
{
    applyRead(entries, ++m_issued, m_lastId < 0);
}

QString ProblemLog::lineKey(int id, qint64 timestamp, const QString &message)
{
    const QByteArray digest =
        QCryptographicHash::hash(message.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);
    return QStringLiteral("%1:%2:%3").arg(id).arg(timestamp).arg(QString::fromLatin1(digest));
}

void ProblemLog::applyRead(const QList<LogEntry> &entries, quint64 serial, bool fromStart)
{
    QSet<QString> failureKeys;
    bool added = false;
    for (const LogEntry &entry : entries) {
        const int id = entry.id;
        if (id > m_lastId)
            m_lastId = id;
        const QString &message = entry.message;
        ProblemLine parsed = ProblemLine::parse(message);
        if (parsed.kind == ProblemLine::Kind::Unknown)
            continue;
        const qint64 seconds = entry.timestamp;
        Line line;
        line.id = id;
        line.at = QDateTime::fromSecsSinceEpoch(seconds);
        line.message = message;
        line.key = lineKey(id, seconds, message);
        line.level = entry.type;
        line.read = serial;
        line.parsed = std::move(parsed);
        if (line.parsed.isFailure())
            failureKeys.insert(line.key);
        m_lines.append(std::move(line));
        added = true;
    }
    if (m_lines.size() > kMaxLines)
        m_lines.remove(0, m_lines.size() - kMaxLines);
    m_readOnce = true;

    if (fromStart) {
        // The whole log, from the top: a dismissed line that isn't in it any more is from
        // before qBittorrent restarted, or has left its 20 000 lines. Either way it is gone.
        QSet<QString> kept = m_dismissed;
        kept.intersect(failureKeys);
        QSet<QString> doubled = m_doubled;
        doubled.intersect(failureKeys);
        if (kept.size() != m_dismissed.size() || doubled.size() != m_doubled.size()) {
            m_dismissed = kept;
            m_doubled = doubled;
            Q_EMIT dismissedChanged();
        }
    }

    rematch();
    if (added || fromStart) {
        updateFailures();
        updateLogLines();
    }
    tellWatches(serial);
    tellJob(serial);
}

void ProblemLog::rematch()
{
    if (m_torrents.isNull())
        return;

    QList<Torrent> candidates;
    for (const QString &hash : std::as_const(m_errored)) {
        if (m_torrents->indexOfHash(hash) >= 0)
            candidates.append(m_torrents->torrent(hash));
    }

    // Oldest first, so the newest line for a torrent is the one kept.
    QHash<QString, TorrentProblem> found;
    QSet<QString> stale;
    for (const Line &line : std::as_const(m_lines)) {
        // docs/32's failures leave a torrent working: never the reason for an error.
        if (line.parsed.isFailure())
            continue;
        bool ambiguous = false;
        const QStringList hashes = ProblemMatch::match(line.parsed, candidates, &ambiguous);
        for (const QString &hash : hashes) {
            // One deleted and added again: the line is about the first.
            const QDateTime added = m_torrents->torrent(hash).addedOn;
            if (added.isValid() && added > line.at)
                continue;
            // #396: read while the torrent still worked, it is an earlier error's. By the clock
            // too, as the state comes a moment after the line; the server's clock being ahead
            // only leaves the line in.
            const Polled until = m_workedUntil.value(hash);
            if (line.id <= until.lastId && line.at.secsTo(until.at) > kStateLagSeconds)
                stale.insert(hash);
            else
                stale.remove(hash);
            TorrentProblem problem = ProblemMatch::describe(line.parsed);
            problem.loggedAt = line.at;
            problem.line = line.message;
            problem.ambiguous = ambiguous;
            const TorrentProblem previous = found.value(hash);
            problem.count =
                previous.found && previous.file == problem.file && previous.detail == problem.detail
                    ? previous.count + 1
                    : 1;
            found.insert(hash, problem);
        }
    }

    for (const Torrent &torrent : std::as_const(candidates)) {
        TorrentProblem problem =
            stale.contains(torrent.hash) ? TorrentProblem() : found.value(torrent.hash);
        if (!problem.found) {
            // Board 44 §2: libtorrent's hybrid error is never logged; a hybrid that errored
            // right after a check is that, and only adding it again clears it.
            problem = torrent.status.phase == TorrentPhase::Errored && torrent.isHybrid() &&
                              m_erroredAfterCheck.contains(torrent.hash)
                          ? ProblemMatch::hybridRecheck()
                          : ProblemMatch::notLogged(torrent.status.phase == TorrentPhase::Missing);
        }
        publish(torrent.hash, problem);
    }

    publishStuck();

    // The notices wait for a read, so they carry the reason (N1).
    tellErrored();
}

void ProblemLog::publish(const QString &hash, const TorrentProblem &problem)
{
    auto it = m_problems.find(hash);
    if (it != m_problems.end() && it.value() == problem)
        return;
    m_problems.insert(hash, problem);
    m_torrents->setProblem(hash, problem.toMap());
}

void ProblemLog::publishFromEngine()
{
    if (m_torrents.isNull())
        return;
    for (const QString &hash : std::as_const(m_errored)) {
        if (m_torrents->indexOfHash(hash) < 0)
            continue;
        const QDateTime since = m_erroredSince.value(hash);
        publish(hash,
                ProblemMatch::fromEngine(m_torrents->torrent(hash), m_engineName, since, m_stop));
    }
    // N1: the notice goes with the engine's own words, at once (nothing to wait for).
    tellErrored();
}

void ProblemLog::tellErrored()
{
    const QSet<QString> pending = std::exchange(m_newlyErrored, {});
    for (const QString &hash : pending) {
        if (!m_errored.contains(hash) || m_torrents->indexOfHash(hash) < 0)
            continue;
        if (repeatsAfterStart(hash)) {
            qInfo().noquote() << QStringLiteral("errored notice for %1 skipped: the error it had "
                                                "when omaseed started it (C39)")
                                     .arg(hash.left(8));
            continue;
        }
        Q_EMIT torrentErrored(hash, m_torrents->torrent(hash).name, m_problems.value(hash));
    }
}

// DECISIONS C39 (#255): after a start omaseed sent, the same error again, before the torrent
// has worked, is what the row already says to the person who pressed `p`: no notice. The
// record stays until the torrent works (updateErrored()), the next start, or another server.
bool ProblemLog::repeatsAfterStart(const QString &hash) const
{
    const auto it = m_startedIn.constFind(hash);
    if (it == m_startedIn.cend())
        return false;
    const TorrentProblem problem = m_problems.value(hash);
    return it->headline == problem.headline && it->detail == problem.detail;
}

void ProblemLog::noteStarted(const QStringList &hashes)
{
    if (!m_torrents.isNull())
        m_torrents->noteStarted(hashes); // C88 PE1: it is no longer one somebody stopped
    for (const QString &hash : hashes) {
        const auto problem = m_problems.constFind(hash);
        if (m_errored.contains(hash) && problem != m_problems.cend())
            m_startedIn.insert(hash, {problem->headline, problem->detail});
        else
            m_startedIn.remove(hash);
    }
}

void ProblemLog::publishStuck()
{
    if (m_torrents.isNull() || m_stuck.isEmpty())
        return;
    // The newest "Failed to move torrent" line about each stuck torrent (board 32's feed).
    QHash<QString, const Line *> newest;
    const Index index = buildIndex();
    for (const Line &line : std::as_const(m_lines)) {
        if (line.parsed.kind != ProblemLine::Kind::MoveFailed)
            continue;
        bool ambiguous = false;
        for (const QString &hash : failureMatch(line, index, &ambiguous)) {
            if (m_stuck.contains(hash))
                newest.insert(hash, &line);
        }
    }
    for (const QString &hash : std::as_const(m_stuck)) {
        if (m_errored.contains(hash) || m_torrents->indexOfHash(hash) < 0)
            continue;
        const Line *line = newest.value(hash);
        TorrentProblem problem = ProblemMatch::describeStuckMove(m_torrents->torrent(hash),
                                                                 line ? &line->parsed : nullptr);
        if (line) {
            problem.loggedAt = line->at;
            problem.line = line->message;
            problem.count = 1;
        }
        publish(hash, problem);
    }
}

// ---- docs/32 (#55): failures ------------------------------------------------------------------

ProblemLog::Index ProblemLog::buildIndex() const
{
    Index index;
    for (int row = 0; row < m_torrents->count(); ++row) {
        const Torrent &torrent = m_torrents->torrentAt(row);
        index.byName[torrent.name].append(row);
        index.byPrefix[printedHash(torrent).left(6).toLower()].append(row);
    }
    return index;
}

QStringList ProblemLog::failureMatch(const Line &line, const Index &index, bool *ambiguous) const
{
    *ambiguous = false;
    QList<int> rows = index.byPrefix.value(line.parsed.hashPrefix);
    for (const QString &name : line.parsed.quoted)
        rows += index.byName.value(name);
    if (!line.parsed.libtorrentName.isEmpty())
        rows += index.byName.value(line.parsed.libtorrentName);
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());

    QList<Torrent> candidates;
    for (int row : std::as_const(rows)) {
        const Torrent &torrent = m_torrents->torrentAt(row);
        // A torrent added after the line was written isn't what it is about, even under the
        // same name (one deleted and added again).
        if (torrent.addedOn.isValid() && line.at.isValid() && torrent.addedOn > line.at)
            continue;
        candidates.append(torrent);
    }
    QStringList hashes = ProblemMatch::match(line.parsed, candidates, ambiguous);
    if (*ambiguous && line.parsed.kind == ProblemLine::Kind::RenameFailed) {
        // Two torrents of one name: the one omaseed had just asked to rename is the one that
        // failed. A line from before it asked stays the twins'.
        QStringList asked;
        for (const QString &hash : std::as_const(hashes)) {
            const auto since = m_renamed.constFind(hash);
            if (since != m_renamed.constEnd() && line.read >= since.value())
                asked << hash;
        }
        if (asked.size() == 1) {
            *ambiguous = false;
            hashes = asked;
        }
    }
    return hashes;
}

bool ProblemLog::isDoubled(const Line &line, const QStringList &hashes) const
{
    if (line.parsed.kind != ProblemLine::Kind::RenameFailed)
        return false;
    if (m_doubled.contains(line.key))
        return true;
    // Later, qBittorrent renames the file itself (its .!qB ending off, the folder of unwanted
    // files), to the name it has: one of those that fails is told.
    if (!line.parsed.systemMessage.contains(QLatin1String("File exists"), Qt::CaseInsensitive))
        return false;
    for (const QString &hash : hashes) {
        const QHash<QString, QDateTime> given = m_given.value(hash.toLower());
        for (auto it = given.cbegin(); it != given.cend(); ++it) {
            if (SharedData::isUnder(line.parsed.torrentFile, it.key()) && // a folder's, its files
                std::abs(it.value().secsTo(line.at)) <= kDoubledSeconds)
                return true;
        }
    }
    return false;
}

void ProblemLog::noteRenameTaken(const QString &hash, const QString &from, const QString &to)
{
    QHash<QString, QDateTime> &given = m_given[hash.toLower()];
    // Asked for another name: a failure that names it by this one is that rename's.
    given.removeIf([&from](const auto &name) {
        return SharedData::isUnder(name.key(), from) || SharedData::isUnder(from, name.key());
    });
    given.insert(to, QDateTime::currentDateTimeUtc());
}

bool ProblemLog::failureTouched() const
{
    const TorrentModel::Change &change = m_torrents->lastChange();
    if (change.full)
        return true;
    for (const QStringList *list : {&change.changed, &change.removed}) {
        for (const QString &hash : *list) {
            if (m_candidates.contains(hash) || m_failures.contains(hash))
                return true;
        }
    }
    return false;
}

void ProblemLog::updateFailures()
{
    if (m_torrents.isNull())
        return;

    struct Group
    {
        QList<const Line *> moves, renames, partfiles;
        QHash<const Line *, bool> ambiguous;
    };
    QHash<QString, Group> groups;
    QSet<QString> candidates;
    QSet<QString> renameStanding;
    QSet<QString> dismissedHashes; ///< C45 V9: what a dismissal alone keeps from showing

    bool any = false;
    bool newlyDoubled = false;
    for (const Line &line : std::as_const(m_lines)) {
        if (isStanding(line.parsed.kind) && !m_settled.contains(line.key)) {
            any = true;
            break;
        }
    }
    const Index index = any ? buildIndex() : Index();

    for (const Line &line : std::as_const(m_lines)) {
        const ProblemLine::Kind kind = line.parsed.kind;
        if (!any || !isStanding(kind) || m_settled.contains(line.key))
            continue;
        const bool dismissedLine = m_dismissed.contains(line.key);
        bool ambiguous = false;
        const QStringList hashes = failureMatch(line, index, &ambiguous);
        if (isDoubled(line, hashes)) {
            newlyDoubled = newlyDoubled || !m_doubled.contains(line.key);
            m_doubled.insert(line.key);
            m_settled.insert(line.key);
            continue;
        }
        for (const QString &hash : hashes) {
            // docs/44 D13: a stuck move's failure is its red problem, not the yellow block.
            if (kind == ProblemLine::Kind::MoveFailed && m_stuck.contains(hash))
                continue;
            candidates.insert(hash);
            const Torrent &torrent = m_torrents->torrent(hash);
            bool fixed = false;
            if (kind == ProblemLine::Kind::MoveFailed) {
                // F1: the files are still where they were until the save path changes.
                fixed = !line.parsed.source.isEmpty() &&
                        !samePath(torrent.savePath, line.parsed.source) &&
                        !samePath(torrent.downloadPath, line.parsed.source);
                // docs/44 D13: a finished torrent's move out of its incomplete folder (the
                // source is still its download path) landed once its content has left it.
                if (!fixed && !line.parsed.source.isEmpty() && !torrent.contentPath.isEmpty() &&
                    samePath(torrent.downloadPath, line.parsed.source))
                    fixed = !ProblemMatch::isUnder(torrent.contentPath, line.parsed.source);
            } else if (kind == ProblemLine::Kind::RenameFailed) {
                // F2: the file kept its old name until it is no longer among its files.
                const auto files = m_files.constFind(hash);
                fixed = files != m_files.constEnd() && !files->contains(line.parsed.torrentFile);
            }
            if (fixed) {
                // Seen fixed: it stays so, even if the torrent goes back where it was.
                if (hashes.size() == 1 && !dismissedLine)
                    m_settled.insert(line.key);
                continue;
            }
            if (dismissedLine) {
                dismissedHashes.insert(hash);
                continue;
            }
            Group &group = groups[hash];
            group.ambiguous.insert(&line, ambiguous);
            if (kind == ProblemLine::Kind::MoveFailed) {
                group.moves << &line;
            } else if (kind == ProblemLine::Kind::RenameFailed) {
                group.renames << &line;
                renameStanding.insert(hash);
            } else {
                group.partfiles << &line;
            }
        }
    }

    QHash<QString, TorrentFailure> failures;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        const Group &group = it.value();
        const Torrent &torrent = m_torrents->torrent(it.key());
        const QString where = torrent.savePath;
        // The newest of each kind, then the newest of those (docs/32 §5: two failures on one
        // torrent show the newest).
        QList<std::pair<int, TorrentFailure>> shown;
        if (!group.moves.isEmpty()) {
            const Line *newest = group.moves.last();
            TorrentFailure failure = ProblemMatch::describeMove(newest->parsed);
            for (const Line *line : group.moves) {
                failure.keys << line->key;
                if (line->parsed.destination == newest->parsed.destination &&
                    line->parsed.systemMessage == newest->parsed.systemMessage)
                    ++failure.count;
            }
            failure.loggedAt = newest->at;
            failure.line = newest->message;
            failure.ambiguous = group.ambiguous.value(newest);
            shown.append({newest->id, failure});
        }
        if (!group.renames.isEmpty()) {
            // One line per file, its newest; files in the order those lines came.
            QList<const Line *> perFile;
            for (const Line *line : group.renames) {
                perFile.removeIf([line](const Line *kept) {
                    return kept->parsed.torrentFile == line->parsed.torrentFile;
                });
                perFile << line;
            }
            QList<ProblemLine> lines;
            for (const Line *line : std::as_const(perFile))
                lines << line->parsed;
            const Line *newest = group.renames.last();
            TorrentFailure failure = ProblemMatch::describeRename(lines, where);
            for (const Line *line : group.renames)
                failure.keys << line->key;
            failure.count = 1;
            failure.loggedAt = newest->at;
            failure.line = newest->message;
            failure.ambiguous = group.ambiguous.value(newest);
            shown.append({newest->id, failure});
        }
        if (!group.partfiles.isEmpty()) {
            const Line *newest = group.partfiles.last();
            TorrentFailure failure = ProblemMatch::describePartfile(newest->parsed, where);
            for (const Line *line : group.partfiles)
                failure.keys << line->key;
            failure.count = 1;
            failure.loggedAt = newest->at;
            failure.line = newest->message;
            failure.ambiguous = group.ambiguous.value(newest);
            shown.append({newest->id, failure});
        }
        const auto newest = std::max_element(
            shown.cbegin(), shown.cend(), [](auto a, auto b) { return a.first < b.first; });
        failures.insert(it.key(), newest->second);
    }

    m_candidates = candidates;
    m_renameStanding = renameStanding;
    for (auto it = failures.cbegin(); it != failures.cend(); ++it)
        dismissedHashes.remove(it.key());
    m_dismissedTorrents = QStringList(dismissedHashes.cbegin(), dismissedHashes.cend());
    m_dismissedTorrents.sort();
    const QSet<QString> before(m_failures.keyBegin(), m_failures.keyEnd());
    for (const QString &hash : before) {
        if (!failures.contains(hash)) {
            m_failures.remove(hash);
            m_torrents->setFailure(hash, {});
        }
    }
    for (auto it = failures.cbegin(); it != failures.cend(); ++it) {
        auto known = m_failures.find(it.key());
        if (known != m_failures.end() && known.value() == it.value())
            continue;
        m_failures.insert(it.key(), it.value());
        m_torrents->setFailure(it.key(), it.value().toMap());
    }
    if (newlyDoubled)
        Q_EMIT dismissedChanged();
}

void ProblemLog::updateLogLines()
{
    if (m_torrents.isNull())
        return;
    QHash<QString, QList<WebSeedLogLine>> webSeeds;
    QVariantMap exported;
    std::optional<Index> index;
    for (const Line &line : std::as_const(m_lines)) {
        if (line.parsed.kind == ProblemLine::Kind::UrlSeedFailed) {
            if (!index)
                index = buildIndex();
            bool ambiguous = false;
            const WebSeedLogLine entry{
                line.parsed.url, ProblemMatch::webSeedStatusText(line.parsed), line.at};
            for (const QString &hash : failureMatch(line, *index, &ambiguous))
                webSeeds[hash].append(entry);
        } else if (line.parsed.kind == ProblemLine::Kind::ExportFailed) {
            // E1: the newest only; it is about the folder, not the torrent.
            exported = {
                {QStringLiteral("folder"), folderOf(line.parsed.file)},
                {QStringLiteral("text"),
                 tr("The last copy failed: %1, writing %2")
                     .arg(line.parsed.systemMessage, baseName(line.parsed.file))},
                {QStringLiteral("at"), line.at},
                {QStringLiteral("line"), line.message},
            };
        }
    }
    if (webSeeds == m_webSeedLines && exported == m_exportFailure)
        return;
    m_webSeedLines = webSeeds;
    m_exportFailure = exported;
    Q_EMIT logLinesChanged();
}

void ProblemLog::noteRechecked(const QStringList &hashes)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const QString &hash : hashes)
        m_checkedAt.insert(hash, now);
}

void ProblemLog::dismiss(const QString &hash)
{
    const TorrentFailure failure = m_failures.value(hash);
    if (failure.isEmpty())
        return;
    for (const QString &key : failure.keys)
        m_dismissed.insert(key);
    Q_EMIT dismissedChanged();
    updateFailures();
}

QStringList ProblemLog::dismissed() const
{
    QStringList keys(m_dismissed.cbegin(), m_dismissed.cend());
    for (const QString &key : m_doubled)
        keys << kDoubled + key;
    keys.sort();
    return keys;
}

void ProblemLog::setDismissed(const QStringList &keys)
{
    m_dismissed.clear();
    m_doubled.clear();
    for (const QString &key : keys) {
        if (key.startsWith(kDoubled))
            m_doubled.insert(key.mid(kDoubled.size()));
        else
            m_dismissed.insert(key);
    }
    updateFailures();
}

void ProblemLog::applyFiles(const QString &hash, const QStringList &paths)
{
    m_files.insert(hash, paths);
    updateFailures();
}

void ProblemLog::checkFiles()
{
    if (m_client.isNull())
        return;
    for (const QString &hash : std::as_const(m_renameStanding)) {
        if (m_filesAsked.contains(hash))
            continue;
        m_filesAsked.insert(hash);
        const quint64 generation = m_generation;
        m_client->files(hash)->then(
            this, [this, hash, generation](const Result<QList<ContentFile>> &result) {
                m_filesAsked.remove(hash);
                if (generation != m_generation || result.isError())
                    return;
                QStringList paths;
                for (const ContentFile &file : result.value())
                    paths << file.path;
                applyFiles(hash, paths);
            });
    }
}

// ---- docs/32 D2 (N1): what omaseed just asked for ---------------------------------------------

void ProblemLog::watchJob(const QStringList &hashes, const QDateTime &since)
{
    m_jobHashes = QSet<QString>(hashes.cbegin(), hashes.cend());
    if (m_jobHashes.isEmpty()) {
        m_jobTold.clear();
        return;
    }
    m_jobSince = since;
}

void ProblemLog::tellJob(quint64 serial)
{
    if (m_jobHashes.isEmpty() || m_torrents.isNull())
        return;
    QList<Torrent> torrents;
    for (const QString &hash : std::as_const(m_jobHashes)) {
        if (m_torrents->indexOfHash(hash) >= 0)
            torrents << m_torrents->torrent(hash);
    }
    // qBittorrent's log counts whole seconds: a line from the second the job began counts.
    const QDateTime since = m_jobSince.isValid() ? m_jobSince.addSecs(-1) : QDateTime();
    for (const Line &line : std::as_const(m_lines)) {
        if (line.read != serial || line.parsed.kind != ProblemLine::Kind::MoveFailed ||
            m_jobTold.contains(line.key) || (since.isValid() && line.at < since))
            continue;
        const QStringList hashes = ProblemMatch::match(line.parsed, torrents, nullptr);
        if (hashes.isEmpty())
            continue;
        m_jobTold.insert(line.key);
        const TorrentProblem words = ProblemMatch::describe(line.parsed);
        for (const QString &hash : hashes)
            Q_EMIT jobMoveFailed(
                hash, line.at, line.parsed.systemMessage, words.causeKey, line.message);
    }
}

int ProblemLog::watchRename(const QString &hash, int files)
{
    if (hash.isEmpty() || m_torrents.isNull())
        return 0;
    if (!m_renamed.contains(hash))
        m_renamed.insert(hash, m_issued + 1);
    Watch watch;
    watch.action = Action::Rename;
    watch.id = m_nextWatchId++;
    watch.hashes = {hash};
    watch.names = {m_torrents->torrent(hash).name};
    watch.total = std::max(1, files);
    watch.fromRead = m_issued + 1;
    watch.age.start();
    m_watches.append(watch);
    return watch.id;
}

void ProblemLog::watchDelete(const QStringList &hashes)
{
    if (hashes.isEmpty() || m_torrents.isNull())
        return;
    Watch watch;
    watch.action = Action::Delete;
    watch.hashes = hashes;
    for (const QString &hash : hashes)
        watch.names << m_torrents->torrent(hash).name;
    watch.total = int(hashes.size());
    watch.fromRead = m_issued + 1;
    watch.age.start();
    m_watches.append(watch);
}

void ProblemLog::endWatches()
{
    m_watches.removeIf(
        [this](const Watch &watch) { return watch.age.durationElapsed() >= m_watchDuration; });
}

void ProblemLog::tellWatches(quint64 serial)
{
    if (m_watches.isEmpty() || m_torrents.isNull())
        return;
    struct RenameFailure
    {
        int id = 0;
        QString hash;
        QStringList files;
    };
    QList<RenameFailure> renameFailures; // told after the loop: m_watches stays put
    for (Watch &watch : m_watches) {
        if (serial < watch.fromRead)
            continue;
        QList<Torrent> torrents;
        for (const QString &hash : std::as_const(watch.hashes)) {
            if (m_torrents->indexOfHash(hash) >= 0)
                torrents << m_torrents->torrent(hash);
        }
        QString reason;
        QString file;
        QStringList toldFiles;
        bool told = false;
        for (const Line &line : std::as_const(m_lines)) {
            if (line.read != serial || watch.counted.contains(line.key))
                continue;
            const ProblemLine::Kind kind = line.parsed.kind;
            QStringList failed;
            if (watch.action == Action::Rename && kind == ProblemLine::Kind::RenameFailed) {
                const QStringList about = ProblemMatch::match(line.parsed, torrents, nullptr);
                if (!about.isEmpty() && !isDoubled(line, about)) {
                    failed = {line.parsed.torrentFile};
                    file = line.parsed.torrentFile;
                }
            } else if (watch.action == Action::Delete &&
                       kind == ProblemLine::Kind::ContentRemovalFailed &&
                       watch.names.contains(line.parsed.quoted.value(0))) {
                failed = {line.parsed.quoted.value(0)};
            }
            if (failed.isEmpty())
                continue;
            watch.counted.insert(line.key);
            for (const QString &one : std::as_const(failed))
                watch.failed.insert(one);
            toldFiles << failed;
            reason = line.parsed.systemMessage;
            told = true;
        }
        if (!told)
            continue;

        const int count = int(watch.failed.size());
        QString text;
        QStringList stillHere;
        switch (watch.action) {
        case Action::Rename:
            text = count == 1 ? tr("%1 kept its old name: %2").arg(baseName(file), reason)
                              : tr("%1 files kept their old names: %2").arg(count).arg(reason);
            if (m_torrents->indexOfHash(watch.hashes.value(0)) >= 0)
                stillHere = watch.hashes;
            break;
        case Action::Delete:
            text =
                watch.total == 1
                    ? tr("%1 was removed, its files weren't: %2").arg(watch.names.value(0), reason)
                    : tr("%1 of %2 were removed, their files weren't: %3")
                          .arg(count)
                          .arg(watch.total)
                          .arg(reason);
            break;
        }
        stillHere.sort();
        Q_EMIT watchedFailure(text, stillHere);
        if (watch.action == Action::Rename)
            renameFailures.append({watch.id, watch.hashes.value(0), toldFiles});
    }
    // A delete whose every torrent failed has nothing more to say.
    m_watches.removeIf([](const Watch &watch) {
        return watch.action != Action::Rename && watch.failed.size() >= watch.total;
    });
    for (const RenameFailure &failure : std::as_const(renameFailures))
        Q_EMIT renameWatchFailed(failure.id, failure.hash, failure.files);
}

} // namespace omaseed::core
