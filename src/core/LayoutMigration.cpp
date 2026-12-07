#include "core/LayoutMigration.hpp"

#include "core/LayoutBlocks.hpp"
#include "core/LayoutReader.hpp"
#include "core/LibraryDisplays.hpp"

#include <QJsonArray>
#include <QSet>

#include <cmath>
#include <optional>

namespace omaseed::core {

namespace {

/// A saved width in base-12 units, held to a layout's bounds (docs/66 §7); none for 0, a
/// value that isn't a number, or one of `defaults`.
std::optional<int> width(const QJsonValue &value, const QList<int> &defaults = {})
{
    if (!value.isDouble())
        return std::nullopt;
    const int units = int(std::lround(value.toDouble()));
    if (units <= 0 || defaults.contains(units))
        return std::nullopt;
    return qBound(LayoutBlocks::kMinimumWidth, units, LayoutBlocks::kMaximumWidth);
}

/// `value` when it is one of `offered`, else "" (the App's own oneOf falls back the same way).
QString offered(const QJsonValue &value, const QStringList &offered)
{
    const QString text = value.toString();
    return offered.contains(text) ? text : QString();
}

QStringList knownNames(const QJsonValue &value, const QStringList &known)
{
    QStringList names;
    for (const QJsonValue &item : value.toArray())
        if (known.contains(item.toString()) && !names.contains(item.toString()))
            names << item.toString();
    return names;
}

} // namespace

QString LayoutMigration::description()
{
    return QStringLiteral("Your arrangement before layouts.");
}

LayoutMigrationResult LayoutMigration::fromState(const QJsonObject &state,
                                                 const QString &defaultServerId)
{
    const Layout omarchy = LayoutReader::omarchy();
    Layout found; // sparse: only what state.json says
    found.version = LayoutReader::kVersion;

    // The three rows of Appearance (C49 LY12 a): an unknown value is the default, as today.
    const QJsonObject appearance = state.value(QStringLiteral("appearance")).toObject();
    found.addWindow =
        offered(appearance.value(QStringLiteral("addWindow")), LayoutBlocks::addWindowLayouts());
    found.detailsPlacement = offered(appearance.value(QStringLiteral("detailsPlacement")),
                                     LayoutBlocks::detailsPlacements());
    found.speeds =
        offered(appearance.value(QStringLiteral("speedsPlace")), LayoutBlocks::speedsPlaces());
    found.railWidth = width(appearance.value(QStringLiteral("railWidth")));

    // The Servers switch: off hides the rail's servers group.
    const QJsonObject general = state.value(QStringLiteral("general")).toObject();
    if (!general.value(QStringLiteral("showServersGroup")).toBool(true))
        found.rail.hidden << QStringLiteral("servers");

    // The library's display, as AppLibrary reads it: the saved one, else C24 H4's (table for
    // an install made before, rows for a new one).
    const QJsonObject displays = state.value(QStringLiteral("displays")).toObject();
    found.libraryDisplay =
        displays.isEmpty() ? LibraryDisplays::initialLibrary(
                                 LibraryDisplays::isExistingInstall(state, !state.isEmpty()))
                           : LibraryDisplays::fromJson(displays, QStringLiteral("table")).library();

    // The default server's table only (LY7 a: one table for every server); never the demo's.
    const QString id = defaultServerId == QLatin1String("demo") ? QString() : defaultServerId;
    const QJsonObject table =
        id.isEmpty() ? QJsonObject()
                     : state.value(QStringLiteral("tables")).toObject().value(id).toObject();
    if (!table.isEmpty()) {
        const QStringList &columns = LayoutBlocks::columns();
        QStringList shown = knownNames(table.value(QStringLiteral("columns")), columns);
        if (shown.isEmpty())
            shown = LayoutBlocks::defaultColumns(); // MainView keeps the defaults for none
        const QStringList order = knownNames(table.value(QStringLiteral("columnOrder")), columns);
        const LayoutList arranged = LayoutReader::resolved(LayoutList{order, {}}, columns);
        found.table.order = arranged.order;
        for (const QString &column : arranged.order)
            if (!shown.contains(column))
                found.table.hidden << column;
        const QJsonObject widths = table.value(QStringLiteral("columnWidths")).toObject();
        for (auto it = widths.constBegin(); it != widths.constEnd(); ++it)
            if (columns.contains(it.key()))
                if (const auto units = width(it.value()))
                    found.tableWidths.insert(it.key(), *units);
        found.detailsWidth = width(table.value(QStringLiteral("detailsWidth")),
                                   {kDetailsWidth, kLegacyDetailsWidth});
        found.detailsHeight = width(table.value(QStringLiteral("detailsHeight")),
                                    {kDetailsHeight, kLegacyDetailsHeight});
    }

    // Laid over omarchy (the guards held), then only what differs is kept.
    const Layout migrated = LayoutReader::resolved(found);
    LayoutMigrationResult result;
    QJsonObject &keys = result.keys;
    const auto names = [](const QStringList &list) { return QJsonArray::fromStringList(list); };
    if (migrated.libraryDisplay != omarchy.libraryDisplay)
        keys.insert(QStringLiteral("library"),
                    QJsonObject{{QStringLiteral("display"), migrated.libraryDisplay}});

    QJsonObject tableKeys;
    // Both lists when either moved: a resolved list hides a default-hidden column the file's
    // order doesn't name, so a shown one needs its name in `order`.
    if (migrated.table != omarchy.table) {
        tableKeys.insert(QStringLiteral("order"), names(migrated.table.order));
        tableKeys.insert(QStringLiteral("hidden"), names(migrated.table.hidden));
    }
    if (!migrated.tableWidths.isEmpty()) {
        QJsonObject widths;
        for (auto it = migrated.tableWidths.constBegin(); it != migrated.tableWidths.constEnd();
             ++it)
            widths.insert(it.key(), it.value());
        tableKeys.insert(QStringLiteral("widths"), widths);
    }
    if (!tableKeys.isEmpty())
        keys.insert(QStringLiteral("table"), tableKeys);

    QJsonObject rail;
    if (migrated.rail.hidden != omarchy.rail.hidden)
        rail.insert(QStringLiteral("hidden"), names(migrated.rail.hidden));
    if (migrated.railWidth)
        rail.insert(QStringLiteral("width"), *migrated.railWidth);
    if (!rail.isEmpty())
        keys.insert(QStringLiteral("rail"), rail);

    QJsonObject details;
    if (migrated.detailsPlacement != omarchy.detailsPlacement)
        details.insert(QStringLiteral("placement"), migrated.detailsPlacement);
    if (migrated.detailsWidth)
        details.insert(QStringLiteral("width"), *migrated.detailsWidth);
    if (migrated.detailsHeight)
        details.insert(QStringLiteral("height"), *migrated.detailsHeight);
    if (!details.isEmpty())
        keys.insert(QStringLiteral("details"), details);

    if (migrated.speeds != omarchy.speeds)
        keys.insert(QStringLiteral("speeds"), migrated.speeds);
    if (migrated.addWindow != omarchy.addWindow)
        keys.insert(QStringLiteral("addWindow"), migrated.addWindow);

    result.differs = !keys.isEmpty();
    return result;
}

QJsonObject LayoutMigration::fileKeys(const LayoutMigrationResult &result)
{
    QJsonObject keys = result.keys;
    keys.insert(QStringLiteral("cloned_from"),
                QJsonObject{{QStringLiteral("layout"), QStringLiteral("omarchy")},
                            {QStringLiteral("version"), LayoutReader::kVersion}});
    keys.insert(QStringLiteral("description"), description());
    return keys;
}

} // namespace omaseed::core
