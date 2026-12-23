#pragma once

#include "core/Reply.hpp"
#include "core/engines/EngineClient.hpp"

#include <QList>
#include <QObject>
#include <QPointer>

#include <functional>

namespace omaseed::core {

/// Edits an engine makes by reading a whole list, changing it and writing it back (#392): one
/// starts only once the one before it has settled, or it would read the list without that one's
/// change and write it back so. An edit that fails doesn't stop the next.
///
/// A member of its engine, not a child: gone before the wire is, so no waiting edit is sent
/// while the engine is being destroyed.
class EditQueue : public QObject
{
public:
    /// Starts the edit: the read, and the write its answer leads to, as one reply.
    using Edit = std::function<Reply<Done> *()>;

    /// `edit` once its turn comes, at once when none is out. Aborting the reply gives it up.
    Reply<Done> *add(const Edit &edit, QObject *parent);
    /// Every edit still waiting settles as Cancelled. The one out is the wire's to cancel, after.
    void cancelWaiting();

private:
    struct Waiting
    {
        QPointer<Reply<Done>> reply;
        Edit edit;
    };

    void next();

    QList<Waiting> m_waiting;
    bool m_out = false;
};

} // namespace omaseed::core
