#include "core/CheckReading.hpp"

#include "core/TorrentModel.hpp"

#include <algorithm>

namespace omaseed::core {

namespace {

/// No check reads faster than this, per ms (one core hashes 2 to 3 GB/s).
constexpr double kFastestCheckPerMs = 4.0e6;
/// It ended when what it still had to read fits in this many times what it could have read
/// since the last poll, at the fastest pace seen: a pace isn't even.
constexpr double kCheckSlack = 2;
/// Polls are at least this far apart, whatever the clock says between two of them.
constexpr qint64 kCheckGapFloorMs = 1000;
/// One this small, never seen running, ended between two polls; a bigger one is believed when
/// it happens twice in a row. So is one this small seen once, early: too early for a pace.
constexpr qint64 kQuickCheckBytes = 256LL * 1024 * 1024;

} // namespace

bool CheckReading::checking(TorrentPhase phase)
{
    return phase == TorrentPhase::Checking || phase == TorrentPhase::Loading;
}

double CheckReading::readingOf(const Torrent &torrent)
{
    return torrent.recheckProgress >= 0 ? torrent.recheckProgress : torrent.progress;
}

double CheckReading::readingOfAll(const TorrentModel &torrents)
{
    double all = 0;
    for (int row = 0; row < torrents.count(); ++row) {
        const Torrent &torrent = torrents.torrentAt(row);
        if (checking(torrent.status.phase))
            all += readingOf(torrent);
    }
    return all;
}

bool CheckReading::startsByItself(const Torrent &torrent)
{
    return torrent.status.phase == TorrentPhase::Errored &&
           torrent.errorMessage.contains(QLatin1String("No data found"), Qt::CaseInsensitive);
}

void CheckReading::askCheck(const QDateTime &at)
{
    checkSeen = false;
    checkRead = -1;
    checkReadAt = QDateTime();
    checkPace = 0;
    checkPaced = false;
    checkQuietAt = at;
    checkGapMs = 0;
    checkLost = false;
    checkProgress = -1;
    checkChangedAt = QDateTime();
    checkPolls = 0;
    checkAnswer = 0;
}

void CheckReading::noteCheck(const Torrent &torrent, const QDateTime &at)
{
    const double read = readingOf(torrent);
    const bool running = torrent.status.phase == TorrentPhase::Checking &&
                         !torrent.status.has(TorrentFlag::Queued) && read > 0;
    if (!running || read < checkRead) {
        // Waiting behind another check, or begun again: nothing it read before counts.
        checkSeen = false;
        checkRead = -1;
        checkPace = 0;
        checkPaced = false;
        checkGapMs = 0;
        checkPolls = 0;
    }
    if (!running) {
        checkQuietAt = at;
        return;
    }
    const bool first = checkRead < 0;
    const qint64 ms = (first ? checkQuietAt : checkReadAt).msecsTo(at);
    if (ms > 0)
        checkPace = std::max(checkPace, (read - (first ? 0 : checkRead)) / double(ms));
    checkPaced = !first;
    if (checkPaced) {
        checkOwnPace = std::max(checkOwnPace, checkPace);
        checkPaceOld = false;
    }
    checkSeen = true;
    checkRead = read;
    checkReadAt = at;
}

bool CheckReading::checkSettled(const QDateTime &at)
{
    if (checkSeen)
        return true;
    if (checkAnswer == 0)
        return false;
    checkGapMs = std::max(checkGapMs, checkQuietAt.msecsTo(at));
    checkQuietAt = at;
    return ++checkPolls >= kCheckQuietPolls;
}

bool CheckReading::checkEnded(const Torrent &torrent, const QDateTime &at) const
{
    if (checkEndedAt(checkOwnPace, torrent, at))
        return true;
    // Every one asked since omaseed started went too fast for the pace it kept: that is how a check
    // read from memory goes. A person's stop, or a server's, doesn't come each time.
    return checkPaceOld && checksCut >= kCheckRepeats && checkEndedAt(0, torrent, at);
}

bool CheckReading::checkEndedAt(double pace, const Torrent &torrent, const QDateTime &at) const
{
    const double bytes = double(torrent.size);
    if (!checkSeen) {
        // It ran within one gap between polls. Once one was seen at its pace, that pace says
        // whether the whole of it fits there.
        const auto ms = double(std::max(checkGapMs, kCheckGapFloorMs));
        return bytes <= kFastestCheckPerMs * ms && (pace <= 0 || pace * ms >= 1.0) &&
               (bytes <= double(kQuickCheckBytes) || checkUnseen);
    }
    const double left = 1.0 - checkRead;
    if (left <= 0)
        return true;
    const auto ms = double(std::max(checkReadAt.msecsTo(at), kCheckGapFloorMs));
    if (left * bytes > kFastestCheckPerMs * ms)
        return false;
    // A first reading is mostly the wait for it to start, and may come at the same point each
    // time it is asked. Not after one whose pace said it had far to go.
    return left <= checkPace * ms * kCheckSlack ||
           (bytes <= double(kQuickCheckBytes) && !checkPaced && checkCutOnce && pace <= 0);
}

void CheckReading::noteCut(const QDateTime &at)
{
    if (!checkSeen)
        return;
    checkHalted = checkHalted || checkPaced;
    if (checkPaced)
        return;
    cutLeft = 1.0 - checkRead;
    cutMs = std::max(checkReadAt.msecsTo(at), kCheckGapFloorMs);
}

bool CheckReading::halted() const
{
    return checkHalted ||
           (checkOwnPace > 0 && !checkPaceOld && cutLeft > checkOwnPace * cutMs * kCheckSlack);
}

bool CheckReading::checkAgain()
{
    checkUnseen = !checkSeen;
    checkCutOnce = checkSeen && !checkPaced;
    return ++checksCut <= kCheckRepeats;
}

bool CheckReading::checkStuck(double read, const QDateTime &at)
{
    // #330's B2: a check reads on, piece by piece; one whose reading stands still this long
    // never ends (Deluge's, research/294-locate (5): Checking at 0 % for good).
    if (!checkChangedAt.isValid() || read != checkProgress) {
        checkProgress = read;
        checkChangedAt = at;
        return false;
    }
    return checkChangedAt.secsTo(at) >= kCheckStuckSeconds;
}

} // namespace omaseed::core
