// MoveController's sheet half (board 42 S1–S3, board 43 Q1–Q4, P1, S1, E2; DECISIONS C15,
// C16): what a move would do, worded, before anything is sent. The job half is in
// MoveController.cpp.

#include "ui/app/MoveController.hpp"

#include "ui/app/MoveWords.hpp"

#include "core/CategoryModel.hpp"
#include "core/ErrorWords.hpp"
#include "core/FileOwnership.hpp"
#include "core/Format.hpp"
#include "core/FreeSpace.hpp"
#include "core/LandingFiles.hpp"
#include "core/OtherLibraries.hpp"
#include "core/SharedData.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/EngineClient.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QLocale>
#include <QSet>
#include <QThreadPool>

#include <algorithm>

namespace omaseed::app {

using core::FolderTree;
using core::MoveDisk;
using core::MoveJob;
using core::MovePlan;
using core::SharedData;
using namespace movewords;

namespace {

/// The loose files' walk is read again when it is older than this (S1 is read again on every
/// change of the field, and the files beside a folder don't change that fast).
constexpr qint64 kWalkFreshSeconds = 60;

/// A line a selection's quiet sheet keeps even when every check passed (C16 L3, L13).
QVariantMap always(QVariantMap line)
{
    line.insert(QStringLiteral("always"), true);
    return line;
}

/// A selection going to several drives, each named (L5, L11): "20 MB to /tmp, 30 GB free;
/// 5 MB to /home, 100 GB free". "" for one drive.
QString perDrive(const MovePlan &plan)
{
    QStringList parts;
    for (const MovePlan::DriveRoom &room : plan.drives())
        parts << MoveController::tr("%1 to %2, %3 free")
                     .arg(core::Format::size(room.bytes),
                          room.drive,
                          core::Format::size(std::max<qint64>(0, room.bytesFree)));
    return parts.join(QStringLiteral("; "));
}

/// DECISIONS C61 FT1 (board 72 §6): the difference a complete torrent's copy at its target
/// shows, in the left-out line's words; "" when it was no candidate (today's line then).
QString differenceWords(const MovePlan::Item &item)
{
    switch (item.found) {
    case MovePlan::Item::Found::Differs:
        return MoveController::tr("its files there differ (%1 of %2 at their sizes; \"%3\" is %4 "
                                  "there, %5 here)")
            .arg(QString::number(item.foundFiles),
                 QString::number(item.wantedFiles),
                 FolderTree::baseName(item.differs),
                 core::Format::size(item.differsThere),
                 core::Format::size(item.differsHere));
    case MovePlan::Item::Found::Partly:
        return MoveController::tr("%1 of its %2 files are there")
            .arg(QString::number(item.foundFiles), QString::number(item.wantedFiles));
    case MovePlan::Item::Found::CannotCompare:
        return MoveController::tr("%1 is already in %2, and omaseed can't compare sizes there "
                                  "from here")
            .arg(FolderTree::baseName(item.why), FolderTree::parentOf(item.why));
    default:
        return {};
    }
}

/// differenceWords()'s code, as `do move` and the agents' guide name it.
QString differenceCode(const MovePlan::Item &item)
{
    switch (item.found) {
    case MovePlan::Item::Found::Differs:
        return QStringLiteral("differs-at-destination");
    case MovePlan::Item::Found::Partly:
        return QStringLiteral("partly-at-destination");
    case MovePlan::Item::Found::CannotCompare:
        return QStringLiteral("cannot-compare");
    default:
        return {};
    }
}

/// DECISIONS C61 FT7 (board 72 §6): the sheet's lines for the copies already there. One
/// accent line (kind "copies") saying what happens to them, which carries FT4's tick: `tick`
/// (some source copy can go), `tickOn` and `tickOff` (its words either way), `tickNote`. Then
/// FT6: a torrent whose source copy a torrent that stays still uses (yellow), and a copy there
/// another torrent already owns (a fact). None without copies.
/// `unsure`: MoveController::copiesUnsure().
QVariantList copyLines(const MovePlan &plan, const QString &newPath, const QString &unsure)
{
    QVariantList out;
    const QStringList hashes = plan.useCopy();
    if (hashes.isEmpty())
        return out;
    QString to = newPath;
    QStringList froms;
    int files = 0;
    qint64 bytes = 0;
    int deletes = 0;
    QStringList sharing;
    QStringList owned;
    for (const QString &hash : hashes) {
        const MovePlan::Item *item = plan.item(hash);
        if (item == nullptr)
            continue;
        if (to.isEmpty())
            to = item->to;
        if (!item->sharedWith.isEmpty())
            sharing << hash;
        if (!item->thereOwner.isEmpty())
            owned << hash;
        if (item->keepSource)
            continue;
        ++deletes;
        files += int(item->copyFiles.size());
        bytes += item->copyBytes;
        if (!froms.contains(item->from))
            froms << item->from;
    }
    // Each from its own place (a move back): their common folder names them.
    const QString from = froms.size() == 1 ? froms.constFirst() : MovePlan::commonFolder(froms);
    const int count = int(hashes.size());
    QVariantMap line = always(check(
        QStringLiteral("copies"),
        counted(count,
                MoveController::tr("%1 already in %2, the same names and sizes: it is pointed "
                                   "there and rechecked. Nothing is copied for it."),
                MoveController::tr("%1 already in %2, the same names and sizes: each is pointed "
                                   "there and rechecked. Nothing is copied for them."))
            .arg(to),
        QString(),
        hashes));
    if (deletes > 0) {
        const QString filesText =
            counted(files, MoveController::tr("%1 file"), MoveController::tr("%1 files")) +
            QStringLiteral(", ") + core::Format::size(bytes);
        line.insert(QStringLiteral("tick"), true);
        line.insert(QStringLiteral("tickOn"),
                    deletes == 1
                        ? MoveController::tr("then delete its copy in %1 (%2), once it checks")
                              .arg(from, filesText)
                        : MoveController::tr("then delete their copies in %1 (%2), each once it "
                                             "checks")
                              .arg(from, filesText));
        line.insert(QStringLiteral("tickOff"),
                    deletes == 1 ? MoveController::tr("then delete its copy in %1 · off: both "
                                                      "copies stay, listed in the summary")
                                       .arg(from)
                                 : MoveController::tr("then delete their copies in %1 · off: both "
                                                      "copies stay, listed in the summary")
                                       .arg(from));
        line.insert(QStringLiteral("tickNote"),
                    MoveController::tr("Only their own files, at their sizes; files no torrent "
                                       "owns stay. A copy that doesn't check is pointed back, both "
                                       "kept."));
    }
    out << line;
    if (!unsure.isEmpty())
        out << always(check(QStringLiteral("warn"), unsure));
    for (const QString &hash : std::as_const(sharing)) {
        const MovePlan::Item *item = plan.item(hash);
        out << always(check(
            QStringLiteral("warn"),
            (item->sharedWith.size() == 1
                 ? MoveController::tr("%1 shares its files with a torrent that stays (%2): it uses "
                                      "the copy there; its copy in %3 stays for the other.")
                 : MoveController::tr("%1 shares its files with torrents that stay (%2): it uses "
                                      "the copy there; its copy in %3 stays for the others."))
                .arg(item->name, item->sharedWith.join(QStringLiteral(", ")), item->from),
            QString(),
            {hash}));
    }
    for (const QString &hash : std::as_const(owned)) {
        const MovePlan::Item *item = plan.item(hash);
        out << always(check(QStringLiteral("fact"),
                            MoveController::tr("%1's copy in %2 is %3's too: they share it from "
                                               "then on.")
                                .arg(item->name, item->to, item->thereOwner),
                            QString(),
                            {hash}));
    }
    return out;
}

/// DECISIONS C61 FT7: the copies already there as an agent's answer lists them (#330's C1):
/// [{hash, name, from, to, files, bytes, deletes, sharedWith, thereOwner}]. `deletes` is false
/// where a torrent that stays keeps the source copy (FT6); the move's `keepSource` keeps all.
QVariantList copyWords(const MovePlan &plan)
{
    QVariantList out;
    for (const QString &hash : plan.useCopy()) {
        const MovePlan::Item *item = plan.item(hash);
        if (item == nullptr)
            continue;
        out << QVariantMap{{QStringLiteral("hash"), item->hash},
                           {QStringLiteral("name"), item->name},
                           {QStringLiteral("from"), item->from},
                           {QStringLiteral("to"), item->to},
                           {QStringLiteral("files"), int(item->copyFiles.size())},
                           {QStringLiteral("bytes"), item->copyBytes},
                           {QStringLiteral("deletes"), !item->keepSource},
                           {QStringLiteral("sharedWith"), item->sharedWith},
                           {QStringLiteral("thereOwner"), item->thereOwner}};
    }
    return out;
}

/// #324: every torrent of a selection the plan doesn't move, each with why as a code and in
/// words: [{hash, name, why, message}]. A requested hash the plan has no item for (no save path,
/// no target of its own) is said too, so nothing is dropped silently.
QVariantList leftOutWords(const MovePlan &plan, const QStringList &requested)
{
    QVariantList out;
    QSet<QString> seen;
    for (const MovePlan::Item &item : plan.items()) {
        seen.insert(item.hash);
        QString why;
        QString message;
        switch (item.kind) {
        case MovePlan::Item::Kind::Move:
        case MovePlan::Item::Kind::PulledIn:
            continue;
        // DECISIONS C61 FT2: a copy already there isn't left out: it is pointed at and rechecked
        // (`copies`, copyWords()).
        case MovePlan::Item::Kind::UseCopy:
            continue;
        case MovePlan::Item::Kind::LeftOut: {
            // DECISIONS C61 FT1: a complete torrent compared with what is there names the
            // difference.
            message = differenceWords(item);
            if (!message.isEmpty()) {
                why = differenceCode(item);
                break;
            }
            why = QStringLiteral("exists-at-destination");
            const QString what = core::ErrorWords::whatIsThere(
                item.thereBytes, item.thereIsFolder, item.thereOwnerKnown, item.thereOwner);
            message = (item.thereIsFolder ? MoveController::tr("its folder %1 is already in %2")
                                          : MoveController::tr("a file %1 is already in %2"))
                          .arg(FolderTree::baseName(item.why), FolderTree::parentOf(item.why));
            if (!what.isEmpty())
                message += QStringLiteral(" (%1)").arg(what);
            message += MoveController::tr(": move it aside, move, then merge it back");
            break;
        }
        case MovePlan::Item::Kind::AlreadyThere:
            why = QStringLiteral("already-there");
            message = MoveController::tr("already at %1").arg(item.from);
            break;
        case MovePlan::Item::Kind::Spans:
            why = QStringLiteral("spans");
            message = MoveController::tr("its files span %1: it stays").arg(item.why);
            break;
        case MovePlan::Item::Kind::MovedSince:
            why = QStringLiteral("moved-since");
            message =
                MoveController::tr("moved since by something else: it stays at %1").arg(item.why);
            break;
        case MovePlan::Item::Kind::IntoItself:
            why = QStringLiteral("into-itself");
            message = MoveController::tr("it would go inside its own folder %1").arg(item.why);
            break;
        }
        out << QVariantMap{{QStringLiteral("hash"), item.hash},
                           {QStringLiteral("name"), item.name},
                           {QStringLiteral("why"), why},
                           {QStringLiteral("message"), message}};
    }
    for (const QString &hash : requested) {
        if (seen.contains(hash))
            continue;
        seen.insert(hash);
        out << QVariantMap{{QStringLiteral("hash"), hash},
                           {QStringLiteral("name"), QString()},
                           {QStringLiteral("why"), QStringLiteral("no-place")},
                           {QStringLiteral("message"),
                            MoveController::tr("omaseed knows no place to move it to")}};
    }
    return out;
}

/// #325: each destination drive with what lands there at full size and what it has:
/// [{drive, bytes, fullBytes, growing, free, keep, hashes}], free -1 unknown.
QVariantList landingWords(const MovePlan &plan)
{
    QVariantList out;
    for (const MovePlan::Landing &landing : plan.landings())
        out << QVariantMap{{QStringLiteral("drive"), landing.drive},
                           {QStringLiteral("bytes"), landing.bytes},
                           {QStringLiteral("fullBytes"), landing.fullBytes},
                           {QStringLiteral("growing"), landing.growing},
                           {QStringLiteral("free"), landing.bytesFree},
                           {QStringLiteral("keep"), plan.lowDiskThreshold()},
                           {QStringLiteral("hashes"), landing.hashes}};
    return out;
}

/// Where the room's figure comes from, under its line: this machine, the server for that
/// folder (C25 K23, "by Transmission's count"), or the server's default drive.
QString roomSource(const MovePlan &plan, const QString &server, const QString &engine)
{
    if (plan.freeReadHere())
        return MoveController::tr("read on this machine, which sees %1's disks").arg(server);
    if (plan.freeReadOnServer())
        return MoveController::tr("by %1's count, read on %2").arg(engine, server);
    return MoveController::tr("%1's own figure for its default drive").arg(engine);
}

/// The folders a plan's room is read for: its new path, or each torrent's target.
QStringList roomFolders(const MovePlan &plan, const QString &newPath)
{
    QStringList folders;
    if (!newPath.isEmpty())
        folders << newPath;
    for (const MovePlan::Item &item : plan.items()) {
        if ((item.kind == MovePlan::Item::Kind::Move ||
             item.kind == MovePlan::Item::Kind::PulledIn) &&
            !folders.contains(item.to) && folders.size() < 8)
            folders << item.to;
    }
    return folders;
}

/// "/tmp and /home", "/a, /b and /c".
QString driveNames(const MovePlan &plan)
{
    QStringList names;
    for (const MovePlan::DriveRoom &room : plan.drives())
        names << room.drive;
    const QString last = names.takeLast();
    return names.isEmpty()
               ? last
               : MoveController::tr("%1 and %2").arg(names.join(QStringLiteral(", ")), last);
}

/// #131: the writing check's subject, the destination folders the check looked at (only those
/// answering No when `failed`): "/a", "/a and 2 more". `madeIn` gets the folder a missing one
/// will be made in, when there is exactly one; "" otherwise. Empty when nothing was checked.
QString writeFolders(const MovePlan &plan, bool failed, QString *madeIn)
{
    QList<MovePlan::WriteCheck> checks;
    for (const MovePlan::WriteCheck &check : plan.writeChecks()) {
        if (!failed || check.access == MoveDisk::Access::No)
            checks << check;
    }
    *madeIn = QString();
    if (checks.isEmpty())
        return {};
    if (checks.size() == 1) {
        *madeIn = checks.constFirst().madeIn;
        return checks.constFirst().folder;
    }
    return MoveController::tr("%1 and %n more", nullptr, int(checks.size() - 1))
        .arg(checks.constFirst().folder);
}

/// The drive plan.drive() names: what goes there, -1 when it is the only one.
qint64 bytesToDrive(const MovePlan &plan)
{
    for (const MovePlan::DriveRoom &room : plan.drives()) {
        if (room.drive == plan.drive())
            return room.bytes;
    }
    return -1;
}

} // namespace

// ---- the sheet (S1–S3) ----------------------------------------------------------------------

QStringList MoveController::ownedLocalPaths() const
{
    // M9: a file is a torrent's when it lies under the torrent's content path, or is one of
    // the files of a torrent added without a subfolder. Every torrent's content path counts
    // (a torrent saved elsewhere may still have its folder in this one).
    QStringList owned;
    if (m_hooks.probe == nullptr)
        return owned;
    const QHash<QString, QStringList> alsoAt =
        m_job == nullptr ? QHash<QString, QStringList>() : m_job->filesAlsoAt();
    for (const core::Torrent &torrent : library()) {
        const QString save = SharedData::normalize(torrent.savePath);
        const QString content = SharedData::normalize(torrent.contentPath);
        if (!content.isEmpty() && content != save) {
            QStringList at{content};
            for (const QString &to : alsoAt.value(torrent.hash))
                at << core::LandingFiles::contentAt(save, content, to);
            for (const QString &path : std::as_const(at))
                if (const QString local = m_hooks.probe->localPathFor(path); !local.isEmpty())
                    owned << local;
            continue;
        }
        // One saved elsewhere by its text may be here by another path (#397): scanLoose().
        for (const QString &at : QStringList{save} + alsoAt.value(torrent.hash))
            for (const QString &file : m_files.value(torrent.hash)) {
                const QString local = m_hooks.probe->localPathFor(FolderTree::join(at, file));
                if (!local.isEmpty())
                    owned << local;
            }
    }
    return owned;
}

MoveController::LooseAsk MoveController::looseAsk(const QString &folder,
                                                  const QDateTime &since) const
{
    LooseAsk ask;
    ask.folder = folder;
    ask.owned = ownedLocalPaths();
    ask.folders << folder;
    if (m_hooks.probe == nullptr)
        return ask;
    for (const core::Torrent &torrent : library()) {
        const QString save = m_hooks.probe->localPathFor(torrent.savePath);
        if (save.isEmpty())
            continue;
        ask.folders << save;
        if (SharedData::normalize(torrent.contentPath) == SharedData::normalize(torrent.savePath) &&
            (!m_files.contains(torrent.hash) || m_filesUnread.contains(torrent.hash) ||
             m_filesAt.value(torrent.hash) < since))
            ask.unlisted.insert(torrent.hash, SharedData::normalize(save));
    }
    // C85 RC1: what another saved server's torrents use there is no more loose than these.
    if (m_hooks.otherUsers) {
        for (const core::OwnershipTorrent &other : m_hooks.otherUsers()) {
            ask.folders << other.savePath;
            if (!other.filesKnown)
                ask.owned << other.contentPath;
            for (const core::OwnershipFile &file : other.files)
                ask.owned << FolderTree::join(other.savePath, file.path);
        }
    }
    ask.folders.removeDuplicates();
    return ask;
}

MoveController::LooseAnswer MoveController::walkLoose(const LooseAsk &ask, const QDateTime &now)
{
    using core::LooseFiles;
    constexpr auto kAge = std::chrono::minutes(15);
    LooseAnswer answer;
    answer.places = core::FilePlaces::read(ask.folders);
    answer.result = LooseFiles::scan(ask.folder, ask.owned, now, kAge, {}, answer.places);
    // A pool shows a drive's files as its own: only the files tell (FilePlaces).
    if (answer.result.loose > 0 && answer.places.acrossPool({ask.folder})) {
        QStringList loose;
        for (const core::LooseFile &file : std::as_const(answer.result.files))
            if (file.verdict == core::LooseFile::Verdict::Loose)
                loose << file.path;
        answer.places = core::FilePlaces::read(ask.folders, loose);
        answer.result = LooseFiles::scan(ask.folder, ask.owned, now, kAge, {}, answer.places);
    }
    const QString folder = SharedData::normalize(ask.folder);
    const auto meets = [](const QString &a, const QString &b) {
        return SharedData::isUnder(a, b) || SharedData::isUnder(b, a);
    };
    for (auto it = ask.unlisted.cbegin(); it != ask.unlisted.cend(); ++it)
        if (meets(it.value(), folder) ||
            meets(answer.places.key(it.value()), answer.places.key(folder)))
            answer.unlisted << it.key();
    if (!answer.unlisted.isEmpty())
        answer.result.complete = false;
    return answer;
}

bool MoveController::canAsk() const
{
    return m_hooks.engine != nullptr && m_hooks.engine->client() != nullptr;
}

void MoveController::fetchFiles(const QStringList &hashes, const QDateTime &since)
{
    if (!canAsk())
        return;
    for (const QString &hash : hashes) {
        if (m_filesPending.contains(hash) ||
            (m_files.contains(hash) && (!since.isValid() || m_filesAt.value(hash) >= since)))
            continue;
        m_filesPending.insert(hash);
        const QString server = m_serverId;
        const QDateTime asked = now();
        QPointer<MoveController> self(this);
        m_hooks.engine->client()->files(hash)->then(
            this,
            [self, hash, server, asked](const core::Result<QList<core::ContentFile>> &result) {
                if (self.isNull() || self->m_serverId != server)
                    return;
                self->m_filesPending.remove(hash);
                QStringList names;
                QList<core::ContentFile> contents;
                if (!result.isError()) {
                    contents = result.value();
                    for (const core::ContentFile &file : std::as_const(contents))
                        names << file.path;
                }
                // C61 FT1: an unreadable list compares nothing (no copy is used on it).
                self->m_contents.insert(hash, contents);
                // An unreadable list is an empty one, and nothing in the folder is loose then
                // (#376, scanLoose()): any file there could be this torrent's.
                self->m_files.insert(hash, names);
                self->m_filesAt.insert(hash, asked);
                if (result.isError())
                    self->m_filesUnread.insert(hash);
                else
                    self->m_filesUnread.remove(hash);
                ++self->m_planRevision;
                Q_EMIT self->planChanged();
                if (!self.isNull() && self->m_carryWait == CarryWait::Lists &&
                    self->m_filesPending.isEmpty())
                    self->onCarryWanted();
            });
    }
}

QStringList MoveController::ownedServerPaths(const QString &root) const
{
    // M9, as ownedLocalPaths() but as the server writes them (C16 L13).
    QStringList owned;
    const QString normalRoot = SharedData::normalize(root);
    for (const core::Torrent &torrent : library()) {
        const QString save = SharedData::normalize(torrent.savePath);
        const QString content = SharedData::normalize(torrent.contentPath);
        if (!content.isEmpty() && content != save) {
            owned << content;
            continue;
        }
        if (!SharedData::isUnder(save, normalRoot) && !SharedData::isUnder(normalRoot, save))
            continue;
        for (const QString &file : m_files.value(torrent.hash))
            owned << FolderTree::join(save, file);
    }
    return owned;
}

QStringList MoveController::foldersToList(const QString &root) const
{
    // The folder, every save path below it, and the folders between.
    const QString normalRoot = SharedData::normalize(root);
    QSet<QString> folders{normalRoot};
    for (const core::Torrent &torrent : library()) {
        QString folder = SharedData::normalize(torrent.savePath);
        while (!folder.isEmpty() && folder != normalRoot &&
               SharedData::isUnder(folder, normalRoot) && !folders.contains(folder)) {
            folders.insert(folder);
            folder = FolderTree::parentOf(folder);
        }
    }
    QStringList out(folders.cbegin(), folders.cend());
    out.sort();
    return out;
}

core::LooseFiles::OnServer MoveController::looseOnServer(const QString &root) const
{
    return core::LooseFiles::onServer(
        root, foldersToList(root), m_serverFolders, ownedServerPaths(root));
}

void MoveController::fetchListings(const QStringList &folders)
{
    if (!m_serverLists || m_hooks.engine == nullptr || m_hooks.engine->client() == nullptr)
        return;
    for (const QString &folder : folders) {
        if (folder.isEmpty() || m_listingsPending.contains(folder))
            continue;
        m_listingsPending.insert(folder);
        const QString server = m_serverId;
        QPointer<MoveController> self(this);
        m_hooks.engine->client()->folderContent(folder)->then(
            this, [self, folder, server](const core::Result<core::ServerFolder> &result) {
                if (self.isNull() || self->m_serverId != server)
                    return;
                self->m_listingsPending.remove(folder);
                core::ServerFolder listed;
                if (!result.isError())
                    listed = result.value();
                if (listed.state == core::ServerFolder::State::Unsupported)
                    self->m_serverLists = false;
                // A listing read again that fails keeps the one it had.
                if (listed.state != core::ServerFolder::State::Failed ||
                    !self->m_serverFolders.contains(folder))
                    self->m_serverFolders.insert(folder, listed);
                self->m_serverFoldersAt.insert(folder, self->now());
                ++self->m_planRevision;
                Q_EMIT self->planChanged();
            });
    }
}

void MoveController::fetchRoom(const QStringList &folders)
{
    // C25 K23: an engine that reads any folder's free space is asked for the destinations,
    // where this machine can't see the disks; a reading a minute old is asked again behind
    // it. Not while the engine is busy moving (K22): the question would wait behind the copy.
    if (!m_features.roomOnServer || m_hooks.engine == nullptr ||
        m_hooks.engine->client() == nullptr || !m_hooks.engine->client()->busyMoving().isEmpty() ||
        (m_hooks.probe != nullptr && m_hooks.probe->seesServerDisks()))
        return;
    for (const QString &folder : folders) {
        if (folder.isEmpty() || m_roomPending.contains(folder))
            continue;
        const auto at = m_serverRoomAt.constFind(folder);
        if (at != m_serverRoomAt.cend() && at.value().secsTo(now()) < kWalkFreshSeconds)
            continue;
        m_roomPending.insert(folder);
        const QString server = m_serverId;
        QPointer<MoveController> self(this);
        m_hooks.engine->client()->freeSpace(folder)->then(
            this, [self, folder, server](const core::Result<core::FreeSpaceAt> &result) {
                if (self.isNull() || self->m_serverId != server)
                    return;
                self->m_roomPending.remove(folder);
                self->m_serverRoomAt.insert(folder, self->now());
                if (!result.isError() && result.value().bytesFree >= 0) {
                    self->m_serverRoom.insert(folder,
                                              {result.value().bytesFree, result.value().path});
                    self->m_serverRoomUnread.remove(folder);
                } else {
                    self->m_serverRoomUnread.insert(folder);
                }
                ++self->m_planRevision;
                Q_EMIT self->planChanged();
            });
    }
}

bool MoveController::roomPending(const QStringList &folders) const
{
    return std::any_of(folders.cbegin(), folders.cend(), [this](const QString &folder) {
        return m_roomPending.contains(folder) && !m_serverRoom.contains(folder);
    });
}

core::FreeSpaceProbe MoveController::planProbe() const
{
    core::FreeSpaceProbe probe = m_hooks.probe != nullptr ? *m_hooks.probe : core::FreeSpaceProbe();
    probe.setServerReadings(m_serverRoom);
    return probe;
}

void MoveController::checkTargets(MovePlan::Input *input) const
{
    if (!defaultFolderMissing() || !m_features.roomOnServer || !canAsk())
        return;
    // While a job's copy runs the server answers nothing (K22): a move asked for now waits behind
    // that job, and is checked when its turn comes (replan()).
    if (m_job != nullptr && m_job->isActive() && !m_hooks.engine->client()->busyMoving().isEmpty())
        return;
    input->checksTargets = true;
    for (auto at = m_serverRoomAt.cbegin(); at != m_serverRoomAt.cend(); ++at) {
        if (at.value().secsTo(now()) >= kWalkFreshSeconds)
            continue; // fetchRoom() asks again
        input->targetRoom.insert(at.key(),
                                 m_serverRoomUnread.contains(at.key())
                                     ? QPair<qint64, QString>(-1, QString())
                                     : m_serverRoom.value(at.key()));
    }
}

void MoveController::scanLoose(const QString &root)
{
    if (m_hooks.probe == nullptr || !m_hooks.probe->seesServerDisks())
        return;
    const QString local = m_hooks.probe->localPathFor(root);
    if (local.isEmpty())
        return;
    LooseWalk &walk = m_loose[root];
    if (walk.running)
        return;
    if (walk.at.isValid() && walk.at.secsTo(now()) < kWalkFreshSeconds && walk.local == local)
        return;
    walk.root = root;
    walk.local = local;
    walk.running = true;
    const QDateTime at = now();
    const QDateTime since = at.addSecs(-kWalkFreshSeconds);
    const LooseAsk ask = looseAsk(local, since);
    const int serial = ++m_walkSerial;
    QPointer<MoveController> self(this);
    QThreadPool::globalInstance()->start([self, root, ask, at, since, serial]() {
        LooseAnswer answer = walkLoose(ask, at);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, root, answer = std::move(answer), at, since, serial]() {
                if (self.isNull())
                    return;
                auto found = self->m_loose.find(root);
                if (found == self->m_loose.end() || serial < self->m_walkSerial - 64)
                    return;
                found->running = false;
                found->places = answer.places;
                QStringList need;
                bool cameIn = false; // while this walk ran, which began without it
                for (const QString &hash : answer.unlisted) {
                    if (!self->m_files.contains(hash) || self->m_filesAt.value(hash) < since)
                        need << hash;
                    else if (!self->m_filesUnread.contains(hash))
                        cameIn = true;
                }
                if (!need.isEmpty() && self->canAsk()) {
                    // Walked again once they are in (planChanged asks for the plan again).
                    found->at = QDateTime();
                    self->fetchFiles(need, since);
                    return;
                }
                if (cameIn) {
                    found->at = QDateTime();
                    self->scanLoose(root);
                    return;
                }
                found->at = at;
                found->result = answer.result;
                ++self->m_planRevision;
                Q_EMIT self->planChanged();
                ++self->m_revision;
                Q_EMIT self->changed();
            },
            Qt::QueuedConnection);
    });
}

MovePlan MoveController::makePlan(const QString &root, const QString &newPath, bool carry) const
{
    MovePlan::Input input;
    input.torrents = library();
    input.root = root;
    input.newPath = newPath;
    input.files = m_files;
    input.contents = m_contents;
    input.readsContents = m_hooks.engine != nullptr && m_hooks.engine->client() != nullptr;
    const core::FreeSpaceProbe probe = planProbe();
    input.probe = m_hooks.probe != nullptr ? &probe : nullptr;
    input.serverFolders = m_serverFolders;
    // With no client to ask (a demo, a test), the server can't list either.
    input.serverLists =
        m_serverLists && m_hooks.engine != nullptr && m_hooks.engine->client() != nullptr;
    if (m_hooks.lowDiskBytes)
        input.lowDiskThreshold = m_hooks.lowDiskBytes();
    checkTargets(&input);
    const auto walk = m_loose.constFind(SharedData::normalize(root));
    const bool walked = walk != m_loose.cend() && !walk->running;
    QStringList inFolder;
    for (const core::Torrent &torrent : std::as_const(input.torrents))
        if (SharedData::isUnder(SharedData::normalize(torrent.savePath), root) ||
            SharedData::isUnder(SharedData::normalize(torrent.contentPath), root))
            inFolder << torrent.hash;
    input.usedElsewhere = usedElsewhere(inFolder, walked ? walk->places : core::FilePlaces());
    if (walked) {
        if (carry)
            input.looseBytes = walk->result.looseBytes;
        // #397: a torrent outside the folder by its text may use the files in it.
        input.placeOf = [this, places = walk->places](const QString &serverPath) {
            const QString local =
                m_hooks.probe == nullptr ? QString() : m_hooks.probe->localPathFor(serverPath);
            return local.isEmpty() ? QString() : places.key(SharedData::normalize(local));
        };
    }
    return MovePlan::make(input);
}

QVariantList MoveController::checkLines(const MovePlan &plan,
                                        const QString &newPath,
                                        const QString &name,
                                        const QString &unsure)
{
    // S1's lines (board 42), for a folder and for a selection (board 43 Q2: word for word).
    const QString server = serverName();
    const QString engine = engineName();
    const bool selection = plan.isSelection();
    QVariantList checks;
    const bool pathOk = plan.blocker() != MovePlan::Blocker::NoPath &&
                        plan.blocker() != MovePlan::Blocker::SameFolder &&
                        plan.blocker() != MovePlan::Blocker::InsideTheFolder;
    if (pathOk) {
        const QString drive = plan.drive().isEmpty() ? FolderTree::parentOf(newPath) : plan.drive();
        // C16 L13: said once, so a remote move never reads as checked as a local one.
        // C25 K23: what runs on the server is what its engine can do there.
        if (!plan.seesDisks()) {
            QString line;
            if (m_features.listFolders && !m_features.roomOnServer) {
                line = tr("omaseed can't see %1's disks. Checked on %1, through %2: files "
                          "already where the torrents go; the first torrent, sent alone, "
                          "answers for writing. Not checked here: room on that drive, writing, "
                          "the age and size of files no torrent owns.")
                           .arg(server, engine);
            } else if (m_features.listFolders) {
                line = tr("omaseed can't see %1's disks. Checked on %1, through %2: room on "
                          "that drive; files already where the torrents go; the first torrent, "
                          "sent alone, answers for writing. Not checked here: writing, the age "
                          "and size of files no torrent owns.")
                           .arg(server, engine);
            } else if (m_features.roomOnServer) {
                line = tr("omaseed can't see %1's disks. Checked on %1, through %2: room on "
                          "that drive; the first torrent, sent alone, answers for writing. Not "
                          "checked here: files already where the torrents go, writing, the files "
                          "no torrent owns.")
                           .arg(server, engine);
            } else {
                line = tr("omaseed can't see %1's disks. Checked on %1, through %2: the first "
                          "torrent, sent alone, answers for writing. Not checked here: room on "
                          "that drive, files already where the torrents go, writing, the files "
                          "no torrent owns.")
                           .arg(server, engine);
            }
            checks << always(check(QStringLiteral("fact"),
                                   line,
                                   tr("a path map in Settings › Servers lets omaseed see them")));
        }
        // M5 and M6, for what goes: with nothing to move there is nothing to say.
        if (!plan.toMove().isEmpty()) {
            // M5: room.
            if (plan.sameDrive()) {
                checks << check(
                    QStringLiteral("ok"),
                    tr("Room. The same drive: each torrent is renamed, nothing is copied."));
            } else {
                const QString what = plan.bytesToMove() > plan.torrentBytes()
                                         ? tr("%1 to move (torrents and loose files)")
                                         : tr("%1 to move");
                const QString toMove = what.arg(core::Format::size(plan.bytesToMove()));
                const QString drives = perDrive(plan);
                const qint64 there = bytesToDrive(plan);
                // DECISIONS C61 FT2 (board 72 §6): a copy already there takes no room.
                const int copies = int(plan.useCopy().size());
                const QString needNone =
                    copies == 0 ? QString()
                                : QLatin1Char(' ') + counted(copies,
                                                             tr("The %1 with a copy there needs "
                                                                "none."),
                                                             tr("The %1 with a copy there need "
                                                                "none."));
                switch (plan.room()) {
                case MovePlan::Check::Ok:
                case MovePlan::Check::Warn:
                    if (!drives.isEmpty()) {
                        checks << check(plan.room() == MovePlan::Check::Ok ? QStringLiteral("ok")
                                                                           : QStringLiteral("warn"),
                                        tr("Room. %1.").arg(drives) + needNone,
                                        roomSource(plan, server, engine));
                        break;
                    }
                    checks << check(plan.room() == MovePlan::Check::Ok ? QStringLiteral("ok")
                                                                       : QStringLiteral("warn"),
                                    tr("Room. %1, %2 free on %3. %4 left after.")
                                            .arg(toMove,
                                                 core::Format::size(plan.bytesFree()),
                                                 drive,
                                                 core::Format::size(
                                                     std::max<qint64>(0, plan.bytesFreeAfter()))) +
                                        needNone,
                                    roomSource(plan, server, engine));
                    break;
                case MovePlan::Check::Block:
                    checks << check(
                        QStringLiteral("bad"),
                        tr("Not enough room. %1, %2 free on %3, and %4 is kept free.")
                            .arg(there < 0 ? toMove
                                           : tr("%1 to move there").arg(core::Format::size(there)),
                                 core::Format::size(std::max<qint64>(0, plan.bytesFree())),
                                 drive,
                                 core::Format::size(m_hooks.lowDiskBytes ? m_hooks.lowDiskBytes()
                                                                         : 0)));
                    break;
                case MovePlan::Check::Unknown:
                    // K23: an engine that reads the room on the server is being asked.
                    if (m_features.roomOnServer && roomPending(roomFolders(plan, newPath))) {
                        checks << check(QStringLiteral("busy"),
                                        tr("Asking %1 how much room there is where the "
                                           "torrents go…")
                                            .arg(server));
                        break;
                    }
                    checks << check(
                        QStringLiteral("unknown"),
                        tr("Room: can't tell. %1. omaseed can't see %2's disks there.")
                            .arg(toMove, server),
                        tr("a torrent that doesn't fit fails; the job pauses at the first "
                           "\"no space\" from %1")
                            .arg(engine));
                    break;
                }
                // DECISIONS C17 D8: a destination whose driver allocates every file in full.
                const QString fs =
                    m_hooks.probe ? m_hooks.probe->answer(newPath).fileSystem : QString();
                if (core::FileSystems::allocatesInFull(fs))
                    checks << check(QStringLiteral("fact"),
                                    tr("%1: every file of these torrents takes its full size "
                                       "there at once, the parts not downloaded yet too.")
                                        .arg(fs),
                                    tr("a file skipped later keeps that space"));
            }
            // M6: writable. #131: it names the destination folder (as boards 42 and 43 draw
            // it), and the folder a missing one will be made in; the drive only when there
            // is no folder to name.
            QString madeIn;
            switch (plan.writable()) {
            case MovePlan::Check::Ok: {
                const QString folders = writeFolders(plan, false, &madeIn);
                const QString line =
                    folders.isEmpty() ? tr("Writable. %1 is writable by the owner of these files.")
                                            .arg(plan.drives().isEmpty() ? drive : driveNames(plan))
                    : madeIn.isEmpty()
                        ? tr("Writable. %1 is writable by the owner of these files.").arg(folders)
                        : tr("Writable. %1 will be made in %2, which the owner of these files "
                             "can write to.")
                              .arg(folders, madeIn);
                checks << check(QStringLiteral("ok"),
                                line,
                                tr("checked here; %1's own answer comes from the first "
                                   "torrent, which goes alone")
                                    .arg(engine));
                break;
            }
            case MovePlan::Check::Unknown:
                checks << check(
                    QStringLiteral("unknown"),
                    tr("Writable: can't tell here. The first torrent goes alone and answers it."));
                break;
            default: {
                const QString folders = writeFolders(plan, true, &madeIn);
                const QString line =
                    folders.isEmpty()
                        ? tr("Not writable here: the owner of these files can't write to %1.")
                              .arg(plan.drives().isEmpty() ? drive : driveNames(plan))
                    : madeIn.isEmpty()
                        ? tr("Not writable here: the owner of these files can't write to %1.")
                              .arg(folders)
                        : tr("Not writable here: %1 would be made in %2, and the owner of these "
                             "files can't write there.")
                              .arg(folders, madeIn);
                checks << check(QStringLiteral("warn"),
                                line,
                                tr("the check can be wrong for a container's user; the first "
                                   "torrent goes alone and answers it"));
                break;
            }
            }
        }
        // Shared data, pulled in, spans.
        int sharing = 0;
        QStringList sharers;
        for (const QStringList &group : plan.sharedInside()) {
            sharing += int(group.size());
            sharers << group;
        }
        if (sharing > 0 || !plan.pulledIn().isEmpty()) {
            QStringList parts;
            if (sharing > 0)
                parts << (selection ? counted(sharing,
                                              tr("%1 torrent shares files with another of these; "
                                                 "they move together."),
                                              tr("%1 torrents share files with each other; they "
                                                 "move together."))
                                    : counted(sharing,
                                              tr("%1 torrent shares files with others in the "
                                                 "folder; they move together."),
                                              tr("%1 torrents share files with others in the "
                                                 "folder; they move together.")));
            if (!plan.pulledIn().isEmpty())
                parts << counted(
                             int(plan.pulledIn().size()),
                             tr("%1 saved outside has all its files inside %2: it moves too."),
                             tr("%1 saved outside have all their files inside %2: they move too."))
                             .arg(name);
            checks << check(QStringLiteral("ok"),
                            tr("Shared data.") + QLatin1Char(' ') + parts.join(QLatin1Char(' ')),
                            QString(),
                            sharers + plan.pulledIn());
        }
        if (!plan.spans().isEmpty())
            checks << check(
                QStringLiteral("warn"),
                counted(int(plan.spans().size()),
                        tr("%1 spans %2: its files inside would be left without it. It stays."),
                        tr("%1 span %2: their files inside would be left without them. They stay."))
                    .arg(name),
                QString(),
                plan.spans());
        // C85 RC1: what goes is another saved server's too. Assumed: said, nothing held back.
        QStringList elsewhere;
        QStringList servers;
        for (const QString &hash : plan.toMove()) {
            const MovePlan::Item *item = plan.item(hash);
            if (item == nullptr || item->otherServers.isEmpty())
                continue;
            elsewhere << hash;
            servers += item->otherServers;
        }
        servers.sort();
        servers.removeDuplicates();
        if (!elsewhere.isEmpty())
            checks << check(
                QStringLiteral("warn"),
                elsewhere.size() == 1
                    ? tr("A torrent on %1 uses %2's files too: once they move, it no longer finds "
                         "them.")
                          .arg(core::OtherLibraries::namesText(servers),
                               plan.item(elsewhere.constFirst())->name)
                    : tr("Torrents on %1 use the files of %2 of these too: once they move, those "
                         "no longer find them.")
                          .arg(core::OtherLibraries::namesText(servers))
                          .arg(elsewhere.size()),
                QString(),
                elsewhere);
        // M7: automatic management.
        if (!plan.autoManaged().isEmpty()) {
            const QStringList categories = plan.autoManagedCategories();
            checks << check(
                QStringLiteral("warn"),
                counted(
                    int(plan.autoManaged().size()),
                    tr("Automatic management. %1 torrent uses it%2. Moving turns it off for it, as "
                       "qBittorrent does for any set location, and the category still points at "
                       "the old folder."),
                    tr("Automatic management. %1 torrents use it%2. Moving turns it off for them, "
                       "as "
                       "qBittorrent does for any set location, and the category still points at "
                       "the old folder."))
                    .arg(categories.isEmpty()
                             ? QString()
                             : QStringLiteral(" (") +
                                   tr("category %1").arg(categories.join(QStringLiteral(", "))) +
                                   QLatin1Char(')')),
                QString(),
                plan.autoManaged());
        }
        // Board 47 §E on Deluge (assumed): its move turns a torrent's move-when-done off.
        if (m_features.moveEndsWhenDone && !plan.movingWhenDone().isEmpty())
            checks << check(
                QStringLiteral("warn"),
                counted(int(plan.movingWhenDone().size()),
                        tr("Moves when done. %1 torrent goes to another folder when it finishes. "
                           "%2 turns that off for any move it makes: it stays where it goes now."),
                        tr("Moves when done. %1 torrents go to another folder when they finish. "
                           "%2 turns that off for any move it makes: they stay where they go "
                           "now."))
                    .arg(engine),
                QString(),
                plan.movingWhenDone());
        // DECISIONS C61 FT7 (board 72 §6): the copies already there, one accent line with FT4's
        // tick; FT6's sharers that stay, in yellow.
        checks << copyLines(plan, newPath, unsure);
        // M8: left out. DECISIONS C61 FT1: a copy there that isn't the whole torrent at its
        // sizes is named, each with its difference, in a line of its own.
        QStringList leftOut;
        QStringList differ;
        for (const QString &hash : plan.leftOut()) {
            const MovePlan::Item *item = plan.item(hash);
            const bool named = item != nullptr && (item->found == MovePlan::Item::Found::Differs ||
                                                   item->found == MovePlan::Item::Found::Partly);
            (named ? differ : leftOut) << hash;
        }
        if (!differ.isEmpty()) {
            QStringList each;
            for (const QString &hash : std::as_const(differ)) {
                const MovePlan::Item *item = plan.item(hash);
                each << tr("%1: %2").arg(item->name, differenceWords(*item));
            }
            checks << check(QStringLiteral("bad"),
                            tr("%1 left out: %2. Compare them and clear the copy there, then move "
                               "these again.")
                                .arg(differ.size())
                                .arg(each.join(QStringLiteral("; "))),
                            QString(),
                            differ);
        }
        if (!leftOut.isEmpty()) {
            // Moving back, each goes to its own place: the first one's names it.
            const MovePlan::Item *first = plan.item(leftOut.constFirst());
            const QString where =
                !newPath.isEmpty() || first == nullptr ? newPath : FolderTree::parentOf(first->why);
            // #161 (a): what is there, and whose: one torrent's in brackets, several by name
            // (three at most).
            const auto there = [](const MovePlan::Item &item) {
                return core::ErrorWords::whatIsThere(
                    item.thereBytes, item.thereIsFolder, item.thereOwnerKnown, item.thereOwner);
            };
            QString about;
            if (leftOut.size() == 1) {
                if (first != nullptr)
                    about = there(*first);
            } else {
                QStringList each;
                for (const QString &hash : leftOut) {
                    const MovePlan::Item *one = plan.item(hash);
                    const QString what = one == nullptr ? QString() : there(*one);
                    if (!what.isEmpty())
                        each << tr("%1: %2").arg(one->name, what);
                }
                if (each.size() > 3) {
                    const int more = int(each.size()) - 2;
                    each = each.mid(0, 2);
                    each << tr("%1 more").arg(more);
                }
                about = each.join(QStringLiteral("; "));
            }
            const core::ErrorWords::Text words = core::ErrorWords::forLeftOut(
                int(leftOut.size()), where, about, engine, m_features.moveReplacesFile);
            // DECISIONS C28 (#176): an empty file no torrent owns, seen here, is a leftover:
            // "replace it" deletes it, then moves, and the move's line in the log says so.
            const QStringList replace = plan.replaceable();
            QString note;
            if (replace.size() == 1)
                note = tr("replace it: the empty file is deleted, then the move goes");
            else if (replace.size() > 1)
                note = tr("replace them: the %1 empty files are deleted, then the move goes")
                           .arg(replace.size());
            QVariantMap line = check(QStringLiteral("bad"),
                                     words.headline + QStringLiteral(": ") + words.line,
                                     note,
                                     leftOut);
            if (!replace.isEmpty()) {
                line.insert(QStringLiteral("link"),
                            replace.size() == 1 ? tr("replace it") : tr("replace them"));
                line.insert(QStringLiteral("replace"), replace);
            }
            checks << line;
        }
        switch (plan.namesCheck()) {
        case MovePlan::NamesCheck::Here:
            break;
        case MovePlan::NamesCheck::Server:
            if (leftOut.isEmpty())
                checks << check(
                    QStringLiteral("ok"),
                    tr("Nothing already there. %1 listed where the torrents go.").arg(server));
            break;
        case MovePlan::NamesCheck::Pending:
            checks << check(QStringLiteral("busy"),
                            tr("Asking %1 whether files with these torrents' names are already "
                               "where they go…")
                                .arg(server));
            break;
        case MovePlan::NamesCheck::Cannot:
            // C25 K23: an engine that can't list a folder at all is said once, with what it
            // does to a file already there.
            if (!m_features.listFolders) {
                QVariantMap line =
                    check(QStringLiteral("fact"),
                          tr("Names at the destination can't be checked on %1.").arg(engine),
                          m_features.moveReplacesFile
                              ? tr("a file already there by a torrent's name may be replaced by it")
                              : tr("a file already there by a torrent's name is kept, and the move "
                                   "reported done"));
                // DECISIONS C85 RC10: a file may be lost, so a selection's sheet always says it,
                // and an agent's ask, which shows no notes, in one sentence.
                if (m_features.moveReplacesFile && !plan.toMove().isEmpty()) {
                    line = always(line);
                    line.insert(QStringLiteral("asked"),
                                tr("Names at the destination can't be checked on %1: a file "
                                   "already there by a torrent's name may be replaced by it.")
                                    .arg(engine));
                }
                checks << line;
                break;
            }
            checks << check(
                QStringLiteral("unknown"),
                m_serverLists
                    ? tr("Files already there: can't tell. %1 didn't answer when asked to list "
                         "where the torrents go.")
                          .arg(server)
                    : tr("Files already there: can't tell. %1's %2 can't list its "
                         "folders to omaseed.")
                          .arg(server, engine),
                tr("%1 keeps a file already at a torrent's place and reports the move "
                   "done; the torrent then has the wrong data. Look there first.")
                    .arg(engine));
            break;
        }
        // C16: a selection's own reasons to leave one where it is.
        if (!plan.movedSince().isEmpty())
            checks << check(QStringLiteral("warn"),
                            counted(int(plan.movedSince().size()),
                                    tr("%1 was moved since by something else: it stays where it is "
                                       "now."),
                                    tr("%1 were moved since by something else: they stay where "
                                       "they are now.")),
                            QString(),
                            plan.movedSince());
        if (!plan.intoItself().isEmpty())
            checks << check(QStringLiteral("bad"),
                            counted(int(plan.intoItself().size()),
                                    tr("%1 would go inside its own folder: left out."),
                                    tr("%1 would go inside their own folders: left out.")),
                            QString(),
                            plan.intoItself());
        if (!plan.alreadyThere().isEmpty())
            checks << always(check(
                QStringLiteral("fact"),
                newPath.isEmpty()
                    ? tr("%1 already where it was. Skipped.").arg(int(plan.alreadyThere().size()))
                    : tr("%1 already there, at %2. Skipped.")
                          .arg(int(plan.alreadyThere().size()))
                          .arg(newPath),
                QString(),
                plan.alreadyThere()));
        // M6, M12: the order.
        const QStringList order = plan.toMove();
        if (!order.isEmpty()) {
            const MovePlan::Item *first = plan.item(order.first());
            const QString firstText =
                first == nullptr
                    ? QString()
                    : QStringLiteral("%1 (%2)").arg(first->name, core::Format::size(first->bytes));
            // K22: an engine that holds its answers while it moves gets one at a time.
            checks << check(
                QStringLiteral("fact"),
                order.size() == 1 ? tr("Order: %1 goes alone.").arg(firstText)
                : m_features.movesHoldAnswers
                    ? tr("Order: smallest first. %1 goes alone; the rest follow one at a time: "
                         "%2 answers nothing else while it moves one.")
                          .arg(firstText, engine)
                    : tr("Order: smallest first. %1 goes alone; the rest follow, 3 at a "
                         "time in %2's queue.")
                          .arg(firstText, engine));
        }
    }
    return checks;
}

QVariantMap MoveController::plan(const QString &rootIn, const QString &newPathIn, bool carry)
{
    const QString root = SharedData::normalize(rootIn);
    const QString newPath =
        newPathIn.trimmed().isEmpty() ? QString() : SharedData::normalize(newPathIn.trimmed());
    const QString name = FolderTree::baseName(root);
    const QString server = serverName();

    // The file lists first: the plan and the walk both need those of torrents added without a
    // subfolder; nothing is called loose before they are in (fail closed, M9).
    MovePlan plan = makePlan(root, newPath, carry);
    QStringList need = plan.needFiles();
    for (const core::Torrent &torrent : library()) {
        const QString save = SharedData::normalize(torrent.savePath);
        if (SharedData::normalize(torrent.contentPath) == save && SharedData::isUnder(save, root) &&
            !m_files.contains(torrent.hash))
            need << torrent.hash;
    }
    need.removeDuplicates();
    fetchFiles(need);
    const bool filesIn = std::none_of(need.cbegin(), need.cend(), [this](const QString &hash) {
        return !m_files.contains(hash);
    });
    const bool seesDisks = m_hooks.probe != nullptr && m_hooks.probe->seesServerDisks() &&
                           !m_hooks.probe->localPathFor(root).isEmpty();
    if (filesIn && seesDisks)
        scanLoose(root);
    // C16 L13 (#102): without a view of the disks, the server lists the folders M8's check and
    // the loose files' names need; a listing a minute old is read again behind the old one.
    core::LooseFiles::OnServer onServer;
    const bool serverLists =
        m_serverLists && m_hooks.engine != nullptr && m_hooks.engine->client() != nullptr;
    if (!seesDisks && serverLists) {
        onServer = looseOnServer(root);
        QStringList listings = plan.needListings() + onServer.needListings;
        for (auto at = m_serverFoldersAt.cbegin(); at != m_serverFoldersAt.cend(); ++at) {
            if (at.value().secsTo(now()) >= kWalkFreshSeconds)
                listings << at.key();
        }
        listings.removeDuplicates();
        fetchListings(listings);
    }
    if (!seesDisks)
        fetchRoom(plan.needRoom() + QStringList{newPath});
    if (!plan.needRoom().isEmpty())
        m_disksWait = true;

    QVariantMap out;
    const QVariantMap figures = m_folders->figures(root);
    const int count = figures.value(QStringLiteral("count")).toInt();
    out.insert(QStringLiteral("title"), tr("Move %1").arg(name));
    {
        // A plan that can't move (the field is the folder itself) counts nothing: the folder's
        // own figure then.
        const qint64 onDisk = plan.torrentBytes() > 0
                                  ? plan.torrentBytes()
                                  : figures.value(QStringLiteral("bytes")).toLongLong();
        QString header = counted(count, tr("%1 torrent"), tr("%1 torrents")) +
                         QStringLiteral(" · ") + tr("%1 on disk").arg(core::Format::size(onDisk));
        if (plan.partial() > 0)
            header += QStringLiteral(" ") +
                      tr("(%1 in the torrents: %2)")
                          .arg(core::Format::size(plan.sizeOfTorrents()),
                               counted(plan.partial(), tr("%1 is partial"), tr("%1 are partial")));
        if (!server.isEmpty())
            header += QStringLiteral(" · ") + tr("on %1").arg(server);
        out.insert(QStringLiteral("header"), header);
    }
    if (!newPath.isEmpty()) {
        const QString parent = FolderTree::parentOf(newPath);
        out.insert(
            QStringLiteral("explain"),
            FolderTree::baseName(newPath) == name
                ? tr("%1 goes inside %2. Each torrent keeps its place below %1.").arg(name, parent)
                : tr("%1 becomes %2. Each torrent keeps its place below it.").arg(name, newPath));
    }

    QVariantList rows;
    for (const MovePlan::PathRow &row : plan.pathRows())
        rows << QVariantMap{{QStringLiteral("from"), row.from},
                            {QStringLiteral("to"), row.to},
                            {QStringLiteral("count"), row.count}};
    out.insert(QStringLiteral("pathRows"), rows);

    QString blocker;
    switch (plan.blocker()) {
    case MovePlan::Blocker::None:
        break;
    case MovePlan::Blocker::NoPath:
        blocker = tr("Type the folder's new path.");
        break;
    case MovePlan::Blocker::SameFolder:
        blocker = tr("%1 is already there.").arg(name);
        break;
    case MovePlan::Blocker::InsideTheFolder:
        blocker = tr("That is inside %1.").arg(name);
        break;
    case MovePlan::Blocker::NothingToMove:
        blocker = tr("Nothing to move: every torrent is already there or left out.");
        break;
    case MovePlan::Blocker::NoRoom:
        blocker = tr("Not enough room on %1.").arg(plan.drive().isEmpty() ? newPath : plan.drive());
        break;
    case MovePlan::Blocker::AllThere:
        blocker = tr("All %1 are already at %2.").arg(plan.alreadyThere().size()).arg(newPath);
        break;
    }
    out.insert(QStringLiteral("blocker"), blocker);

    const QString unsure = copiesUnsure(plan);
    out.insert(QStringLiteral("checks"), checkLines(plan, newPath, name, unsure));
    out.insert(QStringLiteral("unsure"), unsure);
    out.insert(QStringLiteral("copiesDefault"), unsure.isEmpty());

    // The files no torrent owns: a dry run (M9).
    QVariantMap loose;
    QVariantList looseLines;
    bool carryOffered = false;
    QString carryUnsure; // C85 RC1: why its tick starts off
    if (!seesDisks && serverLists && filesIn && onServer.needListings.isEmpty() &&
        onServer.complete) {
        // C16 L13: their names, as the server lists them; nothing is carried.
        loose.insert(QStringLiteral("state"), QStringLiteral("onServer"));
        loose.insert(QStringLiteral("count"), int(onServer.names.size()));
        if (onServer.names.isEmpty()) {
            looseLines << check(
                QStringLiteral("ok"),
                tr("No files no torrent owns in %1, as %2 lists it.").arg(name, server));
        } else {
            looseLines << check(
                QStringLiteral("warn"),
                counted(int(onServer.names.size()),
                        tr("%1 file or folder no torrent owns in %2 stays where it is: omaseed "
                           "can't see %3's disks, so it can't carry it."),
                        tr("%1 files and folders no torrent owns in %2 stay where they are: "
                           "omaseed can't see %3's disks, so it can't carry them."))
                    .arg(name, server),
                tr("names as %1 lists them; their size and age can't be read from here")
                    .arg(server));
        }
        if (onServer.neverCounts > 0)
            looseLines << check(
                QStringLiteral("fact"),
                counted(onServer.neverCounts, tr("%1 never counts: %2."), tr("%1 never count: %2."))
                    .arg(core::LooseFiles::neverCountPatterns().join(QStringLiteral(", "))));
    } else if (!seesDisks && serverLists && (!filesIn || !onServer.needListings.isEmpty())) {
        loose.insert(QStringLiteral("state"), QStringLiteral("reading"));
        looseLines << check(QStringLiteral("busy"),
                            tr("Asking %1 what is in %2…").arg(server, name));
    } else if (!seesDisks) {
        loose.insert(QStringLiteral("state"), QStringLiteral("cantSee"));
        looseLines << check(
            QStringLiteral("fact"),
            serverLists
                ? tr("Files no torrent owns: %1 couldn't list all of %2. Whatever is there stays "
                     "where it is.")
                      .arg(server, name)
            : !m_features.listFolders
                // K23: Transmission can't list the folder at all.
                ? tr("Loose files stay behind: %1 can't list the folder, so omaseed can't "
                     "name them. A path map in Settings › Servers lets omaseed see them.")
                      .arg(engineName())
                : tr("Files no torrent owns: can't see them. They stay where they are. A path "
                     "map in Settings › Servers lets omaseed see them."));
    } else {
        const auto walk = m_loose.constFind(root);
        if (!filesIn || walk == m_loose.cend() || walk->running || !walk->at.isValid()) {
            loose.insert(QStringLiteral("state"), QStringLiteral("reading"));
            looseLines << check(QStringLiteral("busy"),
                                tr("Looking for files no torrent owns in %1…").arg(name));
        } else {
            const core::LooseFiles::Result &result = walk->result;
            loose.insert(QStringLiteral("state"),
                         result.complete ? QStringLiteral("done") : QStringLiteral("incomplete"));
            loose.insert(QStringLiteral("count"), result.loose);
            loose.insert(QStringLiteral("bytes"), result.looseBytes);
            if (!result.complete) {
                looseLines << check(QStringLiteral("unknown"),
                                    tr("%1 couldn't be read whole: none of its files count as "
                                       "loose, so they stay where they are.")
                                        .arg(name));
            } else if (result.loose == 0 && result.recent == 0 && result.unknown == 0) {
                looseLines << check(QStringLiteral("ok"),
                                    tr("No files no torrent owns in %1.").arg(name));
            } else {
                if (result.loose > 0) {
                    carryOffered = true;
                    const QString files =
                        counted(result.loose,
                                tr("%1 file, %2, in %3, beside the torrents' folders."),
                                tr("%1 files, %2, in %3, beside the torrents' folders."))
                            .arg(core::Format::size(result.looseBytes), name);
                    looseLines << check(
                        QStringLiteral("loose"),
                        files + QLatin1Char(' ') +
                            (carry
                                 ? tr("Carried to the same place below %1 after the torrents land: "
                                      "copied, checked, then removed here. Never deleted.")
                                       .arg(newPath.isEmpty() ? tr("the new path") : newPath)
                                 : tr("Left where they are, and listed in the summary.")));
                    QStringList atStake{root};
                    for (const core::LooseFile &file : result.files)
                        if (file.verdict == core::LooseFile::Verdict::Loose)
                            atStake << file.path;
                    carryUnsure = m_hooks.unsureText ? m_hooks.unsureText(atStake) : QString();
                    if (!carryUnsure.isEmpty() && carryUnsure != unsure)
                        looseLines << check(QStringLiteral("fact"), carryUnsure);
                }
                if (result.recent > 0)
                    looseLines << check(
                        QStringLiteral("warn"),
                        counted(result.recent,
                                tr("%1 changed in the last 15 min: left where it is, "
                                   "listed in the summary."),
                                tr("%1 changed in the last 15 min: left where they are, "
                                   "listed in the summary.")));
                if (result.unknown > 0) {
                    QString first;
                    for (const core::LooseFile &file : result.files) {
                        if (file.verdict == core::LooseFile::Verdict::Unknown) {
                            first = file.relative;
                            break;
                        }
                    }
                    looseLines << check(
                        QStringLiteral("unknown"),
                        counted(result.unknown,
                                tr("%1 couldn't be read (%2): unknown, so left where it is."),
                                tr("%1 couldn't be read (%2 and more): unknown, so left "
                                   "where they are."))
                            .arg(first));
                }
            }
            if (result.neverCounts > 0)
                looseLines << check(
                    QStringLiteral("fact"),
                    counted(
                        result.neverCounts, tr("%1 never counts: %2."), tr("%1 never count: %2."))
                        .arg(core::LooseFiles::neverCountPatterns().join(QStringLiteral(", "))));
        }
    }
    loose.insert(QStringLiteral("rows"), looseLines);
    out.insert(QStringLiteral("loose"), loose);
    out.insert(QStringLiteral("carryOffered"), carryOffered);
    out.insert(QStringLiteral("carryDefault"), carryOffered && carryUnsure.isEmpty());

    // DECISIONS C61 FT7: the move button's count includes the copies already there.
    const int moveCount = int(plan.toMove().size() + plan.useCopy().size());
    out.insert(QStringLiteral("moveCount"), moveCount);
    out.insert(QStringLiteral("moveHashes"), plan.toMove());
    out.insert(QStringLiteral("copyHashes"), plan.useCopy());
    out.insert(QStringLiteral("copies"), copyWords(plan));
    // #102: nothing is sent before the server has said what is already there.
    out.insert(QStringLiteral("canMove"),
               plan.canMove() && plan.namesCheck() != MovePlan::NamesCheck::Pending);
    const bool behind = m_job != nullptr && m_job->state() != MoveJob::State::Idle &&
                        m_job->state() != MoveJob::State::Done &&
                        m_job->state() != MoveJob::State::Ended;
    out.insert(QStringLiteral("queuedBehind"),
               behind ? FolderTree::baseName(m_job->root()) : QString());
    out.insert(QStringLiteral("moveText"),
               behind ? tr("move after %1").arg(FolderTree::baseName(m_job->root()))
               : moveCount == 0
                   ? tr("move")
                   : counted(moveCount, tr("move %1 torrent"), tr("move %1 torrents")));
    return out;
}

QVariantList MoveController::looseRows(const QString &rootIn) const
{
    QVariantList rows;
    const auto walk = m_loose.constFind(SharedData::normalize(rootIn));
    if (walk == m_loose.cend() && m_serverLists && !m_serverFolders.isEmpty()) {
        // C16 L13: names only, as the server lists them.
        const QString root = SharedData::normalize(rootIn);
        const core::LooseFiles::OnServer onServer = looseOnServer(root);
        if (!onServer.complete)
            return rows;
        const QString name = FolderTree::baseName(root);
        const QString what = tr("stays: omaseed can't see %1's disks").arg(serverName());
        for (const QString &entry : onServer.names)
            rows << QVariantMap{{QStringLiteral("path"), name + QLatin1Char('/') + entry},
                                {QStringLiteral("size"), QStringLiteral("—")},
                                {QStringLiteral("what"), what},
                                {QStringLiteral("kind"), QStringLiteral("warn")}};
        return rows;
    }
    if (walk == m_loose.cend() || walk->running)
        return rows;
    const QString name = FolderTree::baseName(walk->root);
    for (const core::LooseFile &file : walk->result.files) {
        QString what;
        QString kind;
        switch (file.verdict) {
        case core::LooseFile::Verdict::Loose:
            what = tr("carried");
            kind = QStringLiteral("ok");
            break;
        case core::LooseFile::Verdict::NeverCounts:
            what = tr("never counts: %1").arg(file.why);
            kind = QStringLiteral("dim");
            break;
        case core::LooseFile::Verdict::Recent:
            what = tr("%1: stays").arg(file.why);
            kind = QStringLiteral("warn");
            break;
        case core::LooseFile::Verdict::Unknown:
            what = tr("unknown: %1").arg(file.why);
            kind = QStringLiteral("unknown");
            break;
        }
        rows << QVariantMap{{QStringLiteral("path"), name + QLatin1Char('/') + file.relative},
                            {QStringLiteral("size"),
                             file.isFolder ? QStringLiteral("—") : core::Format::size(file.size)},
                            {QStringLiteral("what"), what},
                            {QStringLiteral("kind"), kind}};
    }
    return rows;
}

QString MoveController::looseText(const QString &root) const
{
    QStringList lines;
    for (const QVariant &row : looseRows(root)) {
        const QVariantMap map = row.toMap();
        lines << QStringLiteral("%1\t%2\t%3")
                     .arg(map.value(QStringLiteral("path")).toString(),
                          map.value(QStringLiteral("size")).toString(),
                          map.value(QStringLiteral("what")).toString());
    }
    return lines.join(QLatin1Char('\n'));
}

// ---- a selection (board 43, DECISIONS C16) --------------------------------------------------

namespace {

MovePlan::Rule ruleOf(const QString &rule)
{
    if (rule == QLatin1String("keepPlaces"))
        return MovePlan::Rule::KeepPlaces;
    if (rule == QLatin1String("eachOwn"))
        return MovePlan::Rule::EachOwn;
    return MovePlan::Rule::OneFolder; // L5's default
}

QJsonObject pathsJson(const QHash<QString, QString> &paths)
{
    QJsonObject out;
    for (auto it = paths.cbegin(); it != paths.cend(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

QHash<QString, QString> pathsOf(const QJsonValue &json)
{
    QHash<QString, QString> out;
    const QJsonObject object = json.toObject();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        out.insert(it.key(), it.value().toString());
    return out;
}

/// C18 D7: when a finished move ended, "16:24" today, "20 Oct 16:24" another day.
QString whenText(const QDateTime &at, const QDateTime &now)
{
    const QDateTime local = at.toLocalTime();
    const QString time = QLocale().toString(local.time(), QLocale::ShortFormat);
    if (local.date() == now.toLocalTime().date())
        return time;
    return QLocale().toString(local.date(), QStringLiteral("d MMM")) + QLatin1Char(' ') + time;
}

/// Where a finished move went, for its line: the folder, or "their places below ROOT".
QString whereOf(const core::MoveRecord &record)
{
    return record.newPath.isEmpty() ? MoveController::tr("their places") : record.newPath;
}

} // namespace

MovePlan MoveController::planFor(const QJsonObject &spec) const
{
    const QString kind = spec.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("folder") || kind.isEmpty())
        return makePlan(spec.value(QStringLiteral("root")).toString(),
                        spec.value(QStringLiteral("newPath")).toString(),
                        spec.value(QStringLiteral("carry")).toBool());
    MovePlan::Input input;
    input.torrents = library();
    input.hashes = spec.value(QStringLiteral("hashes")).toVariant().toStringList();
    input.rule = ruleOf(spec.value(QStringLiteral("rule")).toString());
    input.newPath = spec.value(QStringLiteral("newPath")).toString();
    input.targets = pathsOf(spec.value(QStringLiteral("targets")));
    input.expectedAt = pathsOf(spec.value(QStringLiteral("expectedAt")));
    input.files = m_files;
    input.contents = m_contents;
    input.readsContents = m_hooks.engine != nullptr && m_hooks.engine->client() != nullptr;
    const core::FreeSpaceProbe probe = planProbe();
    input.probe = m_hooks.probe != nullptr ? &probe : nullptr;
    input.serverFolders = m_serverFolders;
    input.serverLists =
        m_serverLists && m_hooks.engine != nullptr && m_hooks.engine->client() != nullptr;
    if (m_hooks.lowDiskBytes)
        input.lowDiskThreshold = m_hooks.lowDiskBytes();
    checkTargets(&input);
    input.usedElsewhere = usedElsewhere(
        input.hashes, m_hooks.sharedPlaces ? m_hooks.sharedPlaces() : core::FilePlaces());
    return MovePlan::make(input);
}

QHash<QString, QStringList> MoveController::usedElsewhere(const QStringList &hashes,
                                                          const core::FilePlaces &places) const
{
    const QList<core::OwnershipTorrent> others =
        m_hooks.otherUsers ? m_hooks.otherUsers() : QList<core::OwnershipTorrent>();
    if (others.isEmpty() || m_hooks.probe == nullptr)
        return {};
    const QSet<QString> asked(hashes.cbegin(), hashes.cend());
    QList<core::OwnershipTorrent> library;
    for (const core::Torrent &torrent : this->library()) {
        if (!asked.contains(torrent.hash))
            continue;
        core::OwnershipTorrent own;
        own.hash = torrent.hash;
        own.name = torrent.name;
        own.savePath = torrent.savePath;
        own.contentPath = torrent.contentPath;
        // A torrent with a folder of its own has no list here: its folder answers for it.
        if (const auto files = m_files.constFind(torrent.hash);
            files != m_files.cend() && !m_filesUnread.contains(torrent.hash)) {
            own.filesKnown = true;
            for (const QString &file : *files)
                own.files.append({file, 0, 0});
        }
        library << own;
    }
    const core::FreeSpaceProbe *probe = m_hooks.probe;
    return core::FileOwnership(
               library + others,
               // Named here, seen now or not: there are others only where it was seen once.
               [probe](const QString &path) { return probe->nameHere(path); },
               places)
        .usedElsewhere(hashes)
        .servers;
}

QString MoveController::copiesUnsure(const MovePlan &plan) const
{
    if (!m_hooks.unsureText || m_hooks.engine == nullptr)
        return {};
    QStringList contents;
    for (const QString &hash : plan.useCopy())
        if (const MovePlan::Item *item = plan.item(hash); item != nullptr && !item->keepSource)
            contents << m_hooks.engine->torrents()->torrent(hash).contentPath;
    return contents.isEmpty() ? QString() : m_hooks.unsureText(contents);
}

bool MoveController::fetchFor(const MovePlan &plan)
{
    fetchFiles(plan.needFiles());
    fetchListings(plan.needListings());
    if (!plan.seesDisks()) {
        QStringList targets;
        for (const MovePlan::Item &item : plan.items()) {
            if ((item.kind == MovePlan::Item::Kind::Move ||
                 item.kind == MovePlan::Item::Kind::PulledIn) &&
                !targets.contains(item.to) && targets.size() < 8)
                targets << item.to;
        }
        fetchRoom(plan.needRoom() + targets);
    }
    // Not asked while the engine is busy moving: asked again after its next answer.
    if (!plan.needRoom().isEmpty())
        m_disksWait = true;
    const bool files = std::any_of(plan.needFiles().cbegin(),
                                   plan.needFiles().cend(),
                                   [this](const QString &hash) { return !m_files.contains(hash); });
    return files || plan.namesCheck() == MovePlan::NamesCheck::Pending;
}

QJsonObject MoveController::selectionSpec(const QStringList &hashes,
                                          const QString &newPath,
                                          const QString &rule) const
{
    // The title the band and the summary use: the torrent's name, or "6 torrents".
    QString title = counted(int(hashes.size()), tr("%1 torrent"), tr("%1 torrents"));
    if (hashes.size() == 1 && m_hooks.engine != nullptr &&
        m_hooks.engine->torrents()->indexOfHash(hashes.constFirst()) >= 0)
        title = m_hooks.engine->torrents()->torrent(hashes.constFirst()).name;
    return {{QStringLiteral("kind"), QStringLiteral("selection")},
            {QStringLiteral("title"), title},
            {QStringLiteral("hashes"), QJsonArray::fromStringList(hashes)},
            {QStringLiteral("rule"),
             rule == QLatin1String("keepPlaces") ? QStringLiteral("keepPlaces")
                                                 : QStringLiteral("oneFolder")},
            {QStringLiteral("newPath"),
             newPath.trimmed().isEmpty() ? QString() : SharedData::normalize(newPath.trimmed())}};
}

QJsonObject MoveController::backSpec() const
{
    // L11: each torrent the last job moved, to where it was; one moved since stays.
    if (holding())
        return m_held->back;
    if (m_job == nullptr)
        return {};
    const QHash<QString, QString> from = m_job->movedFrom();
    if (from.isEmpty())
        return {};
    QStringList hashes = from.keys();
    hashes.sort();
    QJsonObject spec{
        {QStringLiteral("kind"), QStringLiteral("back")},
        {QStringLiteral("title"), counted(int(hashes.size()), tr("%1 torrent"), tr("%1 torrents"))},
        {QStringLiteral("hashes"), QJsonArray::fromStringList(hashes)},
        {QStringLiteral("rule"), QStringLiteral("eachOwn")},
        {QStringLiteral("targets"), pathsJson(from)},
        {QStringLiteral("expectedAt"), pathsJson(m_job->movedTo())},
        {QStringLiteral("backOf"), m_job->title()},
        {QStringLiteral("backFrom"), m_job->newPath()},
        // #203: a folder's move back takes the folder at its new place too, once empty.
        {QStringLiteral("backOfKind"), m_job->kind()},
        {QStringLiteral("startedAt"), m_job->startedAt().toString(Qt::ISODate)},
        // C18 D7: what goes back leaves the job's record in the history.
        {QStringLiteral("historyId"), recordIdOfJob()}};
    // C32 D19: and the loose files it carried, from the list the record kept.
    if (const core::MoveRecord *record = m_history.find(recordIdOfJob()))
        addCarryBack(&spec, *record);
    return spec;
}

void MoveController::addCarryBack(QJsonObject *spec, const core::MoveRecord &record) const
{
    if (record.carriedFiles.isEmpty() || record.carriedFrom.isEmpty() ||
        record.carriedTo.isEmpty() || m_hooks.probe == nullptr || !m_hooks.probe->seesServerDisks())
        return;
    const QString at = m_hooks.probe->localPathFor(record.carriedTo);
    if (at.isEmpty() || m_hooks.probe->localPathFor(record.carriedFrom).isEmpty())
        return;
    const QList<core::CarryFile> files = core::LooseCarry::backList(at, record.carriedFiles, now());
    const bool any = std::any_of(files.cbegin(), files.cend(), [](const core::CarryFile &file) {
        return file.outcome == core::CarryFile::Outcome::ToDo;
    });
    spec->insert(QStringLiteral("carryFrom"), record.carriedTo);
    spec->insert(QStringLiteral("carryTo"), record.carriedFrom);
    spec->insert(QStringLiteral("carryFiles"), core::LooseCarry::toJson(files));
    spec->insert(QStringLiteral("carry"), any);
}

QVariantMap MoveController::carryBackWords(const QJsonObject &spec)
{
    // C32 D19 (board 51): the tick, what each file the move carried does, and what was put
    // there since, which stays. Shown whether or not the tick is on.
    const QJsonArray json = spec.value(QStringLiteral("carryFiles")).toArray();
    if (json.isEmpty())
        return {};
    // What goes back first, then what stays (board 51's order).
    QList<core::CarryFile> files = core::LooseCarry::fromJson(json);
    std::stable_sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
        return a.outcome == core::CarryFile::Outcome::ToDo &&
               b.outcome != core::CarryFile::Outcome::ToDo;
    });
    const QString from = spec.value(QStringLiteral("carryFrom")).toString();
    const bool on = spec.value(QStringLiteral("carry")).toBool();
    constexpr int kRowsShown = 6;
    QVariantList rows;
    int going = 0;
    int more = 0;
    QSet<QString> carried;
    for (const core::CarryFile &file : files) {
        carried.insert(file.relative);
        const bool goes = file.outcome == core::CarryFile::Outcome::ToDo;
        going += goes ? 1 : 0;
        if (rows.size() >= kRowsShown) {
            ++more;
            continue;
        }
        rows << QVariantMap{
            {QStringLiteral("name"), file.relative},
            {QStringLiteral("detail"),
             goes ? tr("%1 · as carried").arg(core::Format::size(file.size)) : file.why},
            {QStringLiteral("verdict"), goes && on ? tr("back") : tr("stays")},
            {QStringLiteral("kind"),
             goes                                                ? QStringLiteral("ok")
             : file.outcome == core::CarryFile::Outcome::Changed ? QStringLiteral("warn")
                                                                 : QStringLiteral("fact")}};
    }
    // What the walk of the new place finds that the move didn't carry: named, never carried.
    scanLoose(from);
    const auto walk = m_loose.constFind(from);
    if (walk != m_loose.cend() && !walk->running) {
        for (const core::LooseFile &file : walk->result.files) {
            if (file.isFolder || file.verdict == core::LooseFile::Verdict::NeverCounts ||
                carried.contains(file.relative))
                continue;
            if (rows.size() >= kRowsShown + 2) {
                ++more;
                continue;
            }
            rows << QVariantMap{
                {QStringLiteral("name"), file.relative},
                {QStringLiteral("detail"), tr("put there since; the move didn't carry it")},
                {QStringLiteral("verdict"), tr("stays")},
                {QStringLiteral("kind"), QStringLiteral("fact")}};
        }
    }
    if (more > 0)
        rows << QVariantMap{{QStringLiteral("name"), tr("and %1 more").arg(more)},
                            {QStringLiteral("detail"), QString()},
                            {QStringLiteral("verdict"), QString()},
                            {QStringLiteral("kind"), QStringLiteral("fact")}};
    return {{QStringLiteral("text"),
             counted(int(files.size()),
                     tr("Carry back the %1 loose file the move carried"),
                     tr("Carry back the %1 loose files the move carried"))},
            {QStringLiteral("note"),
             tr("copied, compared, then removed at %1, as the move did").arg(from)},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("count"), going},
            {QStringLiteral("total"), int(files.size())},
            {QStringLiteral("on"), on}};
}

QJsonObject MoveController::backSpecOf(const QString &id, const QString &only) const
{
    // C18 D7: a finished move's torrents, each to where it was, after its summary closed.
    const core::MoveRecord *record = m_history.find(id);
    if (record == nullptr)
        return {};
    QStringList hashes = record->from.keys();
    if (!only.isEmpty())
        hashes = hashes.contains(only) ? QStringList{only} : QStringList();
    if (hashes.isEmpty())
        return {};
    hashes.sort();
    QHash<QString, QString> from;
    QHash<QString, QString> to;
    for (const QString &hash : std::as_const(hashes)) {
        from.insert(hash, record->from.value(hash));
        to.insert(hash, record->to.value(hash));
    }
    QStringList hadAutoTmm;
    for (const QString &hash : record->hadAutoTmm) {
        if (from.contains(hash))
            hadAutoTmm << hash;
    }
    const QString title = hashes.size() == 1 && record->names.contains(hashes.constFirst())
                              ? record->names.value(hashes.constFirst())
                              : counted(int(hashes.size()), tr("%1 torrent"), tr("%1 torrents"));
    QJsonObject spec{{QStringLiteral("kind"), QStringLiteral("back")},
                     {QStringLiteral("title"), title},
                     {QStringLiteral("hashes"), QJsonArray::fromStringList(hashes)},
                     {QStringLiteral("rule"), QStringLiteral("eachOwn")},
                     {QStringLiteral("targets"), pathsJson(from)},
                     {QStringLiteral("expectedAt"), pathsJson(to)},
                     {QStringLiteral("backOf"), record->title},
                     {QStringLiteral("backFrom"), record->newPath},
                     {QStringLiteral("backOfKind"), record->kind},
                     {QStringLiteral("startedAt"), record->startedAt.toString(Qt::ISODate)},
                     {QStringLiteral("historyId"), id},
                     {QStringLiteral("hadAutoTmm"), QJsonArray::fromStringList(hadAutoTmm)},
                     {QStringLiteral("carried"), only.isEmpty() ? record->carried : 0}};
    // C32 D19: the whole move carries back what it carried; "this one only" carries none.
    if (only.isEmpty())
        addCarryBack(&spec, *record);
    return spec;
}

namespace {

/// The sheet's tick (C32 D19): off, nothing is carried back.
QJsonObject withCarry(QJsonObject spec, bool carry)
{
    if (!carry && spec.value(QStringLiteral("carry")).toBool())
        spec.insert(QStringLiteral("carry"), false);
    return spec;
}

} // namespace

QVariantMap MoveController::planBackOf(const QString &id, const QString &only, bool carry)
{
    const QJsonObject spec = withCarry(backSpecOf(id, only), carry);
    if (spec.isEmpty())
        return {};
    const MovePlan plan = planFor(spec);
    const bool fetching = fetchFor(plan);
    QVariantMap words = selectionWords(plan, spec);
    words.insert(QStringLiteral("pending"),
                 awaitDisks() || fetching || roomPending(roomFolders(plan, QString())));
    return words;
}

QStringList MoveController::goingBack(const QString &id) const
{
    return m_history.check(id, savePaths()).goBack;
}

QVariantMap MoveController::lastMoveOf(const QString &hash) const
{
    const core::MoveRecord *record = m_history.lastFor(hash);
    if (record == nullptr)
        return {};
    const core::MoveHistory::BackCheck all = m_history.check(record->id, savePaths());
    const int others = int(record->from.size()) - 1;
    // #330: a selection's title counts what was picked; the block says what landed (moved or
    // on a copy already there, the record's torrents), as B2's Done headline does.
    const QString title =
        record->kind == QLatin1String("folder") ? record->title
        : others == 0 ? record->names.value(hash, record->title)
                      : counted(int(record->from.size()), tr("%1 torrent"), tr("%1 torrents"));
    return {{QStringLiteral("id"), record->id},
            {QStringLiteral("title"), title},
            {QStringLiteral("when"), whenText(record->finishedAt, now())},
            {QStringLiteral("today"),
             record->finishedAt.toLocalTime().date() == now().toLocalTime().date()},
            {QStringLiteral("from"), record->from.value(hash)},
            {QStringLiteral("to"), record->to.value(hash)},
            {QStringLiteral("others"), others},
            {QStringLiteral("hashes"), QStringList(record->from.keys())},
            {QStringLiteral("carried"), record->carried > 0 ? tr("loose files too") : QString()},
            {QStringLiteral("canBack"), !all.goBack.isEmpty()},
            {QStringLiteral("canBackThis"), all.goBack.contains(hash)}};
}

QVariantMap MoveController::newestMove() const
{
    const core::MoveRecord *record = m_history.newest();
    if (record == nullptr)
        return {};
    const core::MoveHistory::BackCheck all = m_history.check(record->id, savePaths());
    return {{QStringLiteral("id"), record->id},
            {QStringLiteral("title"), record->title},
            {QStringLiteral("when"), whenText(record->finishedAt, now())},
            {QStringLiteral("where"), whereOf(*record)},
            {QStringLiteral("count"), int(record->from.size())},
            {QStringLiteral("canBack"), !all.goBack.isEmpty()}};
}

QVariantList MoveController::moveLines() const
{
    // C18 D7: one line per move in the log, oldest first, worded as qBittorrent's are: a name
    // in quotes (the torrent's, so the log's torrent chip finds it, or the folder's), a
    // selection by its count alone (its title is the count).
    QVariantList out;
    const QList<core::MoveRecord> &records = m_history.records();
    for (auto it = records.crbegin(); it != records.crend(); ++it) {
        const core::MoveRecord &record = *it;
        const int count = int(record.from.size());
        const QString torrents = counted(count, tr("%1 torrent"), tr("%1 torrents"));
        QString text;
        if (count == 1)
            text = tr("omaseed moved \"%1\" to %2")
                       .arg(record.names.value(record.from.keys().constFirst(), record.title),
                            whereOf(record));
        else if (record.kind == QLatin1String("folder"))
            text = tr("omaseed moved the folder \"%1\", %2, to %3")
                       .arg(record.title, torrents, whereOf(record));
        else
            text = tr("omaseed moved %1 to %2").arg(torrents, whereOf(record));
        if (record.carried > 0)
            text += QLatin1Char(' ') +
                    counted(record.carried, tr("and %1 loose file"), tr("and %1 loose files"));
        // DECISIONS C28 (#176): what "replace it" deleted before the move.
        if (record.replaced.size() == 1)
            text += QLatin1Char(' ') + tr("after deleting the empty file no torrent owned at %1")
                                           .arg(record.replaced.constFirst());
        else if (record.replaced.size() > 1)
            text +=
                QLatin1Char(' ') + tr("after deleting %1 empty files no torrent owned in its way")
                                       .arg(record.replaced.size());
        out << QVariantMap{{QStringLiteral("at"), record.finishedAt.toSecsSinceEpoch()},
                           {QStringLiteral("message"), text},
                           {QStringLiteral("id"), record.id}};
    }
    return out;
}

std::optional<QJsonObject> MoveController::replan(const QJsonObject &spec)
{
    // L12: checked again now; one that can't move any more is dropped. A restart or a switch lost
    // the torrents, their file lists and the server's listings: it waits for them, as a new
    // move does (startSpec), rather than read as one that can't move (#388). Whether it sees
    // the disks comes after its first answer; planned blind, a name at the target goes unseen.
    // With Transmission's default folder missing nothing will tell: the plan checks the names at
    // the destination itself, and it goes where that can't be done (DECISIONS C85 RC3).
    m_dropWhy.clear();
    const bool missing = defaultFolderMissing();
    if (!m_synced || (disksUnknown() && !missing))
        return std::nullopt;
    if (disksNeverKnown() && m_features.moveReplacesFile && !missing) {
        m_dropWhy = namesUnchecked();
        return QJsonObject();
    }
    const MovePlan plan = planFor(spec);
    if (fetchFor(plan) && canAsk())
        return std::nullopt;
    if (!plan.canMove())
        return QJsonObject();
    return MoveJob::planJson(plan, spec.value(QStringLiteral("carry")).toBool(), 0, spec);
}

QVariantMap MoveController::planSelection(const QStringList &hashes,
                                          const QString &newPath,
                                          const QString &rule)
{
    const QJsonObject spec = selectionSpec(hashes, newPath, rule);
    const MovePlan plan = planFor(spec);
    const bool fetching = fetchFor(plan);
    QVariantMap words = selectionWords(plan, spec);
    // C45 V15 (#293): an agent's move waits for the plan's every check before it asks, and to know
    // whether omaseed sees the disks (#388).
    words.insert(QStringLiteral("pending"),
                 awaitDisks() || fetching || roomPending(roomFolders(plan, plan.newPath())));
    return words;
}

QVariantMap MoveController::planBack(bool carry)
{
    const QJsonObject spec = withCarry(backSpec(), carry);
    if (spec.isEmpty())
        return {};
    const MovePlan plan = planFor(spec);
    fetchFor(plan);
    return selectionWords(plan, spec);
}

QVariantMap MoveController::selectionWords(const MovePlan &plan, const QJsonObject &spec)
{
    const QString kind = spec.value(QStringLiteral("kind")).toString();
    const bool back = kind == QLatin1String("back");
    const QString title = spec.value(QStringLiteral("title")).toString();
    const QString newPath = plan.newPath();
    const QString server = serverName();
    const QStringList hashes = spec.value(QStringLiteral("hashes")).toVariant().toStringList();
    const int count = int(hashes.size());
    const int folders = int(plan.savePaths().size());

    QVariantMap out;
    out.insert(QStringLiteral("title"),
               back ? tr("Move %1 back").arg(title) : tr("Move %1").arg(title));
    {
        qint64 onDisk = 0;
        for (const MovePlan::Item &item : plan.items())
            onDisk += item.bytes;
        QStringList parts;
        if (back) {
            const QDateTime at = QDateTime::fromString(
                spec.value(QStringLiteral("startedAt")).toString(), Qt::ISODate);
            parts << (at.isValid() ? tr("each to where it was before %1")
                                         .arg(QLocale().toString(at.toLocalTime().time(),
                                                                 QLocale::ShortFormat))
                                   : tr("each to where it was"));
        } else {
            parts << (folders > 1 ? tr("%1 from %2 folders")
                                        .arg(counted(count, tr("%1 torrent"), tr("%1 torrents")))
                                        .arg(folders)
                                  : counted(count, tr("%1 torrent"), tr("%1 torrents")));
        }
        QString disk = tr("%1 on disk").arg(core::Format::size(onDisk));
        if (plan.partial() > 0)
            disk += QStringLiteral(" ") +
                    tr("(%1 in the torrents: %2)")
                        .arg(core::Format::size(plan.sizeOfTorrents()),
                             counted(plan.partial(), tr("%1 is partial"), tr("%1 are partial")));
        parts << disk;
        if (!server.isEmpty())
            parts << tr("on %1").arg(server);
        out.insert(QStringLiteral("header"), parts.join(QStringLiteral(" · ")));
        out.insert(QStringLiteral("bytes"), onDisk);
    }
    // C45 V17 (#293): the room as an agent's ask says it: "512 GB free there", per drive for
    // a move to several, "on the same drive" for a rename, "" when it isn't known.
    out.insert(QStringLiteral("roomText"),
               plan.sameDrive()           ? tr("on the same drive")
               : !plan.drives().isEmpty() ? perDrive(plan)
               : plan.bytesFree() >= 0
                   ? tr("%1 free there").arg(core::Format::size(plan.bytesFree()))
                   : QString());
    // L5: the choice, only when they come from two save paths or more.
    out.insert(QStringLiteral("savePaths"), folders);
    out.insert(QStringLiteral("commonRoot"), plan.root());
    out.insert(QStringLiteral("ruleOffered"), !back && folders > 1);
    out.insert(QStringLiteral("rule"), spec.value(QStringLiteral("rule")).toString());
    if (!back && !newPath.isEmpty()) {
        out.insert(QStringLiteral("explain"),
                   plan.rule() == MovePlan::Rule::KeepPlaces
                       ? tr("each goes to the same place below %1").arg(newPath)
                   : count == 1 ? tr("it goes into %1").arg(newPath)
                                : tr("all %1 go into %2").arg(count).arg(newPath));
        out.insert(QStringLiteral("keepText"), tr("keep their places below %1").arg(plan.root()));
    }
    QVariantList rows;
    if (back || (folders > 1 && plan.rule() == MovePlan::Rule::KeepPlaces)) {
        for (const MovePlan::PathRow &row : plan.pathRows())
            rows << QVariantMap{{QStringLiteral("from"), row.from},
                                {QStringLiteral("to"), row.to},
                                {QStringLiteral("count"), row.count}};
    }
    out.insert(QStringLiteral("pathRows"), rows);

    QString blocker;
    switch (plan.blocker()) {
    case MovePlan::Blocker::None:
    case MovePlan::Blocker::SameFolder:
    case MovePlan::Blocker::InsideTheFolder:
        break;
    case MovePlan::Blocker::NoPath:
        blocker = tr("Type the new path.");
        break;
    case MovePlan::Blocker::AllThere: {
        // Each to its own place (a retry, a move back) has no one path: the torrent's own.
        QString at = newPath;
        for (const MovePlan::Item &item : plan.items()) {
            if (at.isEmpty() && item.kind == MovePlan::Item::Kind::AlreadyThere)
                at = item.to;
        }
        if (count == 1)
            blocker = tr("It is already at %1.").arg(at);
        else if (newPath.isEmpty())
            blocker = tr("All %1 are already where they would go.").arg(count);
        else
            blocker = tr("All %1 are already at %2.").arg(count).arg(newPath);
        break;
    }
    case MovePlan::Blocker::NothingToMove:
        blocker = tr("Nothing to move: every torrent is already there or left out.");
        break;
    case MovePlan::Blocker::NoRoom:
        blocker = tr("Not enough room on %1.").arg(plan.drive().isEmpty() ? newPath : plan.drive());
        break;
    }
    out.insert(QStringLiteral("blocker"), blocker);

    // L3: a line shows only when it says something; when every check passed, one green line
    // stands for them.
    const QString unsure = copiesUnsure(plan);
    QVariantList all = checkLines(plan, newPath, title, unsure);
    out.insert(QStringLiteral("copiesDefault"), unsure.isEmpty());
    out.insert(QStringLiteral("unsure"), unsure);
    // C18 D7: a finished move's way back says who moved the others since.
    const QString historyId = back ? spec.value(QStringLiteral("historyId")).toString() : QString();
    const core::MoveHistory::BackCheck since =
        historyId.isEmpty() ? core::MoveHistory::BackCheck()
                            : m_history.check(historyId, savePaths(), hashes);
    if (!historyId.isEmpty() && m_history.find(historyId) != nullptr) {
        const QStringList generic = plan.movedSince();
        all.removeIf([&generic](const QVariant &value) {
            const QVariantMap line = value.toMap();
            return !generic.isEmpty() &&
                   line.value(QStringLiteral("hashes")).toStringList() == generic;
        });
        for (const auto &group : since.movedAgain) {
            const core::MoveRecord *later = m_history.find(group.first);
            if (later == nullptr)
                continue;
            QVariantMap line = check(
                QStringLiteral("warn"),
                counted(int(group.second.size()),
                        tr("%1 was moved again since, by the move to %2 (%3): it stays where it "
                           "is now."),
                        tr("%1 were moved again since, by the move to %2 (%3): they stay where "
                           "they are now."))
                    .arg(whereOf(*later), whenText(later->finishedAt, now())),
                tr("Moving that one back first puts them where this move left them."),
                group.second);
            line.insert(QStringLiteral("link"), tr("move that one back first"));
            line.insert(QStringLiteral("backFirst"), later->id);
            all << line;
        }
        if (!since.outside.isEmpty())
            all << check(QStringLiteral("warn"),
                         counted(int(since.outside.size()),
                                 tr("%1 was moved since outside omaseed: it stays where it is "
                                    "now."),
                                 tr("%1 were moved since outside omaseed: they stay where they "
                                    "are now.")),
                         QString(),
                         since.outside);
        if (!since.gone.isEmpty())
            all << check(QStringLiteral("fact"),
                         counted(int(since.gone.size()),
                                 tr("%1 is no longer in the library."),
                                 tr("%1 are no longer in the library.")));
    }
    QVariantList checks;
    bool says = false;
    for (const QVariant &value : all) {
        const QString lineKind = value.toMap().value(QStringLiteral("kind")).toString();
        if (lineKind == QLatin1String("warn") || lineKind == QLatin1String("bad") ||
            lineKind == QLatin1String("unknown") || lineKind == QLatin1String("busy"))
            says = true;
    }
    if (plan.blocker() == MovePlan::Blocker::NoRoom) {
        for (const QVariant &value : all) {
            if (value.toMap().value(QStringLiteral("kind")).toString() == QLatin1String("bad"))
                checks << value;
        }
    } else if (says) {
        checks = all;
    } else if (plan.blocker() == MovePlan::Blocker::None) {
        for (const QVariant &value : all) {
            if (value.toMap().value(QStringLiteral("always")).toBool())
                checks << value;
        }
        if (plan.sameDrive())
            checks.prepend(check(QStringLiteral("ok"),
                                 tr("Same drive: a rename, it lands at once. Room and access "
                                    "are fine.")));
        else if (!plan.drives().isEmpty())
            checks.prepend(check(QStringLiteral("ok"),
                                 tr("Room and access are fine: %1.").arg(perDrive(plan))));
        else if (plan.bytesFree() >= 0)
            checks.prepend(check(QStringLiteral("ok"),
                                 tr("Room and access are fine on %1: %2 to move, %3 free.")
                                     .arg(plan.drive(),
                                          core::Format::size(plan.bytesToMove()),
                                          core::Format::size(plan.bytesFree()))));
        else
            checks.prepend(check(QStringLiteral("ok"), tr("Room and access are fine.")));
    } else {
        for (const QVariant &value : all) {
            if (value.toMap().value(QStringLiteral("always")).toBool())
                checks << value;
        }
    }
    if (back) {
        // L11: what moving back doesn't put back. A finished move's (C18 D7) from its record.
        const QStringList had =
            spec.contains(QStringLiteral("hadAutoTmm"))
                ? spec.value(QStringLiteral("hadAutoTmm")).toVariant().toStringList()
            : m_job == nullptr ? QStringList()
                               : m_job->hadAutoTmm();
        int hadHere = 0;
        for (const QString &hash : had)
            hadHere += plan.toMove().contains(hash) ? 1 : 0;
        if (hadHere > 0)
            checks << check(QStringLiteral("warn"),
                            counted(hadHere,
                                    tr("Automatic management stays off for the %1 that had it. "
                                       "Turning it on again is up to you (the torrent's menu)."),
                                    tr("Automatic management stays off for the %1 that had it. "
                                       "Turning it on again is up to you (the torrent's menu).")),
                            QString(),
                            had);
        const int carried = spec.contains(QStringLiteral("carried"))
                                ? spec.value(QStringLiteral("carried")).toInt()
                            : m_carryDone ? m_carryResult.carried
                                          : 0;
        // C32 D19: with the list the move kept, the sheet's own block says what goes back.
        // Without it (a record from before, or no view of the disks) they stay, as before.
        if (carried > 0 && !spec.contains(QStringLiteral("carryFiles")))
            checks << check(QStringLiteral("fact"),
                            counted(carried,
                                    tr("The %1 loose file carried stays at %2."),
                                    tr("The %1 loose files carried stay at %2."))
                                .arg(spec.value(QStringLiteral("backFrom")).toString()));
    }
    // Q4: a move running now goes first.
    const bool behind = m_job != nullptr && m_job->isActive();
    if (behind) {
        const QString left = timeLeft(m_job->secondsLeft());
        QString line = tr("The move of %1 is running (%2 of %3). These go when it ends.")
                           .arg(m_job->title())
                           .arg(m_job->moved())
                           .arg(m_job->total());
        if (!left.isEmpty())
            line += QLatin1Char(' ') + tr("That is %1.").arg(left);
        checks << always(check(QStringLiteral("fact"), line));
    }
    out.insert(QStringLiteral("checks"), checks);
    const QVariantMap carryBack = back ? carryBackWords(spec) : QVariantMap();
    const int filesBack = carryBack.value(QStringLiteral("on")).toBool()
                              ? carryBack.value(QStringLiteral("count")).toInt()
                              : 0;
    out.insert(QStringLiteral("carryBack"), carryBack);
    out.insert(QStringLiteral("footNote"),
               carryBack.isEmpty() ? QString() : tr("the list is the one the move kept"));
    out.insert(QStringLiteral("loose"), QVariantMap());
    out.insert(QStringLiteral("carryOffered"), false);
    out.insert(QStringLiteral("carryDefault"), false);

    // DECISIONS C61 FT7: the move button's count includes the copies already there;
    // `moveHashes` stays what is sent, `copyHashes` and `copies` (copyWords) what is pointed.
    const int moveCount = int(plan.toMove().size() + plan.useCopy().size());
    out.insert(QStringLiteral("moveCount"), moveCount);
    out.insert(QStringLiteral("moveHashes"), plan.toMove());
    out.insert(QStringLiteral("copyHashes"), plan.useCopy());
    out.insert(QStringLiteral("copies"), copyWords(plan));
    out.insert(QStringLiteral("leftOut"), leftOutWords(plan, back ? QStringList() : hashes));
    out.insert(QStringLiteral("landing"), landingWords(plan));
    out.insert(QStringLiteral("noRoom"), plan.blocker() == MovePlan::Blocker::NoRoom);
    out.insert(QStringLiteral("canMove"),
               plan.canMove() && plan.namesCheck() != MovePlan::NamesCheck::Pending);
    out.insert(QStringLiteral("queuedBehind"), behind ? m_job->title() : QString());
    out.insert(
        QStringLiteral("moveText"),
        behind ? tr("move after %1").arg(m_job->title())
        : back && since.stay() > 0 && filesBack > 0
            ? tr("move %1 back · %2 · %3 stay")
                  .arg(moveCount)
                  .arg(counted(filesBack, tr("%1 file"), tr("%1 files")))
                  .arg(since.stay())
        : back && since.stay() > 0 ? tr("move %1 back · %2 stay").arg(moveCount).arg(since.stay())
        : back && filesBack > 0    ? tr("move %1 back · %2")
                                         .arg(moveCount)
                                         .arg(counted(filesBack, tr("%1 file"), tr("%1 files")))
        : back                     ? tr("move %1 back").arg(moveCount)
        : count == 1               ? tr("move")
        : moveCount == 0 ? tr("move")
                         : counted(moveCount, tr("move %1 torrent"), tr("move %1 torrents")));
    return out;
}

QVariantList MoveController::places(const QString &typed) const
{
    // P1: recent destinations, the library's folders, the categories' folders not among
    // them; `typed` narrows all three.
    const QString needle = typed.trimmed();
    const auto wanted = [&needle](const QString &path) {
        return needle.isEmpty() || path.contains(needle, Qt::CaseInsensitive);
    };
    QVariantList out;
    QSet<QString> seen;
    for (const QString &path : m_recents) {
        if (!wanted(path) || seen.contains(path))
            continue;
        seen.insert(path);
        out << QVariantMap{{QStringLiteral("path"), path},
                           {QStringLiteral("kind"), QStringLiteral("recent")}};
    }
    QList<core::FolderNode> nodes = m_folders->nodes();
    for (const core::FolderNode &node : std::as_const(nodes)) {
        if (!node.isSavePath || !wanted(node.path) || seen.contains(node.path))
            continue;
        seen.insert(node.path);
        out << QVariantMap{{QStringLiteral("path"), node.path},
                           {QStringLiteral("kind"), QStringLiteral("folder")},
                           {QStringLiteral("count"), node.countHere}};
    }
    if (m_hooks.engine != nullptr) {
        const core::CategoryModel *categories = m_hooks.engine->categories();
        for (const QString &name : categories->names()) {
            const QString path = SharedData::normalize(categories->savePathOf(name));
            if (path.isEmpty() || !wanted(path) || seen.contains(path))
                continue;
            seen.insert(path);
            out << QVariantMap{{QStringLiteral("path"), path},
                               {QStringLiteral("kind"), QStringLiteral("category")},
                               {QStringLiteral("name"), name}};
        }
    }
    return out;
}

} // namespace omaseed::app
