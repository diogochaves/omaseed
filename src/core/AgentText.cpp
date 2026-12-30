#include "core/AgentText.hpp"

#include "core/Format.hpp"
#include "core/ServerLog.hpp"
#include "core/TorrentStory.hpp"

#include <QJsonArray>
#include <QJsonValue>
#include <QStringList>

#include <algorithm>

namespace omaseed::core::AgentText {

namespace {

enum class Colour { Red = 31, Green = 32, Yellow = 33, Blue = 34, Bold = 1 };

QString paint(const QString &text, Colour colour, const TextStyle &style)
{
    if (!style.colour || text.isEmpty())
        return text;
    return QStringLiteral("\x1b[%1m").arg(int(colour)) + text + QStringLiteral("\x1b[0m");
}

QDateTime nowOf(const TextStyle &style)
{
    return (style.now.isValid() ? style.now : QDateTime::currentDateTime()).toLocalTime();
}

/// An answer's time ("2026-11-12T14:05:40Z") in TorrentStory's words; "" when null.
QString when(const QJsonValue &iso, const TextStyle &style)
{
    const QDateTime at = QDateTime::fromString(iso.toString(), Qt::ISODate);
    if (!at.isValid())
        return QString();
    return TorrentStory::timeWords(at.toLocalTime(), nowOf(style));
}

/// "1 torrent" / "2 torrents": a one/many pair, C41's plain kind (no `%n`).
QString count(qint64 n, const QString &one, const QString &many)
{
    return QStringLiteral("%1 %2").arg(n).arg(n == 1 ? one : many);
}

QString torrents(qint64 n)
{
    return count(n, QStringLiteral("torrent"), QStringLiteral("torrents"));
}

/// The rail's five questions (C24 H2) in two rows: what wants a look, then what is calm.
QString questionLines(const QJsonObject &questions)
{
    const auto n = [&](const char *key) { return questions.value(QLatin1String(key)).toInteger(); };
    QStringList act;
    if (n("needsYou") > 0)
        act << count(n("needsYou"), QStringLiteral("needs you"), QStringLiteral("need you"));
    if (n("arriving") > 0)
        act << QStringLiteral("%1 arriving").arg(n("arriving"));
    if (n("landedToday") > 0)
        act << QStringLiteral("%1 landed today").arg(n("landedToday"));
    QStringList calm;
    if (n("givingBack") > 0)
        calm << QStringLiteral("%1 giving back").arg(n("givingBack"));
    if (n("resting") > 0)
        calm << QStringLiteral("%1 resting").arg(n("resting"));

    const QString head = QStringLiteral("  ") + torrents(n("all"));
    const QString separator = QStringLiteral(" · ");
    if (act.isEmpty() && calm.isEmpty())
        return head + QLatin1Char('\n');
    if (act.isEmpty() || calm.isEmpty())
        return head + QStringLiteral(": ") + (act + calm).join(separator) + QLatin1Char('\n');
    return head + QStringLiteral(": ") + act.join(separator) + QLatin1Char('\n') +
           QString(head.size() + 2, QLatin1Char(' ')) + calm.join(separator) + QLatin1Char('\n');
}

/// "also seedbox · Transmission · 38 torrents, seen yesterday 21:10".
QString otherServerLine(const QJsonObject &server, const TextStyle &style)
{
    const QString name = server.value(QLatin1String("name")).toString();
    const QString engine = engineName(server.value(QLatin1String("engine")).toString());
    const QString state = server.value(QLatin1String("state")).toString();
    const qint64 seenCount = server.value(QLatin1String("count")).toInteger(-1);
    const QString seen = when(server.value(QLatin1String("seen")), style);

    QString tail;
    if (state == QLatin1String("down")) {
        tail = paint(QStringLiteral("unreachable"), Colour::Red, style) +
               QStringLiteral(" when last tried");
        if (!seen.isEmpty())
            tail += QStringLiteral(", ") + seen;
    } else if (state == QLatin1String("refused")) {
        const QString reason = server.value(QLatin1String("reason")).toString();
        tail = paint(reason.isEmpty() ? QStringLiteral("refused") : reason, Colour::Red, style) +
               QStringLiteral(" when last tried");
        if (!seen.isEmpty())
            tail += QStringLiteral(", ") + seen;
    } else if (seen.isEmpty()) {
        tail = QStringLiteral("never seen");
    } else {
        tail = seenCount >= 0 ? torrents(seenCount) + QStringLiteral(", seen ") + seen
                              : QStringLiteral("seen ") + seen;
    }
    return QStringLiteral("  also %1 · %2 · %3\n").arg(name, engine, tail);
}

QString speedLine(const QJsonObject &answer)
{
    const QJsonObject speed = answer.value(QLatin1String("speed")).toObject();
    const QString pick =
        answer.value(QLatin1String("alt")).toObject().value(QLatin1String("pick")).toString();
    const QString limits = pick.isEmpty() || pick == QLatin1String("off")
                               ? QStringLiteral("alternative limits off")
                               : QStringLiteral("alternative limits on (%1)").arg(pick);
    return QStringLiteral("  ↓ %1   ↑ %2   %3\n")
        .arg(Format::speed(speed.value(QLatin1String("down")).toInteger()),
             Format::speed(speed.value(QLatin1String("up")).toInteger()),
             limits);
}

QString moveLine(const QJsonObject &moves, const TextStyle &style)
{
    const QJsonObject now = moves.value(QLatin1String("now")).toObject();
    if (moves.value(QLatin1String("running")).toInt() <= 0 || now.isEmpty())
        return QString();
    QString line = QStringLiteral("  ") +
                   paint(QStringLiteral("1 move running"), Colour::Blue, style) +
                   QStringLiteral(": %1 → %2, %3 of %4 there")
                       .arg(now.value(QLatin1String("title")).toString(),
                            now.value(QLatin1String("to")).toString())
                       .arg(now.value(QLatin1String("there")).toInt())
                       .arg(now.value(QLatin1String("of")).toInt());
    const int queued = moves.value(QLatin1String("queued")).toInt();
    if (queued > 0)
        line += QStringLiteral(" · ") +
                count(queued, QStringLiteral("more waits"), QStringLiteral("more wait"));
    return line + QLatin1Char('\n');
}

/// C60 BZ8: a saturated drive's one yellow line, then its way out naming C54's `do queueing`
/// and `do stop`; nothing while no drive is saturated.
QString slowLines(const QJsonObject &answer, const TextStyle &style)
{
    const QJsonObject why = answer.value(QLatin1String("whySlow")).toObject();
    if (why.isEmpty())
        return QString();
    const QString slow =
        wrap(QStringLiteral("Slow: ") + why.value(QLatin1String("sentence")).toString(),
             style.width,
             QStringLiteral("  "),
             QStringLiteral("    "));
    QString out = QStringLiteral("  ") + paint(slow.mid(2).chopped(1), Colour::Yellow, style) +
                  QLatin1Char('\n');

    QStringList ways;
    const QString engine =
        answer.value(QLatin1String("server")).toObject().value(QLatin1String("engine")).toString();
    // C25: each engine's own word for a check.
    const QString check = engine == QLatin1String("transmission") ? QStringLiteral("verify")
                          : engine == QLatin1String("deluge")     ? QStringLiteral("check")
                                                                  : QStringLiteral("recheck");
    if (why.value(QLatin1String("somethingElse")).toBool()) {
        ways << QStringLiteral(
            "omaseed's torrents use little of it; something else on this machine is busy there");
    } else {
        // Deluge always queues (C54 QD4): only its limit can come down.
        const bool queueOff =
            engine != QLatin1String("deluge") &&
            !why.value(QLatin1String("queueing")).toObject().value(QLatin1String("on")).toBool();
        const int checking = why.value(QLatin1String("torrents"))
                                 .toObject()
                                 .value(QLatin1String("checking"))
                                 .toInt();
        for (const QJsonValue &value : why.value(QLatin1String("ways")).toArray()) {
            const QJsonObject way = value.toObject();
            const QString name = way.value(QLatin1String("way")).toString();
            if (name == QLatin1String("queueing")) {
                const int downloads = way.value(QLatin1String("downloads")).toInt();
                ways << (queueOff ? QStringLiteral("queueing on with a few active (do queueing "
                                                   "on --downloads %1)")
                                  : QStringLiteral(
                                        "fewer active at once (do queueing on --downloads %1)"))
                            .arg(downloads);
            } else if (name == QLatin1String("stop-downloads")) {
                ways << (checking > 0
                             ? QStringLiteral("stop the downloads there until the %1 ends (do "
                                              "stop)")
                                   .arg(check)
                             : QStringLiteral("stop some of the downloads there (do stop)"));
            }
        }
    }
    if (ways.isEmpty())
        ways << QStringLiteral("it eases when the %1 ends").arg(check);
    out += wrap(QStringLiteral("Way out: ") + ways.join(QStringLiteral(", or ")) + QLatin1Char('.'),
                style.width,
                QStringLiteral("  "),
                QStringLiteral("    "));
    return out;
}

} // namespace

QString wrap(const QString &text, int width, const QString &first, const QString &rest)
{
    QString out;
    QString line = first;
    bool empty = true; // nothing but the prefix on the line yet
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < paragraphs.size(); ++i) {
        if (i > 0) {
            // A line break in the text (a refusal's second line) starts a line under `rest`.
            out += line + QLatin1Char('\n');
            line = rest;
            empty = true;
        }
        for (const QString &word : paragraphs.at(i).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (!empty && line.size() + 1 + word.size() > width) {
                out += line + QLatin1Char('\n');
                line = rest;
                empty = true;
            }
            if (!empty)
                line += QLatin1Char(' ');
            line += word;
            empty = false;
        }
    }
    return out + line + QLatin1Char('\n');
}

QString engineName(const QString &engine)
{
    if (engine == QLatin1String("qbittorrent"))
        return QStringLiteral("qBittorrent");
    if (engine == QLatin1String("transmission"))
        return QStringLiteral("Transmission");
    if (engine == QLatin1String("deluge"))
        return QStringLiteral("Deluge");
    return engine;
}

QString failure(const QString &message, const TextStyle &style)
{
    return wrap(message, style.width, QString(), QString());
}

QString status(const QJsonObject &answer, const TextStyle &style)
{
    const QJsonObject server = answer.value(QLatin1String("server")).toObject();
    const QString name = server.value(QLatin1String("name")).toString();
    const QString engine = engineName(server.value(QLatin1String("engine")).toString());
    const bool reachable = server.value(QLatin1String("reachable")).toBool();
    const bool hidden = answer.value(QLatin1String("window")).toString() == QLatin1String("hidden");
    const QJsonArray servers = answer.value(QLatin1String("servers")).toArray();
    QJsonObject current;
    for (const QJsonValue &value : servers)
        if (value.toObject().value(QLatin1String("current")).toBool())
            current = value.toObject();

    QString out;
    QStringList head{
        paint(name.isEmpty() ? QStringLiteral("no server") : name, Colour::Bold, style)};
    if (reachable) {
        const QString version = server.value(QLatin1String("version")).toString();
        head << (version.isEmpty() ? engine : engine + QLatin1Char(' ') + version);
        const QString connection = server.value(QLatin1String("connection")).toString();
        head << paint(connection,
                      connection == QLatin1String("connected") ? Colour::Green : Colour::Yellow,
                      style);
    } else {
        if (!engine.isEmpty())
            head << engine;
        const QString state = current.value(QLatin1String("state")).toString();
        const bool problem = server.value(QLatin1String("problem")).isObject();
        if (state == QLatin1String("first-sync") && !problem)
            head << QStringLiteral("connecting");
        else if (state == QLatin1String("refused"))
            head << paint(QStringLiteral("refused"), Colour::Red, style);
        else
            head << paint(QStringLiteral("unreachable"), Colour::Red, style);
    }
    if (hidden)
        head << QStringLiteral("window hidden");
    out += head.join(QStringLiteral(" · ")) + QLatin1Char('\n');

    const QJsonObject questions = answer.value(QLatin1String("questions")).toObject();
    if (reachable) {
        out += speedLine(answer);
        out += questionLines(questions);
    } else {
        const QJsonObject problem = server.value(QLatin1String("problem")).toObject();
        const QString line = problem.value(QLatin1String("line")).toString();
        if (!line.isEmpty())
            out += wrap(line, style.width, QStringLiteral("  "), QStringLiteral("  "));
        const int retryIn = problem.value(QLatin1String("retryIn")).toInt();
        if (retryIn > 0)
            out += QStringLiteral("  omaseed tries again in %1 s.\n").arg(retryIn);
        const qint64 lastCount = current.value(QLatin1String("count")).toInteger(-1);
        const QString seen = when(current.value(QLatin1String("seen")), style);
        if (lastCount >= 0 && !seen.isEmpty())
            out += QStringLiteral("  %1 when last seen, %2\n").arg(torrents(lastCount), seen);
    }
    out += moveLine(answer.value(QLatin1String("moves")).toObject(), style);
    const qint64 paused = answer.value(QLatin1String("paused")).toInteger();
    if (paused > 0)
        out += QStringLiteral("  %1 paused by Pause Torrents: Resume Torrents starts them again\n")
                   .arg(paused);
    // C54 QD4: one line while the server queues.
    const QJsonObject queueing = answer.value(QLatin1String("queueing")).toObject();
    if (queueing.value(QLatin1String("on")).toBool()) {
        QStringList limits;
        for (const char *name : {"downloads", "uploads", "torrents"}) {
            const QJsonValue value = queueing.value(QLatin1String(name));
            if (!value.isDouble())
                continue;
            limits << (value.toInt() < 0
                           ? QStringLiteral("no limit on %1").arg(QLatin1String(name))
                           : QStringLiteral("%1 %2").arg(value.toInt()).arg(QLatin1String(name)));
        }
        QString line = QStringLiteral("  queueing on");
        if (!limits.isEmpty())
            line += QStringLiteral(": %1 at a time").arg(limits.join(QStringLiteral(", ")));
        if (queueing.value(QLatin1String("ignoreSlow")).toBool())
            line += QStringLiteral(", slow ones not counted");
        out += line + QLatin1Char('\n');
    }
    out += slowLines(answer, style);
    for (const QJsonValue &value : servers)
        if (!value.toObject().value(QLatin1String("current")).toBool())
            out += otherServerLine(value.toObject(), style);
    if (reachable && questions.value(QLatin1String("needsYou")).toInt() > 0)
        out += QStringLiteral("omaseed errors says what needs you.\n");
    return out;
}

QString errors(const QJsonObject &answer, const TextStyle &style)
{
    const QJsonObject server = answer.value(QLatin1String("server")).toObject();
    const QString name = server.value(QLatin1String("name")).toString();
    const QJsonObject problem = server.value(QLatin1String("problem")).toObject();
    const QJsonArray torrents = answer.value(QLatin1String("torrents")).toArray();

    QStringList head{
        paint(name.isEmpty() ? QStringLiteral("no server") : name, Colour::Bold, style)};
    // The server's own problem comes first (C45 V9); what is held of its torrents follows.
    if (!problem.isEmpty())
        head << paint(QStringLiteral("unreachable"), Colour::Red, style);
    if (!torrents.isEmpty())
        head << paint(
            count(torrents.size(), QStringLiteral("needs you"), QStringLiteral("need you")),
            Colour::Red,
            style);
    else if (problem.isEmpty())
        head << paint(QStringLiteral("nothing needs you."), Colour::Green, style);
    QString out = head.join(QStringLiteral(" · ")) + QLatin1Char('\n');
    if (!problem.isEmpty()) {
        const QString line = problem.value(QLatin1String("line")).toString();
        if (!line.isEmpty())
            out += wrap(line, style.width, QStringLiteral("  "), QStringLiteral("  "));
        const int retryIn = problem.value(QLatin1String("retryIn")).toInt();
        if (retryIn > 0)
            out += QStringLiteral("  omaseed tries again in %1 s.\n").arg(retryIn);
    }

    // The facts line up one column past the longest name, as the board's mock.
    qsizetype column = 0;
    for (const QJsonValue &value : torrents)
        column = std::max(column, value.toObject().value(QLatin1String("name")).toString().size());
    column += 2;

    for (const QJsonValue &value : torrents) {
        const QJsonObject torrent = value.toObject();
        const QString torrentName = torrent.value(QLatin1String("name")).toString();
        const QString kind = torrent.value(QLatin1String("kind")).toString();
        // C2 D1: a failure is yellow, everything else that needs you red.
        const Colour colour = kind == QLatin1String("failure") ? Colour::Yellow : Colour::Red;
        out += QLatin1Char('\n') + paint(torrentName, Colour::Bold, style) +
               QString(column - torrentName.size(), QLatin1Char(' ')) +
               paint(torrent.value(QLatin1String("fact")).toString(), colour, style) +
               QLatin1Char('\n');
        const QString sentence = torrent.value(QLatin1String("sentence")).toString();
        if (!sentence.isEmpty())
            out += wrap(sentence, style.width, QStringLiteral("  "), QStringLiteral("  "));
        QStringList meta;
        const QString since = when(torrent.value(QLatin1String("since")), style);
        if (!since.isEmpty())
            meta << QStringLiteral("since ") + since;
        // #299: a locate is the agent's action, not the window's words ("move…").
        const QJsonObject fixObject = torrent.value(QLatin1String("fix")).toObject();
        const QString fix =
            fixObject.value(QLatin1String("do")).toString() == QLatin1String("locate")
                ? QStringLiteral("locate --to FOLDER")
                : fixObject.value(QLatin1String("words")).toString();
        if (!fix.isEmpty())
            meta << QStringLiteral("fix: ") + fix;
        if (!meta.isEmpty())
            out += QStringLiteral("  ") + meta.join(QStringLiteral(" · ")) + QLatin1Char('\n');
        for (const QJsonValue &logValue : torrent.value(QLatin1String("log")).toArray()) {
            const QJsonObject line = logValue.toObject();
            const QDateTime at =
                QDateTime::fromString(line.value(QLatin1String("at")).toString(), Qt::ISODate);
            const QString first =
                QStringLiteral("  log %1  ")
                    .arg(ServerLog::timeText(at.toSecsSinceEpoch(), nowOf(style)));
            out += wrap(line.value(QLatin1String("message")).toString(),
                        style.width,
                        first,
                        QString(first.size(), QLatin1Char(' ')));
        }
    }

    const qint64 dismissed = answer.value(QLatin1String("dismissed")).toInteger();
    if (dismissed > 0)
        out += QLatin1Char('\n') +
               (dismissed == 1
                    ? QStringLiteral("1 dismissed in the window is left out.\n")
                    : QStringLiteral("%1 dismissed in the window are left out.\n").arg(dismissed));
    return out;
}

QString log(const QJsonObject &answer, const TextStyle &style)
{
    const QJsonObject server = answer.value(QLatin1String("server")).toObject();
    const QString name = server.value(QLatin1String("name")).toString();
    const QString level = answer.value(QLatin1String("level")).toString();
    const QJsonArray lines = answer.value(QLatin1String("lines")).toArray();
    const qint64 matched = answer.value(QLatin1String("matched")).toInteger();

    QString levels;
    if (level == QLatin1String("normal"))
        levels = QStringLiteral("every level");
    else if (level == QLatin1String("critical"))
        levels = QStringLiteral("critical");
    else if (level == QLatin1String("info"))
        levels = QStringLiteral("info and worse");
    else
        levels = QStringLiteral("warnings and worse");
    QString which;
    const qint64 next = answer.value(QLatin1String("next")).toInteger();
    if (lines.isEmpty())
        which = next > 0 ? QStringLiteral("nothing new since %1").arg(next)
                         : QStringLiteral("no lines");
    else if (lines.size() < matched)
        which = QStringLiteral("the last %1 of %2").arg(lines.size()).arg(matched);
    else
        which = count(matched, QStringLiteral("line"), QStringLiteral("lines"));
    QString out =
        QStringList{paint(name.isEmpty() ? QStringLiteral("no server") : name, Colour::Bold, style),
                    QStringLiteral("qBittorrent's log"),
                    levels,
                    which}
            .join(QStringLiteral(" · ")) +
        QLatin1Char('\n');

    // C3 D15: where qBittorrent's memory of its log begins.
    const QString oldest = when(answer.value(QLatin1String("oldest")), style);
    // DECISIONS C45: a problems-only read cannot see where the memory begins (fromStart null).
    const QJsonValue fromStart = answer.value(QLatin1String("fromStart"));
    if (!oldest.isEmpty() && fromStart.isNull())
        out +=
            QStringLiteral("The oldest of these qBittorrent still keeps is from %1.\n").arg(oldest);
    else if (!oldest.isEmpty())
        out += fromStart.toBool()
                   ? QStringLiteral("qBittorrent's memory of its log begins at its start, %1.\n")
                         .arg(oldest)
                   : QStringLiteral("qBittorrent keeps its last 20 000 lines in memory; these "
                                    "start %1.\n")
                         .arg(oldest);

    // The time, the level in its colour (C3's chips), the message wrapped under itself.
    for (const QJsonValue &value : lines) {
        const QJsonObject line = value.toObject();
        const QDateTime at =
            QDateTime::fromString(line.value(QLatin1String("at")).toString(), Qt::ISODate);
        const QString lineLevel = line.value(QLatin1String("level")).toString();
        const QString time = ServerLog::timeText(at.toSecsSinceEpoch(), nowOf(style));
        const QString padded = lineLevel.leftJustified(8, QLatin1Char(' '));
        const QString first = time + QLatin1Char(' ') + padded + QLatin1Char(' ');
        QString block = wrap(line.value(QLatin1String("message")).toString(),
                             style.width,
                             first,
                             QString(first.size(), QLatin1Char(' ')));
        if (style.colour &&
            (lineLevel == QLatin1String("critical") || lineLevel == QLatin1String("warning"))) {
            const Colour colour =
                lineLevel == QLatin1String("critical") ? Colour::Red : Colour::Yellow;
            block.replace(time.size() + 1, padded.size(), paint(padded, colour, style));
        }
        out += block;
    }
    return out;
}

namespace {

/// The column a move's time starts at, as the board's mock lines them up.
constexpr qsizetype kMoveTimeColumn = 48;
const QString kMoveIndent(9, QLatin1Char(' '));

/// "today 12:10" for today, TorrentStory's words for any other day.
QString landedWhen(const QJsonValue &iso, const TextStyle &style)
{
    const QDateTime at = QDateTime::fromString(iso.toString(), Qt::ISODate);
    if (!at.isValid())
        return QString();
    const QString words = when(iso, style);
    return at.toLocalTime().date() == nowOf(style).date() ? QStringLiteral("today ") + words
                                                          : words;
}

/// "running  games → /mnt/fast/games      since 13:40": the label in its colour, the title
/// bold, the time at its column (on a line of its own when the head reaches it).
QString moveHead(const QString &label,
                 Colour colour,
                 const QJsonObject &move,
                 const QString &time,
                 const TextStyle &style)
{
    const QString title = move.value(QLatin1String("title")).toString();
    const QString to = move.value(QLatin1String("to")).toString();
    const QString tail = to.isEmpty() ? QString() : QStringLiteral(" → ") + to;
    const qsizetype plain = kMoveIndent.size() + title.size() + tail.size();
    // The title starts at the indent's column: "carrying" is the one label of 8.
    const QString padded = label.leftJustified(kMoveIndent.size() - 2, QLatin1Char(' '));
    QString out =
        paint(padded, colour, style) +
        QString(std::max<qsizetype>(1, kMoveIndent.size() - padded.size()), QLatin1Char(' ')) +
        paint(title, Colour::Bold, style) + tail;
    if (time.isEmpty())
        return out + QLatin1Char('\n');
    if (plain + 2 > kMoveTimeColumn)
        return out + QLatin1Char('\n') + QString(kMoveTimeColumn, QLatin1Char(' ')) + time +
               QLatin1Char('\n');
    return out + QString(kMoveTimeColumn - plain, QLatin1Char(' ')) + time + QLatin1Char('\n');
}

/// "20.0 of 48.0 GB", or "800 MB of 48.0 GB" when the units differ.
QString bytesOf(qint64 there, qint64 of)
{
    const QString done = Format::size(there);
    const QString all = Format::size(of);
    const qsizetype space = done.lastIndexOf(QLatin1Char(' '));
    if (space > 0 && all.endsWith(done.mid(space)))
        return done.left(space) + QStringLiteral(" of ") + all;
    return done + QStringLiteral(" of ") + all;
}

/// C18 D7's move back, from MoveHistory::check's counts: "all 3 go back", "it stays; moved
/// outside omaseed", parts joined with " · ".
QString backWords(const QJsonObject &back, const QString &serverName, const TextStyle &style)
{
    if (back.isEmpty())
        return QStringLiteral("known once omaseed is on %1").arg(serverName);
    const qint64 goBack = back.value(QLatin1String("goBack")).toInteger();
    const qint64 again = back.value(QLatin1String("movedAgain")).toInteger();
    const qint64 outside = back.value(QLatin1String("movedOutside")).toInteger();
    const qint64 gone = back.value(QLatin1String("gone")).toInteger();
    const QJsonArray by = back.value(QLatin1String("movedAgainBy")).toArray();
    const QString byWords =
        by.size() == 1
            ? QStringLiteral("moved again by %1's move")
                  .arg(landedWhen(by.at(0).toObject().value(QLatin1String("finished")), style))
            : QStringLiteral("moved again by later moves");
    const qint64 all = goBack + again + outside + gone;
    if (all == 1) {
        if (goBack == 1)
            return QStringLiteral("it goes back");
        if (again == 1)
            return QStringLiteral("it stays; ") + byWords;
        if (outside == 1)
            return QStringLiteral("it stays; moved outside omaseed");
        return QStringLiteral("it's gone from the library");
    }
    if (all > 0 && goBack == all)
        return QStringLiteral("all %1 go back").arg(all);
    QStringList parts;
    if (goBack > 0)
        parts << count(goBack, QStringLiteral("goes back"), QStringLiteral("go back"));
    if (again > 0)
        parts << QStringLiteral("%1 %2; %3")
                     .arg(again)
                     .arg(again == 1 ? QStringLiteral("stays") : QStringLiteral("stay"), byWords);
    if (outside > 0)
        parts << count(outside,
                       QStringLiteral("stays; moved outside omaseed"),
                       QStringLiteral("stay; moved outside omaseed"));
    if (gone > 0)
        parts << count(gone,
                       QStringLiteral("is gone from the library"),
                       QStringLiteral("are gone from the library"));
    return parts.isEmpty() ? QStringLiteral("nothing left to move back")
                           : parts.join(QStringLiteral(" · "));
}

} // namespace

namespace {

/// DECISIONS C61 FT8 (board 72 §8): a landed move's copies used, "used the copy there,
/// checked 100 % · 12 files (3.4 GB) deleted from FROM", named when the move had others;
/// several summed. "" when it used none.
QString usedCopyWords(const QJsonObject &move)
{
    QList<QJsonObject> copies;
    const QJsonArray torrents = move.value(QLatin1String("torrents")).toArray();
    for (const QJsonValue &value : torrents)
        if (value.toObject().value(QLatin1String("used")).toString() == QLatin1String("copy"))
            copies << value.toObject();
    if (copies.isEmpty())
        return {};
    qint64 files = 0;
    qint64 bytes = 0;
    qint64 kept = 0;
    int shortOf = 100;
    int deleted = 0;
    int asked = 0;
    QStringList froms;
    QStringList seeders;
    for (const QJsonObject &copy : std::as_const(copies)) {
        shortOf = std::min(shortOf, copy.value(QLatin1String("checked")).toInt());
        kept += copy.value(QLatin1String("kept")).toInteger();
        const QJsonValue gone = copy.value(QLatin1String("deleted"));
        if (gone.isObject()) {
            ++deleted;
            files += gone.toObject().value(QLatin1String("files")).toInteger();
            bytes += gone.toObject().value(QLatin1String("bytes")).toInteger();
            const QString from = copy.value(QLatin1String("from")).toString();
            if (!froms.contains(from))
                froms << from;
        }
        asked += copy.value(QLatin1String("keptAsAsked")).toBool() ? 1 : 0;
        for (const QJsonValue &name : copy.value(QLatin1String("sharedWith")).toArray())
            if (!seeders.contains(name.toString()))
                seeders << name.toString();
    }
    const bool one = copies.size() == 1;
    QStringList said;
    said << (one ? (torrents.size() > 1
                        ? copies.constFirst().value(QLatin1String("name")).toString() +
                              QStringLiteral(": ")
                        : QString()) +
                       QStringLiteral("used the copy there, checked %1 %").arg(shortOf)
                 : QStringLiteral("%1 used the copy there, checked %2 %")
                       .arg(copies.size())
                       .arg(shortOf));
    const QString from = froms.size() == 1 ? froms.constFirst() : QStringLiteral("where they were");
    if (deleted > 0)
        said << QStringLiteral("%1 %2 (%3) deleted from %4")
                    .arg(Format::count(files),
                         files == 1 ? QStringLiteral("file") : QStringLiteral("files"),
                         Format::size(bytes),
                         from);
    if (kept > 0)
        said << count(kept,
                      QStringLiteral("file no torrent owns kept"),
                      QStringLiteral("files no torrent owns kept"));
    if (!seeders.isEmpty())
        said << QStringLiteral("%1 there: %2 seed%3 %4")
                    .arg(one ? QStringLiteral("its copy stays") : QStringLiteral("copies stay"),
                         seeders.join(QStringLiteral(", ")),
                         seeders.size() == 1 ? QStringLiteral("s") : QString(),
                         one ? QStringLiteral("it") : QStringLiteral("them"));
    if (asked > 0)
        said << (one ? QStringLiteral("its copy kept, as asked")
                     : QStringLiteral("%1 kept, as asked").arg(asked));
    return said.join(QStringLiteral(" · "));
}

} // namespace

QString moves(const QJsonObject &answer, const TextStyle &style)
{
    const QJsonObject server = answer.value(QLatin1String("server")).toObject();
    const QString name = server.value(QLatin1String("name")).toString();
    const QJsonArray running = answer.value(QLatin1String("running")).toArray();
    const QJsonArray landed = answer.value(QLatin1String("landed")).toArray();
    const qint64 kept = answer.value(QLatin1String("kept")).toInteger();

    QString out =
        QStringList{paint(name.isEmpty() ? QStringLiteral("no server") : name, Colour::Bold, style),
                    running.isEmpty() ? QStringLiteral("no move running")
                                      : QStringLiteral("%1 running").arg(running.size()),
                    kept > 0 ? QStringLiteral("%1 landed").arg(kept)
                             : QStringLiteral("none landed")}
            .join(QStringLiteral(" · ")) +
        QLatin1Char('\n');

    if (!running.isEmpty())
        out += QLatin1Char('\n');
    for (const QJsonValue &value : running) {
        const QJsonObject move = value.toObject();
        const QString state = move.value(QLatin1String("state")).toString();
        const bool paused = state == QLatin1String("paused");
        const QString since = when(move.value(QLatin1String("started")), style);
        out += moveHead(state,
                        paused ? Colour::Yellow : Colour::Blue,
                        move,
                        since.isEmpty() ? QString() : QStringLiteral("since ") + since,
                        style);
        const QJsonObject torrents = move.value(QLatin1String("torrents")).toObject();
        QStringList figures{QStringLiteral("%1 of %2 there")
                                .arg(torrents.value(QLatin1String("there")).toInt())
                                .arg(torrents.value(QLatin1String("of")).toInt())};
        const int failed = torrents.value(QLatin1String("failed")).toInt();
        if (failed > 0)
            figures << QStringLiteral("%1 failed").arg(failed);
        if (paused) {
            // The band's words (C15 T1–T4): why it paused; going on or ending stays the
            // window's (docs/62 §7).
            const QString line = move.value(QLatin1String("line")).toString();
            if (!line.isEmpty())
                out += wrap(line, style.width, kMoveIndent, kMoveIndent);
            const QJsonObject room = move.value(QLatin1String("room")).toObject();
            if (room.isEmpty()) {
                figures << QStringLiteral("the window can go on or end it");
            } else {
                // C56 RF7: paused for room, do takes the band's choices too (always asked).
                const QJsonObject waiting = room.value(QLatin1String("waiting")).toObject();
                QStringList facts;
                if (!waiting.isEmpty())
                    facts << QStringLiteral("%1 needs %2")
                                 .arg(waiting.value(QLatin1String("name")).toString(),
                                      Format::size(
                                          waiting.value(QLatin1String("needs")).toInteger()));
                const QJsonValue free = room.value(QLatin1String("free"));
                facts << (free.isNull()
                              ? QStringLiteral("free room unknown")
                              : QStringLiteral("%1 free").arg(Format::size(free.toInteger())))
                      << QStringLiteral("keeps %1")
                             .arg(Format::size(room.value(QLatin1String("keep")).toInteger()));
                out +=
                    wrap(facts.join(QStringLiteral(" · ")), style.width, kMoveIndent, kMoveIndent);
                const QString id = move.value(QLatin1String("id")).toString();
                figures << QStringLiteral("do move-resume or move-end %1 (asks)").arg(id);
            }
        } else {
            const QJsonObject bytes = move.value(QLatin1String("bytes")).toObject();
            const qint64 of = bytes.value(QLatin1String("of")).toInteger();
            if (of > 0)
                figures << bytesOf(bytes.value(QLatin1String("there")).toInteger(), of);
            const QString now =
                move.value(QLatin1String("now")).toObject().value(QLatin1String("name")).toString();
            if (!now.isEmpty())
                figures << QStringLiteral("moving ") + now;
        }
        const qsizetype queued = move.value(QLatin1String("queued")).toArray().size();
        if (queued > 0)
            figures << count(queued, QStringLiteral("more waits"), QStringLiteral("more wait"));
        out += wrap(figures.join(QStringLiteral(" · ")), style.width, kMoveIndent, kMoveIndent);
    }

    if (!landed.isEmpty())
        out += QLatin1Char('\n');
    for (const QJsonValue &value : landed) {
        const QJsonObject move = value.toObject();
        out += moveHead(QStringLiteral("landed"),
                        Colour::Green,
                        move,
                        landedWhen(move.value(QLatin1String("finished")), style),
                        style);
        // DECISIONS C61 FT8: the copies it used, checked there, and what their sources lost.
        if (const QString copies = usedCopyWords(move); !copies.isEmpty())
            out += wrap(copies, style.width, kMoveIndent, kMoveIndent);
        // The move's id, its first 8 characters (as a torrent's hash is named): what do
        // move-back takes, for an agent that reads the lines without --json (C45 V15).
        const QString id = move.value(QLatin1String("id")).toString().left(8);
        // C56 RF6 (#343): the empty folders it removed at its source.
        const int removed = move.value(QLatin1String("foldersRemoved")).toInt();
        const QString emptied = removed > 0 ? count(removed,
                                                    QStringLiteral("empty folder removed"),
                                                    QStringLiteral("empty folders removed")) +
                                                  QStringLiteral(" · ")
                                            : QString();
        out +=
            wrap((id.isEmpty() ? QString() : QStringLiteral("id ") + id + QStringLiteral(" · ")) +
                     emptied + QStringLiteral("move back: ") +
                     backWords(move.value(QLatin1String("back")).toObject(), name, style),
                 style.width,
                 kMoveIndent,
                 kMoveIndent);
    }
    if (kept > landed.size())
        out += QStringLiteral("… %1 more: omaseed moves --landed 20\n").arg(kept - landed.size());
    return out;
}

namespace {

/// #324: a move's left-out torrents, each with why, under its line (yellow: it still moves
/// the rest). A queue word's `skipped` has no message and stays in its outcome.
QString leftOutLines(const QJsonArray &skipped, const QString &indent, const TextStyle &style)
{
    QString out;
    for (const QJsonValue &value : skipped) {
        const QJsonObject torrent = value.toObject();
        const QString message = torrent.value(QLatin1String("message")).toString();
        if (message.isEmpty())
            continue;
        const QString name = torrent.value(QLatin1String("name")).toString();
        const QString line = wrap(QStringLiteral("%1 %2: %3")
                                      .arg(torrent.value(QLatin1String("hash")).toString().left(8),
                                           name.isEmpty() ? QStringLiteral("?") : name,
                                           message),
                                  style.width,
                                  indent,
                                  indent + QStringLiteral("         "));
        out += paint(line.chopped(1), Colour::Yellow, style) + QLatin1Char('\n');
    }
    return out;
}

/// C56 RF7 (#325): a move's room, one line per destination drive: what it takes and what's
/// left beyond what the person keeps (and what's promised there), or that it wasn't checked.
QString roomLines(const QJsonArray &room, const QString &indent, const TextStyle &style)
{
    QString out;
    for (const QJsonValue &value : room) {
        const QJsonObject drive = value.toObject();
        const QString name = drive.value(QLatin1String("drive")).toString();
        QString said;
        if (!drive.value(QLatin1String("seen")).toBool(true)) {
            said = QStringLiteral("%1: room not checked, this machine can't see it").arg(name);
        } else {
            const int growing = drive.value(QLatin1String("growing")).toInt();
            QString counted;
            if (growing > 0)
                counted = drive.value(QLatin1String("preallocated")).toBool()
                              ? QStringLiteral(" (%1 incomplete at full size: pre-allocated)")
                                    .arg(growing)
                              : QStringLiteral(" (%1 incomplete as on disk: not pre-allocated)")
                                    .arg(growing);
            const qint64 promised = drive.value(QLatin1String("promised")).toInteger();
            said =
                QStringLiteral("%1: takes %2%3, %4 left beyond the %5 you keep%6")
                    .arg(name,
                         Format::size(drive.value(QLatin1String("needs")).toInteger()),
                         counted,
                         Format::size(drive.value(QLatin1String("room")).toInteger() -
                                      drive.value(QLatin1String("needs")).toInteger()),
                         Format::size(drive.value(QLatin1String("keep")).toInteger()),
                         promised > 0
                             ? QStringLiteral(" and %1 promised there").arg(Format::size(promised))
                             : QString());
        }
        out += wrap(said, style.width, indent, indent + QStringLiteral("  "));
    }
    return out;
}

} // namespace

QString doAnswer(const QJsonObject &answer, const TextStyle &style)
{
    QString out;
    QString outcome = answer.value(QLatin1String("outcome")).toString();
    // docs/62 §5: "Allowed." shows only when it asked.
    if (answer.value(QLatin1String("asked")).toBool() &&
        answer.value(QLatin1String("answer")).toString() == QLatin1String("allowed"))
        outcome = QStringLiteral("Allowed. ") + outcome;
    // #293: a move answers at its start with its job, as `omaseed moves` names it.
    if (const QString job = answer.value(QLatin1String("job")).toString(); !job.isEmpty())
        outcome += QStringLiteral(" (job %1)").arg(job);
    const QJsonArray failed = answer.value(QLatin1String("failed")).toArray();
    const QJsonArray done = answer.value(QLatin1String("done")).toArray();
    // docs/67 §2: a locate says its find first ("Found 12 of 12 files in /data/b (3.4 GB).").
    if (answer.value(QLatin1String("action")).toString() == QLatin1String("locate") &&
        !done.isEmpty()) {
        const QString to = answer.value(QLatin1String("to")).toString();
        qint64 bytes = 0;
        for (const QJsonValue &value : done)
            bytes += value.toObject().value(QLatin1String("bytes")).toInteger();
        const QJsonObject first = done.first().toObject();
        const int files = first.value(QLatin1String("files")).toInt();
        const QString found =
            done.size() == 1
                ? QStringLiteral("Found %1 of %2 %3 in %4 (%5).")
                      .arg(first.value(QLatin1String("found")).toInt())
                      .arg(files)
                      .arg(files == 1 ? QStringLiteral("file") : QStringLiteral("files"))
                      .arg(to, Format::size(bytes))
                : QStringLiteral("Found every file of %1 torrents in %2 (%3).")
                      .arg(done.size())
                      .arg(to, Format::size(bytes));
        out += wrap(found, style.width, QString(), QStringLiteral("  "));
    }
    const QString head = wrap(outcome, style.width, QString(), QStringLiteral("  "));
    out += failed.isEmpty()
               ? head
               : paint(head.chopped(1), done.isEmpty() ? Colour::Red : Colour::Yellow, style) +
                     QLatin1Char('\n');
    for (const QJsonValue &value : failed) {
        const QJsonObject torrent = value.toObject();
        const QString line =
            wrap(QStringLiteral("%1: %2").arg(torrent.value(QLatin1String("name")).toString(),
                                              torrent.value(QLatin1String("message")).toString()),
                 style.width,
                 QStringLiteral("  "),
                 QStringLiteral("    "));
        out += paint(line.chopped(1), Colour::Red, style) + QLatin1Char('\n');
    }
    out +=
        leftOutLines(answer.value(QLatin1String("skipped")).toArray(), QStringLiteral("  "), style);
    return out;
}

QString doList(const QJsonObject &answer, const TextStyle &style)
{
    // C50 GT3: one line per kind, as the Agents row draws them.
    const auto said = [](const QString &kind, const QString &level) {
        if (kind == QLatin1String("reads"))
            return level == QLatin1String("off") ? QStringLiteral("agents get nothing")
                                                 : QStringLiteral("agents read the library");
        if (level == QLatin1String("allow"))
            return QStringLiteral("run at once");
        if (level == QLatin1String("ask"))
            return QStringLiteral("ask each time");
        return QStringLiteral("not allowed");
    };
    const auto spelled = [](const QString &action) {
        if (action == QLatin1String("move"))
            return QStringLiteral("move --to FOLDER");
        if (action == QLatin1String("move-back") || action == QLatin1String("move-resume") ||
            action == QLatin1String("move-end"))
            return action + QStringLiteral(" MOVE");
        if (action == QLatin1String("locate"))
            return QStringLiteral("locate --to FOLDER");
        if (action == QLatin1String("queueing"))
            return QStringLiteral("queueing on|off"); // C54 QD3
        return action;
    };
    QString out = paint(QStringLiteral("Settings › General › Agents"), Colour::Bold, style) +
                  QLatin1Char('\n');
    const QString indent(17, QLatin1Char(' '));
    for (const QJsonValue &value : answer.value(QLatin1String("lines")).toArray()) {
        const QJsonObject line = value.toObject();
        const QString kind = line.value(QLatin1String("kind")).toString();
        const QString level = line.value(QLatin1String("level")).toString();
        const QString name = kind.left(1).toUpper() + kind.mid(1);
        QStringList actions;
        for (const QJsonValue &action : line.value(QLatin1String("actions")).toArray())
            actions << spelled(action.toString());
        const QString levelWord = level.leftJustified(6);
        const QString painted =
            level == QLatin1String("allow") ? paint(levelWord, Colour::Green, style)
            : level == QLatin1String("ask") ? paint(levelWord, Colour::Yellow, style)
                                            : levelWord;
        out += QStringLiteral("  ") + name.leftJustified(9) + painted + said(kind, level) +
               QLatin1Char('\n');
        out += wrap(actions.join(QStringLiteral(" · ")), style.width, indent, indent);
    }
    QStringList never;
    for (const QJsonValue &value : answer.value(QLatin1String("never")).toArray())
        never << value.toString();
    if (!never.isEmpty())
        out += wrap(
            QStringLiteral("Never through omaseed do: %1.").arg(never.join(QStringLiteral(", "))),
            style.width,
            QString(),
            QString());
    return out;
}

QString doDryRun(const QJsonObject &answer, const TextStyle &style)
{
    // C50 GT5: say first, then do.
    const bool asks = answer.value(QLatin1String("would")).toString() == QLatin1String("ask");
    const QString line = wrap(QStringLiteral("Dry run, nothing done: ") +
                                  answer.value(QLatin1String("outcome")).toString(),
                              style.width,
                              QString(),
                              QStringLiteral("  "));
    return paint(line.chopped(1), asks ? Colour::Yellow : Colour::Green, style) +
           QLatin1Char('\n') +
           leftOutLines(
               answer.value(QLatin1String("skipped")).toArray(), QStringLiteral("  "), style) +
           roomLines(answer.value(QLatin1String("room")).toArray(), QStringLiteral("  "), style);
}

QString doPlan(const QJsonObject &answer, const TextStyle &style)
{
    // C50 GT4, GT5 (board 67 §6): the plan's head, a line each, then its last line.
    const bool dry = answer.value(QLatin1String("dryRun")).toBool();
    const QJsonArray lines = answer.value(QLatin1String("lines")).toArray();
    QString out = paint(QStringLiteral("Plan for %1 · %2%3")
                            .arg(answer.value(QLatin1String("server")).toString(),
                                 torrents(answer.value(QLatin1String("torrents")).toInteger()),
                                 dry ? QStringLiteral(" · dry run, nothing done") : QString()),
                        Colour::Bold,
                        style) +
                  QLatin1Char('\n');
    if (!dry && answer.value(QLatin1String("asked")).toBool() &&
        answer.value(QLatin1String("answer")).toString() == QLatin1String("allowed")) {
        qsizetype asking = 0;
        qsizetype left = 0;
        for (const QJsonValue &value : lines) {
            const QJsonObject line = value.toObject();
            if (!line.contains(QLatin1String("unticked")))
                continue;
            const qsizetype unticked = line.value(QLatin1String("unticked")).toArray().size();
            left += unticked;
            asking += unticked + line.value(QLatin1String("done")).toArray().size() +
                      line.value(QLatin1String("failed")).toArray().size();
        }
        out += left == 0
                   ? QStringLiteral("Allowed.\n")
                   : QStringLiteral("Allowed, %1 of %2 ticked.\n").arg(asking - left).arg(asking);
    }
    const QString indent(14, QLatin1Char(' '));
    for (const QJsonValue &value : lines) {
        const QJsonObject line = value.toObject();
        const QString action = line.value(QLatin1String("action")).toString();
        const QString to = line.value(QLatin1String("to")).toString();
        const QJsonArray listed = dry || line.contains(QLatin1String("would"))
                                      ? line.value(QLatin1String("torrents")).toArray()
                                      : line.value(QLatin1String("done")).toArray();
        QString subject = action == QLatin1String("pause") || action == QLatin1String("resume")
                              ? QString()
                              : QString::number(listed.size());
        const QJsonObject error = line.value(QLatin1String("error")).toObject();
        if (action == QLatin1String("move-back"))
            subject = line.value(QLatin1String("move")).toString();
        else if (!error.isEmpty())
            // #303: how many of the line's torrents it refuses (an off line, all of them).
            subject = !line.contains(QLatin1String("of")) ? QString()
                      : listed.isEmpty()
                          ? QString::number(line.value(QLatin1String("of")).toInteger())
                          : QStringLiteral("%1 of %2")
                                .arg(listed.size())
                                .arg(line.value(QLatin1String("of")).toInteger());
        if (!to.isEmpty())
            subject += QStringLiteral(" → ") + to;
        QString head = QStringLiteral("  ") + action.leftJustified(12) + subject;
        if (line.contains(QLatin1String("would"))) {
            const QString would = line.value(QLatin1String("would")).toString();
            QStringList said;
            if (action == QLatin1String("locate") && !listed.isEmpty() && error.isEmpty()) {
                qint64 found = 0;
                qint64 files = 0;
                for (const QJsonValue &torrent : listed) {
                    found += torrent.toObject().value(QLatin1String("found")).toInteger();
                    files += torrent.toObject().value(QLatin1String("files")).toInteger();
                }
                // #303: the count column is torrents; this says files, never "4 … 11 of 11".
                said << (found == files
                             ? count(files,
                                     QStringLiteral("file found"),
                                     QStringLiteral("files found"))
                             : QStringLiteral("%1 of %2 files found").arg(found).arg(files));
            } else if (action == QLatin1String("remove") && !listed.isEmpty() && error.isEmpty()) {
                said << QStringLiteral("files gone");
            }
            const QString word = QStringLiteral("would ") + would;
            said << (would == QLatin1String("run")   ? paint(word, Colour::Green, style)
                     : would == QLatin1String("ask") ? paint(word, Colour::Yellow, style)
                                                     : paint(would, Colour::Red, style));
            out +=
                head + QStringLiteral("  ") + said.join(QStringLiteral(" · ")) + QLatin1Char('\n');
            out += leftOutLines(line.value(QLatin1String("skipped")).toArray(), indent, style);
            if (!error.isEmpty() && !listed.isEmpty()) {
                // #303: each torrent refused, its hash and why; a why's further lines once.
                QStringList tails;
                for (const QJsonValue &value : listed) {
                    const QJsonObject torrent = value.toObject();
                    const QString name = torrent.value(QLatin1String("name")).toString();
                    QStringList parts =
                        torrent.value(QLatin1String("message")).toString().split(QLatin1Char('\n'));
                    const QString first = parts.takeFirst();
                    for (const QString &tail : std::as_const(parts))
                        if (!tail.isEmpty() && !tails.contains(tail))
                            tails << tail;
                    const QString why =
                        wrap(QStringLiteral("%1 %2").arg(
                                 torrent.value(QLatin1String("hash")).toString().left(8),
                                 name.isEmpty() || first.contains(name)
                                     ? first
                                     : QStringLiteral("%1: %2").arg(name, first)),
                             style.width,
                             indent,
                             indent + QStringLiteral("         "));
                    out += paint(why.chopped(1), Colour::Red, style) + QLatin1Char('\n');
                }
                for (const QString &tail : std::as_const(tails)) {
                    const QString why = wrap(tail, style.width, indent, indent);
                    out += paint(why.chopped(1), Colour::Red, style) + QLatin1Char('\n');
                }
            } else if (!error.isEmpty()) {
                const QString why =
                    wrap(QStringLiteral("%1: %2").arg(
                             would, error.value(QLatin1String("message")).toString()),
                         style.width,
                         indent,
                         indent);
                out += paint(why.chopped(1), Colour::Red, style) + QLatin1Char('\n');
            }
            continue;
        }
        const QString outcome = line.value(QLatin1String("outcome")).toString();
        out += outcome.isEmpty() ? head + QLatin1Char('\n')
                                 : wrap(outcome, style.width, head + QStringLiteral("  "), indent);
        for (const QJsonValue &failedValue : line.value(QLatin1String("failed")).toArray()) {
            const QJsonObject failed = failedValue.toObject();
            const QString name = failed.value(QLatin1String("name")).toString();
            const QString message = failed.value(QLatin1String("message")).toString();
            const QString why =
                wrap(name.isEmpty() ? message : QStringLiteral("%1: %2").arg(name, message),
                     style.width,
                     indent,
                     indent);
            out += paint(why.chopped(1), Colour::Red, style) + QLatin1Char('\n');
        }
        const QJsonArray unticked = line.value(QLatin1String("unticked")).toArray();
        if (!unticked.isEmpty()) {
            QStringList names;
            for (const QJsonValue &torrent : unticked)
                names << torrent.toObject().value(QLatin1String("name")).toString();
            out += wrap(QStringLiteral("%1 left: unticked in the window · %2")
                            .arg(unticked.size())
                            .arg(names.join(QStringLiteral(", "))),
                        style.width,
                        indent,
                        indent);
        }
    }
    const bool refused = answer.contains(QLatin1String("error"));
    bool failed = false;
    for (const QJsonValue &value : lines)
        failed = failed || !value.toObject().value(QLatin1String("failed")).toArray().isEmpty();
    // A refused plan's last line is its failure, which the CLI says on stderr: said once.
    if (refused)
        return out;
    if (dry)
        out +=
            roomLines(answer.value(QLatin1String("room")).toArray(), QStringLiteral("  "), style);
    const QString last = wrap(answer.value(QLatin1String("outcome")).toString(),
                              style.width,
                              QString(),
                              QStringLiteral("  "));
    out += failed ? paint(last.chopped(1), Colour::Yellow, style) + QLatin1Char('\n') : last;
    return out;
}

namespace {

/// One group's line in space (C52): its key, bytes in N torrents, then each health with bytes.
QString spaceGroupLine(const QJsonObject &group, const QString &indent, const TextStyle &style)
{
    const QJsonObject health = group.value(QLatin1String("health")).toObject();
    QStringList parts{QStringLiteral("%1 in %2")
                          .arg(Format::size(group.value(QLatin1String("bytes")).toInteger()),
                               torrents(group.value(QLatin1String("count")).toInteger()))};
    const std::pair<const char *, const char *> words[] = {{"wellSeeded", "well seeded"},
                                                           {"thin", "thin"},
                                                           {"alone", "alone"},
                                                           {"notCounted", "not counted"},
                                                           {"unknown", "seeders unknown"},
                                                           {"incomplete", "incomplete"}};
    for (const auto &[key, said] : words) {
        const qint64 bytes =
            health.value(QLatin1String(key)).toObject().value(QLatin1String("bytes")).toInteger();
        if (bytes > 0)
            parts << QStringLiteral("%1 %2").arg(QLatin1String(said), Format::size(bytes));
    }
    const QString key = group.value(QLatin1String("key")).toString();
    return wrap(paint(key, Colour::Bold, style) + QLatin1Char(' ') +
                    parts.join(QStringLiteral(" · ")),
                style.width,
                indent,
                indent + QStringLiteral("    "));
}

} // namespace

QString space(const QJsonObject &answer, const TextStyle &style)
{
    const QJsonObject server = answer.value(QLatin1String("server")).toObject();
    const QString name = server.value(QLatin1String("name")).toString();
    const QJsonObject total = answer.value(QLatin1String("total")).toObject();
    const int seeders = answer.value(QLatin1String("seeders")).toInt();
    QString out =
        QStringList{paint(name.isEmpty() ? QStringLiteral("no server") : name, Colour::Bold, style),
                    QStringLiteral("%1 in %2")
                        .arg(Format::size(total.value(QLatin1String("bytes")).toInteger()),
                             torrents(total.value(QLatin1String("count")).toInteger())),
                    QStringLiteral("well seeded: %1 or more seeders").arg(seeders)}
            .join(QStringLiteral(" · ")) +
        QLatin1Char('\n');

    const QJsonArray drives = answer.value(QLatin1String("drives")).toArray();
    if (!drives.isEmpty())
        out += QLatin1Char('\n');
    for (const QJsonValue &value : drives) {
        const QJsonObject drive = value.toObject();
        const QString fileSystem = drive.value(QLatin1String("fileSystem")).toString();
        out +=
            wrap(paint(drive.value(QLatin1String("root")).toString(), Colour::Bold, style) +
                     (fileSystem.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(fileSystem)) +
                     QStringLiteral(" %1 used of %2, %3 free · torrents %4 · not torrents %5")
                         .arg(Format::size(drive.value(QLatin1String("used")).toInteger()),
                              Format::size(drive.value(QLatin1String("bytes")).toInteger()),
                              Format::size(drive.value(QLatin1String("free")).toInteger()),
                              Format::size(drive.value(QLatin1String("torrentBytes")).toInteger()),
                              Format::size(drive.value(QLatin1String("notTorrents")).toInteger())),
                 style.width,
                 QString(),
                 QStringLiteral("    "));
    }

    const QString by = answer.value(QLatin1String("by")).toString();
    const QString then = answer.value(QLatin1String("then")).toString();
    out += QLatin1Char('\n') + (then == QLatin1String("none")
                                    ? QStringLiteral("by %1:\n").arg(by)
                                    : QStringLiteral("by %1, then %2:\n").arg(by, then));
    for (const QJsonValue &value : answer.value(QLatin1String("groups")).toArray()) {
        const QJsonObject group = value.toObject();
        out += spaceGroupLine(group, QString(), style);
        for (const QJsonValue &inner : group.value(QLatin1String("then")).toArray())
            out += spaceGroupLine(inner.toObject(), QStringLiteral("  "), style);
    }

    const QJsonObject group = answer.value(QLatin1String("group")).toObject();
    if (!group.isEmpty()) {
        const QString key = group.value(QLatin1String("key")).toString();
        out += QLatin1Char('\n');
        if (!group.value(QLatin1String("found")).toBool()) {
            out += QStringLiteral("No group %1 by %2.\n").arg(key, by);
            return out;
        }
        out += QStringLiteral("%1, the biggest first:\n").arg(paint(key, Colour::Bold, style));
        for (const QJsonValue &value : group.value(QLatin1String("torrents")).toArray()) {
            const QJsonObject torrent = value.toObject();
            const int seeders = torrent.value(QLatin1String("seeders")).toInt();
            QString swarm =
                seeders < 0 ? QStringLiteral("seeders unknown")
                            : count(seeders, QStringLiteral("seeder"), QStringLiteral("seeders"));
            // #317: 0 seeders on a whole torrent, and the guess why.
            const QString hint = torrent.value(QLatin1String("hint")).toString();
            if (!hint.isEmpty())
                swarm += QStringLiteral(" (%1)").arg(hint);
            out += wrap(QStringLiteral("%1 %2 · %3 · %4")
                            .arg(torrent.value(QLatin1String("name")).toString(),
                                 Format::size(torrent.value(QLatin1String("size")).toInteger()),
                                 swarm,
                                 torrent.value(QLatin1String("hash")).toString().left(8)),
                        style.width,
                        QStringLiteral("  "),
                        QStringLiteral("      "));
        }
        const qint64 more = group.value(QLatin1String("more")).toInteger();
        if (more > 0)
            out += QStringLiteral("  … %1 more (--top)\n").arg(more);
    }
    return out;
}

namespace {

/// How many files and not-owned paths files' lines show before "… N more".
constexpr qsizetype kFilesShown = 10;
constexpr qsizetype kNotOwnedShown = 20;

/// "  3.1 KiB  /path", up to `shown`, then "… N more (--json)".
QString pathLines(const QJsonArray &files, qsizetype shown, const QString &indent)
{
    QString out;
    for (qsizetype i = 0; i < files.size() && i < shown; ++i) {
        const QJsonObject file = files.at(i).toObject();
        out += QStringLiteral("%1%2  %3\n")
                   .arg(indent,
                        Format::size(file.value(QLatin1String("size")).toInteger()),
                        file.value(QLatin1String("path")).toString());
    }
    if (files.size() > shown)
        out += QStringLiteral("%1… %2 more (--json)\n").arg(indent).arg(files.size() - shown);
    return out;
}

qint64 bytesOf(const QJsonArray &files, const char *key)
{
    qint64 total = 0;
    for (const QJsonValue &file : files)
        total += file.toObject().value(QLatin1String(key)).toInteger();
    return total;
}

/// What a walk said: its files no torrent owns, or why there is no list.
QString notOwnedLines(const QJsonObject &walk, const QString &where, const QString &indent)
{
    const QJsonArray notOwned = walk.value(QLatin1String("notOwned")).toArray();
    QString out;
    if (!walk.value(QLatin1String("seen")).toBool(true))
        out += indent + QStringLiteral("omaseed can't see the server's disks from here: what no "
                                       "torrent owns %1 is unknown\n")
                            .arg(where);
    if (!notOwned.isEmpty()) {
        out += indent +
               QStringLiteral("no torrent owns %1 %2, %3:\n")
                   .arg(count(notOwned.size(), QStringLiteral("file"), QStringLiteral("files")),
                        where,
                        Format::size(bytesOf(notOwned, "size")));
        out += pathLines(notOwned, kNotOwnedShown, indent + QStringLiteral("  "));
    } else if (walk.value(QLatin1String("seen")).toBool(true)) {
        out += indent + QStringLiteral("every file %1 is a torrent's\n").arg(where);
    }
    if (walk.value(QLatin1String("capped")).toBool())
        out += indent + QStringLiteral("stopped after so many files: there may be more\n");
    if (const QString unsure = walk.value(QLatin1String("unsure")).toString(); !unsure.isEmpty())
        out += indent + unsure + QLatin1Char('\n');
    return out;
}

} // namespace

QString files(const QJsonObject &answer, const TextStyle &style)
{
    const QString under = answer.value(QLatin1String("under")).toString();
    if (!under.isEmpty())
        return paint(under, Colour::Bold, style) + QLatin1Char('\n') +
               notOwnedLines(answer, QStringLiteral("here"), QStringLiteral("  "));
    QString out;
    for (const QJsonValue &value : answer.value(QLatin1String("torrents")).toArray()) {
        const QJsonObject torrent = value.toObject();
        if (!out.isEmpty())
            out += QLatin1Char('\n');
        out +=
            paint(torrent.value(QLatin1String("name")).toString(), Colour::Bold, style) +
            QStringLiteral(" (%1)\n").arg(torrent.value(QLatin1String("hash")).toString().left(8));
        out += QStringLiteral("  ") + torrent.value(QLatin1String("contentPath")).toString() +
               QLatin1Char('\n');
        const QJsonArray list = torrent.value(QLatin1String("files")).toArray();
        const qint64 size = bytesOf(list, "size");
        const qint64 done = bytesOf(list, "done");
        out += QStringLiteral("  %1, %2%3\n")
                   .arg(count(list.size(), QStringLiteral("file"), QStringLiteral("files")),
                        Format::size(size),
                        done >= size ? QString()
                                     : QStringLiteral(", %1 done").arg(Format::size(done)));
        out += pathLines(list, kFilesShown, QStringLiteral("    "));
        QStringList sharers;
        for (const QJsonValue &sharer : torrent.value(QLatin1String("sharesWith")).toArray()) {
            const QString name = sharer.toObject().value(QLatin1String("name")).toString();
            const QString hash = sharer.toObject().value(QLatin1String("hash")).toString();
            // One on another saved server has no hash here (C85 RC1).
            sharers << (hash.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, hash.left(8)));
        }
        if (!sharers.isEmpty())
            out += wrap(paint(QStringLiteral("shares its files with"), Colour::Yellow, style) +
                            QLatin1Char(' ') + sharers.join(QStringLiteral(", ")),
                        style.width,
                        QStringLiteral("  "),
                        QStringLiteral("    "));
        out += notOwnedLines(torrent, QStringLiteral("in its folders"), QStringLiteral("  "));
    }
    return out;
}

QString lines(const QJsonObject &answer, const TextStyle &style)
{
    const QString command = answer.value(QLatin1String("command")).toString();
    if (command == QLatin1String("status"))
        return status(answer, style);
    if (command == QLatin1String("errors"))
        return errors(answer, style);
    if (command == QLatin1String("log"))
        return log(answer, style);
    if (command == QLatin1String("moves"))
        return moves(answer, style);
    if (command == QLatin1String("space"))
        return space(answer, style);
    if (command == QLatin1String("files"))
        return files(answer, style);
    if (command == QLatin1String("do")) {
        if (answer.value(QLatin1String("list")).toBool())
            return doList(answer, style);
        if (answer.value(QLatin1String("plan")).toBool())
            return answer.contains(QLatin1String("lines")) ? doPlan(answer, style) : QString();
        if (answer.value(QLatin1String("dryRun")).toBool())
            return doDryRun(answer, style);
        return doAnswer(answer, style);
    }
    return QString();
}

} // namespace omaseed::core::AgentText
