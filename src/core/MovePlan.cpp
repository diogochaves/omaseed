#include "core/MovePlan.hpp"

#include "core/FileNumbers.hpp"
#include "core/FolderTree.hpp"
#include "core/OtherLibraries.hpp"
#include "core/SharedData.hpp"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QMap>
#include <QSet>

#include <algorithm>

#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace omaseed::core {

namespace {

QString norm(const QString &path)
{
    return SharedData::normalize(path);
}

/// `path` below `parent`, without the separator: "a/b" for "/x/a/b" under "/x".
QString below(const QString &path, const QString &parent)
{
    if (path == parent)
        return {};
    return path.mid(parent == QLatin1String("/") ? 1 : parent.size() + 1);
}

/// `path` with `suffix` (a path below some folder) taken off its end, or "" when it doesn't
/// end with it.
QString strip(const QString &path, const QString &suffix)
{
    if (suffix.isEmpty())
        return path;
    const QString tail = QLatin1Char('/') + suffix;
    if (!path.endsWith(tail))
        return {};
    const QString left = path.left(path.size() - tail.size());
    return left.isEmpty() ? QStringLiteral("/") : left;
}

bool lexists(const QString &path)
{
    struct stat st{};
    return ::lstat(QFile::encodeName(path).constData(), &st) == 0;
}

/// #161: a file's size, or the total of a folder's files (links not followed); -1 when it
/// can't be read, or is a link.
qint64 sizeOfLocal(const QString &path, bool *folder)
{
    const QFileInfo info(path);
    const bool link = info.isSymLink();
    if (folder != nullptr)
        *folder = !link && info.isDir();
    if (link || !info.exists())
        return -1;
    if (!info.isDir())
        return info.size();
    qint64 bytes = 0;
    QDirIterator it(
        path, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        bytes += it.fileInfo().size();
    }
    return bytes;
}

/// #161 (a): whose `target` (a server path) is: the torrent of `torrents` whose content is at
/// it, inside it or around it. `known` turns false when a torrent without a subfolder, whose
/// files `files` doesn't have, saves where it could be one of them; its hash goes in `need`.
QString ownerOf(const QString &target,
                const QList<Torrent> &torrents,
                const QHash<QString, QStringList> &files,
                bool *known,
                QSet<QString> *need)
{
    *known = true;
    const auto related = [&target](const QString &path) {
        return path == target || SharedData::isUnder(path, target) ||
               SharedData::isUnder(target, path);
    };
    for (const Torrent &torrent : torrents) {
        const QString save = SharedData::normalize(torrent.savePath);
        const QString content = SharedData::normalize(torrent.contentPath);
        if (!content.isEmpty() && content != save) {
            if (related(content))
                return torrent.name;
            continue;
        }
        // Added without a subfolder: its files lie loose in its save path.
        if (save.isEmpty() || !related(save))
            continue;
        const auto listed = files.constFind(torrent.hash);
        if (listed == files.cend()) {
            *known = false;
            need->insert(torrent.hash);
            continue;
        }
        for (const QString &file : *listed) {
            if (related(FolderTree::join(save, SharedData::normalize(file))))
                return torrent.name;
        }
    }
    return {};
}

/// DECISIONS C61 FT1: whether `item`'s whole copy is already at its target. Called once M8
/// found something there; sets `item.found` and, for Same, the files and sizes noted (FT3).
/// `here` maps a server path to this machine's ("" unseen).
void compareCopy(MovePlan::Item &item,
                 const Torrent &torrent,
                 const MovePlan::Input &input,
                 bool seesDisks,
                 const std::function<QString(const QString &)> &here,
                 QSet<QString> *needFiles)
{
    using Found = MovePlan::Item::Found;
    item.found = Found::None;
    // The case is for finished data: an incomplete torrent keeps today's line.
    if (torrent.progress < 1.0)
        return;
    const QString source = seesDisks ? here(item.from) : QString();
    const QString target = seesDisks ? here(item.to) : QString();
    if (source.isEmpty() || target.isEmpty() || !input.disk.stat) {
        item.found = Found::CannotCompare; // a folder by its name is there; no sizes from here
        return;
    }
    const auto listed = input.contents.constFind(torrent.hash);
    if (listed == input.contents.cend()) {
        if (!input.readsContents)
            return; // no list to be had: today's line
        needFiles->insert(torrent.hash);
        item.found = Found::Pending;
        return;
    }
    QList<ContentFile> wanted;
    QList<ContentFile> padding;
    for (const ContentFile &file : *listed) {
        if (file.priority && *file.priority == 0)
            continue; // skipped: not required (C50 GT2)
        if (FileNumbers::isPadding(file.path, file.size)) {
            padding << file;
            continue;
        }
        if (file.progress < 1.0)
            return; // not complete after all: today's line
        wanted << file;
    }
    if (wanted.isEmpty())
        return;
    // #404: Deluge never writes padding. Transmission does, and its check reads it: there at the
    // source, it is as wanted at the target, and goes from the source with the rest.
    for (const ContentFile &file : std::as_const(padding)) {
        if (input.disk.stat(source + QLatin1Char('/') + file.path) == file.size)
            wanted << file;
    }
    // Every file at its full size at the source too: the old copy is deleted on the strength
    // of this find (FT3).
    if (!LocateCheck::check(wanted, source, input.disk.stat).all())
        return;
    const LocateCheck::Result there = LocateCheck::check(wanted, target, input.disk.stat);
    item.wantedFiles = there.files;
    if (there.all()) {
        item.found = Found::Same;
        item.foundFiles = there.found;
        item.copyFiles = wanted;
        item.copyBytes = 0;
        for (const ContentFile &file : std::as_const(wanted))
            item.copyBytes += file.size;
        return;
    }
    int present = 0;
    qint64 presentBytes = 0;
    for (const ContentFile &file : std::as_const(wanted)) {
        const std::optional<qint64> size = input.disk.stat(target + QLatin1Char('/') + file.path);
        if (!size.has_value())
            continue;
        ++present;
        presentBytes += *size;
        if (*size != file.size && item.differs.isEmpty()) {
            item.differs = file.path;
            item.differsThere = *size;
            item.differsHere = file.size;
        }
    }
    // Nothing of it there, or only empty files (an earlier failed copy's leftovers, #161, that
    // C28 replaces): no candidate at all; a copy needs real content (#330's gate).
    if (present == 0 || presentBytes == 0) {
        item.differs.clear();
        return;
    }
    if (present == int(wanted.size())) {
        item.found = Found::Differs;
        item.foundFiles = there.found;
    } else {
        item.found = Found::Partly;
        item.foundFiles = present;
    }
}

/// DECISIONS C85 RC3: whether a target is the server's own folder on this machine. A folder of
/// that path here may be another machine's, or not the one a container calls by it, so it takes
/// both proofs together (Input::checksTargets); whatever is missing says No.
class SeenTargets
{
public:
    enum class Seen {
        No,
        Pending, ///< a file list or the server's reading is still to come
        Yes,
    };

    SeenTargets(const MovePlan::Input &input, QSet<QString> *needFiles)
        : m_input(input)
        , m_needFiles(needFiles)
    {}

    Seen of(const QString &folder)
    {
        const auto known = m_seen.constFind(folder);
        if (known != m_seen.cend())
            return *known;
        const Seen seen = look(folder);
        m_seen.insert(folder, seen);
        return seen;
    }
    const QSet<QString> &needRoom() const { return m_needRoom; }

private:
    static constexpr int kProofs = 3;      ///< torrents looked for in a folder, the newest
    static constexpr int kProofFiles = 64; ///< files of each

    Seen look(const QString &folder)
    {
        const FreeSpaceProbe *probe = m_input.probe;
        if (probe == nullptr || folder.isEmpty() || !m_input.disk.exists || !m_input.disk.stat)
            return Seen::No;
        const QString here = probe->nameHere(folder);
        if (here.isEmpty())
            return Seen::No;
        if (!m_input.disk.exists(here)) {
            // Not there, in a folder that is the server's: nothing is there to replace. One that
            // holds torrents and isn't here is a drive not mounted here.
            const QString parent = FolderTree::parentOf(folder);
            if (holdsSome(folder) || parent.isEmpty() || parent == folder ||
                probe->nameHere(parent) != FolderTree::parentOf(here))
                return Seen::No;
            return of(parent);
        }
        const QList<const Torrent *> proofs = savedIn(folder);
        if (proofs.isEmpty())
            return Seen::No;
        bool pending = false;
        const auto room = m_input.targetRoom.constFind(folder);
        if (room == m_input.targetRoom.cend()) {
            if (!m_input.readsContents)
                return Seen::No;
            m_needRoom.insert(folder);
            pending = true;
        } else if (norm(room->second) != folder || !probe->agreesHere(folder, room->first)) {
            return Seen::No;
        }
        for (const Torrent *torrent : proofs) {
            const auto listed = m_input.contents.constFind(torrent->hash);
            if (listed == m_input.contents.cend()) {
                if (!m_input.readsContents)
                    return Seen::No;
                m_needFiles->insert(torrent->hash);
                pending = true;
                continue;
            }
            QList<ContentFile> wanted;
            for (ContentFile file : *listed) {
                if (file.size <= 0 || (file.priority && *file.priority == 0) ||
                    FileNumbers::isPadding(file.path, file.size))
                    continue;
                file.progress = 1.0; // it is complete now, whenever the list was read
                wanted << file;
                if (wanted.size() == kProofFiles)
                    break;
            }
            if (!LocateCheck::check(wanted, here, m_input.disk.stat).all())
                return Seen::No;
        }
        return pending ? Seen::Pending : Seen::Yes;
    }

    /// Whether a torrent of the server's has data in `folder` or below it.
    bool holdsSome(const QString &folder) const
    {
        return std::any_of(
            m_input.torrents.cbegin(), m_input.torrents.cend(), [&folder](const Torrent &torrent) {
                return torrent.completed > 0 && SharedData::isUnder(norm(torrent.savePath), folder);
            });
    }

    /// The complete torrents saved in `folder` itself whose files should be there, newest first.
    QList<const Torrent *> savedIn(const QString &folder) const
    {
        QList<const Torrent *> out;
        for (const Torrent &torrent : m_input.torrents) {
            if (torrent.progress >= 1.0 && torrent.completed > 0 &&
                (torrent.status.phase == TorrentPhase::Seeding ||
                 torrent.status.phase == TorrentPhase::Stopped) &&
                norm(torrent.savePath) == folder)
                out << &torrent;
        }
        std::sort(out.begin(), out.end(), [](const Torrent *a, const Torrent *b) {
            return a->completionOn != b->completionOn ? a->completionOn > b->completionOn
                                                      : a->hash < b->hash;
        });
        return out.mid(0, kProofs);
    }

    const MovePlan::Input &m_input;
    QSet<QString> *m_needFiles;
    QSet<QString> m_needRoom;
    QHash<QString, Seen> m_seen;
};

MoveDisk::Access canWriteAs(const QString &localTarget, const QString &ownerOf)
{
    struct stat owner{};
    if (::stat(QFile::encodeName(ownerOf).constData(), &owner) != 0)
        return MoveDisk::Access::Unknown;

    QString at = QDir::cleanPath(localTarget);
    struct stat st{};
    while (::stat(QFile::encodeName(at).constData(), &st) != 0) {
        const QString up = QFileInfo(at).path();
        if (up == at)
            return MoveDisk::Access::Unknown;
        at = up;
    }
    if (!S_ISDIR(st.st_mode))
        return MoveDisk::Access::No;
    struct statvfs fs{};
    if (::statvfs(QFile::encodeName(at).constData(), &fs) == 0 && (fs.f_flag & ST_RDONLY))
        return MoveDisk::Access::No;

    const uid_t uid = owner.st_uid;
    if (uid == ::geteuid())
        return ::access(QFile::encodeName(at).constData(), W_OK | X_OK) == 0 ? MoveDisk::Access::Yes
                                                                             : MoveDisk::Access::No;
    if (uid == 0)
        return MoveDisk::Access::Yes;
    if (st.st_uid == uid)
        return (st.st_mode & S_IWUSR) && (st.st_mode & S_IXUSR) ? MoveDisk::Access::Yes
                                                                : MoveDisk::Access::No;
    // The owner's groups, when this machine knows the owner by name.
    bool inGroup = false;
    if (const passwd *pw = ::getpwuid(uid)) {
        int count = 64;
        QList<gid_t> groups(count);
        if (::getgrouplist(pw->pw_name, pw->pw_gid, groups.data(), &count) < 0) {
            groups.resize(count);
            ::getgrouplist(pw->pw_name, pw->pw_gid, groups.data(), &count);
        }
        groups.resize(std::max(0, count));
        inGroup = groups.contains(st.st_gid);
    } else {
        // A container's user this machine has no name for: only its own group is known.
        inGroup = owner.st_gid == st.st_gid;
    }
    if (inGroup)
        return (st.st_mode & S_IWGRP) && (st.st_mode & S_IXGRP) ? MoveDisk::Access::Yes
                                                                : MoveDisk::Access::No;
    return (st.st_mode & S_IWOTH) && (st.st_mode & S_IXOTH) ? MoveDisk::Access::Yes
                                                            : MoveDisk::Access::No;
}

/// #131: what the writing check of `folder` (a server path) looked at: the folder, or the
/// nearest existing folder above it, found through `local` and `exists`.
MovePlan::WriteCheck writeCheckOf(const QString &folder,
                                  MoveDisk::Access access,
                                  const std::function<QString(const QString &)> &local,
                                  const MoveDisk &disk)
{
    MovePlan::WriteCheck check{folder, QString(), access};
    if (!disk.exists)
        return check;
    QString at = folder;
    while (!at.isEmpty()) {
        const QString here = local(at);
        if (here.isEmpty())
            return check;
        if (disk.exists(here))
            break;
        const QString up = FolderTree::parentOf(at);
        if (up == at)
            return check;
        at = up;
    }
    if (!at.isEmpty() && at != folder)
        check.madeIn = at;
    return check;
}

/// C28 (#176): the file goes only if it is still what the plan saw, an empty regular file;
/// lstat, so a link to an empty file is never followed.
bool removeEmptyFile(const QString &path)
{
    struct stat st{};
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
        return false;
    if (!S_ISREG(st.st_mode) || st.st_size != 0)
        return false;
    return ::unlink(QFile::encodeName(path).constData()) == 0;
}

} // namespace

MoveDisk MoveDisk::real()
{
    MoveDisk disk;
    disk.exists = lexists;
    disk.sizeOf = sizeOfLocal;
    disk.canWrite = canWriteAs;
    disk.removeEmpty = removeEmptyFile;
    disk.stat = LocateCheck::statLocal;
    return disk;
}

bool MovePlan::isReplaceable(const Item &item)
{
    return item.kind == Item::Kind::LeftOut && item.thereBytes == 0 && !item.thereIsFolder &&
           item.thereOwnerKnown && item.thereOwner.isEmpty() && !item.why.isEmpty();
}

QStringList MovePlan::replaceable() const
{
    QStringList out;
    for (const Item &item : m_items) {
        if (isReplaceable(item) && !out.contains(item.why))
            out << item.why;
    }
    return out;
}

QString MovePlan::commonFolder(const QStringList &paths)
{
    QString common;
    bool first = true;
    for (const QString &one : paths) {
        const QString path = norm(one);
        if (path.isEmpty())
            continue;
        if (first) {
            common = path;
            first = false;
            continue;
        }
        while (!common.isEmpty() && common != QLatin1String("/") &&
               !SharedData::isUnder(path, common))
            common = FolderTree::parentOf(common);
        if (common.isEmpty())
            common = QStringLiteral("/");
    }
    return common;
}

MovePlan MovePlan::make(const Input &input)
{
    MovePlan plan;
    plan.m_selection = !input.hashes.isEmpty();
    plan.m_rule = plan.m_selection ? input.rule : Rule::KeepPlaces;
    const QSet<QString> chosen(input.hashes.cbegin(), input.hashes.cend());
    QString rootIn = input.root;
    if (plan.m_selection) {
        QSet<QString> saves;
        for (const Torrent &torrent : input.torrents) {
            if (chosen.contains(torrent.hash) && !norm(torrent.savePath).isEmpty())
                saves.insert(norm(torrent.savePath));
        }
        plan.m_savePaths = QStringList(saves.cbegin(), saves.cend());
        plan.m_savePaths.sort();
        // L5: "keep their places below ROOT", ROOT their deepest common folder.
        if (rootIn.isEmpty())
            rootIn = commonFolder(plan.m_savePaths);
    }
    plan.m_root = norm(rootIn);
    plan.m_newPath = norm(input.newPath);
    const QString &root = plan.m_root;
    const QString &to = plan.m_newPath;
    const bool eachOwn = plan.m_selection && plan.m_rule == Rule::EachOwn;

    if (plan.m_selection) {
        if (to.isEmpty() && !eachOwn)
            plan.m_blocker = Blocker::NoPath;
    } else if (to.isEmpty()) {
        plan.m_blocker = Blocker::NoPath;
    } else if (to == root) {
        plan.m_blocker = Blocker::SameFolder;
    } else if (SharedData::isUnder(to, root)) {
        plan.m_blocker = Blocker::InsideTheFolder;
    }

    const FreeSpaceProbe *probe = input.probe;
    plan.m_seesDisks = probe != nullptr && probe->seesServerDisks();
    const auto local = [&](const QString &serverPath) {
        return plan.m_seesDisks ? probe->localPathFor(serverPath) : QString();
    };
    const bool newPathAboveRoot = !to.isEmpty() && SharedData::isUnder(root, to);

    QHash<QString, const Torrent *> byHash;
    for (const Torrent &torrent : input.torrents)
        byHash.insert(torrent.hash, &torrent);

    QList<SharedDataRow> rows;
    QList<Item> moving;
    QList<Item> others;
    QSet<QString> needFiles;
    for (const Torrent &torrent : input.torrents) {
        const QString save = norm(torrent.savePath);
        const QString content = norm(torrent.contentPath);
        rows << SharedDataRow{
            torrent.hash, torrent.savePath, torrent.contentPath, torrent.completed};
        if (plan.m_selection) {
            if (!chosen.contains(torrent.hash) || save.isEmpty())
                continue;
            Item item;
            item.hash = torrent.hash;
            item.name = torrent.name;
            item.from = save;
            item.bytes = std::max<qint64>(0, torrent.completed);
            item.fullBytes = std::max(item.bytes, torrent.size);
            item.autoTmm = torrent.autoTmm;
            item.category = torrent.category;
            item.whenDone = !torrent.downloadPath.isEmpty() &&
                            SharedData::normalize(torrent.downloadPath) != save;
            switch (plan.m_rule) {
            case Rule::OneFolder:
                item.to = to;
                break;
            case Rule::KeepPlaces:
                item.to = to.isEmpty() || root.isEmpty() ? QString()
                                                         : FolderTree::targetFor(save, root, to);
                break;
            case Rule::EachOwn:
                item.to = norm(input.targets.value(torrent.hash));
                break;
            }
            if (eachOwn) {
                // L11: one moved since by something else stays where it is now.
                const auto at = input.expectedAt.constFind(torrent.hash);
                if (at != input.expectedAt.cend() && norm(*at) != save) {
                    item.kind = Item::Kind::MovedSince;
                    item.why = save;
                    others << item;
                    continue;
                }
                if (item.to.isEmpty())
                    continue;
            }
            if (!item.to.isEmpty() && item.to == save) {
                item.kind = Item::Kind::AlreadyThere;
                others << item;
                continue;
            }
            if (!item.to.isEmpty() && !content.isEmpty() && content != save &&
                (item.to == content || SharedData::isUnder(item.to, content))) {
                item.kind = Item::Kind::IntoItself;
                item.why = content;
                others << item;
                continue;
            }
            moving << item;
            continue;
        }
        if (save.isEmpty() || root.isEmpty())
            continue;

        Item item;
        item.hash = torrent.hash;
        item.name = torrent.name;
        item.from = save;
        item.bytes = std::max<qint64>(0, torrent.completed);
        item.fullBytes = std::max(item.bytes, torrent.size);
        item.autoTmm = torrent.autoTmm;
        item.category = torrent.category;
        item.whenDone =
            !torrent.downloadPath.isEmpty() && SharedData::normalize(torrent.downloadPath) != save;
        const bool noRoot = content.isEmpty() || content == save;

        if (SharedData::isUnder(save, root)) {
            item.to = to.isEmpty() ? QString() : FolderTree::targetFor(save, root, to);
            moving << item;
            continue;
        }
        if (!to.isEmpty() && !newPathAboveRoot && SharedData::isUnder(save, to)) {
            item.kind = Item::Kind::AlreadyThere;
            others << item;
            continue;
        }
        if (!SharedData::isUnder(root, save))
            continue; // elsewhere in the library

        // Saved above the folder: does it hold files in it?
        const QString rel = below(root, save);
        if (!noRoot) {
            if (content == root) {
                // Its root folder is the folder: it goes along, under the same name.
                const QString parent = to.isEmpty() ? QString() : strip(to, rel);
                if (!to.isEmpty() && parent.isEmpty()) {
                    item.kind = Item::Kind::Spans;
                    item.why = content;
                    others << item;
                } else {
                    item.kind = Item::Kind::PulledIn;
                    item.to = parent;
                    moving << item;
                }
            } else if (SharedData::isUnder(root, content)) {
                item.kind = Item::Kind::Spans; // its content holds the whole folder
                item.why = content;
                others << item;
            }
            continue;
        }
        const auto files = input.files.constFind(torrent.hash);
        if (files == input.files.cend()) {
            needFiles.insert(torrent.hash);
            continue;
        }
        int inside = 0;
        for (const QString &file : *files)
            inside += SharedData::isUnder(norm(file), rel) ? 1 : 0;
        if (inside == 0)
            continue;
        const QString parent = to.isEmpty() ? QString() : strip(to, rel);
        if (inside == files->size() && (to.isEmpty() || !parent.isEmpty())) {
            item.kind = Item::Kind::PulledIn;
            item.to = parent;
            moving << item;
        } else {
            item.kind = Item::Kind::Spans;
            item.why = root;
            others << item;
        }
    }

    // Shared data among the ones that move: they move together (docs/26, #28). A sharer from
    // outside that the walk above didn't take in spans the folder.
    QStringList movingHashes;
    for (const Item &item : std::as_const(moving))
        movingHashes << item.hash;
    const SharedData::Result shared =
        SharedData::find(movingHashes, rows, input.files, input.placeOf);
    plan.m_sharedInside = shared.inside;
    for (const QString &hash : shared.needFiles)
        needFiles.insert(hash);
    QSet<QString> listed;
    for (const Item &item : std::as_const(others))
        listed.insert(item.hash);
    // A selection's sharers outside it are the shared-data guard's question (#28), not the
    // plan's.
    if (plan.m_selection)
        plan.m_sharedOutside = shared.outside;
    for (const QString &hash : plan.m_selection ? QStringList() : shared.outside) {
        const Torrent *torrent = byHash.value(hash);
        if (listed.contains(hash) || torrent == nullptr)
            continue;
        Item item;
        item.hash = hash;
        item.name = torrent->name;
        item.from = norm(torrent->savePath);
        item.bytes = torrent->completed;
        item.kind = Item::Kind::Spans;
        item.why = norm(torrent->contentPath);
        others << item;
    }

    // M8: a file already at a torrent's target. Here when this machine sees the server's
    // disks; else in the folders qBittorrent listed (C16 L13, #102).
    const bool checkTargets = !plan.m_seesDisks && input.checksTargets;
    const bool askServer = !plan.m_seesDisks && !checkTargets && input.serverLists;
    SeenTargets targetsHere(input, &needFiles);
    bool targetUnseen = false;
    bool targetPending = false;
    plan.m_namesCheck = plan.m_seesDisks    ? NamesCheck::Here
                        : input.serverLists ? NamesCheck::Server
                                            : NamesCheck::Cannot;
    QSet<QString> needListings;
    bool failed = false;
    bool namesNeedFiles = false;
    if ((plan.m_seesDisks && input.disk.exists) || askServer || checkTargets) {
        for (Item &item : moving) {
            const Torrent *torrent = byHash.value(item.hash);
            if (torrent == nullptr || item.to.isEmpty())
                continue;
            if (checkTargets) {
                const SeenTargets::Seen seen = targetsHere.of(item.to);
                targetUnseen = targetUnseen || seen == SeenTargets::Seen::No;
                targetPending = targetPending || seen == SeenTargets::Seen::Pending;
                if (seen != SeenTargets::Seen::Yes)
                    continue;
            }
            const QString save = norm(torrent->savePath);
            const QString content = norm(torrent->contentPath);
            QStringList targets;
            if (!content.isEmpty() && content != save) {
                targets << FolderTree::join(item.to, below(content, save));
            } else if (const auto files = input.files.constFind(item.hash);
                       files != input.files.cend()) {
                for (const QString &file : *files)
                    targets << FolderTree::join(item.to, norm(file));
            } else {
                needFiles.insert(item.hash);
                namesNeedFiles = true;
            }
            // A list the server didn't give names nothing to look for.
            if (targets.isEmpty())
                targetUnseen = true;
            for (const QString &target : std::as_const(targets)) {
                bool there = false;
                if (plan.m_seesDisks || checkTargets) {
                    const QString here = checkTargets ? probe->nameHere(target) : local(target);
                    there = !here.isEmpty() && input.disk.exists(here);
                } else {
                    const QString folder = FolderTree::parentOf(target);
                    const auto listed = input.serverFolders.constFind(folder);
                    if (listed == input.serverFolders.cend()) {
                        needListings.insert(folder);
                        continue;
                    }
                    if (listed->state == ServerFolder::State::Unsupported)
                        plan.m_namesCheck = NamesCheck::Cannot;
                    else if (listed->state == ServerFolder::State::Failed)
                        failed = true;
                    there = listed->has(FolderTree::baseName(target));
                }
                if (there) {
                    item.kind = Item::Kind::LeftOut;
                    item.why = target;
                    // #161 (a): the line says what is there and whose it is, so a leftover
                    // (an empty file of an earlier failed copy) reads as one.
                    if (plan.m_seesDisks && input.disk.sizeOf)
                        item.thereBytes = input.disk.sizeOf(local(target), &item.thereIsFolder);
                    item.thereOwner = ownerOf(
                        target, input.torrents, input.files, &item.thereOwnerKnown, &needFiles);
                    if (!item.thereOwner.isEmpty())
                        item.thereOwnerKnown = true;
                    // C61 FT1: unless its whole copy is there already.
                    compareCopy(item, *torrent, input, plan.m_seesDisks, local, &needFiles);
                    // Another torrent's data that isn't this one's whole copy is that
                    // torrent's, not a copy of this one that differs: #161's line says whose.
                    if ((item.found == Item::Found::Differs || item.found == Item::Found::Partly) &&
                        !item.thereOwner.isEmpty()) {
                        item.found = Item::Found::None;
                        item.differs.clear();
                    }
                    if (item.found == Item::Found::Same)
                        item.kind = Item::Kind::UseCopy;
                    break;
                }
            }
        }
    }
    if (askServer && plan.m_namesCheck == NamesCheck::Server) {
        if (!needListings.isEmpty() || namesNeedFiles)
            plan.m_namesCheck = NamesCheck::Pending;
        else if (failed)
            plan.m_namesCheck = NamesCheck::Cannot;
    }
    if (checkTargets) {
        plan.m_namesCheck = targetPending || namesNeedFiles ? NamesCheck::Pending
                            : targetUnseen                  ? NamesCheck::Cannot
                                                            : NamesCheck::Here;
        const QSet<QString> &rooms = targetsHere.needRoom();
        plan.m_needRoom = QStringList(rooms.cbegin(), rooms.cend());
        plan.m_needRoom.sort();
    }
    plan.m_needListings = QStringList(needListings.cbegin(), needListings.cend());
    plan.m_needListings.sort();

    // C61 FT6: a torrent using the copy there leaves its source copy to whoever still uses it:
    // a sharer outside the move, or one in it that doesn't use the copy there (it stays, or
    // the move carries that copy). Nothing on disk splits, so no `splits-shared` for it.
    QHash<QString, Item::Kind> kindOf;
    for (const Item &item : std::as_const(moving))
        kindOf.insert(item.hash, item.kind);
    for (Item &item : moving) {
        item.otherServers = input.usedElsewhere.value(item.hash);
        if (item.kind != Item::Kind::UseCopy)
            continue;
        QStringList users = shared.outsideOf.value(item.hash);
        for (const QStringList &group : std::as_const(shared.inside)) {
            if (!group.contains(item.hash))
                continue;
            for (const QString &hash : group) {
                if (hash != item.hash && kindOf.value(hash) != Item::Kind::UseCopy)
                    users << hash;
            }
        }
        for (const QString &hash : std::as_const(users)) {
            const Torrent *torrent = byHash.value(hash);
            if (torrent != nullptr && !item.sharedWith.contains(torrent->name))
                item.sharedWith << torrent->name;
        }
        for (const QString &server : std::as_const(item.otherServers))
            item.sharedWith << OtherLibraries::torrentOn(server);
        item.keepSource = !item.sharedWith.isEmpty();
    }

    // M12: smallest first, then by name.
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    const auto bySize = [&collator](const Item &a, const Item &b) {
        if (a.bytes != b.bytes)
            return a.bytes < b.bytes;
        return collator.compare(a.name, b.name) < 0;
    };
    std::stable_sort(moving.begin(), moving.end(), bySize);
    QList<Item> going;
    for (const Item &item : std::as_const(moving)) {
        // C61 FT2: a copy already there takes no room and no place in the waves.
        if (item.kind == Item::Kind::LeftOut || item.kind == Item::Kind::UseCopy)
            others << item;
        else
            going << item;
    }
    std::stable_sort(others.begin(), others.end(), [&collator](const Item &a, const Item &b) {
        if (a.kind != b.kind)
            return int(a.kind) < int(b.kind);
        return collator.compare(a.name, b.name) < 0;
    });
    plan.m_items = going + others;

    // #426: files that several of the ones that go have are on the disk once. Only their lists
    // tell which; past kSharedLists torrents none is asked for, and each counts whole.
    constexpr int kSharedLists = 200;
    QSet<QString> goingHashes;
    for (const Item &item : std::as_const(going))
        goingHashes.insert(item.hash);
    int asked = 0;
    for (const QStringList &group : std::as_const(shared.inside)) {
        QStringList together;
        for (const QString &hash : group) {
            if (goingHashes.contains(hash))
                together << hash;
        }
        asked += int(together.size());
        if (together.size() < 2 || !input.readsContents || asked > kSharedLists)
            continue;
        for (const QString &hash : std::as_const(together)) {
            if (!input.contents.contains(hash))
                needFiles.insert(hash);
        }
    }
    plan.countSharedOnce(input);

    QMap<QPair<QString, QString>, int> paths;
    for (const Item &item : std::as_const(plan.m_items).first(going.size())) {
        plan.m_torrentBytes += item.bytes - item.sharedBytes;
        if (const Torrent *torrent = byHash.value(item.hash)) {
            plan.m_sizeOfTorrents += torrent->size - item.sharedFullBytes;
            plan.m_partial += torrent->completed < torrent->size ? 1 : 0;
        }
        ++paths[{item.from, item.to}];
    }
    for (auto it = paths.cbegin(); it != paths.cend(); ++it)
        plan.m_pathRows << PathRow{it.key().first, it.key().second, it.value()};
    plan.m_bytesToMove = plan.m_torrentBytes + std::max<qint64>(0, input.looseBytes);
    plan.m_needFiles = QStringList(needFiles.cbegin(), needFiles.cend());
    plan.m_needFiles.sort();

    // DECISIONS C61 FT2: a plan of copies already there only still moves: each is pointed at
    // its copy and rechecked (the job, when the move's spec says `useCopies`).
    const bool copies = std::any_of(others.cbegin(), others.cend(), [](const Item &item) {
        return item.kind == Item::Kind::UseCopy;
    });
    if (plan.m_blocker == Blocker::None && going.isEmpty() && !copies) {
        const bool allThere = plan.m_selection && !others.isEmpty() &&
                              std::all_of(others.cbegin(), others.cend(), [](const Item &item) {
                                  return item.kind == Item::Kind::AlreadyThere;
                              });
        plan.m_blocker = allThere ? Blocker::AllThere : Blocker::NothingToMove;
    }
    plan.m_lowDiskThreshold = input.lowDiskThreshold;
    if (plan.m_selection) {
        if (!to.isEmpty() || eachOwn) {
            plan.roomForEach(input);
            plan.landingsFor(input);
        }
        return plan;
    }
    if (to.isEmpty())
        return plan;

    // M5: room.
    if (probe != nullptr) {
        const FreeSpaceProbe::Answer there = probe->answer(to);
        // Read here on both sides: answer() gives the server's own figure for its default
        // folder, which names no drive (#388; C56 RF7 for the landings).
        if (plan.m_seesDisks)
            plan.m_sameDrive =
                FreeSpaceProbe::sameDrive(probe->answerLocal(root), probe->answerLocal(to));
        if (there.source != FreeSpaceProbe::Source::Unknown) {
            plan.m_bytesFree = there.bytesFree;
            plan.m_drive = there.where;
            plan.m_freeReadHere = there.source == FreeSpaceProbe::Source::Local;
            plan.m_freeReadOnServer = there.source == FreeSpaceProbe::Source::Server;
        }
    }
    plan.m_bytesFreeAfter = plan.m_bytesFree < 0 ? -1 : plan.m_bytesFree - plan.m_bytesToMove;
    if (plan.m_sameDrive) {
        plan.m_room = Check::Ok;
    } else if (plan.m_bytesFree < 0) {
        plan.m_room = Check::Unknown;
    } else if (plan.m_bytesFree - plan.m_bytesToMove < input.lowDiskThreshold) {
        plan.m_room = Check::Block;
        if (plan.m_blocker == Blocker::None)
            plan.m_blocker = Blocker::NoRoom;
    } else {
        plan.m_room = Check::Ok;
    }
    plan.landingsFor(input);

    // M6: writable, as the owner of the folder's files. The local check can be wrong both
    // ways (a container's user), so No is a warning: the first torrent goes alone and answers.
    if (plan.m_seesDisks && input.disk.canWrite) {
        const QString target = local(to);
        const QString source = local(root);
        if (!target.isEmpty() && !source.isEmpty()) {
            const MoveDisk::Access access = input.disk.canWrite(target, source);
            plan.m_writeChecks << writeCheckOf(to, access, local, input.disk);
            switch (access) {
            case MoveDisk::Access::Yes:
                plan.m_writable = Check::Ok;
                break;
            case MoveDisk::Access::No:
                plan.m_writable = Check::Warn;
                break;
            case MoveDisk::Access::Unknown:
                plan.m_writable = Check::Unknown;
                break;
            }
        }
    }
    return plan;
}

void MovePlan::countSharedOnce(const Input &input)
{
    // A file counts with the first item that has it, at one place going to one place. Never less
    // than is there: a file one of them has in part counts whole for the other, and a list that
    // says more than the torrent's own count (read before a check, say) shares nothing.
    QSet<QString> together;
    for (const QStringList &group : std::as_const(m_sharedInside))
        together.unite(QSet<QString>(group.cbegin(), group.cend()));
    QSet<QString> onDisk;
    QSet<QString> landing;
    for (Item &item : m_items) {
        const auto listed = input.contents.constFind(item.hash);
        if (!together.contains(item.hash) || listed == input.contents.cend())
            continue;
        QHash<QString, qint64> whole;
        QHash<QString, qint64> wanted;
        qint64 wholeBytes = 0;
        qint64 wantedBytes = 0;
        for (const ContentFile &file : *listed) {
            if (file.size <= 0 || (file.priority && *file.priority == 0))
                continue; // a skipped file isn't in the torrent's counts
            const QString key = FolderTree::join(item.from, norm(file.path)) + QChar(0x1f) +
                                FolderTree::join(item.to, norm(file.path));
            wanted.insert(key, file.size);
            wantedBytes += file.size;
            if (file.progress >= 1.0) {
                whole.insert(key, file.size);
                wholeBytes += file.size;
            }
        }
        const auto count = [](const QHash<QString, qint64> &files, QSet<QString> &counted) {
            qint64 bytes = 0;
            for (auto it = files.cbegin(); it != files.cend(); ++it) {
                if (counted.contains(it.key()))
                    bytes += it.value();
                else
                    counted.insert(it.key());
            }
            return bytes;
        };
        if (wholeBytes <= item.bytes)
            item.sharedBytes = count(whole, onDisk);
        if (wantedBytes <= std::max(item.bytes, item.fullBytes))
            item.sharedFullBytes = count(wanted, landing);
    }
}

qint64 MovePlan::bytesOnDisk() const
{
    qint64 bytes = 0;
    for (const Item &item : m_items)
        bytes += item.bytes - item.sharedBytes;
    return bytes;
}

void MovePlan::landingsFor(const Input &input)
{
    // #325: what lands on each drive at full size. M5's room counts bytes on disk, what the
    // move itself writes; an incomplete torrent then grows there to its size (pre-allocated at
    // once when the engine allocates), so an agent's plan is checked on that.
    m_landings.clear();
    const FreeSpaceProbe *probe = input.probe;
    QMap<QString, Landing> by;
    for (Item &item : m_items) {
        if ((item.kind != Item::Kind::Move && item.kind != Item::Kind::PulledIn) ||
            item.to.isEmpty())
            continue;
        FreeSpaceProbe::Answer there;
        if (probe != nullptr) {
            there = probe->answer(item.to);
            // C56 RF7: read here on both sides, so the server's default folder (answered by its
            // own figure) is a drive too.
            if (m_seesDisks) {
                const FreeSpaceProbe::Answer here = probe->answerLocal(item.to);
                item.drive = here.where;
                item.rename = FreeSpaceProbe::sameDrive(probe->answerLocal(item.from), here);
                if (item.rename)
                    continue; // it grows where it already is
            }
        }
        const bool known = there.source != FreeSpaceProbe::Source::Unknown;
        const QString key = known && !there.where.isEmpty() ? there.where : item.to;
        Landing &landing = by[key];
        landing.drive = key;
        landing.bytes += item.bytes - item.sharedBytes;
        landing.fullBytes += std::max(item.bytes, item.fullBytes) - item.sharedFullBytes;
        landing.growing += item.fullBytes > item.bytes ? 1 : 0;
        landing.hashes << item.hash;
        if (known)
            landing.bytesFree = landing.bytesFree < 0
                                    ? there.bytesFree
                                    : std::min(landing.bytesFree, there.bytesFree);
    }
    for (const Landing &landing : std::as_const(by))
        m_landings << landing;
}

void MovePlan::roomForEach(const Input &input)
{
    // M5 and M6 for a selection: its torrents may come from several drives and, moving back,
    // go to several. Room is read per destination drive, and a torrent renamed on its own
    // drive needs none; the line names the drive with the least left after.
    const FreeSpaceProbe *probe = input.probe;
    const auto local = [this, probe](const QString &serverPath) {
        return m_seesDisks ? probe->localPathFor(serverPath) : QString();
    };
    struct Drive
    {
        qint64 bytes = 0;
        qint64 free = -1;
        bool local = false;
        bool server = false;
    };
    QMap<QString, Drive> drives;
    bool unknown = false;
    bool allSame = true;
    bool any = false;
    QMap<QString, QString> writes; // target → a source, for M6
    for (const Item &item : std::as_const(m_items)) {
        if (item.kind != Item::Kind::Move && item.kind != Item::Kind::PulledIn)
            continue;
        any = true;
        if (writes.size() < 16 && !writes.contains(item.to))
            writes.insert(item.to, item.from);
        if (probe == nullptr) {
            unknown = true;
            allSame = false;
            continue;
        }
        const FreeSpaceProbe::Answer there = probe->answer(item.to);
        QString name = there.where;
        if (m_seesDisks) {
            const FreeSpaceProbe::Answer here = probe->answerLocal(item.to);
            if (FreeSpaceProbe::sameDrive(probe->answerLocal(item.from), here))
                continue; // a rename
            name = here.where;
        } else if (there.source == FreeSpaceProbe::Source::Default &&
                   probe->answer(item.from).source == FreeSpaceProbe::Source::Default) {
            // Both ends in the server's default folder: most likely a rename, but nothing here
            // can tell, so it isn't what blocks the move.
            unknown = true;
            allSame = false;
            continue;
        }
        // #388: the server's default folder, whose figure comes with no drive.
        if (name.isEmpty())
            name = probe->defaultSavePath();
        allSame = false;
        if (there.source == FreeSpaceProbe::Source::Unknown) {
            unknown = true;
            continue;
        }
        Drive &drive = drives[name];
        drive.bytes += item.bytes - item.sharedBytes;
        drive.free = drive.free < 0 ? there.bytesFree : std::min(drive.free, there.bytesFree);
        drive.local = drive.local || there.source == FreeSpaceProbe::Source::Local;
        drive.server = there.source == FreeSpaceProbe::Source::Server;
    }
    m_sameDrive = any && allSame;
    QString worst;
    for (auto it = drives.cbegin(); it != drives.cend(); ++it) {
        const qint64 after = it->free - it->bytes;
        if (worst.isEmpty() || after < drives.value(worst).free - drives.value(worst).bytes)
            worst = it.key();
    }
    if (drives.size() > 1) {
        for (auto it = drives.cbegin(); it != drives.cend(); ++it)
            m_drives << DriveRoom{it.key(), it->bytes, it->free};
        std::stable_sort(m_drives.begin(), m_drives.end(), [](const auto &a, const auto &b) {
            return a.bytesFree - a.bytes < b.bytesFree - b.bytes;
        });
    }
    if (!worst.isEmpty()) {
        const Drive drive = drives.value(worst);
        m_drive = worst;
        m_bytesFree = drive.free;
        m_bytesFreeAfter = drive.free - drive.bytes;
        m_freeReadHere = drive.local;
        m_freeReadOnServer = drive.server;
    }
    if (m_sameDrive) {
        m_room = Check::Ok;
    } else if (!worst.isEmpty() && m_bytesFreeAfter < input.lowDiskThreshold) {
        m_room = Check::Block;
        if (m_blocker == Blocker::None)
            m_blocker = Blocker::NoRoom;
    } else if (unknown || worst.isEmpty()) {
        m_room = Check::Unknown;
    } else {
        m_room = Check::Ok;
    }

    if (!m_seesDisks || !input.disk.canWrite || writes.isEmpty())
        return;
    bool no = false;
    bool notKnown = false;
    for (auto it = writes.cbegin(); it != writes.cend(); ++it) {
        const QString target = local(it.key());
        const QString source = local(it.value());
        if (target.isEmpty() || source.isEmpty()) {
            notKnown = true;
            continue;
        }
        const MoveDisk::Access access = input.disk.canWrite(target, source);
        m_writeChecks << writeCheckOf(it.key(), access, local, input.disk);
        switch (access) {
        case MoveDisk::Access::Yes:
            break;
        case MoveDisk::Access::No:
            no = true;
            break;
        case MoveDisk::Access::Unknown:
            notKnown = true;
            break;
        }
    }
    m_writable = no ? Check::Warn : notKnown ? Check::Unknown : Check::Ok;
}

QStringList MovePlan::toMove() const
{
    QStringList out;
    for (const Item &item : m_items) {
        if (item.kind == Item::Kind::Move || item.kind == Item::Kind::PulledIn)
            out << item.hash;
    }
    return out;
}

const MovePlan::Item *MovePlan::item(const QString &hash) const
{
    for (const Item &one : m_items) {
        if (one.hash == hash)
            return &one;
    }
    return nullptr;
}

QStringList MovePlan::leftOut() const
{
    return hashesOf(Item::Kind::LeftOut);
}

QStringList MovePlan::hashesOf(Item::Kind kind) const
{
    QStringList out;
    for (const Item &item : m_items) {
        if (item.kind == kind)
            out << item.hash;
    }
    return out;
}

QStringList MovePlan::autoManaged() const
{
    QStringList out;
    for (const Item &item : m_items) {
        if (item.autoTmm && (item.kind == Item::Kind::Move || item.kind == Item::Kind::PulledIn))
            out << item.hash;
    }
    return out;
}

QStringList MovePlan::movingWhenDone() const
{
    QStringList out;
    for (const Item &item : m_items) {
        if (item.whenDone && (item.kind == Item::Kind::Move || item.kind == Item::Kind::PulledIn))
            out << item.hash;
    }
    return out;
}

QStringList MovePlan::autoManagedCategories() const
{
    QStringList out;
    for (const Item &item : m_items) {
        if (item.autoTmm && (item.kind == Item::Kind::Move || item.kind == Item::Kind::PulledIn) &&
            !item.category.isEmpty() && !out.contains(item.category))
            out << item.category;
    }
    out.sort();
    return out;
}

} // namespace omaseed::core
