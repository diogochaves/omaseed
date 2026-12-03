#include "core/AgentGate.hpp"

#include "core/Format.hpp"

namespace omaseed::core {

namespace {

const QString kOff = QStringLiteral("off");
const QString kAsk = QStringLiteral("ask");
const QString kAllow = QStringLiteral("allow");

} // namespace

AgentGate::Kind AgentGate::kindOf(const QString &action)
{
    for (const Kind kind : {Kind::Fixes, Kind::Moves, Kind::Remove, Kind::Delete, Kind::Queueing}) {
        if (actionsOf(kind).contains(action))
            return kind;
    }
    return Kind::None;
}

QStringList AgentGate::actionsOf(Kind kind)
{
    switch (kind) {
    case Kind::Fixes:
        // C50 GT3: C45 V14's fixes, and locate (GT2).
        return {QStringLiteral("retry"),
                QStringLiteral("start-here"),
                QStringLiteral("recheck"),
                QStringLiteral("reannounce"),
                QStringLiteral("pause"),
                QStringLiteral("resume"),
                QStringLiteral("dismiss"),
                QStringLiteral("locate"),
                // C54 QD1, QD2: stop, start and the queue's order.
                QStringLiteral("stop"),
                QStringLiteral("start"),
                QStringLiteral("top"),
                QStringLiteral("bottom"),
                QStringLiteral("up"),
                QStringLiteral("down")};
    case Kind::Moves:
        // C56 RF7: a move paused for room, gone on with or ended as its band does.
        return {QStringLiteral("move"),
                QStringLiteral("move-back"),
                QStringLiteral("move-resume"),
                QStringLiteral("move-end")};
    case Kind::Remove:
        return {QStringLiteral("remove")};
    case Kind::Delete:
        // C53 DF1: a torrent and its files, for good.
        return {QStringLiteral("delete")};
    case Kind::Queueing:
        // C54 QD3: one named setting, qBittorrent's queueing and its limits.
        return {QStringLiteral("queueing")};
    case Kind::None:
        break;
    }
    return {};
}

QStringList AgentGate::neverActions()
{
    // C45 V14 as C50 and C53 leave it: rename, categories, tags, adds, settings, servers and
    // quit. Deleting files left this list with C53 (its own line, off · ask); C54 QD3 takes one
    // named setting out of settings, queueing (its own line too), and the rest stay never.
    return {QStringLiteral("rename"),
            QStringLiteral("categories and tags"),
            QStringLiteral("adds"),
            QStringLiteral("settings"),
            QStringLiteral("servers"),
            QStringLiteral("quit")};
}

QStringList AgentGate::levelsOf(Kind kind)
{
    switch (kind) {
    case Kind::Fixes:
        return {kOff, kAsk, kAllow};
    case Kind::Moves:
    case Kind::Remove:
    case Kind::Delete:
    case Kind::Queueing:
        return {kOff, kAsk}; // C50 GT3, C53 DF2, C54 QD3: never without asking
    case Kind::None:
        break;
    }
    return {};
}

QString AgentGate::keyOf(Kind kind)
{
    switch (kind) {
    case Kind::Fixes:
        return QStringLiteral("fixes");
    case Kind::Moves:
        return QStringLiteral("moves");
    case Kind::Remove:
        return QStringLiteral("remove");
    case Kind::Delete:
        return QStringLiteral("delete");
    case Kind::Queueing:
        return QStringLiteral("queueing");
    case Kind::None:
        break;
    }
    return {};
}

QString AgentGate::readsLevel() const
{
    return m_reads ? QStringLiteral("on") : kOff;
}

QString AgentGate::level(Kind kind) const
{
    switch (kind) {
    case Kind::Fixes:
        return m_fixes;
    case Kind::Moves:
        return m_moves;
    case Kind::Remove:
        return m_remove;
    case Kind::Delete:
        return m_delete;
    case Kind::Queueing:
        return m_queueing;
    case Kind::None:
        break;
    }
    return kOff;
}

bool AgentGate::setReads(bool on)
{
    if (m_reads == on)
        return false;
    m_reads = on;
    return true;
}

bool AgentGate::setLevel(Kind kind, const QString &level)
{
    QString *line = nullptr;
    switch (kind) {
    case Kind::Fixes:
        line = &m_fixes;
        break;
    case Kind::Moves:
        line = &m_moves;
        break;
    case Kind::Remove:
        line = &m_remove;
        break;
    case Kind::Delete:
        line = &m_delete;
        break;
    case Kind::Queueing:
        line = &m_queueing;
        break;
    case Kind::None:
        return false;
    }
    QString wanted = kOff;
    if (levelsOf(kind).contains(level))
        wanted = level;
    else if (level == kAllow)
        wanted = kAsk; // C50 GT3: moves and remove never run unasked, whatever the file says
    if (*line == wanted)
        return false;
    *line = wanted;
    return true;
}

AgentGate::Decision AgentGate::decide(const QString &action) const
{
    const Kind kind = kindOf(action);
    if (kind == Kind::None)
        return Decision::Never; // C45 V14
    if (!m_reads)
        return Decision::Off; // C50 GT8: reads off, do answers not-allowed
    const QString line = level(kind);
    if (line == kAllow && kind == Kind::Fixes)
        return Decision::Allow;
    if (line == kAsk || line == kAllow)
        return Decision::Ask;
    return Decision::Off;
}

QString AgentGate::decisionName(Decision decision)
{
    switch (decision) {
    case Decision::Off:
        return kOff;
    case Decision::Ask:
        return kAsk;
    case Decision::Allow:
        return kAllow;
    case Decision::Never:
        return QStringLiteral("never");
    }
    return kOff;
}

QString AgentGate::journalLine(const QString &action,
                               const QString &subject,
                               const QString &how,
                               const AgentOrigin &origin)
{
    QStringList who;
    if (!origin.caller.isEmpty())
        who << origin.caller;
    if (origin.pid != 0)
        who << QStringLiteral("pid %1").arg(origin.pid);
    QString line = QStringLiteral("agent: %1").arg(action);
    if (!subject.isEmpty())
        line += QStringLiteral(" on %1").arg(subject);
    if (!how.isEmpty())
        line += QStringLiteral(", %1").arg(how);
    if (!who.isEmpty())
        line += QStringLiteral(" (%1)").arg(who.join(QStringLiteral(", ")));
    return line;
}

QString AgentGate::lastLine(const QString &action, const QString &subject, const QString &result)
{
    QStringList parts{action};
    if (!subject.isEmpty())
        parts << subject;
    if (!result.isEmpty())
        parts << result;
    return parts.join(QStringLiteral(" · "));
}

QString AgentGate::lastShown(const QString &text, const QDateTime &at)
{
    if (text.isEmpty())
        return QString();
    const QString when = Format::relativeTime(at.toLocalTime());
    return when.isEmpty() ? QStringLiteral("last: %1").arg(text)
                          : QStringLiteral("last: %1 · %2").arg(text, when);
}

void AgentGate::setLast(const QString &text, const QDateTime &at)
{
    m_lastText = text;
    m_lastAt = at;
}

QJsonObject AgentGate::toJson() const
{
    QJsonObject section{{QStringLiteral("reads"), readsLevel()},
                        {QStringLiteral("fixes"), m_fixes},
                        {QStringLiteral("moves"), m_moves},
                        {QStringLiteral("remove"), m_remove},
                        {QStringLiteral("delete"), m_delete},
                        {QStringLiteral("queueing"), m_queueing}};
    if (!m_lastText.isEmpty())
        section.insert(QStringLiteral("last"),
                       QJsonObject{{QStringLiteral("text"), m_lastText},
                                   {QStringLiteral("at"), m_lastAt.toUTC().toString(Qt::ISODate)}});
    return section;
}

AgentGate AgentGate::fromJson(const QJsonObject &section)
{
    AgentGate gate;
    gate.m_reads = section.value(QStringLiteral("reads")).toString() != kOff;
    for (const Kind kind : {Kind::Fixes, Kind::Moves, Kind::Remove, Kind::Delete, Kind::Queueing})
        gate.setLevel(kind, section.value(keyOf(kind)).toString());
    const QJsonObject last = section.value(QStringLiteral("last")).toObject();
    const QString text = last.value(QStringLiteral("text")).toString();
    if (!text.isEmpty())
        gate.setLast(
            text, QDateTime::fromString(last.value(QStringLiteral("at")).toString(), Qt::ISODate));
    return gate;
}

QJsonArray AgentGate::listLines() const
{
    QJsonArray lines;
    lines.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("reads")},
                             {QStringLiteral("level"), readsLevel()},
                             {QStringLiteral("levels"), QJsonArray{QStringLiteral("on"), kOff}},
                             {QStringLiteral("actions"),
                              QJsonArray{QStringLiteral("status"),
                                         QStringLiteral("errors"),
                                         QStringLiteral("log"),
                                         QStringLiteral("moves"),
                                         QStringLiteral("space"),
                                         QStringLiteral("files"),
                                         QStringLiteral("do")}}});
    for (const Kind kind : {Kind::Fixes, Kind::Moves, Kind::Remove, Kind::Delete, Kind::Queueing})
        lines.append(
            QJsonObject{{QStringLiteral("kind"), keyOf(kind)},
                        {QStringLiteral("level"), level(kind)},
                        {QStringLiteral("levels"), QJsonArray::fromStringList(levelsOf(kind))},
                        {QStringLiteral("actions"), QJsonArray::fromStringList(actionsOf(kind))}});
    return lines;
}

} // namespace omaseed::core
