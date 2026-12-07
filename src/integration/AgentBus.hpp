#pragma once

// AgentBus — `io.github.diogochaves.omaseed.Agent`, the words' way in (DECISIONS C45 V3): one
// method per read, each taking the options as JSON and answering one JSON object (C45 V4),
// called by the CLI (AgentClient) or by hand with `busctl --user call`.
//
//   Status(s options) → s      the server, what it does, how many need you (C45 V8)
//   Errors(s options) → s      every torrent that needs you, why, and its fix (C45 V9)
//   Log(s options) → s         qBittorrent's log, warnings and worse by default (C45 V10)
//   Moves(s options) → s       the move running now and the last that landed (C45 V11)
//   Space(s options) → s       the drives and the torrents' bytes by drive, folder or
//                              tracker, split by swarm health (DECISIONS C52)
//   Files(s options) → s       each torrent's files, its sharers and what no torrent owns in
//                              its folders, or under a folder (DECISIONS C56 RF1)
//   UseSkin(s options) → s     draw the skin {"name": NAME} and keep it (DECISIONS C37 U6)
//   UseLayout(s options) → s   arrange the window by the layout {"name": NAME} and keep it
//                              (DECISIONS C49 LY10 a; outside C50's gate, as UseSkin)
//   Do(s options) → s          an action, if the Agents row lets agents act (C45 V14, V15;
//                              C50 GT3): {action, torrents, to, move, dryRun, list, server}
//   signal Asking(u pid, s words)  a Do is now waiting on the person in omaseed's window;
//                              `pid` is its caller's, so the CLI that asked can say so on
//                              stderr before it waits (docs/62 §5, docs/67 §2)
//
// It lives on the app's object path beside org.freedesktop.Application and Status (StatusBus),
// which it leaves as they are. Every method answers later (a delayed reply), as StatusBus's
// slow methods do. Nothing here knows the app: an AgentHandler (app::AgentService) answers.

#include <QDBusConnection>
#include <QString>

#include <functional>

class QObject;

namespace omaseed::integration {

/// What the Agent interface asks of the app. Each read answers through `reply`, exactly once,
/// with one JSON object (an answer, or a failure with "error").
class AgentHandler
{
public:
    using Reply = std::function<void(const QString &json)>;

    virtual ~AgentHandler() = default;

    /// C45 V8. `options` is the JSON the caller sent ("{}" or "" for none).
    virtual void status(const QString &options, Reply reply) = 0;
    /// C45 V9: answers once the log has been read (qBittorrent), at most a few seconds on.
    virtual void errors(const QString &options, Reply reply) = 0;
    /// C45 V10: answers once qBittorrent's log has been read.
    virtual void log(const QString &options, Reply reply) = 0;
    /// C45 V11: any server's, from what omaseed keeps for it.
    virtual void moves(const QString &options, Reply reply) = 0;
    /// C52: the server omaseed is on, from its last sync and this machine's drives.
    virtual void space(const QString &options, Reply reply) = 0;
    /// C56 RF1: the server omaseed is on, once it has read the file lists it needs.
    virtual void files(const QString &options, Reply reply) = 0;
    /// C37 U6: `options` is {"name": NAME}; a skin that reads is drawn and saved as the
    /// choice, anything else is a failure and changes nothing.
    virtual void useSkin(const QString &options, Reply reply) = 0;
    /// C49 LY10 a: `options` is {"name": NAME}; a layout that reads arranges the window and is
    /// saved as the choice, anything else is a failure and changes nothing.
    virtual void useLayout(const QString &options, Reply reply) = 0;
    /// C45 V15, C50 GT3, GT5: `do`. Answers once the server has answered (and, from the ask
    /// window on, the person). `callerPid` is the calling process's pid as the bus daemon
    /// knows it (0 when unknown): who asked, for the ask window and the journal (V17, V18).
    virtual void doAction(const QString &options, uint callerPid, Reply reply) = 0;

    /// How the handler says a Do now waits on the person (the Asking signal); set by exportOn.
    using Asking = std::function<void(uint callerPid, const QString &words)>;
    void setAsking(Asking asking) { m_asking = std::move(asking); }
    /// Sends Asking for `callerPid` (nothing before exportOn, or with no pid).
    void sayAsking(uint callerPid, const QString &words) const
    {
        if (m_asking && callerPid != 0)
            m_asking(callerPid, words);
    }

private:
    Asking m_asking;
};

namespace AgentBus {

/// "io.github.diogochaves.omaseed.Agent" (AgentClient::interfaceName's).
QString interfaceName();

/// Adds the Agent interface to `exported`, the object registered with ExportAdaptors at the
/// app's object path on `connection` (SingleInstance), answering through `handler`, which
/// must outlive `exported`'s event processing. False when `connection` is not connected.
bool exportOn(QObject *exported, const QDBusConnection &connection, AgentHandler *handler);

} // namespace AgentBus

} // namespace omaseed::integration
