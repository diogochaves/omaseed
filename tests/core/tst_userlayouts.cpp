// UserLayouts (DECISIONS C49 LY1 a, #288 build call 8): the person's layouts, one folder each
// under layouts/, named by the folder, held to the skins' name rule, read and watched as the
// skins are (C37 U1).

#include "core/LayoutReader.hpp"
#include "core/UserLayouts.hpp"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>
#include <memory>

using omaseed::core::Layout;
using omaseed::core::LayoutReader;
using omaseed::core::UserLayout;
using omaseed::core::UserLayouts;

class TestUserLayouts : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void names_data();
    void names();
    void listOrder();
    void readOmarchy();
    void readMissing();
    void readKeepsReasonAndDrops();
    void aSaveRedraws();
    void aRenameOverSaveRedraws();
    void theSameBytesAreSilent();
    void aNewFolderIsListed();

private:
    /// Makes `layouts/<name>/layout.json` with `json` (no file when `json` is null).
    void put(const QString &name, const QByteArray &json);
    /// Writes `json` beside layout.json, then renames it over, as an editor saves.
    void saveByRename(const QString &name, const QByteArray &json);
    QStringList listed() const;

    std::unique_ptr<QTemporaryDir> m_tmp;
    QString m_dir;
};

void TestUserLayouts::init()
{
    m_tmp = std::make_unique<QTemporaryDir>();
    QVERIFY(m_tmp->isValid());
    m_dir = m_tmp->filePath(QStringLiteral("layouts"));
    QVERIFY(QDir().mkpath(m_dir));
}

void TestUserLayouts::cleanup()
{
    m_tmp.reset();
}

void TestUserLayouts::put(const QString &name, const QByteArray &json)
{
    const QString folder = m_dir + QLatin1Char('/') + name;
    QVERIFY(QDir().mkpath(folder));
    if (json.isNull())
        return;
    QFile file(folder + QStringLiteral("/layout.json"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(json);
}

void TestUserLayouts::saveByRename(const QString &name, const QByteArray &json)
{
    const QString file = m_dir + QLatin1Char('/') + name + QStringLiteral("/layout.json");
    QFile temporary(file + QStringLiteral(".new"));
    QVERIFY(temporary.open(QIODevice::WriteOnly));
    temporary.write(json);
    temporary.close();
    QCOMPARE(std::rename(qPrintable(temporary.fileName()), qPrintable(file)), 0);
}

QStringList TestUserLayouts::listed() const
{
    QStringList names;
    for (const UserLayout &layout : UserLayouts(m_dir).list())
        names << layout.name;
    return names;
}

void TestUserLayouts::names_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("ok");
    QTest::newRow("plain") << "mine" << true;
    QTest::newRow("dots and dashes") << "wide.v2-b_c" << true;
    QTest::newRow("a digit first") << "2col" << true;
    QTest::newRow("hidden") << ".mine" << false;
    QTest::newRow("a trailing dot") << "mine." << false;
    QTest::newRow("a space") << "my layout" << false;
    QTest::newRow("a slash") << "a/b" << false;
    QTest::newRow("empty") << "" << false;
    QTest::newRow("64 characters") << QString(64, QLatin1Char('a')) << false;
    QTest::newRow("63 characters") << QString(63, QLatin1Char('a')) << true;
    // #288 build call 8: omarchy is the built-in; console and desktop are kept free.
    QTest::newRow("omarchy") << "omarchy" << false;
    QTest::newRow("Omarchy") << "Omarchy" << false;
    QTest::newRow("console") << "console" << false;
    QTest::newRow("DESKTOP") << "DESKTOP" << false;
}

void TestUserLayouts::names()
{
    QFETCH(QString, name);
    QFETCH(bool, ok);
    QCOMPARE(UserLayouts::nameProblem(name).isEmpty(), ok);
}

/// Sorted without case; a folder whose name fails is left out; omarchy is never in the folder.
void TestUserLayouts::listOrder()
{
    put(QStringLiteral("wide"), R"({"version": 1})");
    put(QStringLiteral("Bottom"), R"({"version": 1, "description": "Details below."})");
    put(QStringLiteral("alpha"), R"({"version": 1})");
    put(QStringLiteral("omarchy"), R"({"version": 1})");
    put(QStringLiteral(".hidden"), R"({"version": 1})");
    QCOMPARE(listed(), (QStringList{"alpha", "Bottom", "wide"}));
    const QList<UserLayout> layouts = UserLayouts(m_dir).list();
    QCOMPARE(layouts.at(1).description, QStringLiteral("Details below."));
    QCOMPARE(layouts.at(1).path, m_dir + QStringLiteral("/Bottom"));
    QCOMPARE(layouts.at(1).layout.name, QStringLiteral("Bottom"));
}

void TestUserLayouts::readOmarchy()
{
    QCOMPARE(UserLayouts(m_dir).read(QStringLiteral("omarchy")), LayoutReader::omarchy());
    QCOMPARE(UserLayouts(QString()).read(QStringLiteral("omarchy")), LayoutReader::omarchy());
}

/// No folder: "unknown layout"; a folder without layout.json: "missing". Both draw omarchy.
void TestUserLayouts::readMissing()
{
    const UserLayouts folder(m_dir);
    const Layout unknown = folder.read(QStringLiteral("nope"));
    QCOMPARE(unknown.reason, QStringLiteral("unknown layout"));
    QCOMPARE(unknown.name, QStringLiteral("nope"));
    QCOMPARE(unknown.rail, LayoutReader::omarchy().rail);

    put(QStringLiteral("empty"), QByteArray());
    const Layout missing = folder.read(QStringLiteral("empty"));
    QCOMPARE(missing.reason, QStringLiteral("missing"));
    QCOMPARE(missing.table, LayoutReader::omarchy().table);

    QCOMPARE(folder.read(QStringLiteral("a/b")).reason, QStringLiteral("unknown layout"));
}

/// read() resolves: every key set, the file's own values, its drops and name kept.
void TestUserLayouts::readKeepsReasonAndDrops()
{
    put(QStringLiteral("mine"), R"({"version": 1, "speeds": "left", "addWindow": "one"})");
    const Layout layout = UserLayouts(m_dir).read(QStringLiteral("mine"));
    QVERIFY(layout.drawn());
    QCOMPARE(layout.name, QStringLiteral("mine"));
    QCOMPARE(layout.addWindow, QStringLiteral("one"));
    QCOMPARE(layout.speeds, QStringLiteral("title"));
    QCOMPARE(layout.drops.size(), 1);
    QCOMPARE(layout.drops.first().key, QStringLiteral("speeds"));

    put(QStringLiteral("later"), R"({"version": 9, "speeds": "status"})");
    const Layout newer = UserLayouts(m_dir).read(QStringLiteral("later"));
    QCOMPARE(newer.reason, QStringLiteral("newer"));
    QCOMPARE(newer.speeds, QStringLiteral("title"));
}

/// A save written in place reaches drawnChanged(), with no restart.
void TestUserLayouts::aSaveRedraws()
{
    put(QStringLiteral("mine"), R"({"version": 1})");
    UserLayouts folder(m_dir);
    folder.setDrawn(QStringLiteral("mine"));
    QSignalSpy drawn(&folder, &UserLayouts::drawnChanged);
    put(QStringLiteral("mine"), R"({"version": 1, "speeds": "status"})");
    QTRY_COMPARE(drawn.count(), 1);
    QCOMPARE(folder.read(QStringLiteral("mine")).speeds, QStringLiteral("status"));
}

void TestUserLayouts::aRenameOverSaveRedraws()
{
    put(QStringLiteral("mine"), R"({"version": 1})");
    UserLayouts folder(m_dir);
    folder.setDrawn(QStringLiteral("mine"));
    QSignalSpy drawn(&folder, &UserLayouts::drawnChanged);
    saveByRename(QStringLiteral("mine"), R"({"version": 1, "addWindow": "one"})");
    QTRY_COMPARE(drawn.count(), 1);
    saveByRename(QStringLiteral("mine"), R"({"version": 1, "addWindow": "two"})");
    QTRY_COMPARE(drawn.count(), 2);
}

/// Compared by what reads: the same bytes, or another spelling of the same, say nothing.
void TestUserLayouts::theSameBytesAreSilent()
{
    put(QStringLiteral("mine"), R"({"version": 1, "speeds": "status"})");
    UserLayouts folder(m_dir);
    folder.setDrawn(QStringLiteral("mine"));
    QSignalSpy drawn(&folder, &UserLayouts::drawnChanged);
    QSignalSpy listedSpy(&folder, &UserLayouts::changed);
    put(QStringLiteral("mine"), R"({"version": 1, "speeds": "status"})");
    saveByRename(QStringLiteral("mine"), "{\n  \"speeds\": \"status\",\n  \"version\": 1\n}\n");
    QTest::qWait(UserLayouts::kDebounceMs * 3);
    QCOMPARE(drawn.count(), 0);
    QCOMPARE(listedSpy.count(), 0);
}

/// A folder made while omaseed runs joins the list; layouts/ itself may come later too.
void TestUserLayouts::aNewFolderIsListed()
{
    QVERIFY(QDir(m_dir).removeRecursively());
    UserLayouts folder(m_dir);
    QVERIFY(folder.layouts().isEmpty());
    QSignalSpy changed(&folder, &UserLayouts::changed);
    put(QStringLiteral("wide"), R"({"version": 1})");
    QTRY_COMPARE(folder.layouts().size(), 1);
    QCOMPARE(folder.layouts().first().name, QStringLiteral("wide"));
    QVERIFY(changed.count() >= 1);
}

QTEST_GUILESS_MAIN(TestUserLayouts)
#include "tst_userlayouts.moc"
