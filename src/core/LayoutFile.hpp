#pragma once

// LayoutFile — writes layout files (DECISIONS C49 LY3 a, LY5 a; docs/66 §2): one key changed
// in a file the person may have written by hand, every other byte kept as far as sound (its
// order, `description`, `$schema`, spacing); a clone with every key written out; a new file for
// the migration (LY12 a); a free name. Writes are atomic (QSaveFile). A file that doesn't read,
// or is newer than this omaseed, is never written (LY3 a). Pure Qt Core;
// tests/core/tst_layoutfile.cpp.

#include "core/Layout.hpp"

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace omaseed::core {

/// What a write did. `why` is short English for the person (and the words' codes, C49 LY10 a, LY11
/// a: BadName is `bad-name`, Exists `layout-exists`, Unreadable `unreadable`, the rest
/// `not-written`).
struct LayoutWrite
{
    enum class Status {
        Written,
        /// The name breaks UserLayouts::nameProblem's rule.
        BadName,
        /// A layout of that name is already there (clone, create).
        Exists,
        /// The file isn't there, doesn't parse, has no version or is newer (edit).
        Unreadable,
        /// The key isn't one a layout has, or the value is one the reader would drop (edit).
        BadValue,
        /// The disk refused the write.
        NotWritten,
    };
    Status status = Status::Written;
    QString why;
    /// The layout.json written, or that would have been.
    QString path;
    bool ok() const { return status == Status::Written; }
};

class LayoutFile
{
public:
    /// `$schema` as every file omaseed writes says it: the schema beside `layouts/`.
    static QString schemaPath();

    /// Sets `key` (a dotted path: `speeds`, `rail.width`, `table.widths.status`, `rows.hidden`)
    /// to `value` in the layout.json at `path`, editing the file's own text: the members around
    /// it, their order, `description`, `$schema` and the spacing are kept byte for byte. A key
    /// the file doesn't have is added at the end of its object (its parent objects made as
    /// needed); an undefined `value` takes the key out (null is kept: a width's default).
    /// Refused, the file untouched: a file that doesn't read or is newer (LY3 a), `version` or
    /// `$schema`, a path through a value that isn't an object, and a value the reader would
    /// drop (LY9 a: the result names its why).
    static LayoutWrite edit(const QString &path, const QString &key, const QJsonValue &value);

    /// `layouts/<name>/layout.json` written as `from` resolved, every key out, a default width
    /// as null (docs/66 §2), `cloned_from` naming `from` and its version. Refused for a bad
    /// name or one already there.
    static LayoutWrite clone(const QString &layoutsDir, const Layout &from, const QString &name);

    /// `layouts/<name>/layout.json` written with `keys` (as layout.json says them; `version`
    /// and `$schema` are set here), in the board's order. Refused for a bad name or one
    /// already there.
    static LayoutWrite
    create(const QString &layoutsDir, const QString &name, const QJsonObject &keys);

    /// `base` when no layout has it, else `base-2`, `base-3`… (C49 LY3 a: mine, mine-2); ""
    /// for a base no name can count up from.
    static QString freeName(const QString &layoutsDir,
                            const QString &base = QStringLiteral("mine"));

    /// A whole layout.json's text: `$schema`, `version`, then `keys` in the board's order
    /// (docs/66 §2), two spaces, short objects and lists of names on one line.
    static QByteArray text(const QJsonObject &keys);
};

} // namespace omaseed::core
