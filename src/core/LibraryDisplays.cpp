#include "core/LibraryDisplays.hpp"

#include "core/TorrentFilterModel.hpp"

namespace omaseed::core {

QStringList LibraryDisplays::names()
{
    return {QStringLiteral("rows"), QStringLiteral("table"), QStringLiteral("space")};
}

bool LibraryDisplays::isName(const QString &name)
{
    return names().contains(name);
}

QString LibraryDisplays::canonical(const QString &name)
{
    if (name == QLatin1String("overview") || name == QLatin1String("shelves"))
        return QStringLiteral("space");
    return name;
}

QString LibraryDisplays::libraryKey()
{
    return QStringLiteral("library");
}

QString LibraryDisplays::scopeKey(int question,
                                  const QVariant &category,
                                  const QVariant &tag,
                                  const QVariant &tracker,
                                  const QString &folder)
{
    if (!folder.isEmpty())
        return QStringLiteral("folder:") + folder;
    if (category.isValid())
        return QStringLiteral("category:") + category.toString();
    if (tag.isValid())
        return QStringLiteral("tag:") + tag.toString();
    if (tracker.isValid())
        return QStringLiteral("tracker:") + tracker.toString();
    const QString asked = TorrentFilterModel::questionKey(question);
    if (!asked.isEmpty())
        return QStringLiteral("question:") + asked;
    return libraryKey();
}

bool LibraryDisplays::isExistingInstall(const QJsonObject &state, bool fileExists)
{
    if (!fileExists)
        return false;
    for (auto it = state.constBegin(); it != state.constEnd(); ++it) {
        if (it.key() != QLatin1String("version"))
            return true;
    }
    return false;
}

QString LibraryDisplays::initialLibrary(bool existingInstall)
{
    return existingInstall ? QStringLiteral("table") : QStringLiteral("rows");
}

LibraryDisplays::LibraryDisplays(const QString &library)
    : m_library(isName(library) ? library : QStringLiteral("rows"))
{}

QString LibraryDisplays::displayFor(const QString &scopeKey) const
{
    if (scopeKey == libraryKey())
        return m_library;
    return m_scopes.value(scopeKey, m_library);
}

bool LibraryDisplays::set(const QString &scopeKey, const QString &name)
{
    const QString display = canonical(name);
    if (!isName(display) || scopeKey.isEmpty())
        return false;
    if (scopeKey == libraryKey()) {
        if (m_library == display)
            return false;
        m_library = display;
        return true;
    }
    if (m_scopes.value(scopeKey) == display)
        return false;
    m_scopes.insert(scopeKey, display);
    return true;
}

QJsonObject LibraryDisplays::toJson() const
{
    QJsonObject scopes;
    for (auto it = m_scopes.constBegin(); it != m_scopes.constEnd(); ++it)
        scopes.insert(it.key(), it.value());
    return {{QStringLiteral("library"), m_library},
            {QStringLiteral("scopes"), scopes},
            {QStringLiteral("spaceBy"), m_spaceBy},
            {QStringLiteral("spacePaint"), m_spacePaint}};
}

QStringList LibraryDisplays::spacePaintNames()
{
    return {QStringLiteral("state"), QStringLiteral("health")};
}

bool LibraryDisplays::setSpacePaint(const QString &paint)
{
    if (paint == m_spacePaint || !spacePaintNames().contains(paint))
        return false;
    m_spacePaint = paint;
    return true;
}

QStringList LibraryDisplays::spaceByNames()
{
    return {QStringLiteral("folder"), QStringLiteral("drive"), QStringLiteral("tracker")};
}

bool LibraryDisplays::setSpaceBy(const QString &by)
{
    if (by == m_spaceBy || !spaceByNames().contains(by))
        return false;
    m_spaceBy = by;
    return true;
}

LibraryDisplays LibraryDisplays::fromJson(const QJsonObject &json, const QString &fallback)
{
    const QString library = canonical(json.value(QStringLiteral("library")).toString());
    LibraryDisplays displays(isName(library) ? library : fallback);
    const QJsonObject scopes = json.value(QStringLiteral("scopes")).toObject();
    for (auto it = scopes.constBegin(); it != scopes.constEnd(); ++it) {
        const QString display = canonical(it.value().toString());
        if (isName(display) && it.key() != libraryKey() && !it.key().isEmpty())
            displays.m_scopes.insert(it.key(), display);
    }
    displays.setSpaceBy(json.value(QStringLiteral("spaceBy")).toString());
    displays.setSpacePaint(json.value(QStringLiteral("spacePaint")).toString());
    return displays;
}

} // namespace omaseed::core
