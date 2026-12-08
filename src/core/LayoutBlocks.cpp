#include "core/LayoutBlocks.hpp"

namespace omaseed::core {

const QStringList &LayoutBlocks::railGroups()
{
    static const QStringList names{QStringLiteral("now"),
                                   QStringLiteral("categories"),
                                   QStringLiteral("folders"),
                                   QStringLiteral("tags"),
                                   QStringLiteral("trackers"),
                                   QStringLiteral("servers")};
    return names;
}

const QStringList &LayoutBlocks::rowsGroups()
{
    static const QStringList names{QStringLiteral("needsYou"),
                                   QStringLiteral("arriving"),
                                   QStringLiteral("landed"),
                                   QStringLiteral("givingBack"),
                                   QStringLiteral("resting")};
    return names;
}

const QStringList &LayoutBlocks::columns()
{
    static const QStringList names{QStringLiteral("name"),         QStringLiteral("size"),
                                   QStringLiteral("progress"),     QStringLiteral("status"),
                                   QStringLiteral("seedsPeers"),   QStringLiteral("swarm"),
                                   QStringLiteral("dlspeed"),      QStringLiteral("upspeed"),
                                   QStringLiteral("eta"),          QStringLiteral("addedOn"),
                                   QStringLiteral("completionOn"), QStringLiteral("lastActivity"),
                                   QStringLiteral("ratio"),        QStringLiteral("category"),
                                   QStringLiteral("tags"),         QStringLiteral("tracker"),
                                   QStringLiteral("seeds"),        QStringLiteral("peers"),
                                   QStringLiteral("totalSize"),    QStringLiteral("downloaded"),
                                   QStringLiteral("uploaded"),     QStringLiteral("remaining"),
                                   QStringLiteral("availability"), QStringLiteral("dlLimit"),
                                   QStringLiteral("upLimit"),      QStringLiteral("queue"),
                                   QStringLiteral("timeActive"),   QStringLiteral("seedingTime"),
                                   QStringLiteral("savePath"),     QStringLiteral("hash")};
    return names;
}

const QStringList &LayoutBlocks::defaultColumns()
{
    static const QStringList names{QStringLiteral("name"),
                                   QStringLiteral("size"),
                                   QStringLiteral("progress"),
                                   QStringLiteral("status"),
                                   QStringLiteral("seedsPeers"),
                                   QStringLiteral("swarm"),
                                   QStringLiteral("dlspeed"),
                                   QStringLiteral("upspeed"),
                                   QStringLiteral("eta"),
                                   QStringLiteral("ratio")};
    return names;
}

const QStringList &LayoutBlocks::defaultHiddenColumns()
{
    static const QStringList names = [] {
        QStringList hidden;
        for (const QString &key : columns())
            if (!defaultColumns().contains(key))
                hidden << key;
        return hidden;
    }();
    return names;
}

const QStringList &LayoutBlocks::detailsTabs()
{
    static const QStringList names{QStringLiteral("story"),
                                   QStringLiteral("files"),
                                   QStringLiteral("swarm"),
                                   QStringLiteral("trackers"),
                                   QStringLiteral("facts"),
                                   QStringLiteral("webSeeds")};
    return names;
}

const QStringList &LayoutBlocks::permanentTabs()
{
    static const QStringList names = detailsTabs().mid(0, detailsTabs().size() - 1);
    return names;
}

const QList<QStringList> &LayoutBlocks::consoleColumns()
{
    static const QList<QStringList> columns{
        {QStringLiteral("attention"),
         QStringLiteral("totals"),
         QStringLiteral("tide"),
         QStringLiteral("year")},
        {QStringLiteral("keepingAlive"),
         QStringLiteral("ratioLadder"),
         QStringLiteral("trackers"),
         QStringLiteral("earning")},
        {QStringLiteral("holding"), QStringLiteral("onAir"), QStringLiteral("lately")}};
    return columns;
}

const QStringList &LayoutBlocks::consoleBlocks()
{
    static const QStringList names = [] {
        QStringList all;
        for (const QStringList &column : consoleColumns())
            all << column;
        return all;
    }();
    return names;
}

const QStringList &LayoutBlocks::libraryDisplays()
{
    static const QStringList names{
        QStringLiteral("rows"), QStringLiteral("table"), QStringLiteral("space")};
    return names;
}

const QStringList &LayoutBlocks::detailsPlacements()
{
    static const QStringList names{
        QStringLiteral("auto"), QStringLiteral("right"), QStringLiteral("bottom")};
    return names;
}

const QStringList &LayoutBlocks::speedsPlaces()
{
    static const QStringList names{QStringLiteral("title"), QStringLiteral("status")};
    return names;
}

const QStringList &LayoutBlocks::railSides()
{
    static const QStringList names{QStringLiteral("left"), QStringLiteral("right")};
    return names;
}

const QStringList &LayoutBlocks::statusLinePlaces()
{
    static const QStringList names{QStringLiteral("bottom"), QStringLiteral("top")};
    return names;
}

const QStringList &LayoutBlocks::addWindowLayouts()
{
    static const QStringList names{QStringLiteral("two"), QStringLiteral("one")};
    return names;
}

} // namespace omaseed::core
