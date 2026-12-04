#include "core/AgentPlan.hpp"

#include "core/AgentWords.hpp"
#include "core/Format.hpp"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace omaseed::core::AgentPlan {

namespace {

const QStringList &torrentActions()
{
    static const QStringList actions{QStringLiteral("retry"),
                                     QStringLiteral("start-here"),
                                     QStringLiteral("recheck"),
                                     QStringLiteral("reannounce"),
                                     QStringLiteral("dismiss"),
                                     QStringLiteral("locate"),
                                     QStringLiteral("move"),
                                     QStringLiteral("remove"),
                                     QStringLiteral("delete"),
                                     // C54 QD1, QD2: a top or bottom line keeps its order.
                                     QStringLiteral("stop"),
                                     QStringLiteral("start"),
                                     QStringLiteral("top"),
                                     QStringLiteral("bottom"),
                                     QStringLiteral("up"),
                                     QStringLiteral("down")};
    return actions;
}

Plan usage(const QString &words)
{
    Plan plan;
    plan.usage = words;
    return plan;
}

QString lineUsage(qsizetype index, const QString &words)
{
    return QStringLiteral("omaseed: do --plan, line %1: %2").arg(index + 1).arg(words);
}

} // namespace

Plan parse(const QString &text)
{
    const QString shape = QStringLiteral(
        "omaseed: do --plan takes a JSON plan: {\"v\": 1, \"lines\": [{\"action\": \"recheck\", "
        "\"torrents\": [\"3f9a1c0e\"]}]}. omaseed help do says how.");
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return usage(shape);
    const QJsonObject object = document.object();
    Plan plan;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        const QString key = it.key();
        if (key == QLatin1String("v")) {
            if (!it.value().isDouble() || it.value().toDouble() != 1)
                return usage(QStringLiteral("omaseed: do --plan reads plans of version 1 "
                                            "(\"v\": 1)."));
        } else if (key == QLatin1String("server")) {
            if (!it.value().isString() || it.value().toString().trimmed().isEmpty())
                return usage(QStringLiteral("omaseed: do --plan: \"server\" is a server's name "
                                            "or id, as omaseed status lists them."));
            plan.server = it.value().toString().trimmed();
        } else if (key != QLatin1String("lines")) {
            return usage(
                QStringLiteral(
                    "omaseed: do --plan: a plan doesn't take \"%1\"; it has v, server and lines.")
                    .arg(key));
        }
    }
    const QJsonValue lines = object.value(QLatin1String("lines"));
    if (!lines.isArray() || lines.toArray().isEmpty())
        return usage(shape);

    static const QRegularExpression hashLike(QStringLiteral("^[0-9a-f]{8,64}$"));
    const QJsonArray array = lines.toArray();
    for (qsizetype i = 0; i < array.size(); ++i) {
        if (!array.at(i).isObject())
            return usage(lineUsage(i, QStringLiteral("a line is an object with an action.")));
        const QJsonObject entry = array.at(i).toObject();
        Line line;
        bool hasTorrents = false;
        bool hasKeepSource = false;
        for (auto it = entry.constBegin(); it != entry.constEnd(); ++it) {
            const QString key = it.key();
            const QJsonValue value = it.value();
            if (key == QLatin1String("torrents")) {
                hasTorrents = true;
                if (!value.isArray())
                    return usage(lineUsage(i, QStringLiteral("torrents is a list of hashes.")));
                for (const QJsonValue &hash : value.toArray()) {
                    const QString given = hash.toString().trimmed().toLower();
                    if (!hash.isString() || !hashLike.match(given).hasMatch())
                        return usage(lineUsage(
                            i,
                            QStringLiteral("“%1” isn't a torrent's hash, or 8 or more of its "
                                           "first characters: omaseed errors gives them.")
                                .arg(hash.isString() ? hash.toString()
                                                     : QStringLiteral("a value that isn't text"))));
                    if (!line.torrents.contains(given))
                        line.torrents << given;
                }
            } else if (key == QLatin1String("queueing")) {
                // C54 QD3: {on, downloads, uploads, torrents, ignoreSlow}.
                const QString words = QStringLiteral(
                    "queueing is {\"on\": true or false, and any of \"downloads\", "
                    "\"uploads\", \"torrents\" (0 or more, or \"none\") and \"ignoreSlow\" "
                    "(true or false)}.");
                if (!value.isObject() || !value.toObject().value(QLatin1String("on")).isBool())
                    return usage(lineUsage(i, words));
                const QJsonObject given = value.toObject();
                for (auto field = given.constBegin(); field != given.constEnd(); ++field) {
                    const QString name = field.key();
                    const QJsonValue v = field.value();
                    if (name == QLatin1String("on") || name == QLatin1String("ignoreSlow")) {
                        if (!v.isBool())
                            return usage(lineUsage(i, words));
                        line.queueing.insert(name, v.toBool());
                    } else if (name == QLatin1String("downloads") ||
                               name == QLatin1String("uploads") ||
                               name == QLatin1String("torrents")) {
                        if (v.isString() && v.toString() == QLatin1String("none"))
                            line.queueing.insert(name, -1);
                        else if (v.isDouble() && v.toDouble() == double(v.toInt()) &&
                                 v.toInt() >= 0)
                            line.queueing.insert(name, v.toInt());
                        else
                            return usage(lineUsage(i, words));
                    } else {
                        return usage(lineUsage(i, words));
                    }
                }
            } else if (key == QLatin1String("keepSource")) {
                // DECISIONS C61 FT4: a move line's copies already there keep their source.
                if (!value.isBool())
                    return usage(lineUsage(
                        i,
                        QStringLiteral("keepSource is true or false: true keeps the source "
                                       "copy of each copy already there the move uses.")));
                hasKeepSource = true;
                line.keepSource = value.toBool();
            } else if (key == QLatin1String("action") || key == QLatin1String("to") ||
                       key == QLatin1String("move")) {
                if (!value.isString() || value.toString().trimmed().isEmpty())
                    return usage(
                        lineUsage(i, QStringLiteral("a line doesn't take \"%1\".").arg(key)));
                const QString text = value.toString().trimmed();
                (key == QLatin1String("action") ? line.action
                 : key == QLatin1String("to")   ? line.to
                                                : line.move) = text;
            } else {
                return usage(lineUsage(i, QStringLiteral("a line doesn't take \"%1\".").arg(key)));
            }
        }
        if (line.action.isEmpty())
            return usage(lineUsage(i, QStringLiteral("a line names its action.")));
        // C45 V14: kept, for the app to answer never (the plan refused, not malformed).
        if (AgentWords::isNeverWord(line.action)) {
            plan.lines << line;
            continue;
        }
        const bool withTorrents = torrentActions().contains(line.action);
        const bool isQueueing = line.action == QLatin1String("queueing");
        if (isQueueing != !line.queueing.isEmpty())
            return usage(lineUsage(
                i,
                isQueueing ? QStringLiteral("queueing takes \"queueing\": "
                                            "{\"on\": true}, with any limits.")
                           : QStringLiteral("%1 takes no \"queueing\".").arg(line.action)));
        const bool serverWide = line.action == QLatin1String("pause") ||
                                line.action == QLatin1String("resume") || isQueueing;
        const bool back = line.action == QLatin1String("move-back");
        // C56 RF7: the band's choices on a running move paused for room answer it alone.
        if (line.action == QLatin1String("move-resume") || line.action == QLatin1String("move-end"))
            return usage(
                lineUsage(i,
                          QStringLiteral("%1 is not a plan's line: run it as a do of its own.")
                              .arg(line.action)));
        if (!withTorrents && !serverWide && !back)
            return usage(lineUsage(i, QStringLiteral("do doesn't take \"%1\".").arg(line.action)));
        const bool withFolder =
            line.action == QLatin1String("locate") || line.action == QLatin1String("move");
        if (hasKeepSource && line.action != QLatin1String("move"))
            return usage(lineUsage(
                i, QStringLiteral("%1 takes no \"keepSource\": it is a move's.").arg(line.action)));
        if (withFolder && line.to.isEmpty())
            return usage(
                lineUsage(i, QStringLiteral("%1 takes \"to\", the folder.").arg(line.action)));
        if (!withFolder && !line.to.isEmpty())
            return usage(lineUsage(i, QStringLiteral("%1 takes no \"to\".").arg(line.action)));
        if (back != !line.move.isEmpty())
            return usage(lineUsage(i,
                                   back
                                       ? QStringLiteral("move-back takes \"move\", one move's "
                                                        "id: omaseed moves --json gives them.")
                                       : QStringLiteral("%1 takes no \"move\".").arg(line.action)));
        if (withTorrents && line.torrents.isEmpty())
            return usage(
                lineUsage(i, QStringLiteral("%1 takes its torrents' hashes.").arg(line.action)));
        if ((serverWide || back) && hasTorrents)
            return usage(lineUsage(i,
                                   isQueueing ? QStringLiteral("queueing takes no torrents: it is "
                                                               "the whole server's.")
                                   : serverWide
                                       ? QStringLiteral("%1 takes no torrents: it holds the "
                                                        "whole server.")
                                             .arg(line.action)
                                       : QStringLiteral("move-back takes no torrents, "
                                                        "only the move's id.")));
        plan.lines << line;
    }
    return plan;
}

QJsonObject options(const Line &line, const QString &server, bool dryRun)
{
    QJsonObject out{{QStringLiteral("action"), line.action}};
    if (!line.torrents.isEmpty())
        out.insert(QStringLiteral("torrents"), QJsonArray::fromStringList(line.torrents));
    if (!line.to.isEmpty())
        out.insert(QStringLiteral("to"), line.to);
    if (!line.move.isEmpty())
        out.insert(QStringLiteral("move"), line.move);
    if (!line.queueing.isEmpty())
        out.insert(QStringLiteral("queueing"), line.queueing);
    if (line.keepSource)
        out.insert(QStringLiteral("keepSource"), true);
    if (!server.isEmpty())
        out.insert(QStringLiteral("server"), server);
    if (dryRun)
        out.insert(QStringLiteral("dryRun"), true);
    return out;
}

QList<Group> groups(const QList<Line> &lines, const QList<bool> &asks)
{
    QList<Group> out;
    QHash<QString, qsizetype> at;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const bool asking = asks.value(i);
        const Line &line = lines.at(i);
        const QString to = asking ? line.to : QString();
        const QString key = (asking ? QStringLiteral("a\n") : QStringLiteral("r\n")) + line.action +
                            QLatin1Char('\n') + to;
        if (const auto found = at.constFind(key); found != at.constEnd()) {
            out[found.value()].lines << int(i);
            continue;
        }
        at.insert(key, out.size());
        Group group;
        group.action = line.action;
        group.to = to;
        group.asks = asking;
        group.lines << int(i);
        out << group;
    }
    return out;
}

QString copiesLine(const QJsonArray &copies)
{
    const qsizetype n = copies.size();
    if (n == 0)
        return {};
    qint64 files = 0;
    qint64 bytes = 0;
    qint64 kept = 0;
    int deleting = 0;
    int shared = 0;
    int keptAsAsked = 0;
    QStringList froms;
    for (const QJsonValue &value : copies) {
        const QJsonObject copy = value.toObject();
        const QJsonObject deletes = copy.value(QLatin1String("deletes")).toObject();
        kept += copy.value(QLatin1String("keeps")).toArray().size();
        if (deletes.value(QLatin1String("files")).toInteger() > 0) {
            ++deleting;
            files += deletes.value(QLatin1String("files")).toInteger();
            bytes += deletes.value(QLatin1String("bytes")).toInteger();
            const QString from = copy.value(QLatin1String("from")).toString();
            if (!froms.contains(from))
                froms << from;
        } else if (!copy.value(QLatin1String("sharedWith")).toArray().isEmpty()) {
            ++shared; // FT6: a torrent outside the move seeds it
        } else {
            ++keptAsAsked; // FT4: the line's keepSource
        }
    }
    const QString from = froms.size() == 1 ? froms.constFirst() : QStringLiteral("where they were");
    const QString theFiles = QStringLiteral("%1 %2 (%3)")
                                 .arg(Format::count(files),
                                      files == 1 ? QStringLiteral("file") : QStringLiteral("files"),
                                      Format::size(bytes));
    QStringList said;
    if (n == 1) {
        said << (deleting == 1 ? QStringLiteral("Points it at the copy there and rechecks it, then "
                                                "deletes its %1 from %2 once it checks.")
                                     .arg(theFiles, from)
                               : QStringLiteral("Points it at the copy there and rechecks it."));
    } else {
        const QString head = QStringLiteral("Points %1 torrents at the copies there, rechecks each")
                                 .arg(Format::count(n));
        said << (deleting == 0 ? head + QLatin1Char('.')
                 : deleting == n
                     ? QStringLiteral("%1, then deletes their %2 from %3, each once it checks.")
                           .arg(head, theFiles, from)
                     : QStringLiteral("%1, then deletes %2 from %3, each once it checks.")
                           .arg(head, theFiles, from));
    }
    if (kept > 0)
        said << QStringLiteral("Files no torrent owns stay (%1).").arg(Format::count(kept));
    if (shared > 0)
        said << (n == 1 ? QStringLiteral("It shares its files with torrents that stay: its copy "
                                         "stays.")
                 : shared == 1
                     ? QStringLiteral("1 shares its files with torrents that stay: its copy stays.")
                     : QStringLiteral("%1 share their files with torrents that stay: their "
                                      "copies stay.")
                           .arg(Format::count(shared)));
    if (keptAsAsked > 0)
        said << (n == 1 ? QStringLiteral("Its copy where it was stays (keepSource).")
                 : keptAsAsked == n
                     ? QStringLiteral("Their copies where they were stay (keepSource).")
                     : QStringLiteral("%1 keep their copies where they were (keepSource).")
                           .arg(Format::count(keptAsAsked)));
    return said.join(QLatin1Char(' '));
}

QString actionTitle(const QString &action)
{
    if (action == QLatin1String("move-back"))
        return QStringLiteral("Move back");
    if (action == QLatin1String("start-here"))
        return QStringLiteral("Start here");
    return action.left(1).toUpper() + action.mid(1);
}

QString doneLine(int done, int of, int rechecking, int leftOut)
{
    QString line = QStringLiteral("Done: %1 of %2").arg(done).arg(of);
    if (leftOut > 0)
        line += QStringLiteral(" · %1 left out").arg(leftOut);
    if (rechecking > 0)
        line += QStringLiteral(" · %1 rechecking").arg(rechecking);
    return line;
}

QString outcome(int done, int of, int rechecking, int leftOut)
{
    return doneLine(done, of, rechecking, leftOut) + QStringLiteral(" · by an agent");
}

} // namespace omaseed::core::AgentPlan
