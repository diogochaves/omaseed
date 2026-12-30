#include "ui/app/OwnershipRead.hpp"

#include "core/Reply.hpp"
#include "core/SharedData.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/DetailsData.hpp"
#include "core/engines/EngineClient.hpp"

#include <algorithm>
#include <cmath>

namespace omaseed::app {

namespace {

/// How many file lists are asked of the server at once.
constexpr int kFilesInFlight = 8;

} // namespace

QList<core::OwnershipTorrent> fileUsers(const core::TorrentModel *torrents,
                                        const QHash<QString, QStringList> &alsoAt,
                                        const QList<core::OwnershipTorrent> &others)
{
    QList<core::OwnershipTorrent> library;
    library.reserve(torrents->count() + others.size());
    for (int row = 0; row < torrents->count(); ++row) {
        const core::Torrent &torrent = torrents->torrentAt(row);
        core::OwnershipTorrent out;
        out.hash = torrent.hash;
        out.name = torrent.name;
        out.savePath = torrent.savePath;
        out.contentPath = torrent.contentPath;
        out.size = torrent.size;
        out.alsoAt = alsoAt.value(torrent.hash);
        library.append(out);
    }
    library.append(others);
    return library;
}

bool isInIncompleteFolder(const core::Torrent &torrent)
{
    return !torrent.downloadPath.isEmpty() && !torrent.isComplete() &&
           core::SharedData::normalize(torrent.downloadPath) !=
               core::SharedData::normalize(torrent.savePath);
}

OwnershipRead::OwnershipRead(const core::TorrentModel *torrents,
                             const QHash<QString, QStringList> &alsoAt,
                             const QList<core::OwnershipTorrent> &others)
    : library(fileUsers(torrents, alsoAt, others))
{
    for (qsizetype row = 0; row < torrents->count(); ++row)
        rowOf.insert(library.at(row).hash, row);
}

void OwnershipRead::fill(const std::shared_ptr<OwnershipRead> &read,
                         core::EngineClient *client,
                         QObject *context,
                         const QStringList &hashes,
                         Then then)
{
    read->m_queue.clear();
    for (const QString &hash : hashes)
        if (read->rowOf.contains(hash) && !read->library.at(read->rowOf.value(hash)).filesKnown &&
            !read->m_queue.contains(hash))
            read->m_queue.append(hash);
    if (read->m_queue.isEmpty()) {
        then(true);
        return;
    }
    if (client == nullptr) {
        // #346: no server to ask. The caller must not act on lists it never read.
        then(false);
        return;
    }
    read->m_client = client;
    read->m_context = context;
    read->m_then = std::move(then);
    // #346: a client that goes away drops its replies unanswered; without this `then` would
    // never be called, and an agent's delete would never hear back.
    QObject::disconnect(read->m_gone);
    read->m_gone =
        QObject::connect(client, &QObject::destroyed, context, [read]() { finish(read, false); });
    pump(read);
}

void OwnershipRead::finish(const std::shared_ptr<OwnershipRead> &read, bool ok)
{
    QObject::disconnect(read->m_gone);
    read->m_gone = {};
    read->m_queue.clear();
    const Then then = std::move(read->m_then);
    read->m_then = nullptr;
    if (then && !read->m_context.isNull())
        then(ok);
}

void OwnershipRead::pump(const std::shared_ptr<OwnershipRead> &read)
{
    if (read->m_client.isNull()) {
        finish(read, false);
        return;
    }
    while (!read->m_client.isNull() && !read->m_context.isNull() &&
           read->m_inFlight < kFilesInFlight && !read->m_queue.isEmpty()) {
        const QString hash = read->m_queue.takeFirst();
        ++read->m_inFlight;
        read->m_client->files(hash)->then(
            read->m_context.data(),
            [read, hash](const core::Result<QList<core::ContentFile>> &result) {
                --read->m_inFlight;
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
                if (read->m_context.isNull() || !read->m_then)
                    return; // gone, or already answered (the client went away)
                if (read->m_queue.isEmpty() && read->m_inFlight == 0) {
                    finish(read, true);
                    return;
                }
                pump(read);
            });
    }
}

} // namespace omaseed::app
