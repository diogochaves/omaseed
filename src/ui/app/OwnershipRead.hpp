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
struct Torrent;
} // namespace omaseed::core

namespace omaseed::app {

/// Who may use a file: every torrent of `torrents`, each where its save path says and where its
/// files are, or are about to be, besides (`alsoAt`, MoveJob::filesAlsoAt). The one library a
/// delete, a plan and a move's source delete ask, the window's and an agent's; every file list
/// still unknown. `others`: the other saved servers' (App::otherUsers), after them.
QList<core::OwnershipTorrent> fileUsers(const core::TorrentModel *torrents,
                                        const QHash<QString, QStringList> &alsoAt,
                                        const QList<core::OwnershipTorrent> &others = {});

/// An incomplete torrent whose files are in the incomplete folder: a look at its save path says
/// nothing of them, and the engine deletes them as it always did.
bool isInIncompleteFolder(const core::Torrent &torrent);

class OwnershipRead
{
public:
    /// fileUsers() now.
    OwnershipRead(const core::TorrentModel *torrents,
                  const QHash<QString, QStringList> &alsoAt,
                  const QList<core::OwnershipTorrent> &others = {});

    QList<core::OwnershipTorrent> library;
    /// hash → its index in `library`; the server's own torrents only.
    QHash<QString, qsizetype> rowOf;

    /// What `then` gets: true once every list asked was answered (a refusal included), false
    /// when the client went away first (#346: the caller answers "the server went away").
    using Then = std::function<void(bool ok)>;

    /// Reads the file lists of `hashes` not yet known into `read`, a few at a time, then calls
    /// `then` on the main thread (at once when there is none to read; with false at once when
    /// there is no client, or when it goes away while lists are in flight). A list the server
    /// refuses stays unknown: its torrent then owns everything under its content path. Nothing
    /// more is called once `context` is gone.
    static void fill(const std::shared_ptr<OwnershipRead> &read,
                     core::EngineClient *client,
                     QObject *context,
                     const QStringList &hashes,
                     Then then);

private:
    static void pump(const std::shared_ptr<OwnershipRead> &read);
    /// Calls `m_then` once, with `ok`, and stops listening for the client going away.
    static void finish(const std::shared_ptr<OwnershipRead> &read, bool ok);

    QStringList m_queue;
    int m_inFlight = 0;
    Then m_then;
    QMetaObject::Connection m_gone;
    QPointer<core::EngineClient> m_client;
    QPointer<QObject> m_context;
};

} // namespace omaseed::app
