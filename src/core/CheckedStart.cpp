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

bool inError(TorrentPhase phase)
{
    return phase == TorrentPhase::Errored || phase == TorrentPhase::Missing;
}

bool isStopped(TorrentPhase phase)
{
    return phase == TorrentPhase::Stopped || inError(phase);
}

int percentOf(double progress)
{
    return int(std::clamp(progress, 0.0, 1.0) * 100);
}

} // namespace

const std::array<std::pair<const char *, bool CheckedStart::Item::*>, 8> CheckedStart::kSaved{{
    {"starts", &Item::starts},
    {"fills", &Item::fills},
    {"running", &Item::running},
    {"whole", &Item::whole},
    {"unknown", &Item::unknown},
    {"startsItself", &Item::startsItself},
    {"left", &Item::left},
    {"lent", &Item::lent},
}};

CheckedStart::CheckedStart(QObject *parent)
    : QObject(parent)
{}

bool CheckedStart::wasDownloading(const Torrent &torrent)
{
    return !torrent.completionOn.isValid() || (torrent.progress > 0 && torrent.progress < 1);
}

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

bool CheckedStart::waitsForPause(const QString &hash) const
{
    if (m_hold.isNull() || !m_items.value(hash).lent)
        return held();
    // It ran, so a pause that was there before isn't about it: one pressed since has it.
    return m_hold->busy() || m_hold->hashes().contains(hash.toLower());
}

bool CheckedStart::stoppedRunning(const QString &hash) const
{
    return m_items.value(hash).starts ||
           (!m_hold.isNull() && m_hold->hashes().contains(hash.toLower()));
}

bool CheckedStart::waits(const QString &hash) const
{
    const auto it = m_items.constFind(hash);
    return it != m_items.cend() && !it->left;
}

bool CheckedStart::reads(const QString &hash) const
{
    const Item item = m_items.value(hash);
    // Its start and its stop wait for the pause too.
    const bool paused = item.startsItself && waitsForPause(hash);
    return waits(hash) && !item.whole && item.stage != Stage::Starting && !paused;
}

int CheckedStart::forgetServer(const QString &id)
{
    const QJsonObject kept = m_store.take(id).toObject();
    if (id == m_server)
        m_items.clear();
    if (!kept.isEmpty())
        Q_EMIT storeChanged();
    return int(std::count_if(kept.begin(), kept.end(), [](const QJsonValue &item) {
        return item[QStringLiteral("starts")].toBool() && !item[QStringLiteral("left")].toBool();
    }));
}

QStringList CheckedStart::starting() const
{
    QStringList out;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        if (it->starts && !it->left && it->stage != Stage::Starting)
            out << it.key();
    }
    return out;
}

void CheckedStart::add(const QStringList &hashes,
                       const QString &to,
                       std::optional<bool> ran,
                       bool fills)
{
    for (const QString &hash : hashes) {
        const Torrent torrent = m_torrents.isNull() ? Torrent() : m_torrents->torrent(hash);
        // Asked again while the first check runs: omaseed's own stop isn't a person's.
        const Item before = m_items.value(hash);
        Item item;
        item.to = to.isEmpty() ? QString() : SharedData::normalize(to);
        item.starts = ran.value_or(false) || fills || before.starts;
        item.unknown = !ran && !item.starts;
        item.fills = fills;
        item.running = before.running ||
                       (ran.value_or(false) && !TorrentModel::hidesStop(torrent.status.phase));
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
    end(left);
    start(again);
}

void CheckedStart::borrow(const QString &hash, bool ran)
{
    if (waits(hash)) { // its check, cut by this stop, is asked again after
        Item &item = m_items[hash];
        item.stage = Stage::Held;
        item.borrowed = true;
        item.cut = !item.whole;
        item.restored = false;
        item.polls = item.stops = 0;
        return;
    }
    if (!ran)
        return;
    Item item;
    item.starts = item.running = item.whole = item.borrowed = item.lent = true;
    m_items.insert(hash, item);
    save();
}

void CheckedStart::borrowedLosesPieces(const QString &hash, bool loses)
{
    const auto it = m_items.find(hash);
    if (it == m_items.end() || !it->borrowed || !it->lent || it->cut)
        return;
    it->whole = !loses;
    it->fills = loses;
    save();
}

void CheckedStart::borrowedIsChecked(const QString &hash, const ApiError &error)
{
    const auto it = m_items.find(hash);
    if (it == m_items.end() || !it->lent || it->stage != Stage::Starting)
        return;
    if (!error.leavesUnknown()) {
        remove({hash});
        return;
    }
    it->stage = Stage::Held;
    go({hash}, false);
}

void CheckedStart::borrowRefused(const QString &hash)
{
    const auto it = m_items.find(hash);
    if (it == m_items.end() || !it->borrowed)
        return;
    if (it->whole) {
        remove({hash});
        return;
    }
    it->borrowed = it->cut = false;
    go({hash}, false);
}

CheckedStart::Start CheckedStart::giveBack(const QString &hash)
{
    const auto it = m_items.find(hash);
    if (it == m_items.end())
        return Start::Never;
    if (!std::exchange(it->borrowed, false))
        return Start::Later; // pointed elsewhere meanwhile: its check decides
    const bool cut = std::exchange(it->cut, false);
    if (!cut && !waitsForPause(hash)) { // who asks checks it too, if it lost pieces
        it->stage = Stage::Starting;
        return Start::Now;
    }
    if (it->whole)
        it->stage = Stage::Whole;
    else
        go({hash});
    return Start::Later;
}

bool CheckedStart::startsBackOn(const QString &server, const QString &hash) const
{
    const QJsonObject kept = m_store.value(server).toObject().value(hash).toObject();
    return kept.value(QStringLiteral("starts")).toBool() &&
           !kept.value(QStringLiteral("left")).toBool();
}

void CheckedStart::staysStopped(const QString &hash, int percent)
{
    m_items[hash].starts = percent < 0;
    end({hash});
    Q_EMIT ended(hash, percent < 0 ? Why::Errored : Why::Short, percent);
}

void CheckedStart::end(const QStringList &hashes)
{
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end())
            continue;
        if (it->starts && !m_torrents.isNull() && inError(m_torrents->torrent(hash).status.phase)) {
            Item kept;
            kept.starts = kept.left = true;
            *it = kept;
        } else {
            m_items.erase(it);
        }
    }
    save();
    if (!m_hold.isNull())
        m_hold->release(hashes);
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
        if (const auto it = m_items.constFind(hash);
            it != m_items.cend() && !it->whole && !it->left)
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
    QStringList now;
    for (const QString &hash : hashes) {
        if (waitsForPause(hash))
            continue;
        m_items[hash].stage = Stage::Starting;
        now << hash;
    }
    if (!now.isEmpty())
        Q_EMIT startRequested(now);
}

void CheckedStart::fill(const QStringList &hashes)
{
    for (const QString &hash : hashes) {
        if (const auto it = m_items.find(hash); it != m_items.end()) {
            it->starts = it->fills = it->running = true;
            it->unknown = false;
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
            if (it->whole) // else it is kept until its check is asked: borrowedIsChecked()
                over << hash;
        } else if (error.leavesUnknown() || ++it->refusals < kMaxStarts) {
            it->stage = it->whole ? Stage::Whole : Stage::Sent;
        } else {
            refused << hash;
            const double read = m_torrents.isNull() ? 0 : m_torrents->torrent(hash).progress;
            Q_EMIT ended(hash, Why::Short, percentOf(read));
        }
    }
    remove(over);
    end(refused);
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
            return waitsForPause(hash) ? Next::Wait : Next::Start;
        }
        if (item.starts)
            Q_EMIT ended(hash, Why::Errored, -1);
        return Next::Drop;
    }
    // Someone started it while omaseed was away. One that lost pieces has its check to come all
    // the same: it is stopped for it (C96 PT5).
    if (runs && item.restored && (!item.lent || item.whole))
        return Next::Drop;
    if (runs && !item.restored) {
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
        if (waitsForPause(hash))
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
    // Removed: added again, it is another one's to start. Unless it is that add's own ("add it
    // again"), which the list has a poll or two later.
    if (m_torrents->indexOfHash(hash) < 0)
        return item.stage == Stage::Sent && !item.restored && ++item.polls <= kLandingPolls
                   ? Next::Wait
                   : Next::Drop;
    if (item.left) // until its error is gone: started, or checked by the person
        return TorrentModel::hidesStop(m_torrents->torrent(hash).status.phase) ? Next::Wait
                                                                               : Next::Drop;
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
        if (inError(phase)) {
            Q_EMIT ended(hash, Why::Errored, -1);
            return Next::Drop;
        }
        // Where its progress doesn't say that it was cut, its pace does, and it is asked again.
        if (!item.fills && !CheckReading::progressIsRead(torrent) &&
            !item.checkEnded(torrent, at)) {
            const bool again = item.checkAgain();
            item.checkPaceOld = true; // what it has read is in memory by now
            if (again)
                return Next::Check;
            Q_EMIT ended(hash, Why::NotEnded, -1);
            return isStopped(phase) ? Next::Drop : Next::Stop;
        }
        // Asked while qBittorrent still read the torrent's record again after its re-point, a
        // check reads nothing at all (research/415-point-in-error, `missing`).
        if (torrent.progress <= 0 && !std::exchange(item.readNothing, true))
            return Next::Check;
        const bool reads = item.fills || torrent.progress >= 1.0;
        if (!reads || (item.unknown && isStopped(phase)))
            Q_EMIT ended(hash, Why::Short, percentOf(torrent.progress));
        if (!reads)
            return isStopped(phase) ? Next::Drop : Next::Stop;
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
    return waitsForPause(hash) ? Next::Wait : Next::Start;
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
    end(stay);
    if (!stop.isEmpty())
        Q_EMIT stopRequested(stop);
    if (!cycle.isEmpty())
        Q_EMIT startThenStopRequested(cycle);
    if (!check.isEmpty())
        Q_EMIT recheckRequested(check);
    start(starts);
}

} // namespace omaseed::core
