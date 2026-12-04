#pragma once

// PaddingFiles — the BEP-47 pad files a .torrent names, written zero-filled beside its data so
// a Transmission's check passes (docs/73 §2, DECISIONS C62 XC2 b; #257).
//
// Transmission counts a hybrid's pad files as files of the torrent; qBittorrent and Deluge
// never write them, so a crossing's hybrid checks short with no peer to fetch zeros from.
// omaseed writes them, under the torrent's top folder as it is on disk (`localTop`), each the
// size the .torrent says, all zeros, sparse where the file system allows (`resize`, no data).
//
// It never replaces anything: `check` looks at every pad before `write` touches one. A pad
// already there is fine only when it is a plain file of the right size holding only zeros;
// anything else (another size, data, a folder, a link, a path leaving the top folder) is a
// conflict, and `write` then writes nothing at all. A file is only ever created
// (`QFile::NewOnly`), never opened for writing once it exists.

#include "core/TorrentFile.hpp"

#include <QList>
#include <QString>

namespace omaseed::core {

class PaddingFiles
{
public:
    struct Check
    {
        QList<TorrentFileEntry> write;       ///< not there: to be written
        QList<TorrentFileEntry> alreadyFine; ///< there, the right size, all zeros
        QList<TorrentFileEntry> conflict;    ///< there and not a pad, or not writable here

        bool ok() const { return conflict.isEmpty(); }
    };

    /// What writing `pads` (paths under the torrent's root, as TorrentFile::padFiles has them)
    /// under `localTop` would do. Reads, never writes.
    static Check check(const QString &localTop, const QList<TorrentFileEntry> &pads);

    /// Writes `check.write` under `localTop`: nothing at all when `check` has a conflict, and
    /// what it wrote taken back when one can't be made (a file that appeared since, a disk
    /// that refuses). False with `error` saying why when nothing was left written.
    static bool write(const QString &localTop, const Check &check, QString *error = nullptr);
};

} // namespace omaseed::core
