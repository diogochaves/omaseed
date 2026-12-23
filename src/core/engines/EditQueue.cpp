#include "core/engines/EditQueue.hpp"

#include <utility>

namespace omaseed::core {

namespace {

ApiError givenUp()
{
    return ApiError(ApiError::Kind::Cancelled, QStringLiteral("an edit waiting its turn"));
}

} // namespace

Reply<Done> *EditQueue::add(const Edit &edit, QObject *parent)
{
    auto *reply = new Reply<Done>(parent);
    connect(reply, &ReplyBase::abortRequested, this, [this, reply]() {
        if (m_waiting.removeIf([reply](const Waiting &w) { return w.reply == reply; }) > 0)
            reply->complete(givenUp());
    });
    m_waiting.append({reply, edit});
    next();
    return reply;
}

void EditQueue::cancelWaiting()
{
    const QList<Waiting> waiting = std::exchange(m_waiting, {});
    for (const Waiting &w : waiting) {
        if (!w.reply.isNull())
            w.reply->complete(givenUp());
    }
}

void EditQueue::next()
{
    if (m_out || m_waiting.isEmpty())
        return;
    const Waiting now = m_waiting.takeFirst();
    m_out = true;
    Reply<Done> *sent = now.edit();
    if (!now.reply.isNull())
        connect(now.reply, &ReplyBase::abortRequested, sent, &ReplyBase::abort);
    sent->then(this, [this, reply = now.reply](const Result<Done> &result) {
        m_out = false;
        const QPointer<EditQueue> self(this);
        if (!reply.isNull())
            reply->complete(result);
        if (!self.isNull())
            next();
    });
}

} // namespace omaseed::core
