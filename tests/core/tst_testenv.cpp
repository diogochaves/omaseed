// What tests/OffscreenDefault.cpp gives every test binary before main() (#365): scratch files
// in RAM. Where /dev/shm is a tmpfs with room, TMPDIR is it, so QDir::tempPath() and every
// QTemporaryDir a test makes are there, whatever TMPDIR the caller had.

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <sys/vfs.h>

class TestTestEnv : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void scratchFilesAreInRam();
};

void TestTestEnv::scratchFilesAreInRam()
{
    if (!qEnvironmentVariableIsEmpty("OMASEED_TEST_TMPDIR"))
        QSKIP("OMASEED_TEST_TMPDIR names the folder on purpose");
    struct statfs fs{};
    constexpr unsigned long kTmpfs = 0x01021994;
    if (statfs("/dev/shm", &fs) != 0 || static_cast<unsigned long>(fs.f_type) != kTmpfs ||
        static_cast<unsigned long long>(fs.f_bavail) * static_cast<unsigned long long>(fs.f_bsize) <
            (1ULL << 30))
        QSKIP("no /dev/shm tmpfs with 1 GiB free here (a container's): TMPDIR is left alone");
    QCOMPARE(qgetenv("TMPDIR"), QByteArrayLiteral("/dev/shm"));
    QCOMPARE(QDir::tempPath(), QStringLiteral("/dev/shm"));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(dir.path().startsWith(QStringLiteral("/dev/shm/")));
}

QTEST_GUILESS_MAIN(TestTestEnv)
#include "tst_testenv.moc"
