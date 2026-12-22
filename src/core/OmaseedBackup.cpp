#include "core/OmaseedBackup.hpp"

#include "core/AgentGate.hpp"
#include "core/Paths.hpp"
#include "core/SeedLedger.hpp"
#include "core/ServerStore.hpp"
#include "core/StateFile.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QUuid>

namespace omaseed::core {

namespace {

const QString kManifest = QStringLiteral("manifest.json");
const QString kState = QStringLiteral("state.json");
const QString kServers = QStringLiteral("servers.json");
/// What follows the name of a settings file or a server list that doesn't parse (#394).
const QString kUnreadable = QStringLiteral(".unreadable");
const QString kLedgerDir = QStringLiteral("ledger/");
const QByteArray kSqliteMagic("SQLite format 3\0", 16);

/// The person's own folders a backup carries (#362): one folder per skin or layout, and in
/// each the one file that feature reads (C37 U1, C49 LY1 a).
struct UserFolder
{
    QString prefix; ///< the tar entries' first part, with its slash
    QString file;   ///< the one file in each folder
    bool skins;
};
const UserFolder kUserFolders[] = {
    {QStringLiteral("skins/"), QStringLiteral("skin.json"), true},
    {QStringLiteral("layouts/"), QStringLiteral("layout.json"), false},
};

bool isUserFolderEntry(const QString &name)
{
    for (const UserFolder &kind : kUserFolders) {
        if (name.startsWith(kind.prefix))
            return true;
    }
    return false;
}

/// A folder name a backup may write: no `/` (nor a Windows one), not hidden, so neither `.`
/// nor `..`, and not empty.
bool safeFolderName(const QString &name)
{
    return !name.isEmpty() && !name.startsWith(QLatin1Char('.')) &&
           !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\')) &&
           !name.contains(QChar(0));
}

/// The kind and folder name of `entry` when it is `<kind>/<name>/<its file>` with a safe
/// name; nothing otherwise.
std::optional<std::pair<const UserFolder *, QString>> userFolderOf(const QString &entry)
{
    for (const UserFolder &kind : kUserFolders) {
        if (!entry.startsWith(kind.prefix))
            continue;
        const QString rest = entry.mid(kind.prefix.size());
        const QString tail = QLatin1Char('/') + kind.file;
        if (!rest.endsWith(tail))
            return std::nullopt;
        const QString name = rest.chopped(tail.size());
        if (!safeFolderName(name))
            return std::nullopt;
        return std::pair{&kind, name};
    }
    return std::nullopt;
}

QString dirOf(const UserFolder &kind, const OmaseedBackup::Sources &sources)
{
    return kind.skins ? sources.skinsDir : sources.layoutsDir;
}

QFileDevice::Permissions ownerOnly()
{
    return QFileDevice::ReadOwner | QFileDevice::WriteOwner;
}

/// A file's bytes; nothing when it does not exist or cannot be read.
std::optional<QByteArray> readAll(const QString &path)
{
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly))
        return std::nullopt;
    return file.readAll();
}

bool writeAtomically(const QString &path, const QByteArray &bytes, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error)
            *error = QStringLiteral("cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    QFile::setPermissions(path, ownerOnly());
    return true;
}

/// A connection of its own to a SQLite file, closed and removed on the way out.
class Sqlite
{
public:
    explicit Sqlite(const QString &path)
        : m_name(QStringLiteral("omaseed-backup-") + QUuid::createUuid().toString(QUuid::Id128))
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        db.setDatabaseName(path);
        m_ok = db.open();
        if (!m_ok)
            m_error = db.lastError().text();
    }
    ~Sqlite()
    {
        {
            QSqlDatabase db = QSqlDatabase::database(m_name, false);
            db.close();
        }
        QSqlDatabase::removeDatabase(m_name);
    }
    Sqlite(const Sqlite &) = delete;
    Sqlite &operator=(const Sqlite &) = delete;

    bool ok() const { return m_ok; }
    QString error() const { return m_error; }
    QSqlDatabase db() const { return QSqlDatabase::database(m_name, false); }

private:
    QString m_name;
    bool m_ok = false;
    QString m_error;
};

/// A consistent copy of a ledger file, taken with `VACUUM INTO` (safe while SeedLedger has the
/// file open and writing). Nothing when there is no file or SQLite refuses.
std::optional<QByteArray> snapshotLedger(const QString &path, QString *error)
{
    if (!QFileInfo::exists(path))
        return std::nullopt;
    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        if (error)
            *error = QStringLiteral("no temporary folder for the history copy");
        return std::nullopt;
    }
    const QString out = tmp.filePath(QStringLiteral("ledger.sqlite"));
    {
        Sqlite sqlite(path);
        if (!sqlite.ok()) {
            if (error)
                *error = QStringLiteral("cannot read %1: %2").arg(path, sqlite.error());
            return std::nullopt;
        }
        QSqlQuery q(sqlite.db());
        q.prepare(QStringLiteral("VACUUM INTO ?"));
        q.addBindValue(out);
        if (!q.exec()) {
            if (error)
                *error = QStringLiteral("cannot copy %1: %2").arg(path, q.lastError().text());
            return std::nullopt;
        }
    }
    return readAll(out);
}

QJsonObject parseObject(const QByteArray &bytes, bool *ok)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    *ok = parseError.error == QJsonParseError::NoError && doc.isObject();
    return doc.object();
}

/// A section of state.json keyed by server id as a restore writes it (`tables`, #34): each
/// of the backup's under the id its server has here, and this machine's own for the servers
/// here that the backup brings none for. An entry whose server is neither here nor restored
/// goes: its id could be another server's here.
QJsonObject restoredByServer(const QJsonObject &backup,
                             const QJsonObject &here,
                             const QHash<QString, QString> &localIdOf,
                             const QList<Server> &local)
{
    QJsonObject out;
    for (auto it = backup.constBegin(); it != backup.constEnd(); ++it) {
        const QString id = localIdOf.value(it.key());
        if (!id.isEmpty())
            out.insert(id, it.value());
    }
    for (const Server &server : local) {
        if (!out.contains(server.id) && here.contains(server.id))
            out.insert(server.id, here.value(server.id));
    }
    return out;
}

/// What an agent may do as `state` says it, without the last act's line.
AgentGate gateOf(const QJsonObject &state)
{
    QJsonObject section = state.value(QStringLiteral("agents")).toObject();
    section.remove(QStringLiteral("last"));
    return AgentGate::fromJson(section);
}

/// The backup's state.json as a restore writes it over `here` (DECISIONS C77 RS1–RS3).
QJsonObject restoredState(const QJsonObject &backup,
                          const QJsonObject &here,
                          const QHash<QString, QString> &localIdOf,
                          const QList<Server> &local)
{
    QJsonObject out = backup;
    const auto put = [&out](const QString &key, const QJsonObject &section) {
        if (section.isEmpty())
            out.remove(key);
        else
            out.insert(key, section);
    };
    const auto byServer = [&](const QString &key) {
        return restoredByServer(
            backup.value(key).toObject(), here.value(key).toObject(), localIdOf, local);
    };

    // This machine's: what agents may do, what Pause Torrents holds now, when each server was
    // last seen.
    for (const char *key : {"agents", "pauseHold", "servers"})
        put(QLatin1String(key), here.value(QLatin1String(key)).toObject());

    // What was done here (moves and stories, dismissed failures, a create under way) stays; the
    // backup fills in a server that has none.
    for (const char *name : {"moves", "failures", "create"}) {
        const QString key = QLatin1String(name);
        QJsonObject section = byServer(key);
        const QJsonObject mine = here.value(key).toObject();
        for (auto it = mine.constBegin(); it != mine.constEnd(); ++it)
            section.insert(it.key(), it.value());
        put(key, section);
    }

    put(QStringLiteral("tables"), byServer(QStringLiteral("tables")));
    put(QStringLiteral("log"), byServer(QStringLiteral("log")));

    // The burst's limits come; whether one is running, and the turtle it puts back, is now's.
    const QString presetsKey = QStringLiteral("altPresets");
    const QString running = QStringLiteral("running");
    const QJsonObject mine = here.value(presetsKey).toObject();
    QJsonObject presets = byServer(presetsKey);
    for (const QString &id : presets.keys() + mine.keys()) {
        QJsonObject entry = presets.value(id).toObject();
        const QJsonObject now = mine.value(id).toObject();
        entry.remove(running);
        if (now.contains(running))
            entry.insert(running, now.value(running));
        if (!entry.isEmpty())
            presets.insert(id, entry);
        else
            presets.remove(id);
    }
    put(presetsKey, presets);
    return out;
}

} // namespace

int OmaseedBackup::History::days(qint64 now) const
{
    if (!exists())
        return 0;
    return int(std::max<qint64>(1, (now - start + 86399) / 86400));
}

QString OmaseedBackup::defaultBackupsDir()
{
    QString base = qEnvironmentVariable("XDG_DATA_HOME");
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    return base + QStringLiteral("/omaseed/backups");
}

OmaseedBackup::Sources OmaseedBackup::defaultSources()
{
    Sources s;
    s.statePath = StateFile::path();
    s.serversPath = paths::configDir() + QStringLiteral("/servers.json");
    s.ledgerPath = [](const QString &id) { return SeedLedger::defaultPath(id); };
    s.backupsDir = defaultBackupsDir();
    // Where UserSkins and UserLayouts read them; App passes the folders it reads.
    s.skinsDir = paths::configDir() + QStringLiteral("/skins");
    s.layoutsDir = paths::configDir() + QStringLiteral("/layouts");
    s.machine = QSysInfo::machineHostName();
    return s;
}

QString OmaseedBackup::datedName(const QString &dir, const QString &prefix, qint64 now)
{
    const QString stamp =
        QDateTime::fromSecsSinceEpoch(now).toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
    return dir + QLatin1Char('/') + prefix + QLatin1Char('-') + stamp + kSuffix;
}

OmaseedBackup::History OmaseedBackup::historyOf(const QString &ledgerFile)
{
    History history;
    if (!QFileInfo::exists(ledgerFile))
        return history; // never create one by asking
    Sqlite sqlite(ledgerFile);
    if (!sqlite.ok())
        return history;
    QSqlQuery q(sqlite.db());
    if (q.exec(QStringLiteral("SELECT value FROM meta WHERE key = 'start'")) && q.next())
        history.start = q.value(0).toLongLong();
    return history;
}

QString OmaseedBackup::addressKey(const QUrl &url)
{
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    const int defaultPort = url.scheme() == QLatin1String("https") ? 443 : 80;
    return url.scheme().toLower() + QStringLiteral("://") + url.host().toLower() +
           QLatin1Char(':') + QString::number(url.port(defaultPort)) + path;
}

QByteArray OmaseedBackup::create(const Sources &sources, qint64 now, QString *error)
{
    QList<TarArchive::Entry> entries;
    QJsonObject manifest{{QStringLiteral("format"), kFormat},
                         {QStringLiteral("version"), kVersion},
                         {QStringLiteral("created"),
                          QDateTime::fromSecsSinceEpoch(now, QTimeZone::UTC).toString(Qt::ISODate)},
                         {QStringLiteral("machine"), sources.machine},
                         {QStringLiteral("app"), sources.appVersion}};

    // One that is there and can't be read is no copy at all; one that doesn't parse goes in as
    // it is, under a name no restore reads (DECISIONS C77 KF3).
    for (const QString &path : {sources.statePath, sources.serversPath}) {
        QFile file(path);
        if (file.exists() && !file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("cannot read %1: %2").arg(path, file.errorString());
            return {};
        }
    }

    const std::optional<QByteArray> state = readAll(sources.statePath);
    bool stateOk = false;
    if (state)
        parseObject(*state, &stateOk);
    manifest[QStringLiteral("settings")] = stateOk;
    if (stateOk)
        entries.append({kState, *state, now});
    else if (state)
        entries.append({kState + kUnreadable, *state, now});

    QJsonArray serverList;
    if (const std::optional<QByteArray> servers = readAll(sources.serversPath)) {
        bool ok = false;
        const QJsonObject root = parseObject(*servers, &ok);
        if (ok) {
            entries.append({kServers, *servers, now});
            for (const QJsonValue &value : root.value(QStringLiteral("servers")).toArray()) {
                bool serverOk = false;
                const Server server = Server::fromJson(value.toObject(), &serverOk);
                if (!serverOk)
                    continue;
                QJsonObject row{{QStringLiteral("id"), server.id},
                                {QStringLiteral("name"), server.name},
                                {QStringLiteral("url"), server.url.toString()}};
                if (sources.ledgerPath) {
                    QString why;
                    const QString path = sources.ledgerPath(server.id);
                    if (const std::optional<QByteArray> ledger = snapshotLedger(path, &why)) {
                        entries.append(
                            {kLedgerDir + server.id + QStringLiteral(".sqlite"), *ledger, now});
                        row[QStringLiteral("ledger")] = true;
                        row[QStringLiteral("historyStart")] = historyOf(path).start;
                    } else if (!why.isEmpty()) {
                        if (error)
                            *error = why;
                        return {};
                    }
                }
                serverList.append(row);
            }
        } else {
            entries.append({kServers + kUnreadable, *servers, now});
        }
    }
    manifest[QStringLiteral("servers")] = serverList;

    // #362: each skin's and layout's file, so a restore elsewhere draws the one chosen.
    for (const UserFolder &kind : kUserFolders) {
        const QString dir = dirOf(kind, sources);
        if (dir.isEmpty())
            continue;
        const QStringList names =
            QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &name : names) {
            if (!safeFolderName(name))
                continue;
            const QString path = dir + QLatin1Char('/') + name + QLatin1Char('/') + kind.file;
            if (!QFileInfo(path).isFile())
                continue;
            if (const std::optional<QByteArray> bytes = readAll(path))
                entries.append({kind.prefix + name + QLatin1Char('/') + kind.file, *bytes, now});
        }
    }

    if (sources.extras) {
        for (const TarArchive::Entry &extra : sources.extras()) {
            if (extra.name == kManifest || extra.name == kState || extra.name == kServers ||
                extra.name.startsWith(kLedgerDir) || isUserFolderEntry(extra.name))
                continue; // the parts above are omaseed's own
            entries.append(extra);
        }
    }

    entries.prepend({kManifest, QJsonDocument(manifest).toJson(QJsonDocument::Indented), now});
    return TarArchive::write(entries, error);
}

bool OmaseedBackup::createFile(const Sources &sources,
                               const QString &path,
                               qint64 now,
                               QString *error)
{
    const QByteArray archive = create(sources, now, error);
    if (archive.isEmpty())
        return false;
    return writeAtomically(path, archive, error);
}

std::optional<OmaseedBackup::Contents> OmaseedBackup::parse(const QByteArray &archive,
                                                            QString *error)
{
    const auto fail = [error](const QString &why) -> std::optional<Contents> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    QString why;
    const std::optional<QList<TarArchive::Entry>> entries = TarArchive::read(archive, &why);
    if (!entries)
        return fail(QStringLiteral("This file is not an omaseed backup (%1).").arg(why));

    QHash<QString, QByteArray> byName;
    for (const TarArchive::Entry &entry : *entries)
        byName.insert(entry.name, entry.data);
    if (!byName.contains(kManifest))
        return fail(QStringLiteral("This file is not an omaseed backup: it has no manifest."));
    bool ok = false;
    const QJsonObject manifest = parseObject(byName.value(kManifest), &ok);
    if (!ok || manifest.value(QStringLiteral("format")).toString() != kFormat)
        return fail(QStringLiteral("This file is not an omaseed backup."));
    const int version = manifest.value(QStringLiteral("version")).toInt();
    if (version < 1 || version > kVersion)
        return fail(
            QStringLiteral("This backup was made by a newer omaseed (format %1).").arg(version));

    Contents contents;
    contents.created =
        QDateTime::fromString(manifest.value(QStringLiteral("created")).toString(), Qt::ISODate);
    contents.machine = manifest.value(QStringLiteral("machine")).toString();
    contents.appVersion = manifest.value(QStringLiteral("app")).toString();

    if (manifest.value(QStringLiteral("settings")).toBool()) {
        contents.state = parseObject(byName.value(kState), &ok);
        if (!ok)
            return fail(QStringLiteral("The backup is damaged: its settings do not read."));
        contents.hasSettings = true;
    }

    QHash<QString, qint64> starts;
    QSet<QString> withLedger;
    for (const QJsonValue &value : manifest.value(QStringLiteral("servers")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString id = row.value(QStringLiteral("id")).toString();
        starts.insert(id, qint64(row.value(QStringLiteral("historyStart")).toDouble()));
        if (row.value(QStringLiteral("ledger")).toBool())
            withLedger.insert(id);
    }
    if (byName.contains(kServers)) {
        const QJsonObject root = parseObject(byName.value(kServers), &ok);
        if (!ok)
            return fail(QStringLiteral("The backup is damaged: its server list does not read."));
        contents.hasServers = true;
        contents.defaultId = root.value(QStringLiteral("defaultId")).toString();
        for (const QJsonValue &value : root.value(QStringLiteral("servers")).toArray()) {
            bool serverOk = false;
            ServerPart part;
            part.server = Server::fromJson(value.toObject(), &serverOk);
            if (!serverOk)
                continue;
            const QString ledgerName = kLedgerDir + part.server.id + QStringLiteral(".sqlite");
            if (withLedger.contains(part.server.id)) {
                const QByteArray ledger = byName.value(ledgerName);
                if (!ledger.startsWith(kSqliteMagic))
                    return fail(
                        QStringLiteral("The backup is damaged: the history of %1 does not read.")
                            .arg(part.server.name));
                contents.ledgers.insert(part.server.id, ledger);
                part.hasLedger = true;
                part.history.start = starts.value(part.server.id);
            }
            contents.servers.append(part);
        }
    } else if (!withLedger.isEmpty()) {
        return fail(QStringLiteral("The backup is damaged: it has history but no server list."));
    }

    for (const TarArchive::Entry &entry : *entries) {
        if (entry.name == kManifest || entry.name == kState || entry.name == kServers ||
            entry.name.startsWith(kLedgerDir))
            continue;
        if (isUserFolderEntry(entry.name)) {
            // #362: only `<kind>/<name>/<its file>` with a safe name; anything else is never
            // read, so a crafted backup can't write outside those folders.
            if (userFolderOf(entry.name))
                contents.skinsAndLayouts.append(entry);
            continue;
        }
        contents.extras.append(entry);
    }
    return contents;
}

std::optional<OmaseedBackup::Contents> OmaseedBackup::parseFile(const QString &path, QString *error)
{
    const std::optional<QByteArray> bytes = readAll(path);
    if (!bytes) {
        if (error)
            *error = QStringLiteral("Cannot read %1.").arg(path);
        return std::nullopt;
    }
    return parse(*bytes, error);
}

QList<OmaseedBackup::Match>
OmaseedBackup::match(const Contents &contents, const QList<Server> &local, const Sources &sources)
{
    QList<Match> out;
    for (const ServerPart &part : contents.servers) {
        Match m;
        m.part = part;
        const QString key = addressKey(part.server.url);
        for (const Server &server : local) {
            if (addressKey(server.url) == key) {
                m.localId = server.id;
                break;
            }
        }
        if (!m.localId.isEmpty() && sources.ledgerPath)
            m.local = historyOf(sources.ledgerPath(m.localId));
        m.backupLonger = part.hasLedger && part.history.exists() &&
                         (!m.local.exists() || part.history.start < m.local.start);
        out.append(m);
    }
    return out;
}

std::optional<OmaseedBackup::Outcome> OmaseedBackup::restore(const Contents &contents,
                                                             const Plan &plan,
                                                             ServerStore &store,
                                                             const Sources &sources,
                                                             qint64 now,
                                                             QString *error)
{
    Outcome outcome;
    // What is here goes first, or nothing changes.
    outcome.safetyCopy = datedName(sources.backupsDir, QStringLiteral("before-restore"), now);
    QString why;
    if (!createFile(sources, outcome.safetyCopy, now, &why)) {
        if (error)
            *error = QStringLiteral("Nothing was restored: the copy of what is here failed (%1).")
                         .arg(why);
        return std::nullopt;
    }

    // Servers: by address. The backup's id stays when it is free here. Each backup server's
    // id here is settled first, since the settings' table layouts are keyed by it.
    const QList<Match> matches = match(contents, store.servers(), sources);
    QHash<QString, QString> localIdOf;
    for (const Match &m : matches) {
        if (!m.localId.isEmpty())
            localIdOf.insert(m.part.server.id, m.localId);
        else if (plan.servers)
            localIdOf.insert(m.part.server.id,
                             store.byId(m.part.server.id) ? Server::newId() : m.part.server.id);
    }

    if (plan.settings && contents.hasSettings) {
        bool hereOk = false;
        const QJsonObject here =
            parseObject(readAll(sources.statePath).value_or(QByteArray()), &hereOk);
        const QJsonObject state = restoredState(contents.state, here, localIdOf, store.servers());
        outcome.agentsKept = gateOf(contents.state) != gateOf(here);
        const QByteArray bytes = QJsonDocument(state).toJson(QJsonDocument::Indented);
        if (!writeAtomically(sources.statePath, bytes, error))
            return std::nullopt;
    }

    // #362: the skins and layouts the settings may choose. A file already here stays as it
    // is; a new one is written as `skin clone` and `layout clone` write theirs (no 0600).
    if (plan.settings) {
        for (const TarArchive::Entry &entry : contents.skinsAndLayouts) {
            const auto of = userFolderOf(entry.name);
            if (!of)
                continue;
            const UserFolder &kind = *of->first;
            const QString dir = dirOf(kind, sources);
            if (dir.isEmpty())
                continue;
            const QString path = dir + QLatin1Char('/') + of->second + QLatin1Char('/') + kind.file;
            const QFileInfo info(path);
            QStringList &kept = kind.skins ? outcome.skinsKept : outcome.layoutsKept;
            QStringList &written = kind.skins ? outcome.skinsRestored : outcome.layoutsRestored;
            if (info.exists() || info.isSymLink()) {
                kept.append(of->second);
                continue;
            }
            QDir().mkpath(info.absolutePath());
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(entry.data) != entry.data.size() ||
                !file.commit()) {
                if (error)
                    *error = QStringLiteral("cannot write %1: %2").arg(path, file.errorString());
                return std::nullopt;
            }
            written.append(of->second);
        }
    }

    const auto unsaved = [&store, error]() -> std::optional<Outcome> {
        if (error)
            *error = store.saveError();
        return std::nullopt;
    };
    for (const Match &m : matches) {
        if (!m.localId.isEmpty()) {
            if (plan.servers) {
                if (std::optional<Server> here = store.byId(m.localId)) {
                    here->pathMap = m.part.server.pathMap;
                    if (!store.update(*here))
                        return unsaved();
                }
                outcome.keptServers.append(m.localId);
            }
            continue;
        }
        if (!plan.servers)
            continue;
        Server added = m.part.server;
        added.id = localIdOf.value(m.part.server.id);
        added.isDefault = false;
        if (!store.add(added)) {
            if (!store.saveError().isEmpty())
                return unsaved();
            localIdOf.remove(m.part.server.id);
            continue;
        }
        outcome.addedServers.append(added.id);
    }
    if (plan.servers && store.defaultId().isEmpty() && localIdOf.contains(contents.defaultId))
        if (!store.setDefault(localIdOf.value(contents.defaultId)))
            return unsaved();

    // History: the longer one wins (D4 a); what it replaces is in the safety copy.
    for (const Match &m : matches) {
        if (!plan.history.contains(m.part.server.id) || !m.part.hasLedger || !sources.ledgerPath)
            continue;
        const QString localId = localIdOf.value(m.part.server.id);
        if (localId.isEmpty())
            continue;
        const QString path = sources.ledgerPath(localId);
        const History here = historyOf(path);
        if (here.exists() && here.start <= m.part.history.start) {
            outcome.historyKept.append(localId);
            continue;
        }
        // A WAL or index left from the old file would be read against the new one.
        QFile::remove(path + QStringLiteral("-wal"));
        QFile::remove(path + QStringLiteral("-shm"));
        if (!writeAtomically(path, contents.ledgers.value(m.part.server.id), error))
            return std::nullopt;
        outcome.historyRestored.append(localId);
    }
    return outcome;
}

} // namespace omaseed::core
