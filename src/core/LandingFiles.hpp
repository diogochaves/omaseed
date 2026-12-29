#pragma once

#include "core/SharedData.hpp"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace omaseed::core {

/// Where a move's torrents land, file by file (DECISIONS C56 RF5, #341): two torrents whose
/// destinations end in one file path would have the second find the first's copy there and be
/// left out at its turn. Checked across a plan's lines (and a single move of several torrents)
/// before anything is asked.
///
/// A torrent's files land at its destination folder + each file's name as the server lists it
/// (torrents/files: relative to the save path, with the root folder when there is one; a no-root
/// torrent's files sit straight in the folder). Paths are compared as SharedData compares them.
class LandingFiles
{
public:
    /// One torrent a move takes: where it is now (`source`, the server's paths) and the folder it
    /// goes to. `line` is its plan line's index (-1 for a single move).
    struct Landing
    {
        QString hash;
        QString name;
        int line = -1;
        QString to;
        SharedDataRow source;
    };

    /// Two landings (indexes into the list given) whose files meet at `path`.
    struct Clash
    {
        qsizetype a = 0;
        qsizetype b = 0;
        QString path;
    };

    struct Result
    {
        /// Each pair that lands on one file, once, in the order of their first landing.
        QList<Clash> clashes;
        /// File lists still needed to settle a pair; until they are in, the pair doesn't clash.
        QStringList needFiles;
    };

    /// The torrent's content path once moved: `to` + its content path below its save path. A
    /// content path not under the save path (an incomplete download in a temporary folder) is
    /// taken as `to` itself, so its files settle it.
    static QString destinationContent(const Landing &landing);
    static QString
    contentAt(const QString &savePath, const QString &contentPath, const QString &to);
    /// Where `file` (a name as torrents/files gives it) lands.
    static QString destinationOf(const Landing &landing, const QString &file);
    /// The pairs of `landings` that land on one file. Two landings of one torrent, and torrents
    /// that already share their files where they are (SharedData: they move together, C55 SF1),
    /// never clash. `files` holds the lists known so far (hash → torrents/files names).
    static Result find(const QList<Landing> &landings, const QHash<QString, QStringList> &files);
};

} // namespace omaseed::core
