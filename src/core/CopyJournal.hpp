#pragma once

// CopyJournal — the journal's line for each torrent a move lands by using the copy already at
// its target (DECISIONS C61 FT8, board 72 §7): one line per torrent as it lands, in the story's
// words.
//
//     move: Lantern Festival used the copy in /mnt/backup/Archive, checked 100 %; deleted its
//           12 files (3.4 GB) from /mnt/media/Archive; kept 2 no torrent owns
//     move: Coastal Birdsong: the copy in /mnt/backup/Archive checked 96 %; pointed back at
//           /mnt/media/Archive; both kept
//     move: Night Market used the copy in /mnt/backup/Archive, checked 100 %; its copy in
//           /mnt/media/Archive stays: Harbour Bells seeds it
//
// Written by MoveController (#330): `used()` where deleteSourceOf() answers, and on
// MoveJob::copyChecked for an entry that keeps its source; `checkedShort()` or `stuckShort()`
// on MoveJob::copyShort.
//
// Pure Qt Core.

#include <QString>
#include <QStringList>

namespace omaseed::core::CopyJournal {

/// A copy that passed its check (FT3) and what became of its source copy.
struct Used
{
    QString name;
    QString to;
    QString from;
    int checkedPercent = 100;
    int filesDeleted = 0;
    qint64 bytesDeleted = 0;
    int kept = 0;             ///< RF2: files no torrent owns left beside them
    int stayed = 0;           ///< FT3: files whose size changed since the move was checked
    QStringList sharedWith;   ///< FT6: torrents outside the move that seed the source copy
    bool keptAsAsked = false; ///< FT4: the tick off, --keep-source, a plan's keepSource
    QString refused;          ///< why nothing was deleted (this machine can't see the source)
};

/// "move: NAME used the copy in TO, checked 100 %; deleted its 12 files (3.4 GB) from FROM".
QString used(const Used &copy);

/// FT5: "move: NAME: the copy in TO checked 96 %; pointed back at FROM; both kept"; a
/// percent below 0 (an error there): "the copy in TO didn't check".
QString checkedShort(const QString &name, const QString &to, const QString &from, int percent);

/// #330's B2, cause `copyStuck`: "move: NAME: the copy in TO was still checking after 30 min;
/// pointed back at FROM; both kept".
QString stuckShort(const QString &name, const QString &to, const QString &from, int minutes);

} // namespace omaseed::core::CopyJournal
