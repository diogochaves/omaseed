// App's #346 block (DECISIONS C56 RF2): a delete with files, the window's and an agent's,
// keeps what isn't its torrents'. Kept out of App.cpp so it reads as one piece; the
// declarations sit at the end of App.hpp.
#include "ui/app/App.hpp"

#include "core/DeleteKeeps.hpp"
#include "core/FileOwnership.hpp"
#include "core/ProblemLog.hpp"
#include "core/RemovedKeep.hpp"
#include "core/Reply.hpp"
#include "core/SharedData.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "ui/app/MoveController.hpp"
#include "ui/app/OwnershipRead.hpp"

#include <QPointer>

#include <algorithm>
#include <memory>

namespace omaseed::app {

using namespace omaseed::core;

core::FileOwnership::LocalFor App::ownershipLocalFor() const
{
    // C14 E11: "" where this machine can't see the server's disks. A copy of the probe as it is
    // now, so a walk on a worker thread reads no App state.
    return
        [probe = m_freeSpace](const QString &serverPath) { return probe.localPathFor(serverPath); };
}

core::FileOwnership::LocalFor App::ownershipNameFor() const
{
    if (!disksSeenOnce())
        return ownershipLocalFor();
    return [probe = m_freeSpace](const QString &serverPath) { return probe.nameHere(serverPath); };
}

QHash<QString, QStringList> App::filesAlsoAt() const
{
    const MoveJob *job = m_move == nullptr ? nullptr : m_move->job();
    return job == nullptr ? QHash<QString, QStringList>() : job->filesAlsoAt();
}

void App::checkDelete(const QStringList &hashes, QObject *context, DeleteChecked done)
{
    const TorrentModel *model = m_engine->torrents();
    // An incomplete torrent whose files sit in the incomplete folder: its roots in the save
    // path say nothing of that folder, so it isn't checked (the engine deletes as before).
    QSet<QString> elsewhere;
    for (const QString &hash : hashes) {
        if (model->indexOfHash(hash) < 0)
            continue;
        if (isInIncompleteFolder(model->torrent(hash)))
            elsewhere.insert(hash);
    }
    auto read = std::make_shared<OwnershipRead>(model, filesAlsoAt(), otherUsers());
    // This machine's paths, once for the whole check and the delete after it: the disks may read as
    // not seen for a moment meanwhile (C95 DM4).
    const FileOwnership::LocalFor localFor = ownershipLocalFor();
    const FileOwnership::LocalFor nameFor = ownershipNameFor();
    QPointer<App> self(this);
    QPointer<QObject> guard(context);
    // Their own lists first: their roots come from them. Then where the library's folders really
    // are (#397, on a worker: it reads the disk), then every list a look at their files needs (a
    // torrent whose content could lie there, or hold one of them).
    // #346: the client gone mid-read says so; nothing is deleted on lists never read. Nor on
    // another server (#389): it cancels the lists, which reads as refused, and has its own
    // torrents.
    const auto switched = [session = m_sessions.current()]() { return session.over(); };
    const auto gone = [done]() {
        DeleteKeeps failed;
        failed.failure = DeleteKeeps::serverGoneReason();
        done(failed);
    };
    OwnershipRead::fill(
        read,
        m_client,
        this,
        hashes,
        [self, guard, read, hashes, elsewhere, done, gone, switched, localFor, nameFor](bool ok) {
            if (self.isNull() || guard.isNull())
                return;
            if (!ok || switched()) {
                gone();
                return;
            }
            FileOwnership::run<FilePlaces>(
                FileOwnership(read->library, localFor, {}, nameFor),
                [hashes](const FileOwnership &ownership) {
                    return ownership.readPlacesFor(hashes);
                },
                guard.data(),
                [self, guard, read, hashes, elsewhere, done, gone, switched, localFor, nameFor](
                    const FilePlaces &places) {
                    if (self.isNull() || guard.isNull())
                        return;
                    if (switched()) {
                        gone();
                        return;
                    }
                    const FileOwnership ownership(read->library, localFor, places, nameFor);
                    OwnershipRead::fill(
                        read,
                        self->m_client,
                        self.data(),
                        ownership.missingFilesForDelete(hashes),
                        [self,
                         guard,
                         read,
                         hashes,
                         elsewhere,
                         places,
                         done,
                         gone,
                         switched,
                         localFor,
                         nameFor](bool ok) {
                            if (self.isNull() || guard.isNull())
                                return;
                            if (!ok || switched()) {
                                gone();
                                return;
                            }
                            const QList<OwnershipTorrent> library = read->library;
                            // The walk reads disk: never on the main thread (#327).
                            FileOwnership::run<DeleteKeeps>(
                                FileOwnership(library, localFor, places, nameFor),
                                [library, hashes, elsewhere](const FileOwnership &ownership) {
                                    return DeleteKeeps::check(
                                        ownership, library, hashes, elsewhere);
                                },
                                guard.data(),
                                [self, done, gone, switched, localFor](const DeleteKeeps &check) {
                                    if (self.isNull())
                                        return;
                                    DeleteKeeps found = check;
                                    found.localFor = localFor;
                                    if (switched())
                                        gone();
                                    else
                                        done(found);
                                });
                        });
                });
        });
}

void App::checkDeleteFolders(const QStringList &hashes)
{
    if (hashes.isEmpty() || !m_hasServer || m_client == nullptr) {
        Q_EMIT deleteFoldersChecked(hashes, QString());
        return;
    }
    checkDelete(hashes, this, [this, hashes](const DeleteKeeps &check) {
        const QString where = hashes.size() == 1 ? tr("its folder") : tr("their folders");
        const QString kept = DeleteKeeps::keptText(check.kept());
        QString line;
        if (!check.failure.isEmpty())
            line = tr("omaseed couldn't check %1: %2.").arg(where, check.failure);
        else if (const auto left = std::find_if(check.torrents.cbegin(),
                                                check.torrents.cend(),
                                                [](const auto &one) { return one.left(); });
                 left != check.torrents.cend())
            line = left->filesKnown
                       ? tr("%1: %2.").arg(left->name, left->leftReason())
                       : tr("Other torrents' files are in %1 and omaseed couldn't read its own "
                            "file list: nothing done to it.")
                             .arg(where);
        else if (!kept.isEmpty())
            line = tr("Also in %1: %2: kept.").arg(where, kept);
        else if (check.unchecked())
            line = tr("omaseed can't check %1 for other files: whatever else is there goes too.")
                       .arg(where);
        Q_EMIT deleteFoldersChecked(hashes, line);
    });
}

void App::deleteWithFiles(const QStringList &hashes, std::optional<AgentAct> act, DeleteOwnDone own)
{
    // The folders are checked again now, whatever an ask or the confirm showed: a file put
    // there since stays too.
    checkDelete(hashes, this, [this, hashes, act, own](const DeleteKeeps &check) {
        const TorrentModel *model = m_engine->torrents();
        QStringList present;
        QStringList keeping;
        QStringList engine;
        QStringList left;
        QStringList leftWhy; // each reason once
        QStringList keptFor; // C85 RC1: the other servers whose torrents' files stay
        // A torrent the list doesn't hold yet (added a moment ago, before the next sync) can't
        // have its folder checked: the engine deletes it as it always did.
        for (const QString &hash : hashes) {
            if (model->indexOfHash(hash) < 0) {
                present << hash;
                engine << hash;
            }
        }
        for (const DeleteKeeps::Torrent &torrent : check.torrents) {
            if (model->indexOfHash(torrent.hash) < 0)
                continue;
            // #346: its folder holds others' files and its own list couldn't be read; #376: or
            // another torrent's file could go with it. Neither the engine's delete nor omaseed's
            // own may run, so it isn't removed at all.
            if (torrent.left()) {
                left << torrent.hash;
                if (!leftWhy.contains(torrent.leftReason()))
                    leftWhy << torrent.leftReason();
                continue;
            }
            present << torrent.hash;
            if (torrent.keeping())
                keptFor += torrent.otherServers;
            (torrent.keeping() ? keeping : engine) << torrent.hash;
        }
        const auto failAll = [this, &hashes, &act](const QString &cause, bool toWindow) {
            if (!act && toWindow)
                Q_EMIT actionFailed(QStringLiteral("deleteWithFiles"),
                                    tr("Not deleted: %1").arg(cause));
            if (act && act->answered) {
                ActionOutcome outcome;
                outcome.action = QStringLiteral("deleteWithFiles");
                outcome.hashes = hashes;
                outcome.failedHashes = hashes;
                outcome.cause = cause;
                act->answered(outcome);
            }
        };
        if (!check.failure.isEmpty()) {
            failAll(check.failure, true);
            return;
        }
        // #416: one the list didn't hold when the check began, and holds now, wasn't looked at:
        // everything is read again with it. One listed as a check begins is in what it says, so
        // this ends.
        if (std::any_of(hashes.cbegin(), hashes.cend(), [model, &check](const QString &hash) {
                return model->indexOfHash(hash) >= 0 &&
                       std::none_of(check.torrents.cbegin(),
                                    check.torrents.cend(),
                                    [&hash](const auto &one) { return one.hash == hash; });
            })) {
            deleteWithFiles(hashes, act, own);
            return;
        }
        // #385: before the list is in, every torrent looks like one added a moment ago, and would
        // be deleted unchecked.
        if (!m_engine->globalState()->connected() &&
            std::any_of(hashes.cbegin(), hashes.cend(), [model](const QString &hash) {
                return model->indexOfHash(hash) < 0;
            })) {
            failAll(tr("%1's list of torrents isn't in yet").arg(m_server.name), true);
            return;
        }
        if (!left.isEmpty()) {
            QStringList names;
            for (const QString &hash : std::as_const(left))
                names << model->torrent(hash).name;
            qWarning().noquote() << QStringLiteral("delete: %1 left: %2")
                                        .arg(names.join(QStringLiteral(", ")),
                                             leftWhy.join(QStringLiteral("; ")));
            if (!act)
                Q_EMIT actionFailed(
                    QStringLiteral("deleteWithFiles"),
                    tr("Not deleted: %1: %2")
                        .arg(names.join(QStringLiteral(", ")), leftWhy.join(QStringLiteral("; "))));
            // Not removed: the copy kept for an agent's add back has nothing to bring back.
            if (act)
                for (const QString &hash : std::as_const(left))
                    if (const QString id = act->kept.value(hash); !id.isEmpty())
                        RemovedKeep::forget(id);
            // The agent's answer reads them from the check (AgentDo's delete).
            if (own && keeping.isEmpty())
                own(check, {});
        }
        if (present.isEmpty() && !left.isEmpty()) {
            if (act && act->answered) {
                ActionOutcome outcome;
                outcome.action = QStringLiteral("deleteWithFiles");
                outcome.hashes = hashes;
                outcome.failedHashes = hashes;
                outcome.cause = leftWhy.join(QStringLiteral("; "));
                act->answered(outcome);
            }
            return;
        }
        if (present.isEmpty() || !m_hasServer || m_client == nullptr) {
            failAll(tr("the torrents went away before the delete"), false);
            return;
        }
        keptFor.sort();
        keptFor.removeDuplicates();
        // docs/32 D2: tableAnswer reads the names now, while the torrents are still listed.
        const auto answer = tableAnswer(QStringLiteral("deleteWithFiles"),
                                        present,
                                        QString(),
                                        int(!keeping.isEmpty()) + int(!engine.isEmpty()),
                                        act,
                                        OtherLibraries::namesText(keptFor));
        if (!engine.isEmpty()) {
            // Nothing in their folders but their own files: the engine deletes them, as before.
            // The files' removal may fail after the answer, in the log only.
            m_engine->problems()->watchDelete(engine);
            m_client->remove(engine, true)->then(this, answer);
        }
        if (keeping.isEmpty())
            return;
        // C56 RF2: the torrent only; then omaseed deletes its own files and the folders that
        // leaves empty, so what else is in the folder stays.
        // At the paths the check looked at.
        const FileOwnership::LocalFor localFor = check.localFor;
        m_client->remove(keeping, false)
            ->then(this, [this, answer, keeping, check, own, localFor](const Result<Done> &result) {
                if (result.isError()) {
                    answer(result);
                    return;
                }
                const QList<OwnershipTorrent> library = check.library;
                FileOwnership::run<DeleteKeeps::Deleted>(
                    FileOwnership(library, localFor),
                    [library, keeping, localFor](const FileOwnership &) {
                        return DeleteKeeps::deleteOwn(library, keeping, localFor);
                    },
                    this,
                    [this, answer, result, check, own](const DeleteKeeps::Deleted &deleted) {
                        qInfo().noquote()
                            << QStringLiteral("delete: %1 files and %2 empty folders deleted by "
                                              "omaseed, %3 kept")
                                   .arg(deleted.files)
                                   .arg(deleted.folders)
                                   .arg(check.kept().size());
                        if (!deleted.failed.isEmpty()) {
                            QStringList paths;
                            for (const auto &failed : deleted.failed) {
                                qWarning().noquote()
                                    << QStringLiteral("delete: couldn't delete %1: %2")
                                           .arg(failed.first, failed.second);
                                paths << failed.first;
                            }
                            Q_EMIT actionFailed(QStringLiteral("deleteWithFiles"),
                                                tr("omaseed couldn't delete these files: %1")
                                                    .arg(paths.join(QStringLiteral(", "))));
                        }
                        if (own)
                            own(check, deleted);
                        answer(result);
                    });
            });
    });
}

} // namespace omaseed::app
