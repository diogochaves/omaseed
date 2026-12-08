#pragma once

// Layout — a layout file, read (DECISIONS C49, docs/66 §2): how omaseed's window is arranged,
// apart from how it looks (the skin). LayoutReader::parse() fills it with only what the file
// set, in the right shape; LayoutReader::resolved() lays it over omarchy's built-in, so every
// key has a value. Pure Qt Core.

#include <QHash>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace omaseed::core {

/// A key the reader left at omarchy's, and why (C49 LY9 a, as C37 U5's SkinDrop): its path
/// (`rows.hidden`, `table.widths.status`, `speeds`), the value the file gave there (the one
/// name, for a block in a list; null when there is none) and a short English reason.
struct LayoutDrop
{
    QString key;
    QJsonValue value;
    QString why;
    bool operator==(const LayoutDrop &) const = default;
};

/// The layout this one was cloned from (`"cloned_from": {"layout": NAME, "version": N}`);
/// an empty name when the file says nothing.
struct LayoutOrigin
{
    QString layout;
    int version = 0;
    bool operator==(const LayoutOrigin &) const = default;
};

/// One list of blocks (C49: every list is `order` + `hidden`). As parsed, the names the file
/// gave, each known and once, guards applied; resolved, every block in its place and the
/// hidden ones in that order.
struct LayoutList
{
    QStringList order;
    QStringList hidden;
    bool operator==(const LayoutList &) const = default;
};

struct Layout
{
    /// The layout's name: its folder, or "omarchy" for the built-in (the caller sets it).
    QString name = QStringLiteral("omarchy");
    /// The file's version, 0 when it has none that reads.
    int version = 0;
    /// Why the file is drawn as omarchy, "" when it is drawn as written: "unparseable",
    /// "no version", "newer" (and the caller's "missing", "unknown layout").
    QString reason;
    /// Each key left at omarchy's, with its value and why, in the order met (LY9 a).
    QList<LayoutDrop> drops;
    /// The file's `description` (1 to 120 characters): the Layout row's caption.
    QString description;
    LayoutOrigin clonedFrom;

    /// `library.display`: rows, table or space; "" when the file leaves it.
    QString libraryDisplay;
    LayoutList rows;
    LayoutList table;
    /// `table.widths`: a column's width in base-12 units, only the ones set (as columnWidths).
    QHash<QString, int> tableWidths;
    LayoutList rail;
    /// `rail.width` in base-12 units; none is the skin's `density.railWidth` (LY8).
    std::optional<int> railWidth;
    /// `rail.side`: left or right (DECISIONS C59 PL1, PL8); "" when the file leaves it.
    QString railSide;
    /// `details.placement`: auto, right or bottom; "" when the file leaves it.
    QString detailsPlacement;
    LayoutList details;
    /// `details.width` and `.height` in base-12 units; none is the default.
    std::optional<int> detailsWidth;
    std::optional<int> detailsHeight;
    /// `console.columns`: up to three lists of blocks; empty when the file leaves it.
    QList<QStringList> consoleColumns;
    /// `console.hidden`.
    QStringList consoleHidden;
    /// `statusLine`: bottom or top (DECISIONS C59 PL5, PL8); "" when the file leaves it.
    QString statusLine;
    /// `speeds`: title or status; "" when the file leaves it.
    QString speeds;
    /// `addWindow`: two or one; "" when the file leaves it.
    QString addWindow;

    /// Whether the file is drawn (it read, and is not newer than omaseed).
    bool drawn() const { return reason.isEmpty(); }
    bool operator==(const Layout &) const = default;
};

} // namespace omaseed::core
