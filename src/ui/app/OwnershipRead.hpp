#pragma once

// OwnershipRead — the library core::FileOwnership needs, with the file lists it asks for read
// from the server a few at a time. `omaseed files` (AgentFiles.cpp, C56 RF1) and a delete's
// check of its torrents' folders (AppDelete.cpp, RF2) both gather through it.

#include "core/FileOwnership.hpp"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <memory>

namespace omaseed::core {
class EngineClient;
class TorrentModel;
} // namespace omaseed::core

namespace omaseed::app {

class OwnershipRead
{
public:
    /// The library as `torrents` holds it now, every file list still unknown.
    explicit OwnershipRead(const core::TorrentModel *torrents);

    QList<core::OwnershipTorrent> library;
    QHash<QString, qsizetype> rowOf; ///< hash → its index in `library`

    /// Reads the file lists of `hashes` not yet known into `read`, a few at a time, then calls
    /// `then` on the main thread (at once when there is none to read or no client). A list the
    /// server refuses stays unknown: its torrent then owns everything under its content path.
    /// Nothing more is called once `context` is gone.
    static void fill(const std::shared_ptr<OwnershipRead> &read,
                     core::EngineClient *client,
                     QObject *context,
                     const QStringList &hashes,
                     std::function<void()> then);

private:
    static void pump(const std::shared_ptr<OwnershipRead> &read);

    QStringList m_queue;
    int m_inFlight = 0;
    std::function<void()> m_then;
    QPointer<core::EngineClient> m_client;
    QPointer<QObject> m_context;
};

} // namespace omaseed::app
