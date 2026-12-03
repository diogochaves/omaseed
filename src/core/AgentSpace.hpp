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

/// One torrent, as space reads it.
struct SpaceTorrent
{
    QString hash;
    QString name;
    QString folder;      ///< its save path, as the server says it
    QString contentPath; ///< as the server says it; "" falls back to the folder and name
    QString tracker;     ///< the host it is grouped under (trackerHost), or "trackerless"
    QString drive;       ///< a SpaceDrive's root, or kElsewhere
    qint64 size = 0;     ///< bytes of the selected files
    qint64 completed = 0;
    double progress = 0.0;
    int seeders = -1; ///< seeds in the swarm (num_complete); below 0 unknown
    bool isPrivate = false;
    qint64 seedingTime = 0; ///< seconds
    double ratio = 0.0;
};

/// Everything space says.
struct SpaceInput
{
    QDateTime at;
    QString omaseed;
    Server server;
    Options options; ///< by, then, seeders, group, top
    QList<SpaceDrive> drives;
    QList<SpaceTorrent> torrents;
};

/// How a torrent's swarm stands against `seeders` (C52): "incomplete" until it is whole, then
/// "unknown" (no count), "notCounted" (0: the tracker isn't counting them, #317), "alone" (1:
/// only you), "thin" (under `seeders`) or "wellSeeded".
QString healthOf(const SpaceTorrent &torrent, int seeders);

/// A `--group` row's guess for `health` (#317): a private notCounted torrent "replaced?" (the
/// tracker most likely dropped it), a public one "no count" (its swarm unknown, likely alive);
/// "" for every other health.
QString hintOf(const SpaceTorrent &torrent, const QString &health);

/// space's one JSON object.
QByteArray space(const SpaceInput &input);

} // namespace omaseed::core::AgentAnswers
