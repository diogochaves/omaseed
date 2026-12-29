#pragma once

// ServerSession — "is omaseed still with the server this began on?" (#385, DECISIONS C70).
//
// An action belongs to the server it began on and never carries on against another. App owns the
// one ServerSessions and ends the session at every switch, before anything else of the switch
// happens; whatever works in steps (an ask, a plan, a check then a delete, a job that polls)
// takes a ServerSession when it begins and asks over() before each step that sends or deletes.
//
// A session is one stretch with one server's list. An edit of the current server ends it too, but
// for a new name alone (C85 RC5), and so does going back to a server left before (C70 SS2).
//
// A switch cancels what is in flight while the client still has the old address, so a callback
// may run in the middle of it: over() is already true there, where the address isn't new yet.
// A job in core is given the session; it needs no App.

#include <QtTypes>

#include <memory>

namespace omaseed::core {

class ServerSession
{
public:
    /// No server's: never over.
    ServerSession() = default;

    bool over() const { return m_live != nullptr && *m_live != m_id; }

private:
    friend class ServerSessions;
    explicit ServerSession(std::shared_ptr<const quint64> live)
        : m_live(std::move(live))
        , m_id(*m_live)
    {}

    std::shared_ptr<const quint64> m_live;
    quint64 m_id = 0;
};

/// The sessions' one owner: current() is the one now, next() ends it and begins another.
class ServerSessions
{
public:
    ServerSession current() const { return ServerSession(m_live); }
    void next() { ++*m_live; }

private:
    std::shared_ptr<quint64> m_live = std::make_shared<quint64>(0);
};

} // namespace omaseed::core
