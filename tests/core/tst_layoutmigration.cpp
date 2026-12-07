// LayoutMigration (DECISIONS C49 LY12 a): an install's arrangement before layouts, read from
// state.json as a layout's keys, only those that differ from omarchy's.

#include "core/LayoutBlocks.hpp"
#include "core/LayoutFile.hpp"
#include "core/LayoutMigration.hpp"
#include "core/LayoutReader.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

using omaseed::core::Layout;
using omaseed::core::LayoutBlocks;
using omaseed::core::LayoutFile;
using omaseed::core::LayoutMigration;
using omaseed::core::LayoutMigrationResult;
using omaseed::core::LayoutReader;

namespace {

QJsonObject object(const QByteArray &json)
{
    return QJsonDocument::fromJson(json).object();
}

/// A state.json of an install that chose rows for its library, plus `json`'s sections.
QJsonObject withRows(const QByteArray &json)
{
    QJsonObject state = object(json);
    state.insert(QStringLiteral("displays"),
                 QJsonObject{{QStringLiteral("library"), QStringLiteral("rows")}});
    return state;
}

LayoutMigrationResult migrate(const QJsonObject &state,
                              const QString &server = QStringLiteral("s1"))
{
    return LayoutMigration::fromState(state, server);
}

} // namespace

class TestLayoutMigration : public QObject
{
    Q_OBJECT

private slots:
    void allDefaultWritesNothing();
    void threeRowsDiffer();
    void serversSwitchOffIsHidden();
    void railWidth();
    void libraryTableFromExistingInstall();
    void defaultServersTableOnly();
    void legacy340And220AreDefault();
    void demoKeyIgnored();
    void theFileReadsBackAsTheState();
};

/// Every saved value at its default (as an install that never moved anything saves them).
void TestLayoutMigration::allDefaultWritesNothing()
{
    QVERIFY(!migrate({}).differs);
    QVERIFY(!migrate(object(R"({"version": 1})")).differs);
    const LayoutMigrationResult result = migrate(withRows(R"({
        "general": {"showServersGroup": true, "serversFolded": true},
        "appearance": {"addWindow": "two", "detailsPlacement": "auto", "speedsPlace": "title",
                       "railWidth": 0, "speedsAlignment": "right", "skin": "console"},
        "tables": {"s1": {"columns": [], "detailsWidth": 0, "detailsHeight": 260,
                          "sortRole": "name", "railFolded": ["tags"]}}
    })"));
    QVERIFY(!result.differs);
    QVERIFY(result.keys.isEmpty());

    // The default columns saved in their default order, as MainView saves them.
    QJsonObject state = withRows("{}");
    state.insert(
        QStringLiteral("tables"),
        QJsonObject{{QStringLiteral("s1"),
                     QJsonObject{{QStringLiteral("columns"),
                                  QJsonArray::fromStringList(LayoutBlocks::defaultColumns())},
                                 {QStringLiteral("columnOrder"),
                                  QJsonArray::fromStringList(LayoutBlocks::columns())}}}});
    QVERIFY(!migrate(state).differs);
}

void TestLayoutMigration::threeRowsDiffer()
{
    const LayoutMigrationResult result = migrate(withRows(R"({"appearance":
        {"addWindow": "one", "detailsPlacement": "bottom", "speedsPlace": "status"}})"));
    QVERIFY(result.differs);
    QCOMPARE(result.keys, object(R"({"addWindow": "one", "details": {"placement": "bottom"},
                        "speeds": "status"})"));
    // A value no longer offered is the default, as the App reads it today.
    QVERIFY(!migrate(withRows(R"({"appearance": {"speedsPlace": "left"}})")).differs);
}

void TestLayoutMigration::serversSwitchOffIsHidden()
{
    const LayoutMigrationResult result =
        migrate(withRows(R"({"general": {"showServersGroup": false}})"));
    QCOMPARE(result.keys, object(R"({"rail": {"hidden": ["servers"]}})"));
}

void TestLayoutMigration::railWidth()
{
    QCOMPARE(migrate(withRows(R"({"appearance": {"railWidth": 240}})")).keys,
             object(R"({"rail": {"width": 240}})"));
    // Held to a layout's bounds (docs/66 §7).
    QCOMPARE(migrate(withRows(R"({"appearance": {"railWidth": 20}})")).keys,
             object(R"({"rail": {"width": 32}})"));
}

/// C24 H4: an install that never chose kept the table; one that chose keeps its choice.
void TestLayoutMigration::libraryTableFromExistingInstall()
{
    QCOMPARE(migrate(object(R"({"general": {"pathMapEnabled": true}})")).keys,
             object(R"({"library": {"display": "table"}})"));
    QCOMPARE(migrate(object(R"({"displays": {"library": "overview"}})")).keys,
             object(R"({"library": {"display": "space"}})"));
    QVERIFY(!migrate(object(R"({"displays": {"library": "rows", "scopes": {"tag:x": "table"}}})"))
                 .differs);
}

/// LY7 a: one table for every server, the default server's; the others' are not carried over.
void TestLayoutMigration::defaultServersTableOnly()
{
    const QJsonObject state = withRows(R"({"tables": {
        "s1": {"columns": ["name", "status", "ratio", "category"],
               "columnOrder": ["name", "ratio", "status"],
               "columnWidths": {"status": 140.4, "nope": 90}},
        "s2": {"columns": ["name"], "columnWidths": {"size": 300}, "detailsWidth": 500}
    }})");
    const LayoutMigrationResult result = migrate(state);
    QVERIFY(result.differs);
    const QJsonObject table = result.keys.value(QStringLiteral("table")).toObject();
    QCOMPARE(table.value(QStringLiteral("widths")).toObject(), object(R"({"status": 140})"));
    QVERIFY(!result.keys.contains(QStringLiteral("details")));

    // Written and read back, the table is the one s1 showed.
    QJsonObject file = result.keys;
    file.insert(QStringLiteral("version"), 1);
    const Layout read = LayoutReader::parse(QJsonDocument(file).toJson());
    QVERIFY(read.drops.isEmpty());
    const Layout layout = LayoutReader::resolved(read);
    QStringList shown;
    for (const QString &column : layout.table.order)
        if (!layout.table.hidden.contains(column))
            shown << column;
    // A column the saved order leaves out follows its default neighbour, as TorrentTable
    // completes it (category after ratio).
    QCOMPARE(shown, (QStringList{"name", "ratio", "category", "status"}));

    // No server chosen: no table.
    QVERIFY(!migrate(state, QString()).keys.contains(QStringLiteral("table")));
    QCOMPARE(migrate(state, QStringLiteral("s2")).keys.value(QStringLiteral("details")).toObject(),
             object(R"({"width": 500})"));
}

/// 340 and 220, the defaults earlier versions saved undragged, read as the default; so do
/// 400 and 260, today's.
void TestLayoutMigration::legacy340And220AreDefault()
{
    for (const auto &[w, h] : {std::pair{340, 220}, std::pair{400, 260}, std::pair{0, 0}}) {
        QJsonObject state = withRows("{}");
        state.insert(QStringLiteral("tables"),
                     QJsonObject{{QStringLiteral("s1"),
                                  QJsonObject{{QStringLiteral("detailsWidth"), w},
                                              {QStringLiteral("detailsHeight"), h}}}});
        QVERIFY2(!migrate(state).differs, qPrintable(QStringLiteral("%1×%2").arg(w).arg(h)));
    }
    const LayoutMigrationResult dragged =
        migrate(withRows(R"({"tables": {"s1": {"detailsWidth": 450, "detailsHeight": 300}}})"));
    QCOMPARE(dragged.keys, object(R"({"details": {"width": 450, "height": 300}})"));
}

/// The demo's table (`--demo`) is never an install's arrangement.
void TestLayoutMigration::demoKeyIgnored()
{
    const QJsonObject state = withRows(R"({"tables": {
        "demo": {"columns": ["name"], "detailsWidth": 600}}})");
    QVERIFY(!migrate(state).differs);
    QVERIFY(!migrate(state, QStringLiteral("demo")).differs);
}

/// fileKeys + LayoutFile::create: the file the migration leaves, read back as the state.
void TestLayoutMigration::theFileReadsBackAsTheState()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LayoutMigrationResult result = migrate(object(R"({
        "general": {"showServersGroup": false},
        "appearance": {"speedsPlace": "status", "railWidth": 200},
        "tables": {"s1": {"columns": ["name", "size", "hash"], "detailsHeight": 300}}})"));
    const auto write =
        LayoutFile::create(tmp.path(), QStringLiteral("mine"), LayoutMigration::fileKeys(result));
    QVERIFY(write.ok());
    QFile file(write.path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const Layout read = LayoutReader::parse(file.readAll());
    QVERIFY(read.drawn());
    QVERIFY(read.drops.isEmpty());
    QCOMPARE(read.description, LayoutMigration::description());
    QCOMPARE(read.clonedFrom.layout, QStringLiteral("omarchy"));
    const Layout layout = LayoutReader::resolved(read);
    QCOMPARE(layout.libraryDisplay, QStringLiteral("table"));
    QCOMPARE(layout.speeds, QStringLiteral("status"));
    QCOMPARE(layout.rail.hidden, QStringList{QStringLiteral("servers")});
    QCOMPARE(layout.railWidth, std::optional<int>(200));
    QCOMPARE(layout.detailsHeight, std::optional<int>(300));
    QVERIFY(!layout.table.hidden.contains(QStringLiteral("hash")));
    QVERIFY(layout.table.hidden.contains(QStringLiteral("status")));
}

QTEST_GUILESS_MAIN(TestLayoutMigration)
#include "tst_layoutmigration.moc"
