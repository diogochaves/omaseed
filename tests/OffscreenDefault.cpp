// Every test binary runs on Qt's offscreen platform, set before main() builds any
// QGuiApplication. ctest already sets QT_QPA_PLATFORM=offscreen, but a test run directly
// (`./build/tests/tst_qml -input …`) inherited the desktop's own QT_QPA_PLATFORM (Omarchy
// exports `wayland;xcb`) and opened its windows on the developer's screen. So this does not
// defer to QT_QPA_PLATFORM: to see a test's windows on purpose (inside a nested session such
// as omabox), name the platform in OMASEED_TEST_PLATFORM instead.
//
// The same goes for the XDG homes. ctest points each QML file's config and state at its own
// build/tests/qml-env/<skin>/<Name>; run directly, a test read and wrote the developer's real
// ~/.config/omaseed/state.json (an agent's run did, 2026-10-12). So a home that does not already
// point inside the build tree is pointed at the tests' own folder here, before anything reads it,
// and the desktop's `omarchy` is never run.
//
// The data home is in RAM as well (#366): an App that starts opens its seed ledger and makes its
// backups there, so each run of each test wrote databases to the drive. Whatever ctest or the shell
// set, each process gets a folder of its own, /dev/shm/omaseed-tests-XXXXXX (never under
// XDG_RUNTIME_DIR, which may be missing), locked while it runs and deleted as it ends. One a killed
// run left is deleted by a later run, once nothing holds its lock. Without room in RAM it is what
// ctest set, build/tests/data-home or the QML file's own, and never anything outside the build
// tree.
//
// And for the input method. Omarchy exports QT_IM_MODULE=fcitx, and a test inherits it with
// the session bus: on offscreen, fcitx5-qt still opened an input context in the desktop's own
// fcitx5, filed beside the developer's windows, and every text field a test focused took the
// input focus from the window he was typing in, so his dead keys dropped in every app (one
// tst_qml run sent ~13 400 focus calls, 2026-11-12; #261). No test types through an input
// method, so none loads one, whatever the platform.
//
// And for scratch files (#365). A test's QTemporaryDir, and whatever a helper it starts writes
// there, goes under QDir::tempPath(), which is TMPDIR: on disk wherever TMPDIR points to one,
// and a live test writes its torrents' data and its export files there. So TMPDIR is pointed
// at /dev/shm when that is a tmpfs with room (1 GiB free; a container's 64 MiB one is left
// alone), so a test writes only to RAM (DECISIONS C63). OMASEED_TEST_TMPDIR names another
// folder on purpose.

#include <QByteArray>
#include <QtGlobal>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

namespace {

void keepInsideBuild(const char *name, const QByteArray &fallback)
{
    if (!qgetenv(name).startsWith(QByteArrayLiteral(OMASEED_TEST_BUILD_DIR)))
        qputenv(name, fallback);
}

/// TMPFS_MAGIC, linux/magic.h.
constexpr unsigned long kTmpfs = 0x01021994;
constexpr unsigned long long kRoom = 1ULL << 30;

/// /dev/shm is a tmpfs with room, and this user may write there.
bool ramHasRoom()
{
    struct statfs fs{};
    return statfs("/dev/shm", &fs) == 0 && static_cast<unsigned long>(fs.f_type) == kTmpfs &&
           access("/dev/shm", W_OK | X_OK) == 0 &&
           static_cast<unsigned long long>(fs.f_bavail) *
                   static_cast<unsigned long long>(fs.f_bsize) >=
               kRoom;
}

void tempInRam()
{
    const QByteArray wanted = qgetenv("OMASEED_TEST_TMPDIR");
    if (!wanted.isEmpty())
        qputenv("TMPDIR", wanted);
    else if (ramHasRoom())
        qputenv("TMPDIR", QByteArrayLiteral("/dev/shm"));
}

constexpr char kDataHome[] = "/dev/shm/omaseed-tests-XXXXXX";
constexpr std::size_t kUnique = 6; ///< the X's
constexpr std::time_t kSettled = 60;
char dataHome[sizeof kDataHome] = {};
pid_t dataHomeOwner = 0;

/// Opens the folder and takes its lock, held until the descriptor closes; -1 when another has it.
int lockFolder(const char *path)
{
    const int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/// What killed runs left. One made less than a minute ago may not have its lock yet.
void dropLeftDataHomes()
{
    const std::string prefix(kDataHome, sizeof kDataHome - 1 - kUnique);
    std::error_code error;
    for (std::filesystem::directory_iterator it("/dev/shm", error), end; !error && it != end;
         it.increment(error)) {
        const std::string path = it->path().string();
        struct stat info{};
        if (!path.starts_with(prefix) || lstat(path.c_str(), &info) != 0 ||
            info.st_uid != geteuid() || std::time(nullptr) - info.st_mtime < kSettled)
            continue;
        const int fd = lockFolder(path.c_str());
        if (fd < 0)
            continue;
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
        close(fd);
    }
}

void dataHomeInRam()
{
    if (!ramHasRoom())
        return;
    dropLeftDataHomes();
    std::snprintf(dataHome, sizeof dataHome, "%s", kDataHome);
    if (mkdtemp(dataHome) == nullptr)
        return;
    if (lockFolder(dataHome) < 0) { // held by the process, never closed
        rmdir(dataHome);
        return;
    }
    dataHomeOwner = getpid();
    std::atexit([] {
        std::error_code ignored;
        if (getpid() == dataHomeOwner) // not a child it forked
            std::filesystem::remove_all(dataHome, ignored);
    });
    qputenv("XDG_DATA_HOME", QByteArray(dataHome));
}

const bool offscreenByDefault = [] {
    const QByteArray wanted = qgetenv("OMASEED_TEST_PLATFORM");
    qputenv("QT_QPA_PLATFORM", wanted.isEmpty() ? QByteArrayLiteral("offscreen") : wanted);
    // Qt 6.8+ reads the plural first.
    qputenv("QT_IM_MODULE", QByteArray());
    qputenv("QT_IM_MODULES", QByteArray());

    const QByteArray homes = QByteArrayLiteral(OMASEED_TEST_XDG_DIR);
    keepInsideBuild("XDG_CONFIG_HOME", homes);
    keepInsideBuild("XDG_STATE_HOME", homes);
    keepInsideBuild("XDG_CACHE_HOME", homes + QByteArrayLiteral("/cache"));
    keepInsideBuild("XDG_DATA_HOME", QByteArrayLiteral(OMASEED_TEST_BUILD_DIR "/tests/data-home"));
    dataHomeInRam();
    if (!qEnvironmentVariableIsSet("OMASEED_OMARCHY"))
        qputenv("OMASEED_OMARCHY", "omaseed-tests-have-no-omarchy");
    if (!qEnvironmentVariableIsSet("OMASEED_OMARCHY_SHELL"))
        qputenv("OMASEED_OMARCHY_SHELL", "omaseed-tests-have-no-omarchy");
    tempInRam();
    return true;
}();

} // namespace
