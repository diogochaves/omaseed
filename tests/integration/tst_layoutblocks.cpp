// LayoutBlocks' lists against the QML that draws them (DECISIONS C49 LY4 a, docs/66 §1), as
// tst_skintokens reads the QML for the skin's tokens: a column, a tab or a group added to a view
// and not to the lists (or the other way round) fails here, so a layout can always name it.

#include "core/LayoutBlocks.hpp"

#include <QFile>
#include <QRegularExpression>
#include <QTest>

using omaseed::core::LayoutBlocks;

namespace {

QString qml(const QString &relative)
{
    QFile file(QStringLiteral(OMASEED_SOURCE_QML_DIR "/") + relative);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

/// The text from `start` to the first line that is exactly `end`.
QString between(const QString &text, const QString &start, const QString &end)
{
    const qsizetype from = text.indexOf(start);
    if (from < 0)
        return {};
    const qsizetype to = text.indexOf(end, from);
    return text.mid(from, to < 0 ? -1 : to - from);
}

/// Every "word" in `text`, in order.
QStringList quoted(const QString &text)
{
    static const QRegularExpression word(QStringLiteral("\"(\\w+)\""));
    QStringList out;
    for (auto it = word.globalMatch(text); it.hasNext();)
        out << it.next().captured(1);
    return out;
}

} // namespace

class TestLayoutBlocks : public QObject
{
    Q_OBJECT

private slots:
    void tableColumns()
    {
        // TorrentTable.qml's `columns`: each entry's key, and whether it says `default: false`.
        const QString columns = between(qml(QStringLiteral("Views/TorrentTable.qml")),
                                        QStringLiteral("property var columns: ["),
                                        QStringLiteral("\n    ]\n"));
        QVERIFY(!columns.isEmpty());
        QStringList keys;
        QStringList shown;
        static const QRegularExpression entry(QStringLiteral("\n        \\{"));
        static const QRegularExpression key(QStringLiteral("\"key\": \"(\\w+)\""));
        static const QRegularExpression off(QStringLiteral("\"default\": false"));
        const QStringList entries = columns.split(entry).mid(1);
        for (const QString &text : entries) {
            const auto match = key.match(text);
            QVERIFY2(match.hasMatch(), qPrintable(text.left(80)));
            keys << match.captured(1);
            if (!off.match(text).hasMatch())
                shown << match.captured(1);
        }
        QCOMPARE(keys, LayoutBlocks::columns());
        QCOMPARE(shown, LayoutBlocks::defaultColumns());
    }

    void detailsTabs()
    {
        // Details.qml's `readonly property int tabStory: 0`…, in their numbers' order.
        static const QRegularExpression tab(
            QStringLiteral("readonly property int tab([A-Z]\\w*): (\\d+)"));
        QMap<int, QString> byIndex;
        const QString text = qml(QStringLiteral("Views/Details.qml"));
        for (auto it = tab.globalMatch(text); it.hasNext();) {
            const auto match = it.next();
            QString name = match.captured(1);
            name[0] = name.at(0).toLower();
            byIndex.insert(match.captured(2).toInt(), name);
        }
        QCOMPARE(QStringList(byIndex.values()), LayoutBlocks::detailsTabs());
        // shownTabs' own list of names, the one the layout's order and hidden are read against.
        const QString shown = between(text,
                                      QStringLiteral("readonly property var shownTabs: {"),
                                      QStringLiteral("];"));
        QVERIFY(!shown.isEmpty());
        QCOMPARE(quoted(shown.mid(shown.indexOf(QLatin1Char('[')))), LayoutBlocks::detailsTabs());
        // The last is the one shown only while a torrent has any.
        QCOMPARE(LayoutBlocks::permanentTabs().size(), LayoutBlocks::detailsTabs().size() - 1);
        QVERIFY(!LayoutBlocks::permanentTabs().contains(QStringLiteral("webSeeds")));
    }

    void rowsGroups()
    {
        // LibraryRows.qml's label ids, in the questions' order.
        const QString labels = between(qml(QStringLiteral("Views/LibraryRows.qml")),
                                       QStringLiteral("labelId: ({"),
                                       QStringLiteral("})"));
        QVERIFY(!labels.isEmpty());
        static const QRegularExpression id(
            QStringLiteral("\\[TorrentFilterModel\\.\\w+\\]: \"(\\w+)\""));
        QStringList ids;
        for (auto it = id.globalMatch(labels); it.hasNext();)
            ids << it.next().captured(1);
        QCOMPARE(ids, LayoutBlocks::rowsGroups());
    }

    void railGroups()
    {
        // Rail.qml's groupOrder default names every group in the built-in order
        // (DECISIONS C49 LY5 a), the one drawnGroups falls back on.
        const QString rail = qml(QStringLiteral("Views/Rail.qml"));
        const QString text = between(
            rail, QStringLiteral("property list<string> groupOrder: ["), QStringLiteral("]"));
        QVERIFY(!text.isEmpty());
        QCOMPARE(quoted(text), LayoutBlocks::railGroups());
        QCOMPARE(LayoutBlocks::railGroups().constFirst(), QStringLiteral("now"));
        QCOMPARE(LayoutBlocks::railGroups().constLast(), QStringLiteral("servers"));
    }

    void consoleBlocks()
    {
        // Every block once, three columns, attention first.
        const QStringList &all = LayoutBlocks::consoleBlocks();
        QCOMPARE(all.size(), 11);
        QCOMPARE(QSet<QString>(all.cbegin(), all.cend()).size(), all.size());
        QCOMPARE(LayoutBlocks::consoleColumns().size(), LayoutBlocks::kConsoleColumns);
        QCOMPARE(all.constFirst(), QStringLiteral("attention"));
        // Console.qml's blockComponents: a component for every block, in the built-in order.
        const QString console = qml(QStringLiteral("Views/Console.qml"));
        const QString components = between(
            console, QStringLiteral("readonly property var blockComponents: ({"), QStringLiteral("})"));
        QVERIFY(!components.isEmpty());
        static const QRegularExpression name(QStringLiteral("\"(\\w+)\": \\w+Block"));
        QStringList named;
        for (auto it = name.globalMatch(components); it.hasNext();)
            named << it.next().captured(1);
        QCOMPARE(named, all);
        // The half blocks are blocks too.
        const QString halves = between(
            console, QStringLiteral("readonly property var halfWeights: ({"), QStringLiteral("})"));
        QVERIFY(!halves.isEmpty());
        for (const QString &half : quoted(halves))
            QVERIFY2(all.contains(half), qPrintable(half));
    }
};

QTEST_GUILESS_MAIN(TestLayoutBlocks)
#include "tst_layoutblocks.moc"
