// AgentService's `files` (DECISIONS C56 RF1, #327), kept out of AgentService.cpp so it reads as
// one piece: the torrents matched, the file lists it needs read from the server (a few at a
// time), then core::FileOwnership walks this machine's folders and AgentAnswers::files says it.
#include "core/AgentFiles.hpp"
#include "core/AgentWords.hpp"
#include "core/FileOwnership.hpp"
#include "core/FreeSpace.hpp"
#include "core/Reply.hpp"
#include "core/SharedData.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentModel.hpp"
#include "core/Version.hpp"
#include "core/engines/DetailsData.hpp"
#include "core/engines/EngineClient.hpp"
#include "ui/app/AgentService.hpp"
#include "ui/app/App.hpp"

#include <QPointer>

#include <algorithm>
#include <cmath>
#include <memory>

namespace omaseed::app {

namespace Answers = core::AgentAnswers;

namespace {

/// How many file lists are asked of the server at once.
constexpr int kFilesInFlight = 8;

} // namespace

/// One files read as it gathers the file lists.
struct AgentService::FilesRead
{
    QList<core::OwnershipTorrent> library;
    QHash<QString, qsizetype> rowOf;
    QStringList queue;
    int inFlight = 0;
    std::function<void()> then;
};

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

    auto read = std::make_shared<FilesRead>();
    const core::TorrentModel *torrents = m_app->engine()->torrents();
    read->library.reserve(torrents->count());
    for (int row = 0; row < torrents->count(); ++row) {
        const core::Torrent &torrent = torrents->torrentAt(row);
        core::OwnershipTorrent out;
        out.hash = torrent.hash;
        out.name = torrent.name;
        out.savePath = torrent.savePath;
        out.contentPath = torrent.contentPath;
        out.size = torrent.size;
        read->rowOf.insert(out.hash, read->library.size());
        read->library.append(out);
    }

    const QString under = core::SharedData::normalize(parsed.options.under);
    QPointer<AgentService> self(this);
    const auto answer = [self, read, asked, under, current, reply]() {
        if (self.isNull())
            return;
        // The walks read disk (up to FileOwnership::kWalkCap files each) and stat every file
        // they find: never on the main thread (#327; a large library froze it, #314, #323). The
        // worker gets plain copies: the library as read, the probe's snapshot in localFor.
        const QList<core::OwnershipTorrent> library = read->library;
        const QHash<QString, qsizetype> rowOf = read->rowOf;
        core::FileOwnership::run<QByteArray>(
            core::FileOwnership(library, self->localFor()),
            [library, rowOf, asked, under, current](const core::FileOwnership &ownership) {
                Answers::FilesInput input;
                input.at = QDateTime::currentDateTimeUtc();
                input.omaseed = core::version();
                input.server = current;
                input.under = under;
                if (!under.isEmpty()) {
                    input.underWalk = ownership.notOwnedUnder({under});
                } else {
                    for (const QString &hash : asked) {
                        const core::OwnershipTorrent &torrent = library.at(rowOf.value(hash));
                        Answers::FilesTorrent out;
                        out.hash = hash;
                        out.name = torrent.name;
                        out.contentPath = ownership.contentPath(hash);
                        out.files = ownership.filesOf(hash);
                        for (const QString &other : ownership.sharesWith(hash))
                            out.sharesWith.append({other, library.at(rowOf.value(other)).name});
                        out.notOwned = ownership.notOwnedInRoots({hash});
                        input.torrents.append(out);
                    }
                }
                return Answers::files(input);
            },
            self.data(),
            [reply](const QByteArray &json) { reply(QString::fromUtf8(json)); });
    };

    if (!under.isEmpty()) {
        const core::FileOwnership ownership(read->library, localFor());
        readFiles(read, ownership.missingFilesFor({under}), answer);
        return;
    }
    // The asked torrents' own lists first: their roots come from them. Then every list a walk
    // of those roots, or board 26's check, needs.
    readFiles(read, asked, [self, read, asked, answer]() {
        if (self.isNull())
            return;
        const core::FileOwnership ownership(read->library, self->localFor());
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
        self->readFiles(read, more, answer);
    });
}

core::FileOwnership::LocalFor AgentService::localFor() const
{
    // C14 E11: "" where this machine can't see the server's disks. A copy of the probe as it is
    // now, so a walk on a worker thread reads no App state.
    return [probe = m_app->freeSpaceProbe()](const QString &serverPath) {
        return probe.localPathFor(serverPath);
    };
}

void AgentService::readFiles(const std::shared_ptr<FilesRead> &read,
                             const QStringList &hashes,
                             std::function<void()> then)
{
    core::EngineClient *client = m_app->client();
    read->queue.clear();
    for (const QString &hash : hashes)
        if (read->rowOf.contains(hash) && !read->library.at(read->rowOf.value(hash)).filesKnown)
            read->queue.append(hash);
    if (read->queue.isEmpty() || client == nullptr) {
        // No server to ask: every list stays unknown, and FileOwnership owns their content.
        then();
        return;
    }
    read->then = std::move(then);
    pumpFiles(read);
}

void AgentService::pumpFiles(const std::shared_ptr<FilesRead> &read)
{
    core::EngineClient *client = m_app->client();
    QPointer<AgentService> self(this);
    while (client != nullptr && read->inFlight < kFilesInFlight && !read->queue.isEmpty()) {
        const QString hash = read->queue.takeFirst();
        ++read->inFlight;
        client->files(hash)->then(
            this, [self, read, hash](const core::Result<QList<core::ContentFile>> &result) {
                --read->inFlight;
                // A refusal (the torrent went away) leaves its list unknown: it owns its
                // content path, so nothing of it is called not owned.
                if (!result.isError()) {
                    core::OwnershipTorrent &torrent = read->library[read->rowOf.value(hash)];
                    torrent.filesKnown = true;
                    for (const core::ContentFile &file : result.value()) {
                        const double progress = std::clamp(file.progress, 0.0, 1.0);
                        torrent.files.append(
                            {file.path,
                             file.size,
                             progress >= 1.0 ? file.size
                                             : qint64(std::floor(double(file.size) * progress))});
                    }
                }
                if (self.isNull())
                    return;
                if (read->queue.isEmpty() && read->inFlight == 0) {
                    const std::function<void()> then = std::move(read->then);
                    read->then = nullptr;
                    if (then)
                        then();
                    return;
                }
                self->pumpFiles(read);
            });
    }
}

} // namespace omaseed::app
