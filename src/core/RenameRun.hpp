#pragma once

// RenameRun — several file renames of one torrent, sent one after the other: what the rename sheet,
// the add sheet, an import into qBittorrent and an add again share (#396, #410; DECISIONS C83 LF1).
//
// qBittorrent refuses a name it still lists, and answers a rename before it does it
// (scripts/dev/research/396-chained-renames). So names that chase each other (01 to 02, 02 to 03)
// go in an order that frees each one first, and a name an earlier rename of the run gives up is
// asked for again until it is free, for 30 s at most.

#include "core/Reply.hpp"

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>
#include <utility>

class QObject;

namespace omaseed::core {

class RenameRun
{
public:
    using Move = std::pair<QString, QString>; ///< from, to
    using Moves = QList<Move>;

    static constexpr int kNameFreeWaitMs = 30 * 1000;

    /// Indexes into `moves`, in an order where every target another move gives up is free when its
    /// turn comes. What never frees up is a cycle (a→b, b→a), or waits on one: left out, and put in
    /// `stuck`.
    static QList<int> order(const Moves &moves, QList<int> *stuck = nullptr);

    /// `error` refuses `move` for a name that one of `earlier`, taken before it, gives up, or
    /// gives, and the server hasn't got to yet: `again` runs in a moment on `context`, with how
    /// long it has waited by then. False, and nothing runs, for any other refusal, and past
    /// `limit`.
    static bool askAgain(QObject *context,
                         const ApiError &error,
                         const Moves &earlier,
                         const Move &move,
                         int waited,
                         const std::function<void(int)> &again,
                         int limit = kNameFreeWaitMs);

    /// Sends `moves` in the order given, each asked again as above. One refused goes to `refused`
    /// and the rest goes on; what waits for its name isn't waited for. `then` runs after the last.
    /// `live` is asked before each step: false ends the run there, `then` never called.
    static void
    send(QObject *context,
         const std::function<Reply<QByteArray> *(const QString &, const QString &)> &ask,
         const Moves &moves,
         const std::function<bool()> &live,
         const std::function<void(const Move &, const ApiError &)> &refused,
         const std::function<void()> &then,
         int limit = kNameFreeWaitMs);
};

} // namespace omaseed::core
