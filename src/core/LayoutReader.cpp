#include "core/LayoutReader.hpp"

#include "core/LayoutBlocks.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace omaseed::core {

namespace {

using Drop = std::function<void(const QString &, const QJsonValue &, const QString &)>;

bool isInteger(const QJsonValue &value, int low, int high)
{
    if (!value.isDouble())
        return false;
    const double v = value.toDouble();
    return std::isfinite(v) && std::floor(v) == v && v >= low && v <= high;
}

bool hasControl(const QString &text)
{
    for (const QChar c : text)
        if (c.category() == QChar::Other_Control)
            return true;
    return false;
}

/// "a, b or c": a value not offered, named with what is.
QString notOneOf(const QStringList &names)
{
    if (names.size() < 2)
        return QStringLiteral("not ") + names.value(0);
    return QStringLiteral("not ") + names.mid(0, names.size() - 1).join(QStringLiteral(", ")) +
           QStringLiteral(" or ") + names.last();
}

QString widthWhy()
{
    return QStringLiteral("not a width from %1 to %2, nor null")
        .arg(LayoutBlocks::kMinimumWidth)
        .arg(LayoutBlocks::kMaximumWidth);
}

bool isWidth(const QJsonValue &value)
{
    return isInteger(value, LayoutBlocks::kMinimumWidth, LayoutBlocks::kMaximumWidth);
}

/// A list of block names at `key`: each a known name, once (the first kept, LY9 a). `seen`
/// carries the names already met across several lists (the console's columns).
QStringList readNames(const QString &key,
                      const QJsonValue &value,
                      const QStringList &known,
                      const QString &unknownWhy,
                      QSet<QString> &seen,
                      const Drop &drop)
{
    QStringList names;
    if (!value.isArray()) {
        drop(key, value, QStringLiteral("not a list of names"));
        return names;
    }
    for (const QJsonValue &item : value.toArray()) {
        if (!item.isString())
            drop(key, item, QStringLiteral("not a name"));
        else if (!known.contains(item.toString()))
            drop(key, item, unknownWhy);
        else if (seen.contains(item.toString()))
            drop(key, item, QStringLiteral("named twice; the first kept"));
        else {
            seen.insert(item.toString());
            names << item.toString();
        }
    }
    return names;
}

/// A list's `order` and `hidden`, each read on its own (a block may be in both: its place
/// from order, hidden all the same).
void readList(const QString &block,
              const QJsonObject &object,
              const QStringList &known,
              const QString &unknownWhy,
              LayoutList &list,
              const Drop &drop)
{
    if (object.contains(QLatin1String("order"))) {
        QSet<QString> seen;
        list.order = readNames(block + QStringLiteral(".order"),
                               object.value(QLatin1String("order")),
                               known,
                               unknownWhy,
                               seen,
                               drop);
    }
    if (object.contains(QLatin1String("hidden"))) {
        QSet<QString> seen;
        list.hidden = readNames(block + QStringLiteral(".hidden"),
                                object.value(QLatin1String("hidden")),
                                known,
                                unknownWhy,
                                seen,
                                drop);
    }
}

/// LY4 a's guard on a list: `name` always shown (unless `shownWhy` is empty) and, with
/// `first`, always first (else always last).
void guard(const QString &block,
           LayoutList &list,
           const QString &name,
           const QString &shownWhy,
           const QString &placeWhy,
           bool first,
           const Drop &drop)
{
    if (!shownWhy.isEmpty() && list.hidden.removeOne(name))
        drop(block + QStringLiteral(".hidden"), name, shownWhy);
    const qsizetype at = list.order.indexOf(name);
    if (at >= 0 && at != (first ? 0 : list.order.size() - 1)) {
        list.order.removeAt(at);
        drop(block + QStringLiteral(".order"), name, placeWhy);
    }
}

QJsonArray names(const QStringList &list)
{
    return QJsonArray::fromStringList(list);
}

} // namespace

Layout LayoutReader::omarchy()
{
    Layout layout;
    layout.version = kVersion;
    return resolved(layout);
}

Layout LayoutReader::parse(const QByteArray &json, int appVersion)
{
    Layout layout;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        layout.reason = QStringLiteral("unparseable");
        return layout;
    }
    const QJsonObject root = document.object();

    // C37's version rule, word for word (LY1 a): one positive integer, and a file newer than
    // this omaseed is drawn as omarchy, never half-read.
    const QJsonValue version = root.value(QLatin1String("version"));
    if (!isInteger(version, 1, std::numeric_limits<int>::max())) {
        layout.reason = QStringLiteral("no version");
        return layout;
    }
    layout.version = version.toInt();
    if (layout.version > appVersion) {
        layout.reason = QStringLiteral("newer");
        return layout;
    }

    // LY9 a: what is dropped is named with its value and why, in the order met.
    const Drop drop = [&layout](const QString &key, const QJsonValue &value, const QString &why) {
        layout.drops << LayoutDrop{key, value, why};
    };
    const auto unknownKey =
        [&drop](const QString &block, const QJsonObject &object, const QStringList &keys) {
            for (auto it = object.constBegin(); it != object.constEnd(); ++it)
                if (!keys.contains(it.key()))
                    drop(block + QLatin1Char('.') + it.key(),
                         it.value(),
                         QStringLiteral("not a key of ") + block);
        };
    const auto oneOf = [&drop](const QString &key,
                               const QJsonValue &value,
                               const QStringList &offered) -> QString {
        if (value.isString() && offered.contains(value.toString()))
            return value.toString();
        drop(key, value, notOneOf(offered));
        return {};
    };
    const auto width = [&drop](const QString &key, const QJsonValue &value) -> std::optional<int> {
        if (value.isNull())
            return std::nullopt;
        if (isWidth(value))
            return value.toInt();
        drop(key, value, widthWhy());
        return std::nullopt;
    };

    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        const QString key = it.key();
        const QJsonValue value = it.value();
        if (key == QLatin1String("version") || key == QLatin1String("$schema"))
            continue;

        if (key == QLatin1String("description")) {
            const QString text = value.toString();
            if (value.isString() && !text.isEmpty() && text.size() <= 120 && !hasControl(text))
                layout.description = text;
            else
                drop(key, value, QStringLiteral("not a description of 1 to 120 characters"));
            continue;
        }
        if (key == QLatin1String("cloned_from")) {
            const QJsonObject from = value.toObject();
            const QJsonValue fromLayout = from.value(QLatin1String("layout"));
            const QJsonValue fromVersion = from.value(QLatin1String("version"));
            if (value.isObject() && from.size() == 2 && fromLayout.isString() &&
                !fromLayout.toString().isEmpty() &&
                isInteger(fromVersion, 1, std::numeric_limits<int>::max()))
                layout.clonedFrom = LayoutOrigin{fromLayout.toString(), fromVersion.toInt()};
            else
                drop(key, value, QStringLiteral("not {\"layout\": a name, \"version\": a number}"));
            continue;
        }
        // C59 PL8: bottom or top, a top-level string as speeds is.
        if (key == QLatin1String("statusLine")) {
            layout.statusLine = oneOf(key, value, LayoutBlocks::statusLinePlaces());
            continue;
        }
        if (key == QLatin1String("speeds")) {
            layout.speeds = oneOf(key, value, LayoutBlocks::speedsPlaces());
            continue;
        }
        if (key == QLatin1String("addWindow")) {
            layout.addWindow = oneOf(key, value, LayoutBlocks::addWindowLayouts());
            continue;
        }

        static const QStringList blocks{QStringLiteral("library"),
                                        QStringLiteral("rows"),
                                        QStringLiteral("table"),
                                        QStringLiteral("rail"),
                                        QStringLiteral("details"),
                                        QStringLiteral("console")};
        if (!blocks.contains(key)) {
            drop(key, value, QStringLiteral("not a key of a layout"));
            continue;
        }
        if (!value.isObject()) {
            drop(key, value, QStringLiteral("not an object of its keys"));
            continue;
        }
        const QJsonObject object = value.toObject();

        if (key == QLatin1String("library")) {
            unknownKey(key, object, {QStringLiteral("display")});
            if (object.contains(QLatin1String("display")))
                layout.libraryDisplay = oneOf(QStringLiteral("library.display"),
                                              object.value(QLatin1String("display")),
                                              LayoutBlocks::libraryDisplays());
        } else if (key == QLatin1String("rows")) {
            unknownKey(key, object, {QStringLiteral("order"), QStringLiteral("hidden")});
            readList(key,
                     object,
                     LayoutBlocks::rowsGroups(),
                     QStringLiteral("not a group of the rows display"),
                     layout.rows,
                     drop);
            // LY4 a: a torrent that needs the person is never arranged out of sight.
            guard(key,
                  layout.rows,
                  QStringLiteral("needsYou"),
                  QStringLiteral("needs you is always shown"),
                  QStringLiteral("needs you is always first"),
                  true,
                  drop);
        } else if (key == QLatin1String("table")) {
            unknownKey(
                key,
                object,
                {QStringLiteral("order"), QStringLiteral("hidden"), QStringLiteral("widths")});
            readList(key,
                     object,
                     LayoutBlocks::columns(),
                     QStringLiteral("not a column omaseed knows"),
                     layout.table,
                     drop);
            // LY4 a: Name stays shown; the table pins it first (TorrentTable.qml's columnOrder).
            guard(key,
                  layout.table,
                  QStringLiteral("name"),
                  QStringLiteral("Name is always shown"),
                  QStringLiteral("Name is always first"),
                  true,
                  drop);
            if (object.contains(QLatin1String("widths"))) {
                const QJsonValue widths = object.value(QLatin1String("widths"));
                if (!widths.isObject()) {
                    drop(QStringLiteral("table.widths"),
                         widths,
                         QStringLiteral("not an object of column widths"));
                } else {
                    const QJsonObject each = widths.toObject();
                    for (auto w = each.constBegin(); w != each.constEnd(); ++w) {
                        const QString path = QStringLiteral("table.widths.") + w.key();
                        if (!LayoutBlocks::columns().contains(w.key()))
                            drop(path, w.value(), QStringLiteral("not a column omaseed knows"));
                        else if (!isWidth(w.value()))
                            drop(path,
                                 w.value(),
                                 QStringLiteral("not a width from %1 to %2")
                                     .arg(LayoutBlocks::kMinimumWidth)
                                     .arg(LayoutBlocks::kMaximumWidth));
                        else
                            layout.tableWidths.insert(w.key(), w.value().toInt());
                    }
                }
            }
        } else if (key == QLatin1String("rail")) {
            unknownKey(key,
                       object,
                       {QStringLiteral("order"),
                        QStringLiteral("hidden"),
                        QStringLiteral("width"),
                        QStringLiteral("side")});
            readList(key,
                     object,
                     LayoutBlocks::railGroups(),
                     QStringLiteral("not a group of the rail"),
                     layout.rail,
                     drop);
            // #288 build call 3: now holds needs you's row, so it can move but never hide;
            // servers stays pinned above the foot.
            if (layout.rail.hidden.removeOne(QStringLiteral("now")))
                drop(QStringLiteral("rail.hidden"),
                     QStringLiteral("now"),
                     QStringLiteral("now holds needs you's row; it is always shown"));
            guard(key,
                  layout.rail,
                  QStringLiteral("servers"),
                  QString(),
                  QStringLiteral("the servers sit above the foot, last"),
                  false,
                  drop);
            if (object.contains(QLatin1String("width")))
                layout.railWidth =
                    width(QStringLiteral("rail.width"), object.value(QLatin1String("width")));
            // C59 PL8: left or right; any other value is dropped with why.
            if (object.contains(QLatin1String("side")))
                layout.railSide = oneOf(QStringLiteral("rail.side"),
                                        object.value(QLatin1String("side")),
                                        LayoutBlocks::railSides());
        } else if (key == QLatin1String("details")) {
            unknownKey(key,
                       object,
                       {QStringLiteral("placement"),
                        QStringLiteral("order"),
                        QStringLiteral("hidden"),
                        QStringLiteral("width"),
                        QStringLiteral("height")});
            if (object.contains(QLatin1String("placement")))
                layout.detailsPlacement = oneOf(QStringLiteral("details.placement"),
                                                object.value(QLatin1String("placement")),
                                                LayoutBlocks::detailsPlacements());
            readList(key,
                     object,
                     LayoutBlocks::detailsTabs(),
                     QStringLiteral("not a details tab"),
                     layout.details,
                     drop);
            // #288 build call 1: one tab always shows, so hiding every tab every torrent has
            // drops the last hide.
            const QStringList &permanent = LayoutBlocks::permanentTabs();
            if (std::all_of(permanent.cbegin(), permanent.cend(), [&](const QString &tab) {
                    return layout.details.hidden.contains(tab);
                })) {
                for (qsizetype i = layout.details.hidden.size() - 1; i >= 0; --i) {
                    if (permanent.contains(layout.details.hidden.at(i))) {
                        drop(QStringLiteral("details.hidden"),
                             layout.details.hidden.takeAt(i),
                             QStringLiteral("one tab always shows"));
                        break;
                    }
                }
            }
            if (object.contains(QLatin1String("width")))
                layout.detailsWidth =
                    width(QStringLiteral("details.width"), object.value(QLatin1String("width")));
            if (object.contains(QLatin1String("height")))
                layout.detailsHeight =
                    width(QStringLiteral("details.height"), object.value(QLatin1String("height")));
        } else if (key == QLatin1String("console")) {
            unknownKey(key, object, {QStringLiteral("columns"), QStringLiteral("hidden")});
            const QString unknownWhy = QStringLiteral("not a block of the console");
            if (object.contains(QLatin1String("columns"))) {
                const QJsonValue columns = object.value(QLatin1String("columns"));
                if (!columns.isArray()) {
                    drop(QStringLiteral("console.columns"),
                         columns,
                         QStringLiteral("not a list of columns"));
                } else {
                    // A block in two columns is named twice: the first kept.
                    QSet<QString> seen;
                    const QJsonArray list = columns.toArray();
                    for (qsizetype i = 0; i < list.size(); ++i) {
                        if (i >= LayoutBlocks::kConsoleColumns) {
                            drop(QStringLiteral("console.columns"),
                                 list.at(i),
                                 QStringLiteral("three columns at most"));
                            continue;
                        }
                        layout.consoleColumns << readNames(QStringLiteral("console.columns"),
                                                           list.at(i),
                                                           LayoutBlocks::consoleBlocks(),
                                                           unknownWhy,
                                                           seen,
                                                           drop);
                    }
                    // LY4 a: attention stays first, as needs you does in the rows.
                    const QString attention = QStringLiteral("attention");
                    for (qsizetype c = 0; c < layout.consoleColumns.size(); ++c) {
                        const qsizetype at = layout.consoleColumns[c].indexOf(attention);
                        if (at >= 0 && (c != 0 || at != 0)) {
                            layout.consoleColumns[c].removeAt(at);
                            drop(QStringLiteral("console.columns"),
                                 attention,
                                 QStringLiteral("attention is always first"));
                        }
                    }
                }
            }
            if (object.contains(QLatin1String("hidden"))) {
                QSet<QString> seen;
                layout.consoleHidden = readNames(QStringLiteral("console.hidden"),
                                                 object.value(QLatin1String("hidden")),
                                                 LayoutBlocks::consoleBlocks(),
                                                 unknownWhy,
                                                 seen,
                                                 drop);
                if (layout.consoleHidden.removeOne(QStringLiteral("attention")))
                    drop(QStringLiteral("console.hidden"),
                         QStringLiteral("attention"),
                         QStringLiteral("attention is always shown"));
            }
        }
    }
    return layout;
}

namespace {

/// docs/66 §2, for one list or the console's columns: the named blocks where the file puts
/// them; a block it leaves out follows the nearest block named before it in its default list
/// (after any others that follow it), or, with none named before it, opens its column (closes
/// the last one, for a default column the file doesn't have).
QList<QStringList> arrange(const QList<QStringList> &named, const QList<QStringList> &defaults)
{
    QSet<QString> all;
    for (const QStringList &column : named)
        for (const QString &name : column)
            all.insert(name);
    QHash<QString, QStringList> followers;
    QList<QStringList> leaders(named.size());
    QStringList tail;
    for (qsizetype c = 0; c < defaults.size(); ++c) {
        QString before;
        for (const QString &block : defaults.at(c)) {
            if (all.contains(block))
                before = block;
            else if (!before.isEmpty())
                followers[before] << block;
            else if (c < named.size())
                leaders[c] << block;
            else
                tail << block;
        }
    }
    QList<QStringList> out;
    for (qsizetype c = 0; c < named.size(); ++c) {
        QStringList column = leaders.at(c);
        for (const QString &name : named.at(c))
            column << name << followers.value(name);
        out << column;
    }
    if (out.isEmpty())
        out << QStringList();
    out.last() << tail;
    return out;
}

/// LY4 a's pin, whatever the lists say: `name` moved to the front and shown.
void pinFirst(QStringList &order, QStringList &hidden, const QString &name)
{
    if (order.removeOne(name))
        order.prepend(name);
    hidden.removeOne(name);
}

} // namespace

LayoutList LayoutReader::resolved(const LayoutList &file,
                                  const QStringList &defaultOrder,
                                  const QStringList &defaultHidden)
{
    QStringList named;
    for (const QString &name : file.order)
        if (defaultOrder.contains(name) && !named.contains(name))
            named << name;

    LayoutList list;
    list.order = arrange({named}, {defaultOrder}).constFirst();
    for (const QString &name : std::as_const(list.order)) {
        const bool hidden =
            file.hidden.contains(name) || (!named.contains(name) && defaultHidden.contains(name));
        if (hidden)
            list.hidden << name;
    }
    return list;
}

Layout LayoutReader::resolved(const Layout &file)
{
    Layout out;
    if (file.drawn()) {
        out = file;
    } else {
        out.name = file.name;
        out.version = kVersion;
        out.reason = file.reason;
        out.drops = file.drops;
    }

    if (out.libraryDisplay.isEmpty())
        out.libraryDisplay = LayoutBlocks::libraryDisplays().constFirst();
    out.rows = resolved(out.rows, LayoutBlocks::rowsGroups());
    out.table = resolved(out.table, LayoutBlocks::columns(), LayoutBlocks::defaultHiddenColumns());
    out.rail = resolved(out.rail, LayoutBlocks::railGroups());
    if (out.railSide.isEmpty())
        out.railSide = LayoutBlocks::railSides().constFirst();
    if (out.detailsPlacement.isEmpty())
        out.detailsPlacement = LayoutBlocks::detailsPlacements().constFirst();
    out.details = resolved(out.details, LayoutBlocks::detailsTabs());
    if (out.statusLine.isEmpty())
        out.statusLine = LayoutBlocks::statusLinePlaces().constFirst();
    if (out.speeds.isEmpty())
        out.speeds = LayoutBlocks::speedsPlaces().constFirst();
    if (out.addWindow.isEmpty())
        out.addWindow = LayoutBlocks::addWindowLayouts().constFirst();

    // The console: the file's columns (up to three), each block left out by its neighbour.
    const QList<QStringList> &defaults = LayoutBlocks::consoleColumns();
    out.consoleColumns =
        out.consoleColumns.isEmpty() ? defaults : arrange(out.consoleColumns, defaults);

    // LY4 a, #288 build call 3: what the guards hold, for a layout made in code too.
    pinFirst(out.rows.order, out.rows.hidden, QStringLiteral("needsYou"));
    pinFirst(out.table.order, out.table.hidden, QStringLiteral("name"));
    out.rail.hidden.removeOne(QStringLiteral("now"));
    if (out.rail.order.removeOne(QStringLiteral("servers")))
        out.rail.order.append(QStringLiteral("servers"));
    for (QStringList &column : out.consoleColumns)
        column.removeOne(QStringLiteral("attention"));
    out.consoleColumns.first().prepend(QStringLiteral("attention"));
    out.consoleHidden.removeOne(QStringLiteral("attention"));

    QStringList hidden;
    for (const QStringList &column : std::as_const(out.consoleColumns))
        for (const QString &block : column)
            if (out.consoleHidden.contains(block))
                hidden << block;
    out.consoleHidden = hidden;
    return out;
}

QJsonObject LayoutReader::toJson(const Layout &given, bool everyKey)
{
    const Layout layout = everyKey ? resolved(given) : given;
    const auto width = [](const std::optional<int> &value) {
        return value ? QJsonValue(*value) : QJsonValue(QJsonValue::Null);
    };
    const auto list = [everyKey](QJsonObject &object, const LayoutList &from) {
        if (everyKey || !from.order.isEmpty())
            object.insert(QStringLiteral("order"), names(from.order));
        if (everyKey || !from.hidden.isEmpty())
            object.insert(QStringLiteral("hidden"), names(from.hidden));
    };
    const auto put = [&](QJsonObject &root, const QString &key, const QJsonObject &object) {
        if (everyKey || !object.isEmpty())
            root.insert(key, object);
    };

    QJsonObject root;
    if (!layout.description.isEmpty())
        root.insert(QStringLiteral("description"), layout.description);
    if (!layout.clonedFrom.layout.isEmpty())
        root.insert(QStringLiteral("cloned_from"),
                    QJsonObject{{QStringLiteral("layout"), layout.clonedFrom.layout},
                                {QStringLiteral("version"), layout.clonedFrom.version}});

    QJsonObject library;
    if (!layout.libraryDisplay.isEmpty())
        library.insert(QStringLiteral("display"), layout.libraryDisplay);
    put(root, QStringLiteral("library"), library);

    QJsonObject rows;
    list(rows, layout.rows);
    put(root, QStringLiteral("rows"), rows);

    QJsonObject table;
    list(table, layout.table);
    if (everyKey || !layout.tableWidths.isEmpty()) {
        QJsonObject widths;
        for (auto it = layout.tableWidths.constBegin(); it != layout.tableWidths.constEnd(); ++it)
            widths.insert(it.key(), it.value());
        table.insert(QStringLiteral("widths"), widths);
    }
    put(root, QStringLiteral("table"), table);

    QJsonObject rail;
    list(rail, layout.rail);
    if (everyKey || layout.railWidth)
        rail.insert(QStringLiteral("width"), width(layout.railWidth));
    if (!layout.railSide.isEmpty())
        rail.insert(QStringLiteral("side"), layout.railSide);
    put(root, QStringLiteral("rail"), rail);

    QJsonObject details;
    if (!layout.detailsPlacement.isEmpty())
        details.insert(QStringLiteral("placement"), layout.detailsPlacement);
    list(details, layout.details);
    if (everyKey || layout.detailsWidth)
        details.insert(QStringLiteral("width"), width(layout.detailsWidth));
    if (everyKey || layout.detailsHeight)
        details.insert(QStringLiteral("height"), width(layout.detailsHeight));
    put(root, QStringLiteral("details"), details);

    QJsonObject console;
    if (!layout.consoleColumns.isEmpty()) {
        QJsonArray columns;
        for (const QStringList &column : layout.consoleColumns)
            columns.append(names(column));
        console.insert(QStringLiteral("columns"), columns);
    }
    if (everyKey || !layout.consoleHidden.isEmpty())
        console.insert(QStringLiteral("hidden"), names(layout.consoleHidden));
    put(root, QStringLiteral("console"), console);

    if (!layout.statusLine.isEmpty())
        root.insert(QStringLiteral("statusLine"), layout.statusLine);
    if (!layout.speeds.isEmpty())
        root.insert(QStringLiteral("speeds"), layout.speeds);
    if (!layout.addWindow.isEmpty())
        root.insert(QStringLiteral("addWindow"), layout.addWindow);
    return root;
}

namespace {

QJsonObject described(QJsonObject schema, const QString &description)
{
    schema.insert(QStringLiteral("description"), description);
    return schema;
}

QJsonObject oneOfSchema(const QStringList &offered, const QString &description)
{
    return {{QStringLiteral("type"), QStringLiteral("string")},
            {QStringLiteral("enum"), QJsonArray::fromStringList(offered)},
            {QStringLiteral("default"), offered.constFirst()},
            {QStringLiteral("description"), description}};
}

/// A list of block names: known, each once.
QJsonObject namesSchema(const QStringList &known, const QStringList &byDefault)
{
    return {{QStringLiteral("type"), QStringLiteral("array")},
            {QStringLiteral("items"),
             QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                         {QStringLiteral("enum"), QJsonArray::fromStringList(known)}}},
            {QStringLiteral("uniqueItems"), true},
            {QStringLiteral("default"), QJsonArray::fromStringList(byDefault)}};
}

QJsonObject widthSchema(const QString &description)
{
    return {{QStringLiteral("type"), QJsonArray{QStringLiteral("integer"), QStringLiteral("null")}},
            {QStringLiteral("minimum"), LayoutBlocks::kMinimumWidth},
            {QStringLiteral("maximum"), LayoutBlocks::kMaximumWidth},
            {QStringLiteral("default"), QJsonValue(QJsonValue::Null)},
            {QStringLiteral("description"), description}};
}

QJsonObject blockSchema(const QString &description, const QJsonObject &properties)
{
    return {{QStringLiteral("type"), QStringLiteral("object")},
            {QStringLiteral("description"), description},
            {QStringLiteral("properties"), properties},
            {QStringLiteral("additionalProperties"), false}};
}

const QString kOrder =
    QStringLiteral("The blocks in the order drawn. A block left out keeps its default place.");
const QString kHidden = QStringLiteral(
    "The blocks not drawn. Hiding a block hides it from this view only: its keys and words "
    "still work.");

} // namespace

QJsonObject LayoutReader::schema()
{
    const Layout omarchy = LayoutReader::omarchy();

    QJsonArray consoleDefault;
    for (const QStringList &column : omarchy.consoleColumns)
        consoleDefault.append(QJsonArray::fromStringList(column));

    QJsonObject tableWidths{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("description"),
         QStringLiteral("Column widths in base-12 units, only the ones changed; a base size "
                        "change scales them.")},
        {QStringLiteral("propertyNames"),
         QJsonObject{
             {QStringLiteral("enum"), QJsonArray::fromStringList(LayoutBlocks::columns())}}},
        {QStringLiteral("additionalProperties"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                     {QStringLiteral("minimum"), LayoutBlocks::kMinimumWidth},
                     {QStringLiteral("maximum"), LayoutBlocks::kMaximumWidth}}},
        {QStringLiteral("default"), QJsonObject{}}};

    const QJsonObject properties{
        {QStringLiteral("$schema"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                     {QStringLiteral("description"),
                      QStringLiteral("This schema's path, for an editor. omaseed ignores it.")}}},
        {QStringLiteral("version"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                     {QStringLiteral("minimum"), 1},
                     {QStringLiteral("maximum"), kVersion},
                     {QStringLiteral("description"),
                      QStringLiteral("The key set's version. Without one, or newer than this "
                                     "omaseed, the whole layout is drawn as omarchy's.")}}},
        {QStringLiteral("description"),
         QJsonObject{
             {QStringLiteral("type"), QStringLiteral("string")},
             {QStringLiteral("minLength"), 1},
             {QStringLiteral("maxLength"), 120},
             {QStringLiteral("pattern"), QStringLiteral("^[^\\u0000-\\u001f\\u007f-\\u009f]*$")},
             {QStringLiteral("description"),
              QStringLiteral("The caption under the Layout row in Settings.")}}},
        {QStringLiteral("cloned_from"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("description"),
                      QStringLiteral("The layout this one was cloned from.")},
                     {QStringLiteral("properties"),
                      QJsonObject{{QStringLiteral("layout"),
                                   QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                               {QStringLiteral("minLength"), 1}}},
                                  {QStringLiteral("version"),
                                   QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")},
                                               {QStringLiteral("minimum"), 1}}}}},
                     {QStringLiteral("required"),
                      QJsonArray{QStringLiteral("layout"), QStringLiteral("version")}},
                     {QStringLiteral("additionalProperties"), false}}},
        {QStringLiteral("library"),
         blockSchema(QStringLiteral("The library."),
                     {{QStringLiteral("display"),
                       oneOfSchema(LayoutBlocks::libraryDisplays(),
                                   QStringLiteral("What every scope without a display of its "
                                                  "own shows."))}})},
        {QStringLiteral("rows"),
         blockSchema(
             QStringLiteral("The rows display's groups. Needs you is always shown "
                            "and first."),
             {{QStringLiteral("order"),
               described(namesSchema(LayoutBlocks::rowsGroups(), omarchy.rows.order), kOrder)},
              {QStringLiteral("hidden"),
               described(namesSchema(LayoutBlocks::rowsGroups(), omarchy.rows.hidden), kHidden)}})},
        {QStringLiteral("table"),
         blockSchema(
             QStringLiteral("The table's columns, one arrangement for every server. "
                            "Name is always shown and first."),
             {{QStringLiteral("order"),
               described(namesSchema(LayoutBlocks::columns(), omarchy.table.order), kOrder)},
              {QStringLiteral("hidden"),
               described(namesSchema(LayoutBlocks::columns(), omarchy.table.hidden),
                         kHidden + QStringLiteral(" A column named in order and not "
                                                  "here is shown."))},
              {QStringLiteral("widths"), tableWidths}})},
        {QStringLiteral("rail"),
         blockSchema(
             QStringLiteral("The rail's groups. Now is always shown; servers sit above "
                            "the foot, last."),
             {{QStringLiteral("order"),
               described(namesSchema(LayoutBlocks::railGroups(), omarchy.rail.order), kOrder)},
              {QStringLiteral("hidden"),
               described(namesSchema(LayoutBlocks::railGroups(), omarchy.rail.hidden), kHidden)},
              {QStringLiteral("width"),
               widthSchema(QStringLiteral("The rail's width in base-12 units; null is "
                                          "the skin's."))},
              {QStringLiteral("side"),
               oneOfSchema(LayoutBlocks::railSides(),
                           QStringLiteral("Which side of the window the rail sits on."))}})},
        {QStringLiteral("details"),
         blockSchema(
             QStringLiteral("The details panel. One tab always shows; web seeds only "
                            "while a torrent has any. The digit keys follow the tabs "
                            "shown."),
             {{QStringLiteral("placement"),
               oneOfSchema(LayoutBlocks::detailsPlacements(),
                           QStringLiteral("Where the details sit; auto picks by the "
                                          "window's shape."))},
              {QStringLiteral("order"),
               described(namesSchema(LayoutBlocks::detailsTabs(), omarchy.details.order), kOrder)},
              {QStringLiteral("hidden"),
               described(namesSchema(LayoutBlocks::detailsTabs(), omarchy.details.hidden),
                         kHidden)},
              {QStringLiteral("width"),
               widthSchema(QStringLiteral("The panel's width on the right, base-12 "
                                          "units; null is the default."))},
              {QStringLiteral("height"),
               widthSchema(QStringLiteral("The panel's height at the bottom, base-12 "
                                          "units; null is the default."))}})},
        {QStringLiteral("console"),
         blockSchema(
             QStringLiteral("The seed console's blocks. Attention is always shown and first."),
             {{QStringLiteral("columns"),
               QJsonObject{
                   {QStringLiteral("type"), QStringLiteral("array")},
                   {QStringLiteral("maxItems"), LayoutBlocks::kConsoleColumns},
                   {QStringLiteral("items"),
                    QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                {QStringLiteral("items"),
                                 namesSchema(LayoutBlocks::consoleBlocks(), {})
                                     .value(QStringLiteral("items"))}}},
                   {QStringLiteral("default"), consoleDefault},
                   {QStringLiteral("description"),
                    QStringLiteral("Up to three columns of blocks, drawn side by side when the "
                                   "window is wide. A block left out keeps its default column "
                                   "and place.")}}},
              {QStringLiteral("hidden"),
               described(namesSchema(LayoutBlocks::consoleBlocks(), omarchy.consoleHidden),
                         kHidden)}})},
        {QStringLiteral("statusLine"),
         oneOfSchema(LayoutBlocks::statusLinePlaces(),
                     QStringLiteral("Where the status line goes: at the window's foot or under "
                                    "the title bar."))},
        {QStringLiteral("speeds"),
         oneOfSchema(LayoutBlocks::speedsPlaces(),
                     QStringLiteral("Where the speeds go: the title bar or the status line."))},
        {QStringLiteral("addWindow"),
         oneOfSchema(LayoutBlocks::addWindowLayouts(),
                     QStringLiteral("The add window in two columns or one."))}};

    return {
        {QStringLiteral("$schema"), QStringLiteral("https://json-schema.org/draft/2020-12/schema")},
        {QStringLiteral("title"), QStringLiteral("An omaseed layout (layout.json)")},
        {QStringLiteral("description"),
         QStringLiteral("How omaseed's window is arranged; how it looks is the skin's. Every key "
                        "is optional and a missing one is omarchy's. A key outside this schema "
                        "is left at omarchy's and named by omaseed check.")},
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("required"), QJsonArray{QStringLiteral("version")}},
        {QStringLiteral("properties"), properties},
        {QStringLiteral("additionalProperties"), false}};
}

} // namespace omaseed::core
