#include "core/CheckedStart.hpp"

#include "core/PauseHold.hpp"
#include "core/SharedData.hpp"
#include "core/TorrentModel.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace omaseed::core {

namespace {

/// A stop and a re-point land a moment after their answers (Transmission's; Deluge's move), and
/// the first poll after them may have been asked before.
constexpr int kLandingPolls = 2;
/// A re-point answered and not seen for this long didn't happen.
constexpr qint64 kPointSeconds = 60;
/// One still running this long after its stop is stopped again, a few times.
constexpr qint64 kStopSeconds = 5;
constexpr int kStopsAgain = 3;
/// Times a start is sent that the server refuses, and one is started and stopped (startsItself).
constexpr int kMaxStarts = 3;

bool isStopped(TorrentPhase phase)
{
    return phase == TorrentPhase::Stopped || phase == TorrentPhase::Errored ||
           phase == TorrentPhase::Missing;
}

int percentOf(double progress)
{
    return int(std::clamp(progress, 0.0, 1.0) * 100);
}

} // namespace

const std::array<std::pair<const char *, bool CheckedStart::Item::*>, 6> CheckedStart::kSaved{{
    {"starts", &Item::starts},
    {"fills", &Item::fills},
    {"running", &Item::running},
    {"whole", &Item::whole},
    {"stopped", &Item::stopped},
    {"startsItself", &Item::startsItself},
}};

CheckedStart::CheckedStart(QObject *parent)
    : QObject(parent)
{}

void CheckedStart::setPauseHold(PauseHold *hold)
{
    m_hold = hold;
}

QDateTime CheckedStart::now() const
{
    return m_clock ? m_clock() : QDateTime::currentDateTimeUtc();
}

void CheckedStart::setServer(const QString &id)
{
    if (id == m_server)
        return;
    m_server = id;
    load();
}

void CheckedStart::leaveServer()
{
    load();
}

void CheckedStart::load()
{
    m_items.clear();
    const QJsonObject kept = m_store.value(m_server).toObject();
    for (auto it = kept.begin(); it != kept.end(); ++it) {
        const QJsonObject json = it.value().toObject();
        Item item;
        item.to = json.value(QStringLiteral("to")).toString();
        for (const auto &[key, field] : kSaved)
            item.*field = json.value(QLatin1String(key)).toBool();
        item.stage = item.whole ? Stage::Whole : Stage::Sent;
        item.restored = item.stopFirst = true;
        m_items.insert(it.key(), item);
    }
}

void CheckedStart::save()
{
    if (m_server.isEmpty())
        return;
    QJsonObject kept;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        QJsonObject json{{QStringLiteral("to"), it->to}};
        for (const auto &[key, field] : kSaved) {
            if ((*it).*field)
                json.insert(QLatin1String(key), true);
        }
        kept.insert(it.key(), json);
    }
    if (kept == m_store.value(m_server).toObject())
        return;
    if (kept.isEmpty())
        m_store.remove(m_server);
    else
        m_store.insert(m_server, kept);
    Q_EMIT storeChanged();
}

void CheckedStart::remove(const QStringList &hashes)
{
    for (const QString &hash : hashes)
        m_items.remove(hash);
    save();
}

bool CheckedStart::held() const
{
    return !m_hold.isNull() && (m_hold->held() || m_hold->busy());
}

bool CheckedStart::heldRunning(const QString &hash) const
{
    return !m_hold.isNull() && m_hold->hashes().contains(hash.toLower());
}

QStringList CheckedStart::starting() const
{
    QStringList out;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        if (it->starts && it->stage != Stage::Starting)
            out << it.key();
    }
    return out;
}

void CheckedStart::add(const QStringList &hashes, const QString &to, bool ran, bool fills)
{
    for (const QString &hash : hashes) {
        const Torrent torrent = m_torrents.isNull() ? Torrent() : m_torrents->torrent(hash);
        // Asked again while the first check runs: omaseed's own stop isn't a person's.
        const Item before = m_items.value(hash);
        Item item;
        item.to = to.isEmpty() ? QString() : SharedData::normalize(to);
        item.starts = ran || fills || before.starts;
        item.fills = fills;
        item.running = before.running || (ran && !TorrentModel::hidesStop(torrent.status.phase));
        // Told now: once it is pointed at other files, its error no longer says it.
        item.startsItself = before.startsItself || CheckReading::startsByItself(torrent);
        m_items.insert(hash, item);
    }
    save();
}

void CheckedStart::go(const QStringList &hashes, bool stopped)
{
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end() || it->stage != Stage::Held)
            continue;
        it->stage = Stage::Sent;
        it->stopFirst = !stopped;
        it->since = now();
    }
}

void CheckedStart::undo(const QStringList &hashes, bool stopped)
{
    QStringList again;
    QStringList left;
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end())
            continue;
        if (!stopped) {
            m_items.erase(it);
        } else if (it->running) {
            it->starts = it->whole = true;
            it->stage = Stage::Whole;
            again << hash;
        } else {
            left << hash;
            if (it->starts)
                Q_EMIT ended(hash, Why::Errored, -1);
        }
    }
    leave(left);
    start(again);
}

void CheckedStart::drop(const QStringList &hashes)
{
    QStringList here = hashes;
    here.removeIf([this](const QString &hash) { return !m_items.contains(hash); });
    leave(here);
}

void CheckedStart::staysStopped(const QString &hash, int percent)
{
    leave({hash});
    Q_EMIT ended(hash, percent < 0 ? Why::Errored : Why::Short, percent);
}

void CheckedStart::leave(const QStringList &hashes)
{
    remove(hashes);
    if (!m_hold.isNull())
        m_hold->release(hashes);
}

void CheckedStart::startAgain(const QStringList &hashes)
{
    QStringList now;
    for (const QString &hash : hashes) {
        if (const auto it = m_items.constFind(hash); it != m_items.cend() && !it->whole)
            continue; // a check of its own is under way here: that one decides
        now << hash;
        Item item;
        item.starts = item.running = item.whole = true;
        item.stage = Stage::Whole;
        m_items.insert(hash, item);
    }
    save();
    start(now);
}

void CheckedStart::start(const QStringList &hashes)
{
    if (hashes.isEmpty() || held())
        return;
    for (const QString &hash : hashes)
        m_items[hash].stage = Stage::Starting;
    Q_EMIT startRequested(hashes);
}

void CheckedStart::fill(const QStringList &hashes)
{
    for (const QString &hash : hashes) {
        if (const auto it = m_items.find(hash); it != m_items.end()) {
            it->starts = it->fills = it->running = true;
            it->stopped = false;
        }
    }
    save();
}

void CheckedStart::onRecheckResult(const QStringList &hashes, const ApiError &error)
{
    for (const QString &hash : hashes) {
        if (const auto it = m_items.find(hash); it != m_items.end())
            it->checkAnswer = error.isError() ? -1 : 1;
    }
}

void CheckedStart::onStartResult(const QStringList &hashes, const ApiError &error)
{
    QStringList over;
    QStringList refused;
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end() || it->stage != Stage::Starting)
            continue;
        if (!error.isError()) {
            over << hash;
        } else if (error.leavesUnknown() || ++it->refusals < kMaxStarts) {
            it->stage = Stage::Whole;
        } else {
            refused << hash;
            const double read = m_torrents.isNull() ? 0 : m_torrents->torrent(hash).progress;
            Q_EMIT ended(hash, Why::Short, percentOf(read));
        }
    }
    remove(over);
    leave(refused);
}

void CheckedStart::onStartThenStopResult(const QStringList &hashes, const ApiError &error)
{
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end() || it->stage != Stage::Cycling)
            continue;
        it->startsItself = error.isError(); // then once more
        it->stage = Stage::Sent;
        it->since = now();
        it->polls = it->stops = 0;
    }
    save();
}

/// Its stop and its re-point went out: its check is asked once both are seen.
CheckedStart::Next CheckedStart::begin(const QString &hash, Item &item, const Torrent &torrent)
{
    const TorrentPhase phase = torrent.status.phase;
    const QDateTime at = now();
    const bool checking = CheckReading::checking(phase);
    const bool runs = !checking && !isStopped(phase);
    if (!item.since.isValid())
        item.since = at;
    if (!item.restored && ++item.polls < kLandingPolls)
        return Next::Wait;
    if (!item.to.isEmpty() && SharedData::normalize(torrent.savePath) != item.to) {
        if (!item.restored && item.since.secsTo(at) < kPointSeconds)
            return Next::Wait;
        if (runs)
            return Next::Drop;
        // Never pointed: where it was, so it goes on there if that is what it did.
        if (item.running && phase == TorrentPhase::Stopped) {
            item.whole = true;
            item.stage = Stage::Whole;
            return held() ? Next::Wait : Next::Start;
        }
        if (item.starts)
            Q_EMIT ended(hash, Why::Errored, -1);
        return Next::Drop;
    }
    if (runs) {
        if (item.restored)
            return Next::Drop; // someone started it while omaseed was away
        if (item.since.secsTo(at) < kStopSeconds * (item.stops + 1))
            return Next::Wait;
        return ++item.stops <= kStopsAgain ? Next::Stop : Next::Drop;
    }
    // In error it doesn't say whether that stop landed, and unstopped its check never ends.
    if (std::exchange(item.stopFirst, false) && phase != TorrentPhase::Stopped) {
        item.restored = false;
        item.since = at;
        item.polls = 0;
        return Next::Stop;
    }
    if (checking && item.since.secsTo(at) < kPointSeconds)
        return Next::Wait; // qBittorrent reads a re-pointed torrent's record again first
    if (item.startsItself) {
        if (held())
            return Next::Wait;
        if (++item.cycles <= kMaxStarts)
            return Next::Cycle;
    }
    if (item.startsItself || (item.cycles > 0 && CheckReading::startsByItself(torrent))) {
        Q_EMIT ended(hash, Why::Errored, -1); // refused, or no file there either
        return Next::Drop;
    }
    return Next::Check;
}

CheckedStart::Next
CheckedStart::follow(const QString &hash, Item &item, bool fullUpdate, double reading)
{
    if (m_torrents->indexOfHash(hash) < 0)
        return Next::Drop; // removed: added again, it is another one's to start
    if (item.stage == Stage::Held || item.stage == Stage::Starting || item.stage == Stage::Cycling)
        return Next::Wait;
    const Torrent torrent = m_torrents->torrent(hash);
    const TorrentPhase phase = torrent.status.phase;
    const QDateTime at = now();
    const bool checking = CheckReading::checking(phase);
    if (phase == TorrentPhase::Moving || phase == TorrentPhase::Unknown)
        return Next::Wait;
    if (item.stage == Stage::Sent)
        return begin(hash, item, torrent);

    if (item.stage == Stage::Checking) {
        // A list told whole is one of a server started again, or lost since: its check may have
        // been cut, and it isn't taken up again (#379).
        if (item.checkAnswer < 0 || fullUpdate) {
            if (item.checkAnswer < 0 && !item.checkAgain()) {
                Q_EMIT ended(hash, Why::NotEnded, -1);
                return Next::Drop;
            }
            return Next::Check;
        }
        if (checking) {
            item.noteCheck(torrent, at);
            // One queued behind another check reads nothing: the clock stands only when none
            // of them reads on.
            if (!item.checkStuck(reading, at))
                return Next::Wait;
            Q_EMIT ended(hash, Why::NotEnded, -1);
            return Next::Drop;
        }
        if (!item.checkSettled(at))
            return Next::Wait;
        if (phase == TorrentPhase::Errored || phase == TorrentPhase::Missing) {
            Q_EMIT ended(hash, Why::Errored, -1);
            return Next::Drop;
        }
        const bool read = item.checkEnded(torrent, at);
        if (!read && phase == TorrentPhase::Stopped)
            item.noteCut(at);
        if (item.halted() && item.starts) { // somebody stopped it: only what it reads is said
            item.starts = item.fills = false;
            item.stopped = true;
        }
        if (!read && !item.fills) {
            if (item.checkAgain())
                return Next::Check;
            Q_EMIT ended(hash, Why::NotEnded, -1);
            return isStopped(phase) ? Next::Drop : Next::Stop;
        }
        // Asked while qBittorrent still read the torrent's record again after its re-point, a
        // check reads nothing at all (research/415-point-in-error, `missing`).
        if (torrent.progress <= 0 && !std::exchange(item.readNothing, true))
            return Next::Check;
        if ((torrent.progress < 1.0 && !item.fills) || item.stopped) {
            Q_EMIT ended(hash, Why::Short, percentOf(torrent.progress));
            return isStopped(phase) ? Next::Drop : Next::Stop;
        }
        if (!item.starts)
            return Next::Drop; // stopped by a person before all this
        item.whole = true;
        item.stage = Stage::Whole;
    }

    if (checking)
        return Next::Wait;
    if (!isStopped(phase))
        return Next::Drop; // running already
    if (phase != TorrentPhase::Stopped) {
        Q_EMIT ended(hash, Why::Errored, -1);
        return Next::Drop;
    }
    return held() ? Next::Wait : Next::Start;
}

void CheckedStart::onSynced(bool fullUpdate)
{
    if (m_items.isEmpty() || m_torrents.isNull())
        return;
    const double reading = CheckReading::readingOfAll(*m_torrents);
    QStringList check;
    QStringList cycle;
    QStringList starts;
    QStringList stop;
    QStringList runs;
    QStringList stay;
    const QStringList hashes = m_items.keys();
    for (const QString &hash : hashes) {
        Item &item = m_items[hash];
        switch (follow(hash, item, fullUpdate, reading)) {
        case Next::Wait:
            break;
        case Next::Check:
            item.stage = Stage::Checking;
            item.restored = false;
            item.askCheck(now());
            check << hash;
            break;
        case Next::Cycle:
            item.stage = Stage::Cycling;
            cycle << hash;
            break;
        case Next::Start:
            starts << hash;
            break;
        case Next::Stop:
            stop << hash;
            if (item.stage == Stage::Checking) // over, and running: stopped, and let go
                stay << hash;
            break;
        case Next::Drop: {
            const TorrentPhase phase = m_torrents->torrent(hash).status.phase;
            (TorrentModel::hidesStop(phase) || phase == TorrentPhase::Stopped ? stay : runs)
                << hash;
            break;
        }
        }
    }
    remove(runs);
    leave(stay);
    if (!stop.isEmpty())
        Q_EMIT stopRequested(stop);
    if (!cycle.isEmpty())
        Q_EMIT startThenStopRequested(cycle);
    if (!check.isEmpty())
        Q_EMIT recheckRequested(check);
    start(starts);
}

} // namespace omaseed::core
