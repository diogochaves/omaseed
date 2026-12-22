#pragma once

// SecondCopy — removes a file because another copy of it is somewhere else, never when the two
// paths are one file under two names (DECISIONS C61 FT3, C15 M17: the source goes only while a
// copy is at the target). A folder has two names through a symlink, a bind mount, a name that
// differs in case on exFAT, or a pool (mergerfs, overlay) and the drive under it; comparing
// paths as text sees none of those. Reads and writes the disk: on a worker.

#include <QString>

namespace omaseed::core::SecondCopy {

/// Whether two local paths are one entry on the disk: the same file, in the same folder. Two
/// hard links in different folders are not (one can go, the other stays). A pool and the drive
/// under it say different devices: there the file's size and times tell.
bool sameEntry(const QString &a, const QString &b);

enum class Removed {
    Yes,
    OneFile,  ///< `source` and `target` are one file: nothing removed
    NoTarget, ///< nothing readable at `target`: nothing removed
    Failed,   ///< `source` couldn't be removed; `error` has the errno
};

/// Removes `source` while `target` is still there without it. The source is set aside under a
/// temporary name in its own folder first and the target opened: gone or changed with it, they were
/// one file, and it is put back.
Removed remove(const QString &source, const QString &target, int *error);

} // namespace omaseed::core::SecondCopy
