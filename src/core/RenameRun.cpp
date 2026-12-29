#include "core/RenameRun.hpp"

#include <QSet>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace omaseed::core {

QList<int> RenameRun::order(const Moves &moves, QList<int> *stuck)
{
    // A move waits while its target is still another one's current name.
    QList<int> pending;
    QSet<QString> occupied;
    for (int i = 0; i < moves.size(); ++i) {
        pending.append(i);
        occupied.insert(moves.at(i).first);
    }
    QList<int> order;
    bool moved = true;
    while (!pending.isEmpty() && moved) {
        moved = false;
        for (auto it = pending.begin(); it != pending.end();) {
            const Move &move = moves.at(*it);
            if (occupied.contains(move.second)) {
                ++it;
                continue;
            }
            occupied.remove(move.first);
            order.append(*it);
            it = pending.erase(it);
            moved = true;
        }
    }
    if (stuck)
        *stuck = pending;
    return order;
}

bool RenameRun::askAgain(QObject *context,
                         const ApiError &error,
                         const Moves &earlier,
                         const Move &move,
                         int waited,
                         const std::function<void(int)> &again,
                         int limit)
{
    // Until an earlier one is done, the server lists the name it gives up and not the one it gives.
    // Either may be a folder's.
    if (error.kind() != ApiError::Kind::Conflict || waited >= limit)
        return false;
    const auto within = [](const QString &path, const QString &name) {
        return path == name || path.startsWith(name + QLatin1Char('/'));
    };
    if (std::none_of(earlier.cbegin(), earlier.cend(), [&](const Move &one) {
            return within(move.second, one.first) || within(move.first, one.second);
        }))
        return false;
    const int delay = std::clamp(waited, 50, 1000);
    QTimer::singleShot(delay, context, [again, waited, delay]() { again(waited + delay); });
    return true;
}

namespace {

struct Run
{
    QObject *context = nullptr;
    std::function<Reply<QByteArray> *(const QString &, const QString &)> ask;
    RenameRun::Moves moves; ///< without the refused ones: those before `at` were taken
    std::function<bool()> live;
    std::function<void(const RenameRun::Move &, const ApiError &)> refused;
    std::function<void()> then;
    int limit = 0;
};

void sendMove(const std::shared_ptr<Run> &run, int at, int waited)
{
    if (at >= run->moves.size())
        return run->then();
    const RenameRun::Move move = run->moves.at(at);
    run->ask(move.first, move.second)
        ->then(run->context, [run, at, waited, move](const Result<QByteArray> &answer) {
            const auto next = [run, at, waited, move, answer]() {
                if (!run->live())
                    return;
                if (!answer.isError())
                    return sendMove(run, at + 1, 0);
                const auto again = [run, at](int waitedNow) {
                    if (run->live())
                        sendMove(run, at, waitedNow);
                };
                if (RenameRun::askAgain(run->context,
                                        answer.error(),
                                        run->moves.first(at),
                                        move,
                                        waited,
                                        again,
                                        run->limit))
                    return;
                run->refused(move, answer.error());
                run->moves.removeAt(at);
                sendMove(run, at, 0);
            };
            // Dropped by a switch: its new address is there by the next turn, for `live` to see.
            if (answer.error().kind() == ApiError::Kind::Cancelled)
                QTimer::singleShot(0, run->context, next);
            else
                next();
        });
}

} // namespace

void RenameRun::send(
    QObject *context,
    const std::function<Reply<QByteArray> *(const QString &, const QString &)> &ask,
    const Moves &moves,
    const std::function<bool()> &live,
    const std::function<void(const Move &, const ApiError &)> &refused,
    const std::function<void()> &then,
    int limit)
{
    sendMove(std::make_shared<Run>(Run{context, ask, moves, live, refused, then, limit}), 0, 0);
}

} // namespace omaseed::core
