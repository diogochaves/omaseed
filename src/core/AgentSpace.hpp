#pragma once

// AgentSpace — `omaseed space`, where the library's bytes are (DECISIONS C52, #315): the drives
// this machine sees, then the torrents' bytes grouped by drive, folder or tracker, each group
// split by how well its swarm is seeded. Made from plain inputs, as AgentAnswers' reads are;
// app::AgentService fills them from the torrents, the trackers and the drives. Pure Qt Core.
//
// - Sums only by default: no torrent's name leaves unless `--group` asks for one group's.
// - A drive's `notTorrents` is its used bytes less the torrents' bytes on it, each content path
//   counted once (two torrents seeding the same files share them): about what a reformat would
//   lose that no torrent can download again. It is never below 0.

#include "core/AgentAnswers.hpp"
#include "core/SpaceSums.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace omaseed::core::AgentAnswers {

/// A drive's group key when this machine can't see the torrent's folder (a remote server, a
/// container's path with no map).
inline const char *const kElsewhere = "elsewhere";

/// One drive this machine reads (FreeSpaceProbe::readLocal), by its mount point.
struct SpaceDrive
{
    QString root; ///< the mount point, "/mnt/media"
    QString fileSystem;
    qint64 bytesTotal = 0;
    qint64 bytesFree = 0;
};

/// One torrent, as space reads it (core/SpaceSums).
using SpaceTorrent = core::SpaceTorrent;

/// Everything space says.
struct SpaceInput
{
    QDateTime at;
    QString omaseed;
    Server server;
    Options options; ///< by, then, seeders, group, top
    QList<SpaceDrive> drives;
    /// False: a drive didn't answer in time, and `drives` is what was read before (`note`).
    bool drivesRead = true;
    QList<SpaceTorrent> torrents;
};

/// How a torrent's swarm stands, and a `--group` row's guess for it (core/SpaceSums).
using core::SpaceSums::healthOf;
using core::SpaceSums::hintOf;

/// space's one JSON object.
QByteArray space(const SpaceInput &input);

} // namespace omaseed::core::AgentAnswers
