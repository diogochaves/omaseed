// What tests/OffscreenDefault.cpp gives every test binary before main(): scratch files (#365) and
// the data home (#366) in RAM. Where /dev/shm is a tmpfs with room, TMPDIR is it, so
// QDir::tempPath() and every QTemporaryDir a test makes are there, whatever TMPDIR the caller had;
// and each process has a data home of its own there, gone once it ends. Never the real homes.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>
#include <cstdio>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/vfs.h>

namespace {

const QString kDataHomes = QStringLiteral("/dev/shm/omaseed-tests-");

bool ramHasRoom()
{
    struct statfs fs{};
    constexpr unsigned long kTmpfs = 0x01021994;
    return statfs("/dev/shm", &fs) == 0 && static_cast<unsigned long>(fs.f_type) == kTmpfs &&
           static_cast<unsigned long long>(fs.f_bavail) *
                   static_cast<unsigned long long>(fs.f_bsize) >=
               (1ULL << 30);
}

QString dataHome()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
}

/// This binary run as a person would in a terminal, with `home` as theirs and no
/// XDG_RUNTIME_DIR: it writes a file to its data home and says its homes, one a line (main()).
/// `end` "killed" kills it then.
QStringList directRun(const QString &home, const QString &end = QStringLiteral("ends"))
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("HOME"), home);
    for (const char *name :
         {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
        environment.insert(QLatin1String(name), home + QStringLiteral("/real"));
    environment.remove(QStringLiteral("XDG_RUNTIME_DIR"));
    environment.insert(QStringLiteral("OMASEED_TESTENV_SAY"), end);
    QProcess child;
    child.setProcessEnvironment(environment);
    child.start(QCoreApplication::applicationFilePath(), QStringList());
    if (!child.waitForFinished(30000))
        return {};
    return QString::fromUtf8(child.readAllStandardOutput()).split(QLatin1Char('\n'));
}

/// As if last touched two minutes ago.
bool age(const QString &path)
{
    timespec times[2] = {};
    clock_gettime(CLOCK_REALTIME, &times[0]);
    times[0].tv_sec -= 120;
    times[1] = times[0];
    return utimensat(AT_FDCWD, QFile::encodeName(path).constData(), times, 0) == 0;
}

} // namespace

class TestTestEnv : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void scratchFilesAreInRam();
    void theDataHomeIsInRam();
    void aDirectRunLeavesTheRealHomesAlone();
    void whatAKilledRunLeftGoes();
};

void TestTestEnv::scratchFilesAreInRam()
{
    if (!qEnvironmentVariableIsEmpty("OMASEED_TEST_TMPDIR"))
        QSKIP("OMASEED_TEST_TMPDIR names the folder on purpose");
    if (!ramHasRoom())
        QSKIP("no /dev/shm tmpfs with 1 GiB free here (a container's): TMPDIR is left alone");
    QCOMPARE(qgetenv("TMPDIR"), QByteArrayLiteral("/dev/shm"));
    QCOMPARE(QDir::tempPath(), QStringLiteral("/dev/shm"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(dir.path().startsWith(QStringLiteral("/dev/shm/")));
}

void TestTestEnv::theDataHomeIsInRam()
{
    if (!ramHasRoom())
        QSKIP("no /dev/shm tmpfs with 1 GiB free here (a container's): the build tree's is used");
    QVERIFY2(dataHome().startsWith(kDataHomes), qPrintable(dataHome()));
    QVERIFY(QFileInfo(dataHome()).isDir());
}

// On a machine without room in RAM too (CI's container): inside the build tree then.
void TestTestEnv::aDirectRunLeavesTheRealHomesAlone()
{
    QTemporaryDir home;
    QStringList dataHomes;
    for (int run = 0; run < 2; ++run) {
        const QStringList said = directRun(home.path());
        QVERIFY2(said.size() >= 4, qPrintable(said.join(QLatin1Char('|'))));
        const QString build = QStringLiteral(OMASEED_TEST_BUILD_DIR "/");
        for (const QString &path : said.mid(0, 3))
            QVERIFY2(path.startsWith(build), qPrintable(path));
        QVERIFY2(said.at(3).startsWith(ramHasRoom() ? kDataHomes : build), qPrintable(said.at(3)));
        dataHomes << said.at(3);
        if (ramHasRoom())
            QVERIFY2(!QFileInfo::exists(said.at(3)), qPrintable(said.at(3)));
    }
    if (ramHasRoom()) {
        QVERIFY(dataHomes.at(0) != dataHomes.at(1));
        QVERIFY(!dataHomes.contains(dataHome()));
    }
    QVERIFY(QDir(home.path()).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
}

void TestTestEnv::whatAKilledRunLeftGoes()
{
    if (!ramHasRoom())
        QSKIP("no /dev/shm tmpfs with 1 GiB free here (a container's)");
    QTemporaryDir home;
    const QString left = directRun(home.path(), QStringLiteral("killed")).value(3);
    QVERIFY2(left.startsWith(kDataHomes) && QFileInfo::exists(left), qPrintable(left));
    directRun(home.path());
    QVERIFY(QFileInfo::exists(left)); // just made: it may be about to take its lock
    QVERIFY(age(left));
    QVERIFY(age(dataHome())); // this one runs: its lock keeps it
    directRun(home.path());
    QVERIFY(!QFileInfo::exists(left));
    QVERIFY(QFileInfo::exists(dataHome()));
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    if (const QByteArray end = qgetenv("OMASEED_TESTENV_SAY"); !end.isEmpty()) {
        QFile file(dataHome() + QStringLiteral("/kept"));
        if (!QDir().mkpath(dataHome()) || !file.open(QIODevice::WriteOnly))
            return 1;
        file.close();
        for (const QStandardPaths::StandardLocation location :
             {QStandardPaths::GenericConfigLocation,
              QStandardPaths::GenericStateLocation,
              QStandardPaths::GenericCacheLocation,
              QStandardPaths::GenericDataLocation})
            std::puts(QFile::encodeName(QStandardPaths::writableLocation(location)).constData());
        std::fflush(stdout);
        if (end == "killed")
            std::raise(SIGKILL);
        return 0;
    }
    TestTestEnv test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_testenv.moc"
