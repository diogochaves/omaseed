#pragma once

// keepAside — a file omaseed can't use, moved out of the way of its next write instead of being
// replaced by it (review Q9, #394): servers.json, state.json, a server's move job.

#include <QString>

namespace omaseed::core {

/// How many `NAME.unreadable-*` of one file stay; the oldest beyond them go.
inline constexpr int kKeptAside = 5;

/// Renames `path` to `<path>.unreadable-<yyyyMMdd-HHmmss>` (`-N` when taken), readable by its
/// owner only. The new path, or "" when it could not be moved: the file is then where it was.
QString keepAside(const QString &path);

} // namespace omaseed::core
