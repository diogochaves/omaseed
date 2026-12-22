#include "core/ServerStore.hpp"

#include "core/KeepAside.hpp"
#include "core/Paths.hpp"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLoggingCategory>
#include <QSaveFile>

#include <algorithm>
#include <utility>

namespace omaseed::core {

namespace {

Q_LOGGING_CATEGORY(lcServers, "omaseed.servers", QtInfoMsg)

/// The version a file this build starts is written with: 2 since #84, the engine of each
/// server (Server::engine). 1 had none: all qBittorrent.
constexpr int kFileVersion = 2;
/// The newest version this build reads. A newer build's keys are kept as they are
/// (Server::extra) and written back (DECISIONS C28).
constexpr int kNewestReadable = 2;

QFileDevice::Permissions ownerReadWrite()
{
    return QFileDevice::ReadOwner | QFileDevice::WriteOwner;
}

QFileDevice::Permissions ownerReadWriteExec()
{
    return ownerReadWrite() | QFileDevice::ExeOwner;
}

} // namespace

ServerStore::ServerStore(QObject *parent)
    : QObject(parent)
{}

QString ServerStore::filePath()
{
    return paths::configDir() + QStringLiteral("/servers.json");
}

int ServerStore::indexOf(const QString &id) const
{
    for (int i = 0; i < m_servers.size(); ++i) {
        if (m_servers.at(i).id == id)
            return i;
    }
    return -1;
}

void ServerStore::failLoad(const QString &message)
{
    m_loadError = message;
    m_fileUnreadable = true;
    m_keptPath = filePath();
    qCWarning(lcServers).noquote() << message;
    // Moved aside now rather than at the next save, so the first-run page can say where the
    // user's list went before anything is added (Q9).
    moveUnreadableAside();
    Q_EMIT loadFailed(message);
}

bool ServerStore::moveUnreadableAside() const
{
    if (!m_fileUnreadable)
        return true;
    if (!QFile::exists(filePath())) {
        m_fileUnreadable = false;
        return true;
    }
    const QString aside = keepAside(filePath());
    if (aside.isEmpty()) {
        qCWarning(lcServers).noquote()
            << QStringLiteral("%1 is unreadable and could not be moved aside; it stays in place")
                   .arg(filePath());
        return false;
    }
    qCWarning(lcServers).noquote()
        << QStringLiteral("moved the unreadable %1 to %2").arg(filePath(), aside);
    m_fileUnreadable = false;
    m_keptPath = aside;
    return true;
}

bool ServerStore::load()
{
    QFile file(filePath());
    if (!file.exists())
        return true; // nothing on disk yet; not an error

    if (!file.open(QIODevice::ReadOnly)) {
        failLoad(QStringLiteral("could not open %1: %2").arg(file.fileName(), file.errorString()));
        return false;
    }

    const QByteArray bytes = file.readAll();
    file.close();

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        failLoad(QStringLiteral("%1 is not valid JSON: %2")
                     .arg(file.fileName(), parseError.errorString()));
        return false;
    }

    const QJsonObject root = doc.object();
    const int version = root.value(QStringLiteral("version")).toInt(kFileVersion);
    if (version > kNewestReadable) {
        failLoad(QStringLiteral("%1 has version %2, this build understands up to %3")
                     .arg(file.fileName())
                     .arg(version)
                     .arg(kNewestReadable));
        return false;
    }
    m_loadError.clear();
    m_keptPath.clear();
    m_fileUnreadable = false;

    QList<Server> loaded;
    for (const QJsonValue &value : root.value(QStringLiteral("servers")).toArray()) {
        if (!value.isObject())
            continue;
        bool ok = false;
        Server server = Server::fromJson(value.toObject(), &ok);
        if (ok)
            loaded.append(server);
    }

    m_servers = loaded;
    m_defaultId = root.value(QStringLiteral("defaultId")).toString();
    m_fileVersion = std::max(version, kFileVersion);
    m_rootExtra = root;
    for (const QString &known :
         {QStringLiteral("version"), QStringLiteral("servers"), QStringLiteral("defaultId")})
        m_rootExtra.remove(known);

    // The default flag on each server mirrors the store's defaultId; keep them consistent
    // regardless of what an older or hand-edited file happened to record per-server.
    for (Server &server : m_servers)
        server.isDefault = (server.id == m_defaultId);

    Q_EMIT changed();
    return true;
}

bool ServerStore::save() const
{
    m_saveError.clear();
    if (!m_persistent)
        return true;

    const QString dir = paths::configDir();
    QDir().mkpath(dir);
    QFile::setPermissions(dir, ownerReadWriteExec());

    // The file on disk could not be read (corrupt, or written by a newer build) and load()
    // could not move it aside: it may hold the user's whole server list, so it is never
    // overwritten. One more try; if it still cannot be moved, nothing is written at all.
    if (!moveUnreadableAside()) {
        qCWarning(lcServers).noquote()
            << QStringLiteral("not saving: %1 is unreadable and could not be moved aside")
                   .arg(filePath());
        m_saveError =
            QStringLiteral("%1 can't be read and couldn't be moved aside").arg(filePath());
        return false;
    }

    QJsonArray array;
    for (const Server &server : m_servers) {
        Server toWrite = server;
        toWrite.isDefault = (server.id == m_defaultId);
        array.append(toWrite.toJson());
    }

    QJsonObject root = m_rootExtra;
    root[QStringLiteral("version")] = m_fileVersion;
    root[QStringLiteral("servers")] = array;
    root[QStringLiteral("defaultId")] = m_defaultId;

    QSaveFile file(filePath());
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        m_saveError = QStringLiteral("cannot write %1: %2").arg(filePath(), file.errorString());
        qCWarning(lcServers).noquote() << m_saveError;
        return false;
    }
    m_unsaved = false;

    QFile::setPermissions(filePath(), ownerReadWrite());
    return true;
}

QList<Server> ServerStore::servers() const
{
    return m_servers;
}

int ServerStore::count() const
{
    return m_servers.size();
}

std::optional<Server> ServerStore::byId(const QString &id) const
{
    const int i = indexOf(id);
    if (i < 0)
        return std::nullopt;
    Server server = m_servers.at(i);
    server.isDefault = (server.id == m_defaultId);
    return server;
}

std::optional<Server> ServerStore::defaultServer() const
{
    if (m_defaultId.isEmpty())
        return std::nullopt;
    return byId(m_defaultId);
}

bool ServerStore::keepIfSaved(QList<Server> servers, QString defaultId)
{
    // By value: a caller hands in m_defaultId itself when it stays.
    const QList<Server> before = std::exchange(m_servers, std::move(servers));
    const QString defaultBefore = std::exchange(m_defaultId, std::move(defaultId));
    if (save())
        return true;
    m_servers = before;
    m_defaultId = defaultBefore;
    return false;
}

bool ServerStore::add(const Server &server)
{
    m_saveError.clear();
    if (server.id.isEmpty() || indexOf(server.id) >= 0)
        return false;

    const bool first = m_defaultId.isEmpty() || m_servers.isEmpty();
    if (!keepIfSaved(m_servers + QList<Server>{server}, first ? server.id : m_defaultId))
        return false;
    Q_EMIT added(server.id);
    Q_EMIT changed();
    return true;
}

bool ServerStore::update(const Server &server)
{
    m_saveError.clear();
    const int i = indexOf(server.id);
    if (i < 0)
        return false;

    QList<Server> servers = m_servers;
    servers[i] = server;
    if (!keepIfSaved(servers, m_defaultId))
        return false;
    Q_EMIT updated(server.id);
    Q_EMIT changed();
    return true;
}

bool ServerStore::follow(const Server &server)
{
    m_saveError.clear();
    const int i = indexOf(server.id);
    if (i < 0)
        return false;

    m_servers[i] = server;
    m_unsaved = true;
    const bool ok = save();
    Q_EMIT updated(server.id);
    Q_EMIT changed();
    return ok;
}

bool ServerStore::remove(const QString &id)
{
    m_saveError.clear();
    const int i = indexOf(id);
    if (i < 0)
        return false;

    QList<Server> servers = m_servers;
    servers.removeAt(i);
    const QString first = servers.isEmpty() ? QString() : servers.constFirst().id;
    if (!keepIfSaved(servers, m_defaultId == id ? first : m_defaultId))
        return false;
    Q_EMIT removed(id);
    Q_EMIT changed();
    return true;
}

bool ServerStore::setDefault(const QString &id)
{
    m_saveError.clear();
    if (!id.isEmpty() && indexOf(id) < 0)
        return false;

    const bool saved = (m_defaultId == id && !m_unsaved);
    m_defaultId = id;
    m_unsaved = !saved;
    const bool ok = saved || save();
    Q_EMIT changed();
    return ok;
}

} // namespace omaseed::core
