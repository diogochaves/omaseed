#include "ui/app/LayoutInForce.hpp"

#include "core/LayoutReader.hpp"

#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>

namespace omaseed::app {

using core::Layout;
using core::LayoutReader;
using core::LayoutWrite;

namespace {

/// `object` with the dotted `parts` set to `value` (undefined takes it out), its parent
/// objects made as needed; false for a path through a value that isn't an object.
bool setPath(QJsonObject &object, QStringList parts, const QJsonValue &value)
{
    const QString head = parts.takeFirst();
    if (parts.isEmpty()) {
        if (value.isUndefined())
            object.remove(head);
        else
            object.insert(head, value);
        return true;
    }
    const QJsonValue inner = object.value(head);
    if (!inner.isUndefined() && !inner.isObject())
        return false;
    QJsonObject child = inner.toObject();
    if (!setPath(child, parts, value))
        return false;
    object.insert(head, child);
    return true;
}

} // namespace

LayoutInForce::LayoutInForce(QObject *parent)
    : QObject(parent)
    , m_layout(LayoutReader::omarchy())
{}

QVariantList LayoutInForce::drops() const
{
    QVariantList drops;
    for (const core::LayoutDrop &drop : m_layout.drops)
        drops << QVariantMap{{QStringLiteral("key"), drop.key},
                             {QStringLiteral("value"), drop.value.toVariant()},
                             {QStringLiteral("why"), drop.why}};
    return drops;
}

QVariantMap LayoutInForce::tableWidths() const
{
    QVariantMap widths;
    for (auto it = m_layout.tableWidths.constBegin(); it != m_layout.tableWidths.constEnd(); ++it)
        widths.insert(it.key(), it.value());
    return widths;
}

QVariantList LayoutInForce::consoleColumns() const
{
    QVariantList columns;
    for (const QStringList &column : m_layout.consoleColumns)
        columns << QVariant(column);
    return columns;
}

bool LayoutInForce::edit(const QString &key, const QJSValue &value)
{
    // QML's undefined takes the key out; null and the rest are JSON as they are.
    const QJsonValue json = value.isUndefined() ? QJsonValue(QJsonValue::Undefined)
                            : value.isNull()    ? QJsonValue(QJsonValue::Null)
                                                : QJsonValue::fromVariant(value.toVariant());
    return set(key, json).ok();
}

LayoutWrite LayoutInForce::set(const QString &key, const QJsonValue &value)
{
    LayoutWrite write;
    if (m_editor)
        write = m_editor(key, value);
    else if (const auto layout = edited(m_layout, key, value, &write))
        draw(*layout, m_requested, m_writable, m_pinned);
    setProblem(write.ok() ? QString() : write.why);
    return write;
}

std::optional<Layout> LayoutInForce::edited(const Layout &layout,
                                            const QString &key,
                                            const QJsonValue &value,
                                            LayoutWrite *write)
{
    const auto refuse = [write](LayoutWrite::Status status, const QString &why) {
        if (write)
            *write = LayoutWrite{status, why, QString()};
        return std::nullopt;
    };
    const QStringList parts = key.split(QLatin1Char('.'));
    if (key.isEmpty() || parts.contains(QString()) || parts.first() == QLatin1String("version") ||
        parts.first() == QLatin1String("$schema"))
        return refuse(LayoutWrite::Status::BadValue,
                      QStringLiteral("%1 is not a key omaseed sets").arg(key));

    // The layout as layout.json would say it, every key out, then the one key changed and the
    // whole read back: what the reader would drop is refused with its why (C49 LY9 a), as
    // LayoutFile::edit refuses it in a file.
    QJsonObject keys = LayoutReader::toJson(layout, true);
    const Layout before = LayoutReader::parse(core::LayoutFile::text(keys));
    if (!setPath(keys, parts, value))
        return refuse(LayoutWrite::Status::BadValue,
                      QStringLiteral("%1 is not an object").arg(parts.first()));
    Layout after = LayoutReader::parse(core::LayoutFile::text(keys));
    if (!after.drawn())
        return refuse(LayoutWrite::Status::NotWritten,
                      QStringLiteral("the edit wouldn't read back"));
    for (const core::LayoutDrop &drop : after.drops) {
        if (before.drops.contains(drop))
            continue;
        if (drop.key == key || drop.key.startsWith(key + QLatin1Char('.')) ||
            key.startsWith(drop.key + QLatin1Char('.')))
            return refuse(LayoutWrite::Status::BadValue,
                          QStringLiteral("%1: %2").arg(drop.key, drop.why));
    }
    after.name = layout.name;
    after.drops = layout.drops;
    if (write)
        *write = LayoutWrite{LayoutWrite::Status::Written, QString(), QString()};
    return LayoutReader::resolved(after);
}

void LayoutInForce::draw(const Layout &layout, const QString &requested, bool writable, bool pinned)
{
    if (m_layout == layout && m_requested == requested && m_writable == writable &&
        m_pinned == pinned)
        return;
    m_layout = layout;
    m_requested = requested;
    m_writable = writable;
    m_pinned = pinned;
    // A line per redraw, as the skin's (C37 U1): what a walk and a person reading the log see
    // of an agent's save, a `layout use` and a file that stopped reading (C49 LY4 a).
    QString line = QStringLiteral("layout: %1%2")
                       .arg(requested, pinned ? QStringLiteral(" (pinned)") : QString());
    if (!layout.drawn())
        line += QStringLiteral(" · not drawn: %1").arg(layout.reason);
    else if (!layout.drops.isEmpty())
        line += QStringLiteral(" · dropped %1").arg(layout.drops.size());
    qInfo().noquote() << line;
    Q_EMIT changed();
}

void LayoutInForce::setSavedAs(const QString &name)
{
    if (m_savedAs == name)
        return;
    m_savedAs = name;
    Q_EMIT savedAsChanged();
}

void LayoutInForce::setProblem(const QString &problem)
{
    if (m_problem == problem)
        return;
    m_problem = problem;
    Q_EMIT problemChanged();
}

} // namespace omaseed::app
