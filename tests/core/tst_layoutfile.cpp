// LayoutFile (DECISIONS C49 LY3 a, LY5 a; docs/66 §2): one key edited in the file's own text,
// the rest kept; files omaseed can't read never written; a clone with every key; a free name.

#include "core/LayoutFile.hpp"
#include "core/LayoutReader.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using omaseed::core::Layout;
using omaseed::core::LayoutFile;
using omaseed::core::LayoutReader;
using omaseed::core::LayoutWrite;

namespace {

// A file as a person might write it: its own order, spacing and description.
const QByteArray kHandWritten = R"({
  "$schema": "../../layout.schema.json",
  "version": 1,
  "description": "Details below, speeds in the status line.",
  "speeds": "title",
  "library":  { "display": "table" },
  "rail": {
    "order": ["now", "folders", "categories", "trackers", "tags", "servers"],
    "hidden": ["tags"]
  },
  "details":  { "placement": "bottom" }
}
)";

} // namespace

class TestLayoutFile : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void editKeepsOrderAndDescription();
    void editNestedKey();
    void editAddsAMissingKey();
    void editTakesAKeyOut();
    void editRefusesADroppedValue();
    void unreadableNeverWritten_data();
    void unreadableNeverWritten();
    void newerNeverWritten();
    void cloneWritesEveryKey();
    void cloneRefusesExisting();
    void createWritesTheKeysInOrder();
    void freeNameCountsUp();

private:
    QString put(const QString &name, const QByteArray &bytes);
    static QByteArray contents(const QString &path);

    std::unique_ptr<QTemporaryDir> m_tmp;
    QString m_dir;
};

void TestLayoutFile::init()
{
    m_tmp = std::make_unique<QTemporaryDir>();
    QVERIFY(m_tmp->isValid());
    m_dir = m_tmp->filePath(QStringLiteral("layouts"));
    QVERIFY(QDir().mkpath(m_dir));
}

void TestLayoutFile::cleanup()
{
    m_tmp.reset();
}

QString TestLayoutFile::put(const QString &name, const QByteArray &bytes)
{
    const QString folder = m_dir + QLatin1Char('/') + name;
    QDir().mkpath(folder);
    QFile file(folder + QStringLiteral("/layout.json"));
    if (file.open(QIODevice::WriteOnly))
        file.write(bytes);
    return file.fileName();
}

QByteArray TestLayoutFile::contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// LY3 a: only that key's value changes; every other byte stays.
void TestLayoutFile::editKeepsOrderAndDescription()
{
    const QString path = put(QStringLiteral("mine"), kHandWritten);
    const LayoutWrite write =
        LayoutFile::edit(path, QStringLiteral("speeds"), QStringLiteral("status"));
    QVERIFY2(write.ok(), qPrintable(write.why));
    QByteArray expected = kHandWritten;
    expected.replace("\"speeds\": \"title\"", "\"speeds\": \"status\"");
    QCOMPARE(contents(path), expected);
}

/// A key inside an object: the value replaced in place, its neighbours kept.
void TestLayoutFile::editNestedKey()
{
    const QString path = put(QStringLiteral("mine"), kHandWritten);
    QVERIFY(
        LayoutFile::edit(path, QStringLiteral("rail.hidden"), QJsonArray{"tags", "trackers"}).ok());
    QVERIFY(
        LayoutFile::edit(path, QStringLiteral("details.placement"), QStringLiteral("right")).ok());
    QByteArray expected = kHandWritten;
    expected.replace("\"hidden\": [\"tags\"]", "\"hidden\": [\"tags\", \"trackers\"]");
    expected.replace("{ \"placement\": \"bottom\" }", "{ \"placement\": \"right\" }");
    QCOMPARE(contents(path), expected);
    const Layout layout = LayoutReader::parse(contents(path));
    QCOMPARE(layout.rail.hidden, (QStringList{"tags", "trackers"}));
    QVERIFY(layout.drops.isEmpty());
}

/// A key the file doesn't have joins its object at the end, in the object's style; parent
/// objects are made.
void TestLayoutFile::editAddsAMissingKey()
{
    const QString path = put(QStringLiteral("mine"), kHandWritten);
    QVERIFY(LayoutFile::edit(path, QStringLiteral("details.height"), 300).ok());
    QVERIFY(
        LayoutFile::edit(path, QStringLiteral("rail.width"), QJsonValue(QJsonValue::Null)).ok());
    QVERIFY(LayoutFile::edit(path, QStringLiteral("table.widths.status"), 140).ok());
    QByteArray expected = kHandWritten;
    expected.replace("{ \"placement\": \"bottom\" }",
                     "{ \"placement\": \"bottom\", \"height\": 300 }");
    expected.replace("\"hidden\": [\"tags\"]\n", "\"hidden\": [\"tags\"],\n    \"width\": null\n");
    expected.replace("}\n}\n", "},\n  \"table\": { \"widths\": { \"status\": 140 } }\n}\n");
    QCOMPARE(contents(path), expected);
    const Layout layout = LayoutReader::parse(contents(path));
    QCOMPARE(layout.detailsHeight, std::optional<int>(300));
    QCOMPARE(layout.tableWidths.value(QStringLiteral("status")), 140);
    QVERIFY(layout.drops.isEmpty());

    // A file with only its version: the first key on a line of its own.
    const QString bare = put(QStringLiteral("bare"), "{\"version\": 1}");
    QVERIFY(LayoutFile::edit(bare, QStringLiteral("addWindow"), QStringLiteral("one")).ok());
    QCOMPARE(contents(bare), QByteArray("{\"version\": 1, \"addWindow\": \"one\"}"));
}

/// An undefined value takes the key out; null stays (a width's default).
void TestLayoutFile::editTakesAKeyOut()
{
    const QString path = put(QStringLiteral("mine"), kHandWritten);
    QVERIFY(
        LayoutFile::edit(path, QStringLiteral("speeds"), QJsonValue(QJsonValue::Undefined)).ok());
    QVERIFY(LayoutFile::edit(
                path, QStringLiteral("details.placement"), QJsonValue(QJsonValue::Undefined))
                .ok());
    QVERIFY(
        LayoutFile::edit(path, QStringLiteral("nothing.here"), QJsonValue(QJsonValue::Undefined))
            .ok());
    QByteArray expected = kHandWritten;
    expected.replace("  \"speeds\": \"title\",\n", "");
    expected.replace("{ \"placement\": \"bottom\" }", "{}");
    QCOMPARE(contents(path), expected);
}

/// LY9 a: what the reader would drop is never written; the reader's why comes back.
void TestLayoutFile::editRefusesADroppedValue()
{
    const QString path = put(QStringLiteral("mine"), kHandWritten);
    LayoutWrite write = LayoutFile::edit(path, QStringLiteral("speeds"), QStringLiteral("left"));
    QCOMPARE(write.status, LayoutWrite::Status::BadValue);
    QVERIFY(write.why.startsWith(QStringLiteral("speeds")));
    write = LayoutFile::edit(path, QStringLiteral("rail.width"), 20);
    QCOMPARE(write.status, LayoutWrite::Status::BadValue);
    write = LayoutFile::edit(path, QStringLiteral("rows.hidden"), QJsonArray{"needsYou"});
    QCOMPARE(write.status, LayoutWrite::Status::BadValue);
    write = LayoutFile::edit(path, QStringLiteral("nonsense"), 1);
    QCOMPARE(write.status, LayoutWrite::Status::BadValue);
    write = LayoutFile::edit(path, QStringLiteral("speeds.inner"), 1);
    QCOMPARE(write.status, LayoutWrite::Status::BadValue);
    write = LayoutFile::edit(path, QStringLiteral("version"), 2);
    QCOMPARE(write.status, LayoutWrite::Status::BadValue);
    QCOMPARE(contents(path), kHandWritten);
}

void TestLayoutFile::unreadableNeverWritten_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("unparseable") << QByteArray("{\"version\": 1, \"speeds\": ");
    QTest::newRow("no version") << QByteArray("{\"speeds\": \"title\"}");
    QTest::newRow("not an object") << QByteArray("[1]");
}

/// LY3 a: a file that doesn't read is the person's to fix; the edit leaves it as it is.
void TestLayoutFile::unreadableNeverWritten()
{
    QFETCH(QByteArray, bytes);
    const QString path = put(QStringLiteral("broken"), bytes);
    const LayoutWrite write =
        LayoutFile::edit(path, QStringLiteral("speeds"), QStringLiteral("status"));
    QCOMPARE(write.status, LayoutWrite::Status::Unreadable);
    QCOMPARE(contents(path), bytes);
    const LayoutWrite none = LayoutFile::edit(m_dir + QStringLiteral("/nope/layout.json"),
                                              QStringLiteral("speeds"),
                                              QStringLiteral("status"));
    QCOMPARE(none.status, LayoutWrite::Status::Unreadable);
    QVERIFY(!QFileInfo::exists(m_dir + QStringLiteral("/nope")));
}

void TestLayoutFile::newerNeverWritten()
{
    const QByteArray bytes = "{\"version\": 2, \"speeds\": \"title\", \"newKey\": true}";
    const QString path = put(QStringLiteral("later"), bytes);
    const LayoutWrite write =
        LayoutFile::edit(path, QStringLiteral("speeds"), QStringLiteral("status"));
    QCOMPARE(write.status, LayoutWrite::Status::Unreadable);
    QCOMPARE(write.why, QStringLiteral("written by a newer omaseed"));
    QCOMPARE(contents(path), bytes);
}

/// docs/66 §2: a clone writes every key, default widths as null, and names its source.
void TestLayoutFile::cloneWritesEveryKey()
{
    const LayoutWrite write =
        LayoutFile::clone(m_dir, LayoutReader::omarchy(), QStringLiteral("mine"));
    QVERIFY2(write.ok(), qPrintable(write.why));
    QCOMPARE(write.path, m_dir + QStringLiteral("/mine/layout.json"));
    const QByteArray bytes = contents(write.path);
    QVERIFY(bytes.startsWith("{\n  \"$schema\": \"../../layout.schema.json\",\n  \"version\": 1,\n"
                             "  \"cloned_from\": { \"layout\": \"omarchy\", \"version\": 1 },\n"));
    const QJsonObject root = QJsonDocument::fromJson(bytes).object();
    for (const char *key :
         {"library", "rows", "table", "rail", "details", "console", "speeds", "addWindow"})
        QVERIFY2(root.contains(QLatin1String(key)), key);
    QVERIFY(root.value(QStringLiteral("rail")).toObject().value(QStringLiteral("width")).isNull());
    QVERIFY(root.value(QStringLiteral("rail")).toObject().contains(QStringLiteral("width")));
    QVERIFY(root.value(QStringLiteral("details")).toObject().contains(QStringLiteral("height")));

    const Layout read = LayoutReader::parse(bytes);
    QVERIFY(read.drawn());
    QVERIFY(read.drops.isEmpty());
    Layout resolved = LayoutReader::resolved(read);
    resolved.clonedFrom = {};
    resolved.name = QStringLiteral("omarchy");
    QCOMPARE(resolved, LayoutReader::omarchy());

    // A user layout's clone keeps its description and names it.
    const QString path = put(QStringLiteral("wide"),
                             R"({"version": 1, "description": "Wide.", "speeds": "status"})");
    Layout wide = LayoutReader::resolved(LayoutReader::parse(contents(path)));
    wide.name = QStringLiteral("wide");
    QVERIFY(LayoutFile::clone(m_dir, wide, QStringLiteral("wide-copy")).ok());
    const Layout copy =
        LayoutReader::parse(contents(m_dir + QStringLiteral("/wide-copy/layout.json")));
    QCOMPARE(copy.description, QStringLiteral("Wide."));
    QCOMPARE(copy.speeds, QStringLiteral("status"));
    QCOMPARE(copy.clonedFrom.layout, QStringLiteral("wide"));
}

void TestLayoutFile::cloneRefusesExisting()
{
    const QString path = put(QStringLiteral("mine"), "{\"version\": 1}");
    LayoutWrite write = LayoutFile::clone(m_dir, LayoutReader::omarchy(), QStringLiteral("mine"));
    QCOMPARE(write.status, LayoutWrite::Status::Exists);
    QCOMPARE(contents(path), QByteArray("{\"version\": 1}"));
    write = LayoutFile::clone(m_dir, LayoutReader::omarchy(), QStringLiteral("console"));
    QCOMPARE(write.status, LayoutWrite::Status::BadName);
    write = LayoutFile::clone(m_dir, LayoutReader::omarchy(), QStringLiteral("a b"));
    QCOMPARE(write.status, LayoutWrite::Status::BadName);
    QVERIFY(!QFileInfo::exists(m_dir + QStringLiteral("/console")));
}

/// The migration's file (LY12 a): the given keys in the board's order, version and $schema set.
void TestLayoutFile::createWritesTheKeysInOrder()
{
    const QJsonObject keys{
        {QStringLiteral("speeds"), QStringLiteral("status")},
        {QStringLiteral("description"), QStringLiteral("Mine.")},
        {QStringLiteral("rail"),
         QJsonObject{{QStringLiteral("width"), 200},
                     {QStringLiteral("hidden"), QJsonArray{"servers"}}}},
    };
    const LayoutWrite write = LayoutFile::create(m_dir, QStringLiteral("mine"), keys);
    QVERIFY(write.ok());
    QCOMPARE(contents(write.path),
             QByteArray("{\n"
                        "  \"$schema\": \"../../layout.schema.json\",\n"
                        "  \"version\": 1,\n"
                        "  \"description\": \"Mine.\",\n"
                        "  \"rail\": { \"hidden\": [\"servers\"], \"width\": 200 },\n"
                        "  \"speeds\": \"status\"\n"
                        "}\n"));
    QCOMPARE(LayoutFile::create(m_dir, QStringLiteral("mine"), keys).status,
             LayoutWrite::Status::Exists);
}

void TestLayoutFile::freeNameCountsUp()
{
    QCOMPARE(LayoutFile::freeName(m_dir), QStringLiteral("mine"));
    put(QStringLiteral("mine"), "{\"version\": 1}");
    QCOMPARE(LayoutFile::freeName(m_dir), QStringLiteral("mine-2"));
    put(QStringLiteral("mine-2"), "{\"version\": 1}");
    QDir().mkpath(m_dir + QStringLiteral("/mine-3")); // a folder alone takes the name too
    QCOMPARE(LayoutFile::freeName(m_dir), QStringLiteral("mine-4"));
    QCOMPARE(LayoutFile::freeName(m_dir, QStringLiteral("omarchy")), QStringLiteral("omarchy-2"));
    QCOMPARE(LayoutFile::freeName(m_dir, QString()), QString());
}

QTEST_GUILESS_MAIN(TestLayoutFile)
#include "tst_layoutfile.moc"
