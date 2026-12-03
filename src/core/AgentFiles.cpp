#include "core/AgentFiles.hpp"

#include "core/AgentWords.hpp"

#include <QJsonArray>
#include <QJsonObject>

namespace omaseed::core::AgentAnswers {

namespace {

QJsonArray notOwnedJson(const FileOwnership::Walk &walk)
{
    QJsonArray files;
    for (const FileOwnership::File &file : walk.notOwned)
        files.append(
            QJsonObject{{QStringLiteral("path"), file.path}, {QStringLiteral("size"), file.size}});
    return files;
}

} // namespace

QByteArray files(const FilesInput &input)
{
    QList<std::pair<QString, QJsonValue>> fields =
        envelope(QStringLiteral("files"), input.at, input.omaseed);
    fields.append({QStringLiteral("server"), serverJson(input.server)});
    if (!input.under.isEmpty()) {
        fields.append({
            {QStringLiteral("under"), input.under},
            {QStringLiteral("seen"), input.underWalk.seen},
            {QStringLiteral("capped"), input.underWalk.capped},
            {QStringLiteral("notOwned"), notOwnedJson(input.underWalk)},
        });
        return AgentWords::orderedJson(fields);
    }

    QJsonArray torrents;
    for (const FilesTorrent &torrent : input.torrents) {
        QJsonArray files;
        for (const FileOwnership::File &file : torrent.files)
            files.append(QJsonObject{{QStringLiteral("path"), file.path},
                                     {QStringLiteral("size"), file.size},
                                     {QStringLiteral("done"), file.done}});
        QJsonArray sharers;
        for (const FilesSharer &sharer : torrent.sharesWith)
            sharers.append(QJsonObject{{QStringLiteral("hash"), sharer.hash},
                                       {QStringLiteral("name"), sharer.name}});
        torrents.append(QJsonObject{
            {QStringLiteral("hash"), torrent.hash},
            {QStringLiteral("name"), torrent.name},
            {QStringLiteral("contentPath"), torrent.contentPath},
            {QStringLiteral("files"), files},
            {QStringLiteral("sharesWith"), sharers},
            {QStringLiteral("seen"), torrent.notOwned.seen},
            {QStringLiteral("capped"), torrent.notOwned.capped},
            {QStringLiteral("notOwned"), notOwnedJson(torrent.notOwned)},
        });
    }
    fields.append(
        {{QStringLiteral("under"), QJsonValue::Null}, {QStringLiteral("torrents"), torrents}});
    return AgentWords::orderedJson(fields);
}

} // namespace omaseed::core::AgentAnswers
