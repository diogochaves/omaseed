// LayoutReader (DECISIONS C49 LY1, LY4, LY9; docs/66 §2, §3, §7): all or nothing at the file,
// drops with why at the key, the guards, a list's blocks in their default places, the schema.

#include "core/LayoutBlocks.hpp"
#include "core/LayoutReader.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

using omaseed::core::Layout;
using omaseed::core::LayoutBlocks;
using omaseed::core::LayoutDrop;
using omaseed::core::LayoutList;
using omaseed::core::LayoutReader;

namespace {

Layout read(const QByteArray &json)
{
    return LayoutReader::parse(json);
}

/// A file of version 1 with `body` as its other keys.
Layout readBody(const QByteArray &body)
{
    return read("{\"version\": 1, " + body + "}");
}

QStringList keysOf(const Layout &layout)
{
    QStringList keys;
    for (const LayoutDrop &drop : layout.drops)
        keys << drop.key;
    return keys;
}

} // namespace

class TestLayoutReader : public QObject
{
    Q_OBJECT

private slots:
    void emptyFileIsOmarchy()
    {
        const Layout file = read(R"({"version": 1})");
        QVERIFY(file.drawn());
        QVERIFY(file.drops.isEmpty());
        QCOMPARE(LayoutReader::toJson(file), QJsonObject());

        // docs/66 §1: today's window. Rows display, details auto, speeds in the title bar, two
        // columns, the rail's groups in their order, the table's default columns.
        const Layout omarchy = LayoutReader::omarchy();
        QCOMPARE(LayoutReader::resolved(file), omarchy);
        QCOMPARE(omarchy.libraryDisplay, QStringLiteral("rows"));
        QCOMPARE(omarchy.detailsPlacement, QStringLiteral("auto"));
        QCOMPARE(omarchy.speeds, QStringLiteral("title"));
        QCOMPARE(omarchy.addWindow, QStringLiteral("two"));
        QCOMPARE(omarchy.rail.order, LayoutBlocks::railGroups());
        QVERIFY(omarchy.rail.hidden.isEmpty());
        QCOMPARE(omarchy.rows.order, LayoutBlocks::rowsGroups());
        QCOMPARE(omarchy.table.order, LayoutBlocks::columns());
        QCOMPARE(omarchy.table.hidden, LayoutBlocks::defaultHiddenColumns());
        QCOMPARE(omarchy.details.order, LayoutBlocks::detailsTabs());
        QCOMPARE(omarchy.consoleColumns, LayoutBlocks::consoleColumns());
        QVERIFY(!omarchy.railWidth && !omarchy.detailsWidth && !omarchy.detailsHeight);
        QVERIFY(omarchy.tableWidths.isEmpty());
        QCOMPARE(omarchy.version, LayoutReader::kVersion);
    }

    void everyKeyReads()
    {
        // docs/66 §2's file, with `cloned_from` naming the built-in by its ruled name.
        const Layout layout = read(R"({
  "$schema": "../../layout.schema.json",
  "version": 1,
  "cloned_from": { "layout": "omarchy", "version": 1 },
  "description": "Table first, details below, speeds in the status line.",
  "library":  { "display": "table" },
  "rows":     { "order": ["needsYou", "arriving", "landed", "givingBack", "resting"], "hidden": ["resting"] },
  "table":    { "order": ["name", "progress", "status", "dlspeed", "upspeed", "ratio", "category"],
                "hidden": ["size", "seedsPeers", "swarm", "eta"],
                "widths": { "status": 140 } },
  "rail":     { "order": ["now", "folders", "categories", "trackers", "tags", "servers"], "hidden": ["tags"],
                "width": null },
  "details":  { "placement": "bottom", "order": ["story", "files", "trackers", "swarm", "webSeeds"],
                "hidden": [], "width": null, "height": 260 },
  "console":  { "columns": [["attention", "totals", "tide", "year"],
                            ["keepingAlive", "ratioLadder", "trackers", "earning"],
                            ["holding", "onAir", "lately"]], "hidden": ["year"] },
  "speeds":   "status",
  "addWindow": "one"
})");
        QVERIFY2(layout.drawn(), qPrintable(layout.reason));
        QVERIFY2(layout.drops.isEmpty(), qPrintable(keysOf(layout).join(u',')));
        QCOMPARE(layout.version, 1);
        QCOMPARE(layout.clonedFrom.layout, QStringLiteral("omarchy"));
        QCOMPARE(layout.clonedFrom.version, 1);
        QCOMPARE(layout.description,
                 QStringLiteral("Table first, details below, speeds in the status line."));
        QCOMPARE(layout.libraryDisplay, QStringLiteral("table"));
        QCOMPARE(layout.rows.hidden, QStringList{QStringLiteral("resting")});
        QCOMPARE(layout.table.order.size(), 7);
        QCOMPARE(layout.tableWidths.value(QStringLiteral("status")), 140);
        QCOMPARE(layout.rail.hidden, QStringList{QStringLiteral("tags")});
        QVERIFY(!layout.railWidth);
        QCOMPARE(layout.detailsPlacement, QStringLiteral("bottom"));
        QVERIFY(!layout.detailsWidth);
        QCOMPARE(layout.detailsHeight, std::optional<int>(260));
        QCOMPARE(layout.consoleColumns.size(), 3);
        QCOMPARE(layout.consoleHidden, QStringList{QStringLiteral("year")});
        QCOMPARE(layout.speeds, QStringLiteral("status"));
        QCOMPARE(layout.addWindow, QStringLiteral("one"));

        const Layout resolved = LayoutReader::resolved(layout);
        QCOMPARE(resolved.rail.order,
                 (QStringList{QStringLiteral("now"),
                              QStringLiteral("folders"),
                              QStringLiteral("categories"),
                              QStringLiteral("trackers"),
                              QStringLiteral("tags"),
                              QStringLiteral("servers")}));
        // Facts, left out, follows trackers, the tab before it by default.
        QCOMPARE(resolved.details.order,
                 (QStringList{QStringLiteral("story"),
                              QStringLiteral("files"),
                              QStringLiteral("trackers"),
                              QStringLiteral("facts"),
                              QStringLiteral("swarm"),
                              QStringLiteral("webSeeds")}));
        // Category, named in order and not hidden, shows; tags, named nowhere, stays hidden.
        QVERIFY(!resolved.table.hidden.contains(QStringLiteral("category")));
        QVERIFY(resolved.table.hidden.contains(QStringLiteral("tags")));
        QVERIFY(resolved.table.hidden.contains(QStringLiteral("size")));

        // What it reads it writes back the same.
        QJsonObject json = LayoutReader::toJson(layout);
        json.insert(QStringLiteral("version"), 1);
        QCOMPARE(LayoutReader::parse(QJsonDocument(json).toJson()), layout);
    }

    void unknownBlockDropped()
    {
        const Layout layout = readBody(R"("table": {"order": ["name", "colour", "size"]},
                                          "rows": {"hidden": ["later"]},
                                          "frame": {}, "rail": {"edge": "right"})");
        QVERIFY(layout.drawn());
        QCOMPARE(layout.table.order, (QStringList{QStringLiteral("name"), QStringLiteral("size")}));
        QVERIFY(layout.drops.contains(LayoutDrop{QStringLiteral("table.order"),
                                                 QStringLiteral("colour"),
                                                 QStringLiteral("not a column omaseed knows")}));
        QVERIFY(
            layout.drops.contains(LayoutDrop{QStringLiteral("rows.hidden"),
                                             QStringLiteral("later"),
                                             QStringLiteral("not a group of the rows display")}));
        QVERIFY(keysOf(layout).contains(QStringLiteral("frame")));
        QVERIFY(keysOf(layout).contains(QStringLiteral("rail.edge")));
        QCOMPARE(layout.drops.size(), 4);
    }

    void namedTwiceKeepsFirst()
    {
        const Layout layout = readBody(R"("details": {"order": ["files", "story", "files"]},
            "console": {"columns": [["attention", "tide"], ["tide", "lately"]]})");
        QCOMPARE(layout.details.order,
                 (QStringList{QStringLiteral("files"), QStringLiteral("story")}));
        QCOMPARE(layout.consoleColumns.at(1), QStringList{QStringLiteral("lately")});
        QCOMPARE(layout.drops,
                 (QList<LayoutDrop>{{QStringLiteral("console.columns"),
                                     QStringLiteral("tide"),
                                     QStringLiteral("named twice; the first kept")},
                                    {QStringLiteral("details.order"),
                                     QStringLiteral("files"),
                                     QStringLiteral("named twice; the first kept")}}));
    }

    void needsYouHiddenDropped()
    {
        const Layout layout = readBody(R"("rows": {"hidden": ["needsYou", "resting"]})");
        QCOMPARE(layout.rows.hidden, QStringList{QStringLiteral("resting")});
        QCOMPARE(layout.drops,
                 (QList<LayoutDrop>{{QStringLiteral("rows.hidden"),
                                     QStringLiteral("needsYou"),
                                     QStringLiteral("needs you is always shown")}}));
    }

    void needsYouMovedDropped()
    {
        const Layout layout = readBody(R"("rows": {"order": ["arriving", "needsYou", "resting"]})");
        QCOMPARE(layout.drops,
                 (QList<LayoutDrop>{{QStringLiteral("rows.order"),
                                     QStringLiteral("needsYou"),
                                     QStringLiteral("needs you is always first")}}));
        const LayoutList rows = LayoutReader::resolved(layout).rows;
        QCOMPARE(rows.order.constFirst(), QStringLiteral("needsYou"));
        QCOMPARE(rows.order,
                 (QStringList{QStringLiteral("needsYou"),
                              QStringLiteral("arriving"),
                              QStringLiteral("landed"),
                              QStringLiteral("givingBack"),
                              QStringLiteral("resting")}));

        // First is fine.
        QVERIFY(readBody(R"("rows": {"order": ["needsYou", "resting"]})").drops.isEmpty());
    }

    void attentionGuard()
    {
        const Layout layout = readBody(
            R"("console": {"columns": [["totals"], ["attention", "lately"]], "hidden": ["attention", "year"]})");
        QCOMPARE(layout.consoleHidden, QStringList{QStringLiteral("year")});
        QCOMPARE(layout.drops,
                 (QList<LayoutDrop>{{QStringLiteral("console.columns"),
                                     QStringLiteral("attention"),
                                     QStringLiteral("attention is always first")},
                                    {QStringLiteral("console.hidden"),
                                     QStringLiteral("attention"),
                                     QStringLiteral("attention is always shown")}}));
        const Layout resolved = LayoutReader::resolved(layout);
        QCOMPARE(resolved.consoleColumns.size(), 2);
        QCOMPARE(resolved.consoleColumns.at(0).constFirst(), QStringLiteral("attention"));
        // Every block is somewhere, once; the third column's go to the last there is.
        QStringList all;
        for (const QStringList &column : resolved.consoleColumns)
            all << column;
        QCOMPARE(all.size(), LayoutBlocks::consoleBlocks().size());
        QVERIFY(resolved.consoleColumns.at(1).contains(QStringLiteral("holding")));

        const Layout four = readBody(R"("console": {"columns": [[], [], [], ["lately"]]})");
        QCOMPARE(four.consoleColumns.size(), 3);
        QCOMPARE(keysOf(four), QStringList{QStringLiteral("console.columns")});
        QCOMPARE(four.drops.constFirst().why, QStringLiteral("three columns at most"));
    }

    void nameColumnGuard()
    {
        const Layout layout =
            readBody(R"("table": {"order": ["size", "name"], "hidden": ["name", "eta"]})");
        QCOMPARE(layout.table.order, QStringList{QStringLiteral("size")});
        QCOMPARE(layout.table.hidden, QStringList{QStringLiteral("eta")});
        QCOMPARE(layout.drops,
                 (QList<LayoutDrop>{{QStringLiteral("table.hidden"),
                                     QStringLiteral("name"),
                                     QStringLiteral("Name is always shown")},
                                    {QStringLiteral("table.order"),
                                     QStringLiteral("name"),
                                     QStringLiteral("Name is always first")}}));
        const LayoutList table = LayoutReader::resolved(layout).table;
        QCOMPARE(table.order.constFirst(), QStringLiteral("name"));
        QVERIFY(!table.hidden.contains(QStringLiteral("name")));
    }

    void railGuards()
    {
        // #288 build call 3: now never hidden, servers last; servers may be hidden.
        const Layout layout = readBody(
            R"("rail": {"order": ["servers", "tags", "now"], "hidden": ["now", "servers"]})");
        QCOMPARE(layout.rail.order, (QStringList{QStringLiteral("tags"), QStringLiteral("now")}));
        QCOMPARE(layout.rail.hidden, QStringList{QStringLiteral("servers")});
        QCOMPARE(keysOf(layout),
                 (QStringList{QStringLiteral("rail.hidden"), QStringLiteral("rail.order")}));
        const LayoutList rail = LayoutReader::resolved(layout).rail;
        QCOMPARE(rail.order.constLast(), QStringLiteral("servers"));
        QCOMPARE(rail.order,
                 (QStringList{QStringLiteral("tags"),
                              QStringLiteral("trackers"),
                              QStringLiteral("now"),
                              QStringLiteral("categories"),
                              QStringLiteral("folders"),
                              QStringLiteral("servers")}));
        QCOMPARE(LayoutReader::resolved(layout).rail.hidden,
                 QStringList{QStringLiteral("servers")});
    }

    void sideKey()
    {
        // DECISIONS C59 PL8: rail.side, inside the rail object; missing is left.
        QCOMPARE(LayoutReader::omarchy().railSide, QStringLiteral("left"));
        const Layout layout = readBody(R"("rail": {"side": "right"})");
        QVERIFY(layout.drops.isEmpty());
        QCOMPARE(layout.railSide, QStringLiteral("right"));
        QCOMPARE(LayoutReader::resolved(layout).railSide, QStringLiteral("right"));
        const QJsonObject json = LayoutReader::toJson(layout);
        QCOMPARE(json.value(QStringLiteral("rail")).toObject().value(QStringLiteral("side")),
                 QJsonValue(QStringLiteral("right")));
        QVERIFY(LayoutReader::toJson(readBody(R"("rail": {"width": 200})"))
                    .value(QStringLiteral("rail"))
                    .toObject()
                    .value(QStringLiteral("side"))
                    .isUndefined());
    }

    void badSideDropped()
    {
        // C59 PL8: any other value is dropped with why; a top-level side is not a key.
        const Layout layout = readBody(R"("rail": {"side": "top"}, "railSide": "right")");
        QVERIFY(layout.drawn());
        QVERIFY(layout.railSide.isEmpty());
        QVERIFY(layout.drops.contains(LayoutDrop{QStringLiteral("rail.side"),
                                                 QStringLiteral("top"),
                                                 QStringLiteral("not left or right")}));
        QCOMPARE(layout.drops.size(), 2);
        QCOMPARE(LayoutReader::resolved(layout).railSide, QStringLiteral("left"));
    }

    void statusLineKey()
    {
        // DECISIONS C59 PL8: statusLine, a top-level string; missing is bottom.
        QCOMPARE(LayoutReader::omarchy().statusLine, QStringLiteral("bottom"));
        const Layout layout = readBody(R"("statusLine": "top")");
        QVERIFY(layout.drops.isEmpty());
        QCOMPARE(layout.statusLine, QStringLiteral("top"));
        QCOMPARE(LayoutReader::resolved(layout).statusLine, QStringLiteral("top"));
        QCOMPARE(LayoutReader::toJson(layout).value(QStringLiteral("statusLine")),
                 QJsonValue(QStringLiteral("top")));
        QVERIFY(LayoutReader::toJson(readBody(R"("speeds": "status")"))
                    .value(QStringLiteral("statusLine"))
                    .isUndefined());
        QVERIFY(LayoutReader::schema()
                    .value(QStringLiteral("properties"))
                    .toObject()
                    .contains(QStringLiteral("statusLine")));
    }

    void badStatusLineDropped()
    {
        // C59 PL8: any other value is dropped with why, the rest drawn.
        const Layout layout = readBody(R"("statusLine": "left", "speeds": "status")");
        QVERIFY(layout.drawn());
        QVERIFY(layout.statusLine.isEmpty());
        QCOMPARE(layout.speeds, QStringLiteral("status"));
        QVERIFY(layout.drops.contains(LayoutDrop{QStringLiteral("statusLine"),
                                                 QStringLiteral("left"),
                                                 QStringLiteral("not bottom or top")}));
        QCOMPARE(layout.drops.size(), 1);
        QCOMPARE(LayoutReader::resolved(layout).statusLine, QStringLiteral("bottom"));
    }

    void oneDetailsTabShows()
    {
        // #288 build call 1: hiding every tab drops the last hide.
        const Layout layout = readBody(
            R"("details": {"hidden": ["files", "story", "webSeeds", "facts", "swarm", "trackers"]})");
        QCOMPARE(layout.drops,
                 (QList<LayoutDrop>{{QStringLiteral("details.hidden"),
                                     QStringLiteral("trackers"),
                                     QStringLiteral("one tab always shows")}}));
        QVERIFY(!layout.details.hidden.contains(QStringLiteral("trackers")));
        QVERIFY(layout.details.hidden.contains(QStringLiteral("webSeeds")));
    }

    void widthOutOfRange()
    {
        const Layout layout =
            readBody(R"("table": {"widths": {"status": 20, "eta": 1201, "size": 90, "nope": 80}},
                                          "rail": {"width": 31}, "details": {"width": 1200, "height": "tall"})");
        QCOMPARE(layout.tableWidths, (QHash<QString, int>{{QStringLiteral("size"), 90}}));
        QVERIFY(!layout.railWidth);
        QCOMPARE(layout.detailsWidth, std::optional<int>(1200));
        QVERIFY(!layout.detailsHeight);
        const QStringList keys = keysOf(layout);
        for (const QString &key : {QStringLiteral("table.widths.status"),
                                   QStringLiteral("table.widths.eta"),
                                   QStringLiteral("table.widths.nope"),
                                   QStringLiteral("rail.width"),
                                   QStringLiteral("details.height")})
            QVERIFY2(keys.contains(key), qPrintable(key));
        QCOMPARE(layout.drops.size(), 5);
    }

    void valueNotOffered()
    {
        const Layout layout = readBody(R"("speeds": "left", "addWindow": 2,
                                          "library": {"display": "console"},
                                          "details": {"placement": "top"})");
        QVERIFY(layout.drawn());
        QVERIFY(layout.speeds.isEmpty());
        QVERIFY(layout.addWindow.isEmpty());
        QVERIFY(layout.libraryDisplay.isEmpty());
        QVERIFY(layout.detailsPlacement.isEmpty());
        QCOMPARE(layout.drops.size(), 4);
        QVERIFY(layout.drops.contains(LayoutDrop{QStringLiteral("speeds"),
                                                 QStringLiteral("left"),
                                                 QStringLiteral("not title or status")}));
        QVERIFY(layout.drops.contains(LayoutDrop{QStringLiteral("details.placement"),
                                                 QStringLiteral("top"),
                                                 QStringLiteral("not auto, right or bottom")}));
        QCOMPARE(LayoutReader::resolved(layout).speeds, QStringLiteral("title"));
    }

    void newerVersionIsOmarchy()
    {
        const Layout layout = read(R"({"version": 2, "speeds": "status"})");
        QCOMPARE(layout.reason, QStringLiteral("newer"));
        QCOMPARE(layout.version, 2);
        QVERIFY(layout.speeds.isEmpty());
        QVERIFY(!layout.drawn());
        // Read by a newer omaseed, it is drawn.
        QVERIFY(LayoutReader::parse(R"({"version": 2})", 2).drawn());
        Layout resolved = LayoutReader::resolved(layout);
        QCOMPARE(resolved.reason, QStringLiteral("newer"));
        resolved.reason.clear();
        QCOMPARE(resolved, LayoutReader::omarchy());
    }

    void unparseableIsOmarchy()
    {
        for (const QByteArray &bytes :
             {QByteArray("{\"version\": 1,"), QByteArray("[1]"), QByteArray()}) {
            const Layout layout = read(bytes);
            QCOMPARE(layout.reason, QStringLiteral("unparseable"));
            QVERIFY(layout.drops.isEmpty());
        }
    }

    void noVersion()
    {
        for (const QByteArray &bytes : {QByteArray(R"({"speeds": "status"})"),
                                        QByteArray(R"({"version": "1"})"),
                                        QByteArray(R"({"version": 1.5})"),
                                        QByteArray(R"({"version": 0})")}) {
            const Layout layout = read(bytes);
            QCOMPARE(layout.reason, QStringLiteral("no version"));
            QVERIFY(layout.speeds.isEmpty());
        }
    }

    void missingBlocksKeepDefaultPlace()
    {
        // The named blocks in the file's order; each other block follows the nearest block
        // named before it by default, or opens the list (docs/66 §2).
        const LayoutList list =
            LayoutReader::resolved(LayoutList{{QStringLiteral("e"), QStringLiteral("b")}, {}},
                                   {QStringLiteral("a"),
                                    QStringLiteral("b"),
                                    QStringLiteral("c"),
                                    QStringLiteral("d"),
                                    QStringLiteral("e")});
        QCOMPARE(list.order,
                 (QStringList{QStringLiteral("a"),
                              QStringLiteral("e"),
                              QStringLiteral("b"),
                              QStringLiteral("c"),
                              QStringLiteral("d")}));

        // A block a later omaseed adds (one the file can't name) shows in its place.
        const LayoutList later = LayoutReader::resolved(
            LayoutList{{QStringLiteral("c"), QStringLiteral("a")}, {QStringLiteral("a")}},
            {QStringLiteral("a"), QStringLiteral("new"), QStringLiteral("c")},
            {QStringLiteral("hiddenByDefault")});
        QCOMPARE(later.order,
                 (QStringList{QStringLiteral("c"), QStringLiteral("a"), QStringLiteral("new")}));
        QCOMPARE(later.hidden, QStringList{QStringLiteral("a")});

        // A column hidden by default and left out stays hidden; named in order, it shows.
        const Layout table = readBody(R"("table": {"order": ["name", "hash", "size"]})");
        const LayoutList resolved = LayoutReader::resolved(table).table;
        QVERIFY(!resolved.hidden.contains(QStringLiteral("hash")));
        QVERIFY(resolved.hidden.contains(QStringLiteral("savePath")));
        QCOMPARE(resolved.order.size(), LayoutBlocks::columns().size());
        // As named, then progress and the rest after size, the column before them by default.
        QCOMPARE(resolved.order.mid(0, 4),
                 (QStringList{QStringLiteral("name"),
                              QStringLiteral("hash"),
                              QStringLiteral("size"),
                              QStringLiteral("progress")}));
        QCOMPARE(resolved.order.constLast(), QStringLiteral("savePath"));
    }

    void schemaCoversEveryKey()
    {
        const QJsonObject schema = LayoutReader::schema();
        QCOMPARE(schema.value(QStringLiteral("$schema")).toString(),
                 QStringLiteral("https://json-schema.org/draft/2020-12/schema"));
        const QJsonObject properties = schema.value(QStringLiteral("properties")).toObject();
        QVERIFY(properties.contains(QStringLiteral("version")));
        QVERIFY(properties.contains(QStringLiteral("$schema")));
        QVERIFY(properties.contains(QStringLiteral("description")));
        QVERIFY(properties.contains(QStringLiteral("cloned_from")));

        // Every key a clone of omarchy writes is in the schema, and nothing else is.
        const QJsonObject every = LayoutReader::toJson(LayoutReader::omarchy(), true);
        QStringList inFile;
        for (auto it = every.constBegin(); it != every.constEnd(); ++it) {
            QVERIFY2(properties.contains(it.key()), qPrintable(it.key()));
            inFile << it.key();
            if (!it.value().isObject() || it.key() == QLatin1String("cloned_from"))
                continue;
            const QJsonObject inner = properties.value(it.key())
                                          .toObject()
                                          .value(QStringLiteral("properties"))
                                          .toObject();
            QCOMPARE(QStringList(inner.keys()), it.value().toObject().keys());
        }
        for (const QString &key : properties.keys())
            if (!QStringList{QStringLiteral("version"),
                             QStringLiteral("$schema"),
                             QStringLiteral("description"),
                             QStringLiteral("cloned_from")}
                     .contains(key))
                QVERIFY2(inFile.contains(key), qPrintable(key));

        // The lists name every block LayoutBlocks has.
        const QJsonObject table = properties.value(QStringLiteral("table"))
                                      .toObject()
                                      .value(QStringLiteral("properties"))
                                      .toObject();
        QCOMPARE(table.value(QStringLiteral("order"))
                     .toObject()
                     .value(QStringLiteral("items"))
                     .toObject()
                     .value(QStringLiteral("enum"))
                     .toArray()
                     .toVariantList()
                     .size(),
                 LayoutBlocks::columns().size());
    }

    void schemaDefaultsAreOmarchy()
    {
        const QJsonObject properties =
            LayoutReader::schema().value(QStringLiteral("properties")).toObject();
        const QJsonObject every = LayoutReader::toJson(LayoutReader::omarchy(), true);
        for (auto it = every.constBegin(); it != every.constEnd(); ++it) {
            const QJsonObject property = properties.value(it.key()).toObject();
            if (!it.value().isObject()) {
                QCOMPARE(property.value(QStringLiteral("default")), it.value());
                continue;
            }
            const QJsonObject inner = property.value(QStringLiteral("properties")).toObject();
            const QJsonObject values = it.value().toObject();
            for (auto v = values.constBegin(); v != values.constEnd(); ++v)
                QVERIFY2(inner.value(v.key()).toObject().value(QStringLiteral("default")) ==
                             v.value(),
                         qPrintable(it.key() + QLatin1Char('.') + v.key()));
        }

        // A file of omarchy's every key reads back as omarchy, nothing dropped.
        QJsonObject file = every;
        file.insert(QStringLiteral("version"), 1);
        const Layout read = LayoutReader::parse(QJsonDocument(file).toJson());
        QVERIFY2(read.drops.isEmpty(), qPrintable(keysOf(read).join(u',')));
        QCOMPARE(LayoutReader::resolved(read), LayoutReader::omarchy());
    }
};

QTEST_GUILESS_MAIN(TestLayoutReader)
#include "tst_layoutreader.moc"
