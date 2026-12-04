#pragma once

// TorrentShapes — what each .torrent in a torrents file is shaped like, as far as another
// engine cares (docs/73, DECISIONS C62 XC1, XC2, XC4; #257).
//
// Transmission reads no v2-only torrent and refuses a hybrid whose padding repeats a path
// ("duplicate path"); it counts a hybrid's BEP-47 pad files as files, which qBittorrent and
// Deluge never write. A shape keeps only that, never the .torrent's bytes, so a whole file's
// shapes can be held while the sheet is open.

#include "core/TorrentFile.hpp"
#include "core/TorrentsBackup.hpp"

#include <QHash>
#include <QList>
#include <QString>

namespace omaseed::core {

class TorrentShapes
{
public:
    struct Shape
    {
        bool v2Only = false;          ///< no v1 metadata: Transmission can't add it (C62 XC1)
        bool padsRepeat = false;      ///< a pad file's path appears twice: Transmission refuses it
        bool multiFile = false;       ///< the files sit in a folder named as the torrent
        QList<TorrentFileEntry> pads; ///< the pad files, paths under the torrent's root
        qint64 padBytes = 0;          ///< their sizes added up
        bool operator==(const Shape &other) const = default;

        /// Transmission refuses it whatever omaseed does (C62 XC1).
        bool cantAdd() const { return v2Only || padsRepeat; }
    };

    /// The shape of one parsed .torrent.
    static Shape of(const TorrentFile &parsed);

    /// Every .torrent's shape in `contents`' file, by record id, read in one pass over the
    /// archive, one .torrent at a time (its bytes dropped once parsed). A .torrent that
    /// doesn't parse has no entry. Nothing, with `error` saying why, when the file can't be
    /// read.
    static QHash<QString, Shape> read(const TorrentsBackup::Contents &contents,
                                      QString *error = nullptr);
};

} // namespace omaseed::core
