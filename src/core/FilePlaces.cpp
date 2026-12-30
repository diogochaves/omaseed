#include "core/FilePlaces.hpp"

#include "core/MountInfo.hpp"
#include "core/SecondCopy.hpp"
#include "core/SharedData.hpp"

#include <QFile>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <condition_variable>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <optional>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>

namespace omaseed::core {

namespace {

QString parentOf(const QString &path)
{
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    if (slash < 0 || path.size() == 1)
        return QString();
    return slash == 0 ? QStringLiteral("/") : path.left(slash);
}

/// `folder` with `rest` ("" or "/a/b") under it.
QString with(const QString &folder, const QString &rest)
{
    return folder.endsWith(QLatin1Char('/')) && !rest.isEmpty() ? folder + rest.mid(1)
                                                                : folder + rest;
}

/// What of `path` is below `folder`, which holds it: "" or "/a/b".
QString restOf(const QString &path, const QString &folder)
{
    const QString rest = path.mid(folder.size());
    return rest.isEmpty() || rest.startsWith(QLatin1Char('/')) ? rest : QLatin1Char('/') + rest;
}

bool isFolder(const QString &path, struct stat *info)
{
    return ::stat(QFile::encodeName(path).constData(), info) == 0 && S_ISDIR(info->st_mode);
}

/// A filesystem that may show files another one holds: a pool, a FUSE or a network mount. They
/// have no drive of their own (device major 0); the ones listed have none either, and show
/// only their own files.
bool showsOthers(const MountInfo::Entry &mount)
{
    static const QSet<QString> own{QStringLiteral("btrfs"),
                                   QStringLiteral("zfs"),
                                   QStringLiteral("bcachefs"),
                                   QStringLiteral("tmpfs"),
                                   QStringLiteral("ramfs")};
    return mount.majMin.startsWith(QLatin1String("0:")) && !own.contains(mount.fsType);
}

/// One that stops answering as a whole: a network or FUSE share, or the automount of one. An
/// autofs map of many names isn't: each is a share of its own.
bool isShare(const MountInfo::Entry &mount)
{
    return showsOthers(mount) && mount.mountPoint != QLatin1String("/") && !mount.indirect;
}

/// The top of what `mount` shows, as keys write it: "8:1:", "8:1:/films" for a bind of a folder.
QString topOf(const MountInfo::Entry &mount)
{
    return mount.majMin + QLatin1Char(':') +
           (mount.root == QLatin1String("/") ? QString() : mount.root);
}

/// A path on this machine as it really is.
struct Real
{
    QString path; ///< symlinks followed; what isn't there yet kept as given
    const MountInfo::Entry *mount = nullptr;
    /// Where its filesystem has it: "8:1:/films/Movie".
    QString key() const
    {
        return mount == nullptr ? path : topOf(*mount) + restOf(path, mount->mountPoint);
    }
};

Real realOf(const QString &path, const QList<MountInfo::Entry> &mounts)
{
    Real real;
    QString at = path;
    for (; !at.isEmpty(); at = parentOf(at)) {
        char *found = ::realpath(QFile::encodeName(at).constData(), nullptr);
        if (found == nullptr)
            continue;
        const QString there = QFile::decodeName(found);
        std::free(found);
        real.path = with(there, restOf(path, at));
        // The mount it is on: the one the kernel says, or by its path where it doesn't.
        struct statx info{};
        const bool told = ::statx(AT_FDCWD,
                                  QFile::encodeName(there).constData(),
                                  AT_NO_AUTOMOUNT,
                                  STATX_MNT_ID,
                                  &info) == 0 &&
                          (info.stx_mask & STATX_MNT_ID) != 0;
        for (const MountInfo::Entry &mount : mounts) {
            if (!SharedData::isUnder(there, mount.mountPoint))
                continue;
            if (told ? quint64(mount.id) == info.stx_mnt_id
                     : real.mount == nullptr ||
                           mount.mountPoint.size() >= real.mount->mountPoint.size())
                real.mount = &mount;
        }
        return real;
    }
    real.path = path;
    return real;
}

/// The links straight in `folder`, whatever they lead to: their paths.
QStringList linksIn(const QString &folder)
{
    QStringList out;
    DIR *dir = ::opendir(QFile::encodeName(folder).constData());
    if (dir == nullptr)
        return out;
    while (const dirent *entry = ::readdir(dir)) {
        if (entry->d_type != DT_LNK && entry->d_type != DT_UNKNOWN)
            continue;
        const QString path = with(folder, QLatin1Char('/') + QFile::decodeName(entry->d_name));
        struct stat info{};
        if (entry->d_type == DT_UNKNOWN &&
            (::lstat(QFile::encodeName(path).constData(), &info) != 0 || !S_ISLNK(info.st_mode)))
            continue;
        out << path;
    }
    ::closedir(dir);
    return out;
}

/// The mount `path` is on by its text alone, without a look at it.
const MountInfo::Entry *mountByText(const QString &path, const QList<MountInfo::Entry> &mounts)
{
    const MountInfo::Entry *found = nullptr;
    for (const MountInfo::Entry &mount : mounts)
        if (SharedData::isUnder(path, mount.mountPoint) &&
            (found == nullptr || mount.mountPoint.size() >= found->mountPoint.size()))
            found = &mount;
    return found;
}

/// Follows `path` a name at a time, its links too, and has `enter` say yes to each place on the
/// way, and the mount it is on, before anything is asked there. False: it said no.
bool follow(const QString &path,
            const QList<MountInfo::Entry> &mounts,
            const std::function<bool(const QString &, const MountInfo::Entry *)> &enter)
{
    constexpr int kMostLinks = 40; // the kernel's own limit
    QStringList left = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString at = QStringLiteral("/");
    for (int links = 0; !left.isEmpty();) {
        const QString name = left.takeFirst();
        if (name == QLatin1String("."))
            continue;
        if (name == QLatin1String("..")) {
            at = at.size() == 1 ? at : parentOf(at);
            continue;
        }
        const QString next = with(at, QLatin1Char('/') + name);
        if (!enter(next, mountByText(next, mounts)))
            return false;
        std::array<char, PATH_MAX> target{};
        const ssize_t size =
            ::readlink(QFile::encodeName(next).constData(), target.data(), target.size());
        if (size < 0) {
            if (errno != EINVAL) // not there, or not to be read: no further
                return true;
            at = next; // no link
            continue;
        }
        if (++links > kMostLinks)
            return true;
        const QString leads = QFile::decodeName(QByteArray(target.data(), size));
        if (leads.startsWith(QLatin1Char('/')))
            at = QStringLiteral("/");
        left = leads.split(QLatin1Char('/'), Qt::SkipEmptyParts) + left;
    }
    return true;
}

/// The folders a thread left behind still waits in, across every read().
struct Waiting
{
    struct Stuck
    {
        QString folder;     ///< the one asked
        int mount = -1;     ///< the mount it waits in, where a link leads; -1 unknown
        QString mountPoint; ///< and where that was
        bool share = false; ///< isShare()
    };

    std::mutex lock;
    QHash<const void *, Stuck> stuck;                ///< by what the thread and its reader share
    std::function<void(const QString &)> before;     ///< setBeforeFolder
    std::function<QList<MountInfo::Entry>()> mounts; ///< setMounts
    std::chrono::milliseconds patience = FilePlaces::kPatience;

    static Waiting &instance()
    {
        static auto *waiting = new Waiting; // a thread still in one may outlive the statics
        return *waiting;
    }

    /// Whether a thread waits in `folder`, or in the share `at`, a place on the way there, is on
    /// (`mount`), or was on: with nothing mounted there now, or only its automount, what is in it
    /// is still not known. One in a mount another has since taken the place of says nothing of the
    /// new one. The kernel gives no other mount its id while the thread is in it.
    bool holds(const QString &folder,
               const QString &at,
               const MountInfo::Entry *mount,
               const QList<MountInfo::Entry> &mounts)
    {
        const std::lock_guard<std::mutex> held(lock);
        return std::any_of(stuck.cbegin(), stuck.cend(), [&](const Stuck &one) {
            const MountInfo::Entry *now =
                one.mount < 0 ? nullptr : mountByText(one.mountPoint, mounts);
            const bool gone = now == nullptr || now->mountPoint != one.mountPoint ||
                              (now->id != one.mount && now->fsType == QLatin1String("autofs"));
            if (one.folder == folder)
                return gone || now->id == one.mount;
            if (!one.share)
                return false;
            return gone ? SharedData::isUnder(at, one.mountPoint)
                        : now->id == one.mount && mount != nullptr && mount->id == one.mount;
        });
    }
};

/// Disk reads on a thread of their own, each waited for as long as it shows signs of life. One that
/// shows none is left behind with its thread, and the next gets a new one. It ends with the
/// process: a dead network mount's calls can be killed.
class PatientReader
{
    struct Shared
    {
        std::mutex lock;
        std::condition_variable wake;
        std::function<void()> work;
        bool done = false;
        bool over = false;
        bool left = false; ///< behind, in Waiting::stuck
        std::atomic<quint64> beats{0};
        std::shared_ptr<const QList<MountInfo::Entry>> mounts;
        std::atomic<const MountInfo::Entry *> on{nullptr}; ///< the one of `mounts` it asks
        std::function<void(const QString &)> before;       ///< setBeforeFolder
    };

public:
    /// What a read says as it goes.
    class Look
    {
    public:
        explicit Look(Shared *shared)
            : m_shared(shared)
        {}
        /// Between two looks at the disk.
        void beat() const { ++m_shared->beats; }
        /// Before a look at what is on `mount`.
        void on(const MountInfo::Entry *mount) const
        {
            beat();
            m_shared->on = mount;
        }
        /// Goes where `folder` leads. False: a thread waits on the way there already.
        bool goTo(const QString &folder) const
        {
            const QList<MountInfo::Entry> &mounts = *m_shared->mounts;
            const auto enter = [&](const QString &at, const MountInfo::Entry *mount) {
                on(mount);
                return !Waiting::instance().holds(folder, at, mount, mounts);
            };
            const bool free = follow(folder, mounts, enter);
            if (free && m_shared->before)
                m_shared->before(folder);
            return free;
        }

    private:
        Shared *m_shared;
    };

    explicit PatientReader(std::shared_ptr<const QList<MountInfo::Entry>> mounts)
        : m_mounts(std::move(mounts))
    {
        const std::lock_guard<std::mutex> held(Waiting::instance().lock);
        m_patience = Waiting::instance().patience;
        m_before = Waiting::instance().before;
    }
    ~PatientReader() { leave(); }
    PatientReader(const PatientReader &) = delete;
    PatientReader &operator=(const PatientReader &) = delete;

    /// `work` for `folder`, once where it leads is known to have no thread waiting. False: no
    /// answer, and `work` may still run, so it must hold all it touches.
    bool read(const QString &folder, const std::function<bool(const Look &)> &work)
    {
        if (!m_shared) {
            m_shared = std::make_shared<Shared>();
            m_shared->mounts = m_mounts;
            m_shared->before = m_before;
            std::thread(run, m_shared).detach();
        }
        const std::shared_ptr<Shared> shared = m_shared;
        const auto answered = std::make_shared<bool>(false);
        std::unique_lock<std::mutex> held(shared->lock);
        shared->done = false;
        shared->on = nullptr;
        shared->work = [shared, folder, work, answered]() {
            const Look look(shared.get());
            *answered = look.goTo(folder) && work(look);
        };
        shared->wake.notify_all();
        for (quint64 beats = shared->beats;;) {
            if (shared->wake.wait_for(held, m_patience, [&shared]() { return shared->done; }))
                return *answered;
            if (const quint64 now = shared->beats; now != beats) {
                beats = now;
                continue;
            }
            shared->left = true;
            {
                const MountInfo::Entry *on = shared->on;
                Waiting &waiting = Waiting::instance();
                const std::lock_guard<std::mutex> lock(waiting.lock);
                waiting.stuck.insert(shared.get(),
                                     {folder,
                                      on == nullptr ? -1 : on->id,
                                      on == nullptr ? QString() : on->mountPoint,
                                      on != nullptr && isShare(*on)});
            }
            held.unlock();
            leave();
            m_shared.reset();
            return false;
        }
    }

private:
    static void run(const std::shared_ptr<Shared> &shared)
    {
        std::unique_lock<std::mutex> held(shared->lock);
        while (!shared->over) {
            if (!shared->work) {
                shared->wake.wait(held);
                continue;
            }
            const std::function<void()> work = std::exchange(shared->work, nullptr);
            held.unlock();
            work();
            held.lock();
            shared->done = true;
            shared->wake.notify_all();
            if (shared->left) { // it answers after all: the next read asks it again
                Waiting &waiting = Waiting::instance();
                const std::lock_guard<std::mutex> lock(waiting.lock);
                waiting.stuck.remove(shared.get());
            }
        }
    }

    void leave()
    {
        if (!m_shared)
            return;
        const std::lock_guard<std::mutex> held(m_shared->lock);
        m_shared->over = true;
        m_shared->work = nullptr; // it holds what holds it
        m_shared->wake.notify_all();
    }

    std::shared_ptr<Shared> m_shared;
    std::shared_ptr<const QList<MountInfo::Entry>> m_mounts;
    std::chrono::milliseconds m_patience{};
    std::function<void(const QString &)> m_before;
};

} // namespace

PathNames::PathNames(const QStringList &paths)
{
    for (const QString &path : paths)
        add(path);
}

void PathNames::add(const QString &path)
{
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return;
    m_ends.insert(parts.constLast());
    m_parts.unite(QSet<QString>(parts.cbegin(), parts.cend()));
}

bool PathNames::meets(const QString &path) const
{
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    return !parts.isEmpty() &&
           (m_parts.contains(parts.constLast()) ||
            std::any_of(parts.cbegin(), parts.cend(), [this](const QString &one) {
                return m_ends.contains(one);
            }));
}

void FilePlaces::setBeforeFolder(std::function<void(const QString &)> hook,
                                 std::chrono::milliseconds patience)
{
    Waiting &waiting = Waiting::instance();
    const std::lock_guard<std::mutex> held(waiting.lock);
    waiting.before = std::move(hook);
    waiting.patience = patience;
}

void FilePlaces::setMounts(std::function<QList<MountInfo::Entry>()> mounts)
{
    Waiting &waiting = Waiting::instance();
    const std::lock_guard<std::mutex> held(waiting.lock);
    waiting.mounts = std::move(mounts);
}

FilePlaces FilePlaces::read(const QStringList &folders, const QStringList &atStake)
{
    FilePlaces out;
    // Shared with the reads: one left behind goes on reading them.
    const auto mounts = std::make_shared<const QList<MountInfo::Entry>>([]() {
        Waiting &waiting = Waiting::instance();
        const std::lock_guard<std::mutex> held(waiting.lock);
        return waiting.mounts ? waiting.mounts() : MountInfo::read();
    }());
    const auto place = [](const Real &real) {
        return Place{real.key(),
                     real.mount == nullptr ? QString() : real.mount->majMin,
                     real.mount != nullptr && showsOthers(*real.mount)};
    };
    PatientReader reader(mounts);
    using Look = PatientReader::Look;

    struct Found
    {
        Real real;
        bool folder = false;
        QPair<quint64, quint64> inode;
        QStringList links;
    };
    // What is at `at`; nullptr without an answer.
    const auto answerOf = [&](const QString &at, bool withLinks) -> std::shared_ptr<const Found> {
        const auto found = std::make_shared<Found>();
        if (!reader.read(at, [at, withLinks, found, mounts](const Look &look) {
                found->real = realOf(at, *mounts);
                struct stat info{};
                found->folder = isFolder(at, &info);
                found->inode = {quint64(info.st_dev), quint64(info.st_ino)};
                look.beat();
                if (withLinks)
                    found->links = linksIn(at);
                return true;
            }))
            return nullptr;
        return found;
    };

    QHash<QString, Real> realFolders; // each folder given that answered, once
    QHash<QPair<quint64, quint64>, QString> byInode;
    for (const QString &folder : folders) {
        const QString path = SharedData::normalize(folder);
        if (path.isEmpty() || out.m_read.contains(path))
            continue;
        out.m_read.insert(path);
        const std::shared_ptr<const Found> found = answerOf(path, true);
        if (!found) {
            out.m_unanswered.insert(path);
            continue;
        }
        const Place at = place(found->real);
        out.m_folders.insert(path, at);
        realFolders.insert(path, found->real);
        // One folder under two names a path doesn't tell (exFAT in another case).
        if (found->folder) {
            const auto known = byInode.constFind(found->inode);
            if (known == byInode.constEnd())
                byInode.insert(found->inode, at.key);
            else
                out.join(at.key, *known);
        }
        // Links to folders in it, and what is mounted below it, are somewhere else. Each is asked
        // by itself: one that leads to a disk that doesn't answer says nothing of the rest.
        const auto addBelow = [&](const QString &below, bool isLink) {
            if (out.m_folders.contains(below) || out.m_unanswered.contains(below))
                return;
            const std::shared_ptr<const Found> there = answerOf(below, false);
            if (!there)
                out.m_unanswered.insert(below);
            else if (there->folder || !isLink)
                out.m_folders.insert(below, place(there->real));
        };
        for (const QString &link : found->links)
            addBelow(link, true);
        const QString &real = found->real.path;
        for (const MountInfo::Entry &mount : *mounts)
            if (mount.mountPoint != real && SharedData::isUnder(mount.mountPoint, real))
                addBelow(with(path, restOf(mount.mountPoint, real)), false);
    }

    // A pool and the drive under it. Each folder's files at stake, looked for in every folder read
    // across a pool: under it, by the last parts of their paths, longest first.
    QHash<QString, QStringList> stakes; // folder → names
    for (const QString &file : atStake) {
        const QString path = SharedData::normalize(file);
        stakes[parentOf(path)] << path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
    }
    for (auto it = stakes.cbegin(); it != stakes.cend(); ++it) {
        if (!out.unansweredFolder(it.key()).isEmpty())
            continue;
        const auto joins = std::make_shared<QList<QPair<QString, QString>>>();
        const bool answered = reader.read(
            it.key(),
            [mounts, joins, realFolders, known = out, folder = it.key(), names = *it](
                const Look &look) mutable {
                const Real mine = realOf(folder, *mounts);
                if (mine.mount == nullptr)
                    return true;
                const bool mineShows = showsOthers(*mine.mount);
                const QStringList parts = mine.path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
                for (const Real &theirs : std::as_const(realFolders)) {
                    if (theirs.mount == nullptr || theirs.mount->majMin == mine.mount->majMin ||
                        (!mineShows && !showsOthers(*theirs.mount)))
                        continue;
                    // The other side is the one that may say nothing now.
                    look.on(theirs.mount);
                    if (Waiting::instance().holds(theirs.path, theirs.path, theirs.mount, *mounts))
                        return false;
                    for (qsizetype from = 0; from <= parts.size(); ++from) {
                        look.beat();
                        const QStringList tail = parts.mid(from);
                        const QString there =
                            tail.isEmpty()
                                ? theirs.path
                                : with(theirs.path, QLatin1Char('/') + tail.join(QLatin1Char('/')));
                        struct stat info{};
                        if (!isFolder(there, &info))
                            continue;
                        const Real found = realOf(there, *mounts);
                        if (found.mount == nullptr || found.mount->majMin == mine.mount->majMin ||
                            known.resolved(found.key()) == known.resolved(mine.key()))
                            continue;
                        const auto isSame = [&](const QString &name) {
                            look.beat();
                            return SecondCopy::sameEntry(with(mine.path, QLatin1Char('/') + name),
                                                         with(there, QLatin1Char('/') + name));
                        };
                        if (std::none_of(names.cbegin(), names.cend(), isSame))
                            continue;
                        // The same as far up as their names agree: the pool's root and the
                        // drive's.
                        QString one = mine.key();
                        QString two = found.key();
                        const QString oneTop = topOf(*mine.mount);
                        const QString twoTop = topOf(*found.mount);
                        while (one != oneTop && two != twoTop &&
                               one.section(QLatin1Char('/'), -1) ==
                                   two.section(QLatin1Char('/'), -1)) {
                            one.truncate(one.lastIndexOf(QLatin1Char('/')));
                            two.truncate(two.lastIndexOf(QLatin1Char('/')));
                        }
                        known.join(one, two);
                        joins->append({one, two});
                    }
                }
                return true;
            });
        if (!answered) {
            out.m_unanswered.insert(it.key());
            continue;
        }
        for (const auto &[one, two] : std::as_const(*joins))
            out.join(one, two);
    }
    return out;
}

QString FilePlaces::unansweredFolder(const QString &local) const
{
    if (m_unanswered.isEmpty())
        return {};
    for (QString at = SharedData::normalize(local); !at.isEmpty(); at = parentOf(at))
        if (m_unanswered.contains(at))
            return at;
    return {};
}

void FilePlaces::join(const QString &one, const QString &two)
{
    // A drive in two pools joins them too, so what is joined is what each goes by already.
    QList<QPair<QString, QString>> pairs{{one, two}};
    while (!pairs.isEmpty()) {
        const auto [first, second] = pairs.takeLast();
        QString from = resolved(first);
        QString to = resolved(second);
        if (from == to)
            continue;
        // Always to the shorter, or the first of two as long, whatever is below them: each step
        // of resolved() then goes down, and it can't go round.
        if (from.size() < to.size() || (from.size() == to.size() && from < to))
            std::swap(from, to);
        // A folder under it went by a name of its own: the same folder under `to` goes by it.
        for (auto it = m_same.begin(); it != m_same.end();) {
            if (SharedData::isUnder(it.key(), from)) {
                pairs.append({it.key(), it.value()});
                it = m_same.erase(it);
            } else {
                ++it;
            }
        }
        m_same.insert(from, to);
    }
}

QString FilePlaces::resolved(const QString &path) const
{
    if (m_same.isEmpty())
        return path;
    QString key = path;
    for (QString at = key; !at.isEmpty();) {
        const auto same = m_same.constFind(at);
        if (same == m_same.constEnd()) {
            at = parentOf(at);
            continue;
        }
        key = with(*same, restOf(key, at)); // shorter, or earlier: join()
        at = key;
    }
    return key;
}

QString FilePlaces::key(const QString &local) const
{
    for (QString at = local; !at.isEmpty(); at = parentOf(at)) {
        const auto found = m_folders.constFind(at);
        if (found != m_folders.constEnd())
            return resolved(with(found->key, restOf(local, at)));
    }
    return local;
}

bool FilePlaces::knows(const QStringList &folders) const
{
    return std::all_of(folders.cbegin(), folders.cend(), [this](const QString &folder) {
        return m_read.contains(SharedData::normalize(folder));
    });
}

bool FilePlaces::acrossPool(const QStringList &folders) const
{
    return std::any_of(folders.cbegin(), folders.cend(), [this](const QString &folder) {
        const auto mine = m_folders.constFind(SharedData::normalize(folder));
        return mine != m_folders.constEnd() &&
               std::any_of(m_folders.cbegin(), m_folders.cend(), [&mine](const Place &other) {
                   return other.mount != mine->mount && (mine->view || other.view);
               });
    });
}

} // namespace omaseed::core
