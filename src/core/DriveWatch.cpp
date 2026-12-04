#include "core/DriveWatch.hpp"

#include "core/Format.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace omaseed::core {

namespace {

using Queueing = std::optional<AgentAnswers::QueueingNow>;

/// The busy share of the span between two readings, 0–100.
double busyBetween(const DriveSample &from, const DriveSample &to)
{
    const qint64 span = to.atMs - from.atMs;
    if (span <= 0)
        return 0;
    const double ticks = double(to.ioTicksMs - from.ioTicksMs);
    return std::clamp(ticks * 100.0 / double(span), 0.0, 100.0);
}

/// Whether a server's queue would bring the downloads there down to a few (BZ5's way out,
/// BZ8's `queueing` way): more download there than the suggested count, and the engine lets
/// more than that run, or nobody knows its limit.
bool queueHelps(const DriveReading &reading, EngineKind engine, const Queueing &queueing)
{
    if (reading.load.downloading <= DriveWatch::kSuggestedDownloads)
        return false;
    if (!queueing)
        return true;
    // Deluge always queues; only its active downloading limit counts.
    if (engine != EngineKind::Deluge && !queueing->on)
        return true;
    const std::optional<int> limit = queueing->downloads;
    return !limit || *limit < 0 || *limit > DriveWatch::kSuggestedDownloads;
}

/// Queueing off as the engine says it (qBittorrent's and Transmission's switch; Deluge has
/// none).
bool queueOff(EngineKind engine, const Queueing &queueing)
{
    return engine != EngineKind::Deluge && (!queueing || !queueing->on);
}

/// "312 downloading at once", "1 rechecking (412 GB)", "2 moving to or from it": what
/// competes there, counted (BZ5). "at once" only where queueing would help.
QStringList competing(const DriveReading &reading, EngineKind engine)
{
    const DriveLoad &load = reading.load;
    QStringList parts;
    if (load.downloading > 0) {
        parts.append(load.downloading > DriveWatch::kSuggestedDownloads
                         ? QCoreApplication::translate(
                               "DriveWatch", "%n downloading at once", nullptr, load.downloading)
                         : QCoreApplication::translate(
                               "DriveWatch", "%n downloading", nullptr, load.downloading));
    }
    if (load.checking > 0) {
        // The engine's own word for a check (C25): qBittorrent rechecks, Transmission
        // verifies, Deluge checks.
        QString checks;
        switch (engine) {
        case EngineKind::Transmission:
            checks =
                QCoreApplication::translate("DriveWatch", "%n verifying", nullptr, load.checking);
            break;
        case EngineKind::Deluge:
            checks =
                QCoreApplication::translate("DriveWatch", "%n checking", nullptr, load.checking);
            break;
        case EngineKind::Qbittorrent:
        case EngineKind::Unknown:
            checks =
                QCoreApplication::translate("DriveWatch", "%n rechecking", nullptr, load.checking);
            break;
        }
        if (load.checkingBytes > 0)
            checks += QStringLiteral(" (%1)").arg(Format::size(load.checkingBytes));
        parts.append(checks);
    }
    if (load.moving > 0) {
        parts.append(QCoreApplication::translate(
            "DriveWatch", "%n moving to or from it", nullptr, load.moving));
    }
    return parts;
}

/// The queue half of the way out, with the suggested count (BZ5; C54 QD5's 15 for a hard disk,
/// #349).
QString queueWay(EngineKind engine, const Queueing &queueing)
{
    const int few = DriveWatch::kSuggestedDownloads;
    switch (engine) {
    case EngineKind::Transmission:
        return queueOff(engine, queueing)
                   ? QCoreApplication::translate(
                         "DriveWatch",
                         "Turn the download queue on with a few at once: %1 at a "
                         "time keeps a hard drive writing in long runs.")
                         .arg(few)
                   : QCoreApplication::translate(
                         "DriveWatch",
                         "Lower the download queue to a few: %1 at a time keeps a "
                         "hard drive writing in long runs.")
                         .arg(few);
    case EngineKind::Deluge:
        return QCoreApplication::translate("DriveWatch",
                                           "Lower active downloading to a few: %1 at a time "
                                           "keeps a hard drive writing in long runs.")
            .arg(few);
    case EngineKind::Qbittorrent:
    case EngineKind::Unknown:
        break;
    }
    return queueOff(engine, queueing)
               ? QCoreApplication::translate("DriveWatch",
                                             "Turn queueing on with a few active: %1 at a time "
                                             "keeps a hard drive writing in long runs.")
                     .arg(few)
               : QCoreApplication::translate("DriveWatch",
                                             "Lower Active at once: %1 at a time keeps a hard "
                                             "drive writing in long runs.")
                     .arg(few);
}

/// The stop half: "Or stop the downloads there until the recheck ends." after a queue way,
/// capitalised when it is the only way.
QString stopWay(EngineKind engine, bool checking, bool after)
{
    if (!checking) {
        return after ? QString()
                     : QCoreApplication::translate(
                           "DriveWatch", "Stop some of the downloads there, or let them finish.");
    }
    switch (engine) {
    case EngineKind::Transmission:
        return after ? QCoreApplication::translate(
                           "DriveWatch", "Or stop the downloads there until the verify ends.")
                     : QCoreApplication::translate(
                           "DriveWatch", "Stop the downloads there until the verify ends.");
    case EngineKind::Deluge:
        return after ? QCoreApplication::translate(
                           "DriveWatch", "Or stop the downloads there until the check ends.")
                     : QCoreApplication::translate(
                           "DriveWatch", "Stop the downloads there until the check ends.");
    case EngineKind::Qbittorrent:
    case EngineKind::Unknown:
        break;
    }
    return after ? QCoreApplication::translate(
                       "DriveWatch", "Or stop the downloads there until the recheck ends.")
                 : QCoreApplication::translate("DriveWatch",
                                               "Stop the downloads there until the recheck ends.");
}

} // namespace

int DriveReading::busyPercent() const
{
    return busy ? int(std::floor(*busy)) : 0;
}

double DriveReading::mbPerSecond() const
{
    return std::round(double(bytesPerSecond) / (1024.0 * 1024.0) * 10.0) / 10.0;
}

void DriveWatch::observe(const QString &folder,
                         DriveKind::Kind kind,
                         const DriveSample &sample,
                         const DriveLoad &load)
{
    Watched &watched = m_drives[folder];
    watched.reading.folder = folder;
    watched.reading.kind = kind;
    watched.reading.load = load;

    std::deque<DriveSample> &samples = watched.samples;
    if (!samples.empty()) {
        const DriveSample &last = samples.back();
        if (sample.atMs <= last.atMs)
            return;
        const bool wentBack = sample.ioTicksMs < last.ioTicksMs || sample.writes < last.writes ||
                              sample.sectorsWritten < last.sectorsWritten;
        if (wentBack || sample.atMs - last.atMs > kGapMs) {
            samples.clear();
            watched.belowSinceMs = -1;
        }
    }
    samples.push_back(sample);
    // Keep the newest reading at or before the window's start as its base, nothing older.
    while (samples.size() > 1 && samples.at(1).atMs <= sample.atMs - kWindowMs)
        samples.pop_front();
    measure(watched);
}

void DriveWatch::measure(Watched &watched)
{
    DriveReading &reading = watched.reading;
    const std::deque<DriveSample> &samples = watched.samples;
    if (samples.size() < 2) {
        reading.busy.reset();
        reading.writesPerSecond = 0;
        reading.bytesPerSecond = 0;
    } else {
        const DriveSample &first = samples.front();
        const DriveSample &last = samples.back();
        const double seconds = double(last.atMs - first.atMs) / 1000.0;
        reading.busy = busyBetween(first, last);
        reading.writesPerSecond = double(last.writes - first.writes) / seconds;
        reading.bytesPerSecond =
            qint64(double(last.sectorsWritten - first.sectorsWritten) * 512.0 / seconds);
    }

    // BZ2: only a hard disk, and only while something downloads or checks there.
    const bool active = reading.load.downloading + reading.load.checking > 0;
    if (reading.kind != DriveKind::Kind::Hdd || !active || samples.size() < 2) {
        if (reading.kind != DriveKind::Kind::Hdd || !active) {
            reading.saturated = false;
            reading.saturatedSinceMs = -1;
            watched.belowSinceMs = -1;
        }
        return;
    }

    const DriveSample &last = samples.back();
    if (!reading.saturated) {
        // On from 90 % over a whole 30 s: a single slow write never shows it.
        const bool wholeWindow = last.atMs - samples.front().atMs >= kWindowMs;
        if (wholeWindow && *reading.busy >= kOnPercent) {
            reading.saturated = true;
            reading.saturatedSinceMs = last.atMs;
            watched.belowSinceMs = -1;
        }
        return;
    }

    // Off after 60 s of readings (each 5 s step, the board's line) under 70 %; a reading at
    // 70 % or more starts the minute again.
    const DriveSample &before = samples.at(samples.size() - 2);
    if (busyBetween(before, last) < kOffPercent) {
        if (watched.belowSinceMs < 0)
            watched.belowSinceMs = before.atMs;
        if (last.atMs - watched.belowSinceMs >= kClearMs) {
            reading.saturated = false;
            reading.saturatedSinceMs = -1;
            watched.belowSinceMs = -1;
        }
    } else {
        watched.belowSinceMs = -1;
    }
}

void DriveWatch::keepOnly(const QStringList &folders)
{
    for (auto it = m_drives.begin(); it != m_drives.end();) {
        if (folders.contains(it.key()))
            ++it;
        else
            it = m_drives.erase(it);
    }
}

void DriveWatch::clear()
{
    m_drives.clear();
}

QList<DriveReading> DriveWatch::drives() const
{
    QList<DriveReading> out;
    out.reserve(m_drives.size());
    for (const Watched &watched : m_drives)
        out.append(watched.reading);
    std::sort(out.begin(), out.end(), [](const DriveReading &a, const DriveReading &b) {
        return a.folder < b.folder;
    });
    return out;
}

std::optional<DriveReading> DriveWatch::drive(const QString &folder) const
{
    const auto it = m_drives.constFind(folder);
    if (it == m_drives.constEnd())
        return std::nullopt;
    return it->reading;
}

std::optional<DriveReading> DriveWatch::slowest() const
{
    std::optional<DriveReading> best;
    for (const DriveReading &reading : drives()) {
        if (reading.saturated && (!best || reading.busy.value_or(0) > best->busy.value_or(0)))
            best = reading;
    }
    return best;
}

QString DriveWatch::queueWords(EngineKind engine, const Queueing &queueing, bool card)
{
    if (!queueing)
        return {};
    const std::optional<int> limit = queueing->downloads;
    switch (engine) {
    case EngineKind::Transmission:
        if (!queueing->on)
            return QCoreApplication::translate("DriveWatch",
                                               "Transmission's download queue is off");
        if (limit && *limit >= 0)
            return QCoreApplication::translate(
                "DriveWatch",
                "Transmission's download queue lets %n download at once",
                nullptr,
                *limit);
        return QCoreApplication::translate("DriveWatch", "Transmission's download queue is on");
    case EngineKind::Deluge:
        // Deluge always queues: its active downloading limit is the queue (C54 QD4).
        if (!limit)
            return QCoreApplication::translate("DriveWatch",
                                               "Deluge queues by its active downloading limit");
        if (*limit < 0)
            return QCoreApplication::translate("DriveWatch",
                                               "Deluge has no limit on active downloading");
        return QCoreApplication::translate(
            "DriveWatch", "Deluge lets %n download at once (active downloading)", nullptr, *limit);
    case EngineKind::Qbittorrent:
    case EngineKind::Unknown:
        break;
    }
    if (!queueing->on)
        return card ? QCoreApplication::translate(
                          "DriveWatch", "queueing is off: every torrent downloads at once")
                    : QCoreApplication::translate("DriveWatch", "queueing is off");
    if (!limit)
        return QCoreApplication::translate("DriveWatch", "queueing is on");
    if (*limit < 0)
        return QCoreApplication::translate("DriveWatch",
                                           "queueing is on, with no limit on downloads");
    return QCoreApplication::translate(
        "DriveWatch", "queueing is on, %n downloads at once", nullptr, *limit);
}

bool DriveWatch::somethingElse(const DriveReading &reading)
{
    const DriveLoad &load = reading.load;
    if (load.checking > 0 || load.moving > 0 || reading.bytesPerSecond <= 0)
        return false;
    return load.writingBytesPerSecond * 4 < reading.bytesPerSecond;
}

QString DriveWatch::figures(const DriveReading &reading)
{
    return QCoreApplication::translate("DriveWatch", "%1 writes/s · %2")
        .arg(qRound64(reading.writesPerSecond))
        .arg(reading.bytesPerSecond > 0 ? Format::speed(reading.bytesPerSecond)
                                        : QStringLiteral("0 MB/s"));
}

WhySlow
DriveWatch::whySlow(const DriveReading &reading, EngineKind engine, const Queueing &queueing)
{
    WhySlow why;
    why.folder = reading.folder;
    why.busy = reading.busyPercent();
    why.queueWords = queueWords(engine, queueing, true);
    why.figures = figures(reading);
    why.somethingElse = somethingElse(reading);

    // BZ5: the drive by its folder, how busy, what competes counted, the queue's state.
    QString sentence = QCoreApplication::translate("DriveWatch", "%1 is %2 % busy")
                           .arg(reading.folder)
                           .arg(why.busy);
    const QStringList parts = competing(reading, engine);
    if (!parts.isEmpty())
        sentence += QStringLiteral(": ") + parts.join(QStringLiteral(", "));
    if (const QString queue = queueWords(engine, queueing); !queue.isEmpty())
        sentence += QStringLiteral("; ") + queue;
    why.sentence = sentence + QLatin1Char('.');

    // Then the way out in one line, and BZ8's ways for agents.
    const bool checking = reading.load.checking > 0;
    if (why.somethingElse) {
        why.wayOut = QCoreApplication::translate(
            "DriveWatch",
            "omaseed's torrents use little of it; something else on this machine "
            "is busy there (a copy, a backup, an indexer).");
    } else if (queueHelps(reading, engine, queueing)) {
        why.wayOut = queueWay(engine, queueing);
        if (const QString stop = stopWay(engine, checking, true); !stop.isEmpty())
            why.wayOut += QLatin1Char(' ') + stop;
        why.ways.append({QStringLiteral("queueing"), kSuggestedDownloads});
    } else if (reading.load.downloading > 0) {
        why.wayOut = stopWay(engine, checking, false);
    } else {
        why.wayOut = QCoreApplication::translate("DriveWatch", "It eases when the check ends.");
    }
    if (reading.load.downloading > 0)
        why.ways.append({QStringLiteral("stop-downloads"), reading.load.downloading});
    return why;
}

} // namespace omaseed::core
