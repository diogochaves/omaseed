#include "core/CheckedStart.hpp"

#include "core/SharedData.hpp"
#include "core/TorrentModel.hpp"

#include <algorithm>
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
constexpr int kMaxStarts = 3;

bool isStopped(TorrentPhase phase)
{
    return phase == TorrentPhase::Stopped || phase == TorrentPhase::Errored ||
           phase == TorrentPhase::Missing;
}

} // namespace

CheckedStart::CheckedStart(QObject *parent)
    : QObject(parent)
{}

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
        item.starts = json.value(QStringLiteral("starts")).toBool();
        item.fills = json.value(QStringLiteral("fills")).toBool();
        item.stage = Stage::Sent;
        item.restored = true;
        m_items.insert(it.key(), item);
    }
}

void CheckedStart::save()
{
    if (m_server.isEmpty())
        return;
    QJsonObject kept;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it)
        kept.insert(it.key(),
                    QJsonObject{{QStringLiteral("to"), it->to},
                                {QStringLiteral("starts"), it->starts},
                                {QStringLiteral("fills"), it->fills}});
    if (kept == m_store.value(m_server).toObject())
        return;
    if (kept.isEmpty())
        m_store.remove(m_server);
    else
        m_store.insert(m_server, kept);
    Q_EMIT storeChanged();
}

void CheckedStart::add(const QStringList &hashes, const QString &to, bool starts, bool fills)
{
    for (const QString &hash : hashes) {
        Item item;
        item.to = to.isEmpty() ? QString() : SharedData::normalize(to);
        // Asked again while the first check runs: omaseed's own stop isn't a person's.
        item.starts = starts || m_items.value(hash).starts;
        item.fills = fills;
        m_items.insert(hash, item);
    }
    save();
}

void CheckedStart::go(const QStringList &hashes)
{
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end() || it->stage != Stage::Held)
            continue;
        it->stage = Stage::Sent;
        it->since = now();
    }
}

void CheckedStart::drop(const QStringList &hashes)
{
    for (const QString &hash : hashes)
        m_items.remove(hash);
    save();
}

void CheckedStart::fill(const QStringList &hashes)
{
    for (const QString &hash : hashes) {
        if (const auto it = m_items.find(hash); it != m_items.end())
            it->starts = it->fills = true;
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
    for (const QString &hash : hashes) {
        const auto it = m_items.find(hash);
        if (it == m_items.end() || it->stage != Stage::Starting)
            continue;
        if (error.isError() && it->startsSent < kMaxStarts)
            it->stage = Stage::Whole;
        else
            over << hash;
    }
    drop(over);
}

CheckedStart::Next
CheckedStart::follow(const QString &hash, Item &item, bool fullUpdate, double reading)
{
    if (item.stage == Stage::Held || item.stage == Stage::Starting)
        return Next::Wait;
    if (m_torrents->indexOfHash(hash) < 0)
        return fullUpdate ? Next::Drop : Next::Wait; // removed
    const Torrent torrent = m_torrents->torrent(hash);
    const TorrentPhase phase = torrent.status.phase;
    const QDateTime at = now();
    const bool checking = CheckReading::checking(phase);
    if (phase == TorrentPhase::Moving || phase == TorrentPhase::Unknown)
        return Next::Wait;

    if (item.stage == Stage::Sent) {
        ++item.polls;
        if (!item.since.isValid())
            item.since = at;
        const bool there = item.to.isEmpty() || SharedData::normalize(torrent.savePath) == item.to;
        if (!item.restored && item.polls < kLandingPolls)
            return Next::Wait;
        if (!there) {
            // Never pointed: as it was, so what omaseed stopped runs again.
            if (!item.restored && item.since.secsTo(at) < kPointSeconds)
                return Next::Wait;
            if (item.starts && isStopped(phase))
                return Next::Start;
            return Next::Drop;
        }
        if (checking && !item.restored)
            return Next::Wait; // qBittorrent reads a re-pointed torrent's record again first
        if (!checking && !isStopped(phase)) {
            if (item.restored)
                return Next::Drop; // someone started it while omaseed was away
            if (item.since.secsTo(at) < kStopSeconds * (item.stops + 1))
                return Next::Wait;
            return ++item.stops <= kStopsAgain ? Next::Stop : Next::Drop;
        }
        return Next::Check;
    }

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
        if (!item.fills && !item.checkEnded(torrent, at)) {
            if (item.checkAgain())
                return Next::Check;
            Q_EMIT ended(hash, Why::NotEnded, -1);
            return isStopped(phase) ? Next::Drop : Next::Stop;
        }
        // Asked while qBittorrent still read the torrent's record again after its re-point, a
        // check reads nothing at all (research/415-point-in-error, `missing`).
        if (torrent.progress <= 0 && !std::exchange(item.readNothing, true))
            return Next::Check;
        if (torrent.progress < 1.0 && !item.fills) {
            Q_EMIT ended(hash, Why::Short, int(std::clamp(torrent.progress, 0.0, 1.0) * 100));
            return isStopped(phase) ? Next::Drop : Next::Stop;
        }
        if (!isStopped(phase) || !item.starts)
            return Next::Drop; // running already, or stopped by a person before all this
        item.stage = Stage::Whole;
    }
    return m_held && m_held() ? Next::Wait : Next::Start;
}

void CheckedStart::onSynced(bool fullUpdate)
{
    if (m_items.isEmpty() || m_torrents.isNull())
        return;
    const double reading = CheckReading::readingOfAll(*m_torrents);
    QStringList check;
    QStringList start;
    QStringList stop;
    QStringList gone;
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
        case Next::Start:
            start << hash;
            item.stage = Stage::Starting;
            ++item.startsSent;
            break;
        case Next::Stop:
            stop << hash;
            if (item.stage == Stage::Checking) // over, and running: stopped, and let go
                gone << hash;
            break;
        case Next::Drop:
            gone << hash;
            break;
        }
    }
    drop(gone);
    if (!stop.isEmpty())
        Q_EMIT stopRequested(stop);
    if (!check.isEmpty())
        Q_EMIT recheckRequested(check);
    if (!start.isEmpty())
        Q_EMIT startRequested(start);
}

} // namespace omaseed::core
