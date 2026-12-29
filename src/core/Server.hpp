#pragma once

#include "core/engines/EngineKind.hpp"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QUrl>

namespace omaseed::core {

class ApiError;

/// How a `Server` authenticates. The secret itself (API key or password) is never stored
/// here; it lives in `SecretStore`, keyed by `Server::id`. Which modes an engine offers
/// (C25 K7) is `authModesFor()`.
enum class AuthMode {
    ApiKey, ///< qBittorrent's API key (Bearer)
    Cookie, ///< a username and password: qBittorrent's cookie login, Transmission's Basic
    None,
    Password, ///< one password and no username: deluge-web's
};

/// The sign-in modes `engine` offers, in the order its chips show them (C25 K7): qBittorrent
/// API key, username and password, none; Transmission username and password, none; Deluge
/// its one password. Unknown (not recognised yet) offers qBittorrent's three.
QList<AuthMode> authModesFor(EngineKind engine);

QString authModeToString(AuthMode mode);
/// The modes whose secret is a password (SecretStore::Kind::Password): username and password,
/// and Deluge's lone password. The API key is the other kind.
inline bool usesPassword(AuthMode mode)
{
    return mode == AuthMode::Cookie || mode == AuthMode::Password;
}
AuthMode authModeFromString(const QString &text, bool *ok = nullptr);

/// What a person reads when the server turned the credential down: "wrong username or
/// password" for a cookie login, "the server refused this API key" for a key. Empty for any
/// other failure (unreachable, timed out, …) and for `AuthMode::None`, where the raw error is
/// all there is to say.
QString credentialRefusedText(const ApiError &error, AuthMode mode);

/// What a person reads when TLS refused the server's certificate (ApiError::Kind::Certificate):
/// "untrusted certificate" while none is trusted for the server, "the certificate changed"
/// when `pinned` (Server::certificateSha256) names another one.
QString certificateRefusedText(const QString &pinned);

/// One remote-to-local path rewrite, for servers whose download root is mounted at a
/// different path locally (see the charter's `PathMap`). T2.3 may adapt the shape; kept
/// here as a plain value so `Server` does not depend on the parser module.
struct PathMapping
{
    QString remote;
    QString local;

    bool operator==(const PathMapping &other) const = default;

    QJsonObject toJson() const;
    static PathMapping fromJson(const QJsonObject &object);
};

/// A configured server and the engine it runs (`engine`). Value type: copyable, comparable,
/// JSON round-trippable. Secrets (API key, password) are intentionally absent; see
/// `SecretStore`.
class Server
{
public:
    QString id; ///< stable UUID, generated once with `newId()`
    QString name;
    QUrl url;
    AuthMode authMode = AuthMode::None;
    QString username;
    QList<PathMapping> pathMap;
    bool isDefault = false;
    QDateTime addedAt;
    /// The certificate the person chose to trust for this server (trust on first use, see
    /// CertificatePin), 64 lowercase hex digits; empty when none was. Not a secret.
    QString certificateSha256;
    /// The engine it runs (servers.json v2; a v1 entry is qBittorrent), and the version it
    /// reported at the last contact ("5.2.3"; empty before one). C25 K12. An engine this build
    /// doesn't know (a newer build's) reads as Unknown, its spelling kept in `extra`.
    EngineKind engine = EngineKind::Qbittorrent;
    QString engineVersion;
    /// Deluge's daemon, as deluge-web names it in its host list (web.get_hosts' id): the one
    /// the daemon step picked, connected again when deluge-web has none (C25 K10). Empty for
    /// any other engine, and for a Deluge none was picked for.
    QString daemon;
    /// The folder of the daemon's .torrent files as this machine sees it (a container's
    /// volume, a share), given once in Settings › ENGINE › Backup and read by the torrents
    /// export (docs/DECISIONS.md C40 X3). Empty for a daemon whose files are read where it
    /// says they are, and for a qBittorrent, which sends them over its API.
    QString torrentsFolder;
    /// The keys of this server's servers.json entry that this build doesn't read, as they
    /// were: a newer build's, kept so a save here never drops them. An `engine` or an
    /// `authMode` this build can't read is kept here too, and written back while the field is
    /// still the value it fell back to (Unknown, None). DECISIONS C28.
    QJsonObject extra;

    Server() = default;

    /// A fresh, random, stable identifier for a new server.
    static QString newId();

    /// True for a qBittorrent: no engine recorded (every server before #84), or
    /// "qbittorrent". Any other engine is listed but never connected to (C28) until this
    /// build drives it (C25 K9, `isEngineDriven`).
    bool isQbittorrent() const;
    /// A file on this computer, named by its path here, is one the server can read (SR10,
    /// #194): the address is this computer (a loopback address, or its own name) and no path
    /// map is configured, on or off. A path map says the server sees other folders, as a
    /// qBittorrent in a container on 127.0.0.1 does, so it reads a URL, not a path here. Only
    /// the file-picking meaning of "local": localhost's auth bypass is the server's own call.
    bool readsThisComputersFiles() const;
    /// Its address is this computer: a loopback address, or its own name.
    bool isThisComputer() const;
    /// The engine's name for a sentence: "Transmission", "Deluge", an engine this build
    /// doesn't know as servers.json spells it; empty for a qBittorrent or an unreadable value.
    QString engineName() const;
    /// The engine as servers.json spells it ("qbittorrent", "transmission"); an engine this
    /// build doesn't know as it was stored ("rtorrent"), empty when that value wasn't text.
    /// What the status file's `server.engine` carries (#239).
    QString engineSpelling() const;

    QJsonObject toJson() const;

    /// Parses a `Server` from `object`. Unknown keys are kept, as they are, in `extra`. `ok`,
    /// if given, is set to false when the object is missing a usable `id` (the only field this
    /// refuses to guess).
    static Server fromJson(const QJsonObject &object, bool *ok = nullptr);

    bool operator==(const Server &other) const = default;
};

} // namespace omaseed::core
