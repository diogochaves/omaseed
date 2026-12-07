#pragma once

// LayoutMigration — the arrangement an install made before layouts kept in state.json, as a
// layout's keys (DECISIONS C49 LY12 a, #288's design point 5). Read once, on the first start
// that finds no `appearance.layout`: the three Appearance rows (add window, details panel,
// speeds), the Servers switch, the rail's width, the library's display (C24 H4's rule for an
// install that never chose one) and the default server's table (columns, order, widths, the
// details' sizes). Other servers' tables are not carried over, nor the demo's. Pure Qt Core;
// tests/core/tst_layoutmigration.cpp.

#include <QJsonObject>
#include <QString>

namespace omaseed::core {

struct LayoutMigrationResult
{
    /// Whether anything differs from omarchy's: false, the install chooses omarchy.
    bool differs = false;
    /// Only the keys that differ, as layout.json says them (`speeds`, `rail.hidden`,
    /// `table.order`…); no `version`, `$schema`, `cloned_from` or `description`.
    QJsonObject keys;
};

class LayoutMigration
{
public:
    /// The migrated layout's description (LY12 a).
    static QString description();

    /// What `state` (the whole state.json) arranged, against omarchy's. `defaultServerId` is
    /// the server whose `tables.<id>` is read; "" or "demo" read none.
    static LayoutMigrationResult fromState(const QJsonObject &state,
                                           const QString &defaultServerId);

    /// `result.keys` with `cloned_from` omarchy and the description: what LayoutFile::create
    /// writes as `layouts/mine/layout.json` (or `mine-2`).
    static QJsonObject fileKeys(const LayoutMigrationResult &result);

    /// The details' default sizes in base-12 units (MainView's split: 400 wide, 260 high),
    /// and the defaults before them that earlier versions saved whether dragged or not (340,
    /// docs/11 J1; 220, docs/13): all four read as the default.
    static constexpr int kDetailsWidth = 400;
    static constexpr int kDetailsHeight = 260;
    static constexpr int kLegacyDetailsWidth = 340;
    static constexpr int kLegacyDetailsHeight = 220;
};

} // namespace omaseed::core
