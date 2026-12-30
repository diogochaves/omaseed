#pragma once

// AgentFiles — `omaseed files`, which files are whose (DECISIONS C56 RF1, #327): each named
// torrent's content path, its files, the torrents its files overlap and what no torrent owns
// under its roots; or, with `--under FOLDER`, what no torrent owns under a folder. Made from
// plain inputs, as AgentSpace's; app::AgentService fills them through core::FileOwnership.
// Paths are the server's, as it writes them. Pure Qt Core.

#include "core/AgentAnswers.hpp"
#include "core/FileOwnership.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace omaseed::core::AgentAnswers {

/// A torrent another one shares files with.
struct FilesSharer
{
    QString hash; ///< "" for another saved server's
    QString name;
    /// Not "": another saved server's torrent, by that server's name, as omaseed last saw it
    /// (DECISIONS C85 RC1). Its own name isn't kept: `name` is "a torrent on SERVER".
    QString server = {};
};

/// One named torrent, as files says it.
struct FilesTorrent
{
    QString hash;
    QString name;
    QString contentPath;
    QList<FileOwnership::File> files;
    QList<FilesSharer> sharesWith;
    FileOwnership::Walk notOwned; ///< under its roots
    /// The line about the other saved servers that may use its files, though nothing says whether
    /// (OtherLibraries::unsureText); "" for none.
    QString unsure = {};
};

/// Everything files says.
struct FilesInput
{
    QDateTime at;
    QString omaseed;
    Server server;
    QString under;                 ///< --under's folder; "" when torrents were named
    FileOwnership::Walk underWalk; ///< with --under
    QString underUnsure;           ///< FilesTorrent::unsure for the folder, with --under
    QList<FilesTorrent> torrents;  ///< without --under, in the order asked
};

/// files' one JSON object.
QByteArray files(const FilesInput &input);

} // namespace omaseed::core::AgentAnswers
