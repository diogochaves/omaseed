#pragma once

// StateFile — the one `~/.config/omaseed/state.json` on disk, shared by everything that
// keeps a small durable flag (Xdg's first-run magnet-handler prompt, App's per-event
// notification toggles, and whatever else Phase 4 adds). Every read/write goes through
// readSection()/writeSection() so two callers touching different top-level keys never clobber
// each other: a write reads the file fresh, replaces just its own key, and writes the whole
// object back. A file that is there and can't be used is never replaced (DECISIONS C77): one that
// doesn't parse is moved aside first, one that can't be read stays, and nothing is written.

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <functional>
#include <optional>

namespace omaseed::core {

class StateFile
{
public:
    /// "$XDG_CONFIG_HOME/omaseed/state.json" ("~/.config/omaseed/state.json" when
    /// XDG_CONFIG_HOME is unset).
    static QString path();

    /// The whole file, or `{"version": 1}` when it does not exist or does not parse.
    static QJsonObject read();
    /// The whole file for a writer that must never replace what it can't read (`skin use`
    /// with no omaseed running, DECISIONS C37 U6): `{"version": 1}` when it does not exist,
    /// nothing when it exists and can't be read or does not parse to an object.
    static std::optional<QJsonObject> readStrict();
    /// Writes `state` verbatim, creating the parent directory if needed; false when it
    /// couldn't be written (the old file, if any, is left whole).
    static bool write(const QJsonObject &state);

    /// One top-level key, e.g. "notifications"; an empty object when absent.
    static QJsonObject readSection(const QString &key);
    /// Read-modify-write: replaces `key` in the file with `value`, keeping every other key.
    static void writeSection(const QString &key, const QJsonObject &value);
    /// The same for a key that holds no object ("magnetHandlerAsked").
    static void writeValue(const QString &key, const QJsonValue &value);

    /// Told by a write that met a file it couldn't use: where that file is kept now, or, when
    /// it is still in place and nothing was written, "" and why. One listener, App's.
    using Unusable = std::function<void(const QString &keptPath, const QString &reason)>;
    static void setUnusableListener(Unusable listener);
};

} // namespace omaseed::core
