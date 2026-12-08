#pragma once

// LayoutBlocks — the blocks a layout may order and hide, and the placements it may pick
// (DECISIONS C49 LY4 a, docs/66 §1 and §3): only what omaseed already draws, each list in the
// order omarchy's built-in layout draws it. Written once here, for LayoutReader, the schema and
// the window; tests/integration/tst_layoutblocks.cpp reads the QML so the lists can't drift
// from what the views draw. Pure Qt Core.

#include <QList>
#include <QString>
#include <QStringList>

namespace omaseed::core {

class LayoutBlocks
{
public:
    /// The rail's groups (Rail.qml): now (the views and the questions), categories, folders,
    /// tags, trackers, servers. Servers stays pinned above the foot and now is never hidden
    /// (#288 build call 3).
    static const QStringList &railGroups();
    /// The rows display's groups (LibraryRows.qml's label ids): needs you, arriving, landed,
    /// giving back, resting. The model calls landed `LandedToday`; a layout says the board's
    /// name (#288 build call 2).
    static const QStringList &rowsGroups();
    /// Every column of the table (TorrentTable.qml's `columns`), in the order it declares.
    static const QStringList &columns();
    /// The columns shown by default: those `columns` does not mark `default: false`.
    static const QStringList &defaultColumns();
    /// The columns hidden by default: every other one, in `columns`' order.
    static const QStringList &defaultHiddenColumns();
    /// The details tabs (Details.qml, C24 H6): story, files, swarm, trackers, facts, and web
    /// seeds, drawn only while a torrent has any (#288 build call 1).
    static const QStringList &detailsTabs();
    /// The tabs every torrent has: detailsTabs() without webSeeds. One of them always shows.
    static const QStringList &permanentTabs();
    /// The seed console's blocks in their three columns when wide (docs/66 §1).
    static const QList<QStringList> &consoleColumns();
    /// Those blocks in one list, column by column.
    static const QStringList &consoleBlocks();
    /// The most columns the console draws (docs/66 §3: a fourth is not a key).
    static constexpr int kConsoleColumns = 3;

    /// The library's displays (C24 H4): rows, table, space.
    static const QStringList &libraryDisplays();
    /// Where the details sit: auto, right, bottom.
    static const QStringList &detailsPlacements();
    /// Where the speeds go (C32 D2): title (the title bar), status (the status line).
    static const QStringList &speedsPlaces();
    /// The rail's side (C59 PL1, PL8): left (the default) or right.
    static const QStringList &railSides();
    /// The status line's place (C59 PL5, PL8): bottom (the default) or top.
    static const QStringList &statusLinePlaces();
    /// The add window (C47 I14): two columns or one.
    static const QStringList &addWindowLayouts();

    /// The narrowest and widest a width may be, in base-12 units (docs/66 §7, as the grips).
    static constexpr int kMinimumWidth = 32;
    static constexpr int kMaximumWidth = 1200;
};

} // namespace omaseed::core
