#include "core/engines/EngineClient.hpp"

namespace omaseed::core {

EngineClient::~EngineClient() = default;

Reply<QList<LogEntry>> *EngineClient::log(int, bool)
{
    return unsupported<QList<LogEntry>>(QStringLiteral("the engine's log"));
}

Reply<Done> *EngineClient::pointAt(const QStringList &, const QString &)
{
    return unsupported<Done>(QStringLiteral("re-pointing a torrent without moving its files"));
}

Reply<Done> *EngineClient::queueTop(const QStringList &)
{
    return unsupported<Done>(QStringLiteral("the queue's head"));
}

Reply<Done> *EngineClient::queueBottom(const QStringList &)
{
    return unsupported<Done>(QStringLiteral("the queue's end"));
}

Reply<FetchedMetadata> *EngineClient::fetchMetadata(const QString &, const QString &)
{
    return unsupported<FetchedMetadata>(QStringLiteral("files before the add"));
}

Reply<FreeSpaceAt> *EngineClient::freeSpace(const QString &)
{
    return unsupported<FreeSpaceAt>(QStringLiteral("free space by path"));
}

Reply<ServerFolder> *EngineClient::folderContent(const QString &)
{
    auto *reply = new Reply<ServerFolder>(this);
    ServerFolder folder;
    folder.state = ServerFolder::State::Unsupported;
    QTimer::singleShot(
        0, reply, [reply, folder]() { reply->complete(Result<ServerFolder>(folder)); });
    return reply;
}

Reply<QVariantMap> *EngineClient::sessionPreferences()
{
    return unsupported<QVariantMap>(QStringLiteral("the session's settings"));
}

Reply<Done> *EngineClient::setSessionPreferences(const QVariantMap &)
{
    return unsupported<Done>(QStringLiteral("the session's settings"));
}

Reply<bool> *EngineClient::testPort()
{
    return unsupported<bool>(QStringLiteral("a port test"));
}

} // namespace omaseed::core
