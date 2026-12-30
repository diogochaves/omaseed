// AgentService's `files` (DECISIONS C56 RF1, #327), kept out of AgentService.cpp so it reads as
// one piece: the torrents matched, the file lists it needs read from the server (a few at a
// time), then core::FileOwnership walks this machine's folders and AgentAnswers::files says it.
#include "core/AgentFiles.hpp"
#include "core/AgentWords.hpp"
#include "core/FileOwnership.hpp"
#include "core/FreeSpace.hpp"
#include "core/OtherLibraries.hpp"
#include "core/Reply.hpp"
#include "core/SharedData.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/Version.hpp"
#include "core/engines/DetailsData.hpp"
#include "core/engines/EngineClient.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"
#include "ui/app/OwnershipRead.hpp"

#include <QPointer>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace omaseed::app {

namespace Answers = core::AgentAnswers;

void AgentService::files(const QString &options, Reply reply)
{
    const QString command = QStringLiteral("files");
    if (const QString off = readsOff(command); !off.isEmpty()) {
        reply(off);
        return;
    }
    const Answers::ParsedOptions parsed = Answers::parseOptions(command, options);
    if (!parsed.usage.isEmpty()) {
        reply(failure(command, QStringLiteral("usage"), parsed.usage));
        return;
    }
    if (parsed.options.torrents.isEmpty() == parsed.options.under.isEmpty()) {
        reply(failure(command,
                      QStringLiteral("usage"),
                      QStringLiteral("omaseed: files takes torrents' hashes, or --under FOLDER: "
                                     "omaseed files 3f9a1c0e. omaseed help files says how.")));
        return;
    }
    const Answers::Server current = currentServer();
    if (!parsed.options.server.isEmpty()) {
        QString id;
        const QString refused = serverFailure(command, parsed.options.server, &id);
        if (!refused.isEmpty()) {
            reply(refused);
            return;
        }
        if (id != current.id) {
            // As space (C52): the library omaseed holds is its current server's.
            reply(notCurrent(command, current.name, id));
            return;
        }
    }
    if (firstSync(current)) {
        reply(firstSyncFailure(command, current.name));
        return;
    }

    QStringList asked;
    if (!parsed.options.torrents.isEmpty()) {
        const Answers::TorrentIndex index(logLibrary());
        for (const QString &query : parsed.options.torrents) {
            const Answers::TorrentMatch match = index.match(query, current.name);
            if (!match.code.isEmpty()) {
                reply(failure(command, match.code, match.message));
                return;
            }
            if (!asked.contains(match.torrent.hash))
                asked.append(match.torrent.hash);
        }
    }

    auto read = std::make_shared<OwnershipRead>(
        m_app->engine()->torrents(), m_app->filesAlsoAt(), m_app->otherUsers());

    const QString under = core::SharedData::normalize(parsed.options.under);
    // Where the library's folders really are (DECISIONS C68, #398), once read.
    auto places = std::make_shared<core::FilePlaces>();
    QPointer<AgentService> self(this);
    const auto answer = [self, read, places, asked, under, current, reply, command](bool ok) {
        if (self.isNull())
            return;
        if (!ok) {
            reply(failure(
                command,
                QStringLiteral("failed"),
                QStringLiteral("%1 went away before its file lists were read.").arg(current.name)));
            return;
        }
        // The walks read disk (up to FileOwnership::kWalkCap files each) and stat every file
        // they find: never on the main thread (#327; a large library froze it, #314, #323). The
        // worker gets plain copies: the library as read, the probe's snapshot in localFor.
        const QList<core::OwnershipTorrent> library = read->library;
        const QHash<QString, qsizetype> rowOf = read->rowOf;
        // C85 RC1: the other saved servers nothing rules out.
        QHash<QString, QList<core::OtherLibraries::Unsure>> unsure;
        for (const QString &hash : asked)
            unsure.insert(hash,
                          self->m_app->unsureServers({library.at(rowOf.value(hash)).contentPath}));
        const QString underUnsure = under.isEmpty() ? QString() : self->m_app->unsureText({under});
        core::FileOwnership::run<QByteArray>(
            core::FileOwnership(library, self->localFor(), *places, self->nameFor()),
            [library, rowOf, asked, under, current, unsure, underUnsure](
                const core::FileOwnership &ownership) {
                Answers::FilesInput input;
                input.at = QDateTime::currentDateTimeUtc();
                input.omaseed = core::version();
                input.server = current;
                input.under = under;
                if (!under.isEmpty()) {
                    input.underWalk = ownership.notOwnedUnder({under});
                    input.underUnsure = underUnsure;
                } else {
                    const core::FileOwnership::Elsewhere used = ownership.usedElsewhere(asked);
                    const QHash<QString, QStringList> unanswered =
                        ownership.unansweredElsewhere(asked);
                    for (const QString &hash : asked) {
                        const core::OwnershipTorrent &torrent = library.at(rowOf.value(hash));
                        Answers::FilesTorrent out;
                        out.unsure = core::OtherLibraries::unsureText(
                            core::OtherLibraries::withDoubts(unsure.value(hash),
                                                             used.maybe.value(hash),
                                                             unanswered.value(hash)));
                        out.hash = hash;
                        out.name = torrent.name;
                        out.contentPath = ownership.contentPath(hash);
                        out.files = ownership.filesOf(hash);
                        for (const QString &other : ownership.sharesWith(hash))
                            out.sharesWith.append({other, library.at(rowOf.value(other)).name});
                        for (const QString &server : used.servers.value(hash))
                            out.sharesWith.append(
                                {QString(), core::OtherLibraries::torrentOn(server), server});
                        out.notOwned = ownership.notOwnedInRoots({hash});
                        input.torrents.append(out);
                    }
                }
                return Answers::files(input);
            },
            self.data(),
            [reply](const QByteArray &json) { reply(QString::fromUtf8(json)); });
    };

    // `then` once the folders are read, on a worker. Across a pool only a file tells: the asked
    // torrents' files are looked for on its other side, and the ones no torrent seems to have.
    const auto readPlaces = [self, read, places, asked, under](const std::function<void()> &then) {
        core::FileOwnership::run<core::FilePlaces>(
            core::FileOwnership(read->library, self->localFor(), {}, self->nameFor()),
            [library = read->library,
             rowOf = read->rowOf,
             asked,
             under,
             localFor = self->localFor(),
             nameFor = self->nameFor()](const core::FileOwnership &ownership) {
                QStringList folders;
                QStringList atStake;
                if (!under.isEmpty())
                    folders << under;
                for (const QString &hash : asked) {
                    folders << library.at(rowOf.value(hash)).savePath;
                    for (const core::FileOwnership::File &file : ownership.filesOf(hash))
                        atStake << file.path;
                }
                const core::FilePlaces found =
                    core::FileOwnership::readPlaces(library, nameFor, folders, atStake);
                QStringList locals;
                for (const QString &folder : std::as_const(folders))
                    if (const QString local = nameFor(folder); !local.isEmpty())
                        locals << local;
                if (!found.acrossPool(locals))
                    return found;
                const core::FileOwnership placed(library, localFor, found, nameFor);
                const core::FileOwnership::Walk walk =
                    under.isEmpty() ? placed.notOwnedInRoots(asked) : placed.notOwnedUnder({under});
                for (const core::FileOwnership::File &file : walk.notOwned)
                    atStake << file.path;
                return core::FileOwnership::readPlaces(library, nameFor, folders, atStake);
            },
            self.data(),
            [places, then](const core::FilePlaces &found) {
                *places = found;
                then();
            });
    };
    if (!under.isEmpty()) {
        readPlaces([self, read, places, under, answer]() {
            const core::FileOwnership ownership(
                read->library, self->localFor(), *places, self->nameFor());
            OwnershipRead::fill(read,
                                self->m_app->client(),
                                self.data(),
                                ownership.missingFilesFor({under}),
                                answer);
        });
        return;
    }
    // The asked torrents' own lists first: their roots come from them. Then every list a walk
    // of those roots, or board 26's check, needs.
    OwnershipRead::fill(read,
                        m_app->client(),
                        this,
                        asked,
                        [self, read, places, asked, answer, readPlaces](bool ok) {
                            if (self.isNull())
                                return;
                            if (!ok) {
                                answer(false);
                                return;
                            }
                            readPlaces([self, read, places, asked, answer]() {
                                const core::FileOwnership ownership(
                                    read->library, self->localFor(), *places, self->nameFor());
                                QStringList roots;
                                QStringList more;
                                for (const QString &hash : asked) {
                                    roots.append(ownership.rootsOf(hash));
                                    for (const QString &other : ownership.missingFilesToShare(hash))
                                        if (!more.contains(other))
                                            more.append(other);
                                }
                                for (const QString &other : ownership.missingFilesFor(roots))
                                    if (!more.contains(other))
                                        more.append(other);
                                OwnershipRead::fill(
                                    read, self->m_app->client(), self.data(), more, answer);
                            });
                        });
}

core::FileOwnership::LocalFor AgentService::localFor() const
{
    return m_app->ownershipLocalFor();
}

core::FileOwnership::LocalFor AgentService::nameFor() const
{
    return m_app->ownershipNameFor();
}

} // namespace omaseed::app
