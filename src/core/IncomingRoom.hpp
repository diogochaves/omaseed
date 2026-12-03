#pragma once

// IncomingRoom — what a move or a plan of moves brings to each destination drive, against the
// room that drive has (docs/DECISIONS.md C56 RF7, #325). Each move line's landings (one per
// destination drive, a same-drive move left out: it is a rename) are summed per drive across
// the plan. An incomplete torrent counts its full size when the engine pre-allocates (it takes
// it at once where it lands), else what it has on disk. The room is the drive's free bytes less
// what the person keeps free less what is promised there already (moves running or queued,
// downloads still coming). A drive this machine can't see is never over: it is said, not
// checked.

#include "core/engines/EngineKind.hpp"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace omaseed::core::IncomingRoom {

/// One move line's landing on one drive.
struct Incoming
{
    QString drive;       ///< its mount point, or the target folder when no drive is known
    qint64 onDisk = 0;   ///< what its torrents have on disk now
    qint64 fullSize = 0; ///< the same at full size
    int growing = 0;     ///< incomplete torrents among them
    qint64 free = -1;    ///< the drive's free bytes; -1 this machine can't see it
    qint64 keep = 0;     ///< what the person keeps free (Q16)
    qint64 promised = 0; ///< already promised there (moves running or queued, downloads)
    QStringList hashes;
    int line = -1; ///< its plan line's index, -1 for a single move
};

/// One destination drive, summed.
struct Drive
{
    QString drive;
    bool seen = false; ///< this machine reads its free room
    qint64 needs = 0;  ///< what lands, counted as `preallocated` says
    qint64 onDisk = 0;
    qint64 fullSize = 0;
    int growing = 0;
    bool preallocated = false; ///< incomplete torrents counted at full size
    qint64 free = -1;
    qint64 keep = 0;
    qint64 promised = 0;
    qint64 room = -1; ///< free − keep − promised; -1 unseen
    QList<int> lines; ///< the plan lines landing here, each once, in order
    QStringList hashes;
    bool over = false; ///< seen, and needs more than room

    /// What is left once it lands (negative when over); meaningless unseen.
    qint64 left() const { return room - needs; }
};

/// Every landing summed per drive (in the order drives first appear).
QList<Drive> sum(const QList<Incoming> &incoming, bool preallocates);

/// Whether the engine takes an incomplete torrent's full size at once: qBittorrent's
/// `preallocate_all`, Deluge's `pre_allocate_storage`, Transmission's `preallocation` != 0.
/// `known` false when the preferences don't say (Transmission's RPC doesn't send it): then
/// true, the safe count.
bool preallocates(const QVariantMap &prefs, EngineKind engine, bool *known = nullptr);

} // namespace omaseed::core::IncomingRoom
