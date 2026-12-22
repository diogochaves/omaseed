#include "core/StateFile.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

using omaseed::core::StateFile;

class TestStateFile : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void readWithoutFileGivesVersionOnly();
    void writeSectionCreatesTheFile();
    void writeSectionKeepsOtherSections();
    void readSectionOfUnknownKeyIsEmpty();
    void writeLeavesOnlyTheStateFile();
    void aDamagedFileIsKeptBeforeAWrite(); // #394
    void onlyTheNewestDamagedFilesAreKept();
    void aFileThatCannotBeReadIsNeverReplaced();

private:
    QTemporaryDir m_dir;
    QByteArray m_previousConfigHome;
};

void TestStateFile::init()
{
    QVERIFY(m_dir.isValid());
    m_previousConfigHome = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", m_dir.path().toUtf8());
}

void TestStateFile::cleanup()
{
    if (m_previousConfigHome.isNull())
        qunsetenv("XDG_CONFIG_HOME");
    else
        qputenv("XDG_CONFIG_HOME", m_previousConfigHome);
}

void TestStateFile::readWithoutFileGivesVersionOnly()
{
    const QJsonObject state = StateFile::read();
    QCOMPARE(state.value(QStringLiteral("version")).toInt(), 1);
}

void TestStateFile::writeSectionCreatesTheFile()
{
    StateFile::writeSection(QStringLiteral("notifications"),
                            QJsonObject{{QStringLiteral("completed"), false}});
    QVERIFY(QFile::exists(StateFile::path()));

    const QJsonObject section = StateFile::readSection(QStringLiteral("notifications"));
    QCOMPARE(section.value(QStringLiteral("completed")).toBool(true), false);
}

void TestStateFile::writeSectionKeepsOtherSections()
{
    StateFile::writeSection(QStringLiteral("magnetHandlerAsked"), QJsonObject{});
    QJsonObject state = StateFile::read();
    state.insert(QStringLiteral("magnetHandlerAsked"), true);
    StateFile::write(state);

    StateFile::writeSection(QStringLiteral("notifications"),
                            QJsonObject{{QStringLiteral("diskFull"), false}});

    const QJsonObject after = StateFile::read();
    QCOMPARE(after.value(QStringLiteral("magnetHandlerAsked")).toBool(false), true);
    QCOMPARE(after.value(QStringLiteral("notifications"))
                 .toObject()
                 .value(QStringLiteral("diskFull"))
                 .toBool(true),
             false);
}

void TestStateFile::readSectionOfUnknownKeyIsEmpty()
{
    QVERIFY(StateFile::readSection(QStringLiteral("nope")).isEmpty());
}

// The write goes through a temporary file renamed into place (QSaveFile); nothing of it may
// be left next to state.json afterwards.
void TestStateFile::writeLeavesOnlyTheStateFile()
{
    StateFile::writeSection(QStringLiteral("a"), QJsonObject{{QStringLiteral("x"), 1}});
    StateFile::writeSection(QStringLiteral("b"), QJsonObject{{QStringLiteral("y"), 2}});
    const QDir dir = QFileInfo(StateFile::path()).absoluteDir();
    QCOMPARE(dir.entryList(QDir::Files | QDir::Hidden),
             QStringList({QStringLiteral("state.json")}));
    QCOMPARE(StateFile::readSection(QStringLiteral("a")).value(QStringLiteral("x")).toInt(), 1);
}

namespace {

void put(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

QByteArray bytesOf(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList keptBeside()
{
    return QFileInfo(StateFile::path())
        .absoluteDir()
        .entryList({QStringLiteral("state.json.unreadable-*")}, QDir::Files, QDir::Name);
}

} // namespace

void TestStateFile::aDamagedFileIsKeptBeforeAWrite()
{
    // A trailing comma: one character to put right, once the file is still there.
    const QByteArray damaged = R"({"version": 1, "agents": {"fixes": "ask"},})";
    put(StateFile::path(), damaged);
    StateFile::writeSection(QStringLiteral("displays"), {{QStringLiteral("spaceBy"), 1}});

    const QStringList kept = keptBeside();
    QCOMPARE(kept.size(), 1);
    const QString path = QFileInfo(StateFile::path()).absolutePath() + u'/' + kept.constFirst();
    QCOMPARE(bytesOf(path), damaged);
    QCOMPARE(QFile::permissions(path) &
                 (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther),
             QFile::Permissions());
    QVERIFY(StateFile::readSection(QStringLiteral("displays")).contains(QStringLiteral("spaceBy")));

    StateFile::writeSection(QStringLiteral("general"), {});
    QCOMPARE(keptBeside(), kept);
    QFile::remove(path);
}

void TestStateFile::onlyTheNewestDamagedFilesAreKept()
{
    for (int i = 1; i <= 8; ++i) {
        put(StateFile::path(), "{ oops " + QByteArray::number(i));
        StateFile::writeSection(QStringLiteral("a"), {});
    }
    const QStringList kept = keptBeside();
    QCOMPARE(kept.size(), 5);
    QByteArrayList left;
    for (const QString &name : kept) {
        const QString path = QFileInfo(StateFile::path()).absolutePath() + u'/' + name;
        left << bytesOf(path).right(1);
        QFile::remove(path);
    }
    std::sort(left.begin(), left.end());
    QCOMPARE(left, QByteArrayList({"4", "5", "6", "7", "8"}));
}

void TestStateFile::aFileThatCannotBeReadIsNeverReplaced()
{
    if (::geteuid() == 0)
        QSKIP("root reads every file");
    const QByteArray whole = R"({"version": 1, "agents": {"fixes": "ask"}})";
    put(StateFile::path(), whole);
    QVERIFY(QFile::setPermissions(StateFile::path(), QFile::WriteOwner));
    StateFile::writeSection(QStringLiteral("displays"), {{QStringLiteral("spaceBy"), 1}});
    QVERIFY(QFile::setPermissions(StateFile::path(), QFile::ReadOwner | QFile::WriteOwner));
    QCOMPARE(bytesOf(StateFile::path()), whole);
    QCOMPARE(keptBeside(), QStringList());
}

QTEST_GUILESS_MAIN(TestStateFile)

#include "tst_statefile.moc"
