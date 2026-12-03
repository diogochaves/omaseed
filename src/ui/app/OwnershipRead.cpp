#include "ui/app/OwnershipRead.hpp"

#include "core/Reply.hpp"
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

OwnershipRead::OwnershipRead(const core::TorrentModel *torrents)
{
    library.reserve(torrents->count());
    for (int row = 0; row < torrents->count(); ++row) {
        const core::Torrent &torrent = torrents->torrentAt(row);
        core::OwnershipTorrent out;
        out.hash = torrent.hash;
        out.name = torrent.name;
        out.savePath = torrent.savePath;
        out.contentPath = torrent.contentPath;
        out.size = torrent.size;
        rowOf.insert(out.hash, library.size());
        library.append(out);
    }
}

void OwnershipRead::fill(const std::shared_ptr<OwnershipRead> &read,
                         core::EngineClient *client,
                         QObject *context,
                         const QStringList &hashes,
                         std::function<void()> then)
{
    read->m_queue.clear();
    for (const QString &hash : hashes)
        if (read->rowOf.contains(hash) && !read->library.at(read->rowOf.value(hash)).filesKnown &&
            !read->m_queue.contains(hash))
            read->m_queue.append(hash);
    if (read->m_queue.isEmpty() || client == nullptr) {
        // No server to ask: every list stays unknown, and FileOwnership owns their content.
        then();
        return;
    }
    read->m_client = client;
    read->m_context = context;
    read->m_then = std::move(then);
    pump(read);
}

void OwnershipRead::pump(const std::shared_ptr<OwnershipRead> &read)
{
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
                if (read->m_context.isNull())
                    return;
                if (read->m_queue.isEmpty() && read->m_inFlight == 0) {
                    const std::function<void()> then = std::move(read->m_then);
                    read->m_then = nullptr;
                    if (then)
                        then();
                    return;
                }
                pump(read);
            });
    }
}

} // namespace omaseed::app
