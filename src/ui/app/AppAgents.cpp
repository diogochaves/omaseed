// App's #291 block (board 67, DECISIONS C50 GT3, GT8): the gate on what an agent may do,
// held in state.json's "agents" section. The declarations sit after #286's in App.hpp.
#include "ui/app/App.hpp"

#include "core/ActionOutcome.hpp"
#include "core/engines/qbt/ServerPreferences.hpp"

#include <QTimer>

#include <memory>

namespace omaseed::app {

using core::AgentGate;

namespace {

const QString kAgentsSection = QStringLiteral("agents");

} // namespace

const AgentGate &App::agentGate() const
{
    if (!m_agentGateLoaded) {
        m_agentGateLoaded = true;
        m_agentGate = AgentGate::fromJson(stateSection(kAgentsSection));
    }
    return m_agentGate;
}

QString App::agentFixes() const
{
    return agentGate().level(AgentGate::Kind::Fixes);
}

QString App::agentMoves() const
{
    return agentGate().level(AgentGate::Kind::Moves);
}

QString App::agentRemove() const
{
    return agentGate().level(AgentGate::Kind::Remove);
}

QString App::agentDelete() const
{
    return agentGate().level(AgentGate::Kind::Delete);
}

QString App::agentQueueing() const
{
    return agentGate().level(AgentGate::Kind::Queueing);
}

QVariantMap App::agentLast() const
{
    const AgentGate &gate = agentGate();
    if (gate.lastText().isEmpty())
        return {};
    // `text` is the line as the row shows it ("last: recheck · Arcade Set 01 · today 15:20"),
    // `what` as saved.
    return {{QStringLiteral("text"), AgentGate::lastShown(gate.lastText(), gate.lastAt())},
            {QStringLiteral("what"), gate.lastText()},
            {QStringLiteral("at"), gate.lastAt()}};
}

void App::setAgentReads(const QString &level)
{
    agentGate();
    // C50 GT8: only "off" turns reads off; anything else is the default, on.
    if (m_agentGate.setReads(level != QLatin1String("off")))
        saveAgentGate();
}

void App::setAgentFixes(const QString &level)
{
    setAgentLevel(AgentGate::Kind::Fixes, level);
}

void App::setAgentMoves(const QString &level)
{
    setAgentLevel(AgentGate::Kind::Moves, level);
}

void App::setAgentRemove(const QString &level)
{
    setAgentLevel(AgentGate::Kind::Remove, level);
}

void App::setAgentDelete(const QString &level)
{
    setAgentLevel(AgentGate::Kind::Delete, level);
}

void App::setAgentQueueing(const QString &level)
{
    setAgentLevel(AgentGate::Kind::Queueing, level);
}

void App::setAgentLevel(AgentGate::Kind kind, const QString &level)
{
    agentGate();
    if (m_agentGate.setLevel(kind, level))
        saveAgentGate();
}

void App::setAgentLast(const QString &text, const QDateTime &at)
{
    agentGate();
    m_agentGate.setLast(text, at);
    saveAgentGate();
}

void App::noteAgentAct(const AgentAct &act,
                       const QString &subject,
                       const core::ActionOutcome &outcome)
{
    if (act.word.isEmpty())
        return;
    if (act.plan != 0) {
        // #304: said once, with the rest of the plan (noteAgentPlan).
        m_agentPlans[act.plan].append(outcome);
        return;
    }
    // C45 V18: the journal and the row's last line say what came of it.
    QString how = act.origin.asked ? QStringLiteral("allowed in the window")
                                   : QStringLiteral("allowed in Settings");
    QString result;
    const bool serverWide = outcome.hashes.isEmpty();
    const qsizetype failed = outcome.failedHashes.size();
    if (serverWide ? !outcome.cause.isEmpty() : failed > 0) {
        const bool all = serverWide || failed == outcome.hashes.size();
        result = all ? QStringLiteral("didn't") : QStringLiteral("%1 didn't").arg(failed);
        how += QStringLiteral(", %1").arg(result);
        if (!outcome.cause.isEmpty())
            how += QStringLiteral(": %1").arg(outcome.cause);
    }
    qInfo().noquote() << AgentGate::journalLine(act.word, subject, how, act.origin);
    setAgentLast(AgentGate::lastLine(act.word, subject, result), QDateTime::currentDateTimeUtc());
}

void App::noteAgentPlan(int plan,
                        const core::AgentOrigin &origin,
                        const QString &subject,
                        const QString &journalSubject,
                        const QString &result,
                        const QStringList &torrentLines,
                        const QString &line)
{
    const QList<core::ActionOutcome> parts = m_agentPlans.take(plan);
    QString how = origin.asked ? QStringLiteral("allowed in the window")
                               : QStringLiteral("allowed in Settings");
    if (!result.isEmpty())
        how += QStringLiteral(", %1").arg(result);
    qInfo().noquote() << AgentGate::journalLine(
        QStringLiteral("plan"), journalSubject, how, origin);
    for (const QString &each : torrentLines)
        qInfo().noquote() << each;
    setAgentLast(AgentGate::lastLine(QStringLiteral("plan"), subject, result),
                 QDateTime::currentDateTimeUtc());
    if (!parts.isEmpty())
        m_outcomes->reportPlan(parts, line);
}

void App::noteAgentRefusal(const QString &word,
                           const QString &how,
                           const core::AgentOrigin &origin,
                           const QString &subject)
{
    qInfo().noquote() << AgentGate::journalLine(word, subject, how, origin);
    setAgentLast(AgentGate::lastLine(word, subject, how), QDateTime::currentDateTimeUtc());
}

bool App::queueingForAgent(const QVariantMap &changes, const QString &said, const AgentAct &act)
{
    if (changes.isEmpty() || m_demoMode || !m_hasServer || qbtEngine() == nullptr ||
        m_prefs->isSession())
        return false;
    // C54 QD3: the window's own write (Settings › qBittorrent › Queue), answered on its
    // read-back.
    struct Wait
    {
        QList<QMetaObject::Connection> connections;
        bool over = false;
    };
    auto wait = std::make_shared<Wait>();
    const core::ServerSession session = m_sessions.current();
    const QString was = m_server.name;
    const auto finish = [this, wait, act, said, session, was](const QString &error) {
        if (wait->over)
            return;
        const QString serverName = nameNow(session, was);
        wait->over = true;
        for (const QMetaObject::Connection &connection : std::as_const(wait->connections))
            disconnect(connection);
        core::ActionOutcome outcome;
        outcome.action = QStringLiteral("queueing");
        outcome.target = said;
        outcome.cause = error;
        outcome.byAgent = true;
        if (act.plan != 0) {
            noteAgentAct(act, serverName, outcome); // #304: the plan says it once
        } else {
            const bool failed = !error.isEmpty();
            m_outcomes->reportWords({
                {QStringLiteral("kind"),
                 failed ? QStringLiteral("failed") : QStringLiteral("done")},
                {QStringLiteral("mark"), failed ? QStringLiteral("✕") : QStringLiteral("✓")},
                {QStringLiteral("headline"),
                 failed ? tr("Queueing not changed on %1").arg(serverName) : said},
                {QStringLiteral("line"), error},
                {QStringLiteral("agent"), core::ActionOutcome::byAnAgent()},
            });
            // C45 V18: the journal and the row's last line say the values, not only the word.
            QString how = act.origin.asked ? QStringLiteral("allowed in the window")
                                           : QStringLiteral("allowed in Settings");
            if (failed)
                how += QStringLiteral(", didn't: %1").arg(error);
            const QString lower = said.left(1).toLower() + said.mid(1);
            qInfo().noquote() << AgentGate::journalLine(lower, QString(), how, act.origin);
            setAgentLast(failed ? AgentGate::lastLine(QStringLiteral("queueing"),
                                                      serverName,
                                                      QStringLiteral("didn't"))
                                : said,
                         QDateTime::currentDateTimeUtc());
        }
        if (act.answered)
            act.answered(outcome);
    };
    const QStringList keys = changes.keys();
    wait->connections << connect(
        m_prefs,
        &core::ServerPreferences::applied,
        this,
        [keys, finish](const QStringList &landed, const QStringList &kept) {
            for (const QString &key : keys)
                if (!landed.contains(key))
                    return;
            finish(kept.isEmpty()
                       ? QString()
                       : tr("qBittorrent kept %1 as it was").arg(kept.join(QStringLiteral(", "))));
        });
    wait->connections << connect(m_prefs,
                                 &core::ServerPreferences::applyFailed,
                                 this,
                                 [keys, finish](const QStringList &failed, const QString &error) {
                                     for (const QString &key : keys)
                                         if (!failed.contains(key))
                                             return;
                                     finish(error);
                                 });
    // A server switch drops the answer (ServerPreferences::reset): say so rather than wait.
    QTimer::singleShot(
        60000, this, [finish]() { finish(tr("no answer from the server in a minute")); });
    m_prefs->apply(changes);
    return true;
}

void App::saveAgentGate()
{
    // The section is read again so a key a later omaseed adds survives this one's write.
    QJsonObject section = stateSection(kAgentsSection);
    const QJsonObject gate = m_agentGate.toJson();
    for (auto it = gate.begin(); it != gate.end(); ++it)
        section.insert(it.key(), it.value());
    if (!gate.contains(QStringLiteral("last")))
        section.remove(QStringLiteral("last"));
    writeStateSection(kAgentsSection, section);
    Q_EMIT agentsChanged();
}

} // namespace omaseed::app
