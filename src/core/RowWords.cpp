#include "core/RowWords.hpp"

#include "core/Format.hpp"
#include "core/ScopeSentence.hpp"
#include "core/TorrentFilterModel.hpp"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace omaseed::core {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("RowWords", text);
}

/// `one` for 1, `many` for any other count, with the count put in.
QString counted(qint64 count, const char *one, const char *many)
{
    return (count == 1 ? tr(one) : tr(many)).arg(count);
}

const QString kApart = QStringLiteral(" · ");

/// "2.4×": a ratio as the row's fact says it, one decimal.
QString times(double ratio)
{
    if (ratio >= 9999.0)
        return QStringLiteral("∞×");
    return tr("%1×").arg(QString::number(std::max(0.0, ratio), 'f', 1));
}

bool isChecking(const TorrentStatus &status)
{
    return status.phase == TorrentPhase::Checking || status.phase == TorrentPhase::Loading ||
           status.phase == TorrentPhase::Allocating;
}

bool isMetadata(const TorrentStatus &status)
{
    return status.phase == TorrentPhase::Metadata;
}

/// Waiting for a download or a seeding slot (not for a check: that one is checking).
bool isQueued(const TorrentStatus &status)
{
    return (status.phase == TorrentPhase::Downloading || status.phase == TorrentPhase::Seeding) &&
           status.has(TorrentFlag::Queued);
}

/// Wants data and no seed has any to give.
bool isStalledDownload(const TorrentStatus &status)
{
    return status.phase == TorrentPhase::Downloading && status.has(TorrentFlag::Stalled) &&
           !status.has(TorrentFlag::Queued);
}

/// "48.9 % of 480 MB".
QString partOf(const Torrent &t)
{
    if (t.size <= 0)
        return Format::percent(t.progress);
    return tr("%1 of %2").arg(Format::percent(t.progress), Format::size(t.size));
}

/// The needs-you words: the short cause, the long one, the fix.
void needsYou(const Torrent &t, const RowTrouble &trouble, const QString &engine, RowWords &words)
{
    words.caption = tr("needs you");
    if (!trouble.problemEngine.isEmpty()) {
        // C25 K24 (board 47 §F): the engine's own text, read; the engine stopped it, so the
        // caption says so where "needs you" would be, and the sentence names the engine.
        words.fact = trouble.failedMove               ? tr("didn't move")
                     : trouble.problemCause.isEmpty() ? tr("error")
                                                      : trouble.problemCause;
        if (trouble.errorStopped) {
            words.caption = trouble.cause; // "stopped", or Deluge's "paused"
            words.captionAlert = true;
        }
        // #244: a resume Deluge kept in error isn't paused: say what it is now.
        if (trouble.errorRunning && !trouble.problemSentenceRunning.isEmpty())
            words.sentence = trouble.problemSentenceRunning;
        else
            words.sentence =
                trouble.problemSentence.isEmpty() ? trouble.headline : trouble.problemSentence;
        for (const QString &id : trouble.actions) {
            const QString fix = RowWords::fixWords(id, trouble.stuckMove);
            if (!fix.isEmpty()) {
                words.fix = fix;
                words.fixAction = QStringLiteral("problem:") + id;
                break;
            }
        }
        return;
    }
    // C20: an errored torrent that was stopped says "stopped" in the Status column; the row
    // keeps the cause it stopped on, when the log has one.
    const bool stoppedWord = trouble.errorStopped;
    if (!trouble.cause.isEmpty() && !stoppedWord)
        words.fact = trouble.cause;
    else if (trouble.failureKind == QLatin1String("move"))
        words.fact = tr("didn't move");
    else if (trouble.stuckMove)
        words.fact = tr("move failed");
    else if (t.status.phase == TorrentPhase::Missing || trouble.missingFiles)
        words.fact = tr("files missing");
    else if (!trouble.failureKind.isEmpty())
        words.fact = tr("failed");
    else
        words.fact = stoppedWord ? trouble.cause : tr("error");

    if (!trouble.headline.isEmpty())
        words.sentence = trouble.headline;
    else if (!trouble.failureHeadline.isEmpty())
        words.sentence = trouble.failureHeadline;
    else if (t.status.phase == TorrentPhase::Missing)
        words.sentence = t.savePath.isEmpty() ? tr("its files are gone")
                                              : tr("its files are gone from %1").arg(t.savePath);
    else
        words.sentence = tr("%1 stopped it with an error").arg(engine);

    // The error block's first action leads (docs/28); else the failure block's (docs/32);
    // an error the log says nothing about can still be retried (C20).
    QString action;
    QString from;
    for (const QString &id : trouble.actions) {
        if (!RowWords::fixWords(id, trouble.stuckMove).isEmpty()) {
            action = id;
            from = QStringLiteral("problem");
            break;
        }
    }
    if (action.isEmpty()) {
        for (const QString &id : trouble.failureActions) {
            if (id != QLatin1String("log") && id != QLatin1String("dismiss") &&
                !RowWords::fixWords(id, false).isEmpty()) {
                action = id;
                from = QStringLiteral("failure");
                break;
            }
        }
    }
    if (action.isEmpty() && t.status.phase == TorrentPhase::Errored) {
        action = QStringLiteral("start");
        from = QStringLiteral("problem");
    }
    if (!action.isEmpty()) {
        words.fix = RowWords::fixWords(action, trouble.stuckMove);
        words.fixAction = from + QLatin1Char(':') + action;
    }
}

/// The arriving words, by state.
void arriving(const Torrent &t, const QString &engine, RowWords &words)
{
    if (isMetadata(t.status)) {
        words.fact = tr("finding files");
        words.caption = tr("magnet");
        const int peers = t.numSeeds + t.numLeechs;
        words.sentence = peers > 0 ? counted(peers,
                                             "asking %1 peer for the file list",
                                             "asking %1 peers for the file list")
                                   : tr("looking for peers who have the file list");
        return;
    }
    if (isChecking(t.status)) {
        words.fact = tr("checking");
        words.caption = Format::percent(t.progress);
        words.sentence = tr("making sure the files on disk are whole");
        return;
    }
    if (isQueued(t.status)) {
        words.fact = t.priority == 1 ? tr("next") : tr("queued");
        words.caption = tr("in line");
        words.sentence = tr("starts when a download slot frees");
        return;
    }
    if (t.status.phase == TorrentPhase::Moving) {
        words.fact = tr("moving");
        words.caption = Format::percent(t.progress);
        words.sentence = tr("%1 is moving its files").arg(engine);
        return;
    }
    if (isStalledDownload(t.status)) {
        words.fact = tr("waiting");
        words.caption = tr("no seed");
        QString line = tr("no seed online");
        if (t.lastActivity.isValid() && t.lastActivity.toMSecsSinceEpoch() > 0)
            line += kApart + tr("last data %1").arg(Format::relativeTime(t.lastActivity));
        else
            line += kApart + partOf(t);
        words.sentence = line;
        return;
    }
    // Downloading.
    const qint64 eta = t.eta.value_or(-1);
    words.fact =
        t.hasEta() && eta >= 0 && eta < 8640000 ? ScopeSentence::soon(eta) : QStringLiteral("∞");
    words.caption = tr("to ready");
    QString from;
    if (t.dlspeed > 0)
        from = counted(t.numSeeds, "from %1 seed", "from %1 seeds") + QLatin1Char(' ') +
               tr("at %1").arg(Format::speed(t.dlspeed));
    else if (t.numLeechs > 0)
        from = counted(t.numSeeds, "from %1 seed", "from %1 seeds") + QLatin1Char(' ') +
               counted(t.numLeechs, "and %1 peer", "and %1 peers");
    else
        from = counted(t.numSeeds, "from %1 seed", "from %1 seeds");
    words.sentence = partOf(t) + kApart + from;
}

} // namespace

QString RowWords::fixWords(const QString &action, bool stuckMove)
{
    // The error and failure blocks' words for the same ids (DetailsErrorBlock.qml).
    if (action == QLatin1String("start"))
        return tr("retry");
    // C25 K24: a move the engine stopped it on; started, it seeds where its files are.
    if (action == QLatin1String("startHere"))
        return tr("start it here");
    if (action == QLatin1String("location"))
        return stuckMove ? tr("set location…") : tr("move…");
    if (action == QLatin1String("recheck"))
        return tr("recheck");
    if (action == QLatin1String("addAgain"))
        return tr("add it again…");
    if (action == QLatin1String("folder"))
        return tr("open folder");
    return {};
}

RowWords
RowWords::of(const Torrent &t, int question, const RowTrouble &trouble, const QString &engine)
{
    RowWords words;
    const QString named = engine.isEmpty() ? QStringLiteral("qBittorrent") : engine;

    // Beside the name: what kind of place it is in and how big, "magnet" before the metadata.
    if (isMetadata(t.status) && t.totalSize < 0)
        words.meta = t.category.isEmpty() ? tr("magnet") : t.category + kApart + tr("magnet");
    else if (t.category.isEmpty())
        words.meta = Format::size(std::max<qint64>(0, t.size));
    else
        words.meta = t.category + kApart + Format::size(std::max<qint64>(0, t.size));

    switch (question) {
    case TorrentFilterModel::NeedsYou:
        needsYou(t, trouble, named, words);
        break;
    case TorrentFilterModel::Arriving:
        arriving(t, named, words);
        break;
    case TorrentFilterModel::LandedToday: {
        words.fact = t.completionOn.toLocalTime().toString(QStringLiteral("HH:mm"));
        words.caption = tr("landed");
        QStringList parts;
        if (!t.category.isEmpty())
            parts << tr("in %1").arg(t.category);
        parts << Format::size(std::max<qint64>(0, t.size));
        parts << tr("given back %1 so far").arg(times(t.ratio));
        words.sentence = parts.join(kApart);
        break;
    }
    case TorrentFilterModel::GivingBack: {
        words.fact = times(t.ratio);
        words.caption = tr("given");
        QStringList parts;
        if (isChecking(t.status))
            parts << tr("making sure the files on disk are whole");
        else if (isQueued(t.status))
            parts << tr("waiting for a seeding slot");
        else if (t.upspeed > 0)
            parts << tr("sending %1").arg(Format::speed(t.upspeed)) + QLatin1Char(' ') +
                         counted(std::max(1, t.numLeechs), "to %1 peer", "to %1 peers");
        else
            parts << tr("nobody is asking now");
        if (t.uploaded > 0)
            parts << tr("%1 given").arg(Format::size(t.uploaded));
        words.sentence = parts.join(kApart);
        break;
    }
    case TorrentFilterModel::Resting:
        words.fact = tr("stopped");
        if (t.isComplete()) {
            words.caption = times(t.ratio);
            words.sentence = tr("not sharing") + kApart +
                             tr("%1 on disk").arg(Format::size(std::max<qint64>(0, t.size)));
        } else {
            words.caption = Format::percent(t.progress);
            words.sentence = partOf(t) + kApart + tr("waiting for you to start it");
        }
        break;
    default:
        words.fact = t.stateText();
        break;
    }
    return words;
}

QString RowWords::spaceFact(const Torrent &torrent, const QString &health)
{
    if (health == QLatin1String("incomplete")) {
        // Floored, so a torrent short of whole never says 100 %.
        const int done = std::clamp(static_cast<int>(std::floor(torrent.progress * 100.0)), 0, 99);
        return tr("%1 %").arg(done);
    }
    if (health == QLatin1String("unknown"))
        return tr("not asked yet");
    if (health == QLatin1String("notCounted"))
        return torrent.isPrivate ? tr("replaced?") : tr("no count");
    if (health == QLatin1String("alone"))
        return tr("only you");
    return QCoreApplication::translate("RowWords", "%n seeders", nullptr, torrent.numComplete);
}

QString RowWords::monogram(const QString &name)
{
    // Words split on spaces and the separators release names use.
    static const QRegularExpression apart(QStringLiteral("[\\s._\\-]+"));
    const QStringList parts = name.split(apart, Qt::SkipEmptyParts);
    QString first;
    for (const QString &part : parts) {
        if (!part.isEmpty() && part.at(0).isLetter()) {
            first = part;
            break;
        }
    }
    if (first.isEmpty())
        return {};
    const int at = int(parts.indexOf(first));
    const QString next = at + 1 < parts.size() ? parts.at(at + 1) : QString();
    if (!next.isEmpty() && next.at(0).isLetter())
        return QString(first.at(0)).toUpper() + QString(next.at(0)).toUpper();
    // The first word's first two letters (digits and marks skipped): "distro-2026" is "DI".
    QString two;
    for (const QChar c : first) {
        if (c.isLetter())
            two += c;
        if (two.size() == 2)
            break;
    }
    return two.toUpper();
}

} // namespace omaseed::core
