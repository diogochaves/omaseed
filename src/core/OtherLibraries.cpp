#include "core/OtherLibraries.hpp"

#include "core/FreeSpace.hpp"
#include "core/Paths.hpp"
#include "core/SharedData.hpp"
#include "core/TorrentModel.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QSaveFile>

#include <algorithm>
#include <iterator>

namespace omaseed::core {

namespace {

constexpr int kVersion = 1;
/// A daemon's clock and this machine's may differ by this much, seconds.
constexpr qint64 kClockSlack = 600;
constexpr QFileDevice::Permissions kPrivate = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

QString joined(const QString &folder, const QString &name)
{
    return folder.endsWith(QLatin1Char('/')) ? folder + name : folder + QLatin1Char('/') + name;
}

QString lastOf(const QString &path)
{
    return path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
}

/// `path` below `folder`, which holds it.
QString below(const QString &path, const QString &folder)
{
    return path.mid(folder.size() + (folder.endsWith(QLatin1Char('/')) ? 0 : 1));
}

/// Its address is this computer's, by any of its names or addresses.
bool isHere(const Server &server)
{
    if (server.isThisComputer())
        return true;
    const QHostAddress address(server.url.host());
    return !address.isNull() && QNetworkInterface::allAddresses().contains(address);
}

bool isSameHost(const Server &a, const Server &b)
{
    return a.url.host().compare(b.url.host(), Qt::CaseInsensitive) == 0 || (isHere(a) && isHere(b));
}

int portOf(const QUrl &url)
{
    return url.port(url.scheme() == QLatin1String("https") ? 443 : 80);
}

QString pathOf(const QUrl &url)
{
    return SharedData::normalize(url.path().isEmpty() ? QStringLiteral("/") : url.path());
}

QJsonObject toJson(const QMap<QString, QStringList> &folders)
{
    QJsonObject out;
    for (auto it = folders.cbegin(); it != folders.cend(); ++it)
        out.insert(it.key(), QJsonArray::fromStringList(it.value()));
    return out;
}

QStringList stringsOf(const QJsonValue &value)
{
    QStringList out;
    const QJsonArray array = value.toArray();
    out.reserve(array.size());
    for (const QJsonValue &one : array)
        out << one.toString();
    return out;
}

QMap<QString, QStringList> foldersOf(const QJsonValue &value)
{
    QMap<QString, QStringList> out;
    const QJsonObject object = value.toObject();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        out.insert(it.key(), stringsOf(it.value()));
    return out;
}

QByteArray bytesOf(const OtherLibraries::Library &library)
{
    QJsonObject rootless;
    for (auto it = library.rootless.cbegin(); it != library.rootless.cend(); ++it) {
        QJsonObject one{{QStringLiteral("here"), QJsonArray::fromStringList(it->here)},
                        {QStringLiteral("there"), QJsonArray::fromStringList(it->there)}};
        if (it->listed)
            one.insert(QStringLiteral("files"), QJsonArray::fromStringList(it->files));
        rootless.insert(it.key(), one);
    }
    QJsonObject added;
    for (auto it = library.added.cbegin(); it != library.added.cend(); ++it)
        added.insert(it.key(), it.value());
    return QJsonDocument(QJsonObject{{QStringLiteral("version"), kVersion},
                                     {QStringLiteral("address"), library.address},
                                     {QStringLiteral("at"), library.at.toSecsSinceEpoch()},
                                     {QStringLiteral("seesDisks"), library.seesDisks},
                                     {QStringLiteral("here"), toJson(library.here)},
                                     {QStringLiteral("there"), toJson(library.there)},
                                     {QStringLiteral("rootless"), rootless},
                                     {QStringLiteral("added"), added}})
        .toJson(QJsonDocument::Compact);
}

/// The list in the file at `path`; nothing for one missing, damaged or a newer build's: the
/// server is then one with no list yet.
std::optional<OtherLibraries::Library> loadFrom(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value(QStringLiteral("version")).toInt() != kVersion)
        return std::nullopt;
    OtherLibraries::Library out;
    out.address = root.value(QStringLiteral("address")).toString();
    out.at = QDateTime::fromSecsSinceEpoch(root.value(QStringLiteral("at")).toInteger());
    out.seesDisks = root.value(QStringLiteral("seesDisks")).toBool();
    out.here = foldersOf(root.value(QStringLiteral("here")));
    out.there = foldersOf(root.value(QStringLiteral("there")));
    const QJsonObject rootless = root.value(QStringLiteral("rootless")).toObject();
    for (auto it = rootless.constBegin(); it != rootless.constEnd(); ++it) {
        const QJsonObject one = it.value().toObject();
        out.rootless.insert(it.key(),
                            {stringsOf(one.value(QStringLiteral("here"))),
                             stringsOf(one.value(QStringLiteral("there"))),
                             stringsOf(one.value(QStringLiteral("files"))),
                             one.contains(QStringLiteral("files"))});
    }
    const QJsonObject added = root.value(QStringLiteral("added")).toObject();
    for (auto it = added.constBegin(); it != added.constEnd(); ++it)
        out.added.insert(it.key(), it.value().toInteger());
    return out;
}

void write(const QString &path, const QByteArray &bytes)
{
    const QString folder = path.left(path.lastIndexOf(QLatin1Char('/')));
    QDir().mkpath(folder);
    QFile::setPermissions(folder, kPrivate | QFileDevice::ExeOwner);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(kPrivate) ||
        file.write(bytes) != bytes.size() || !file.commit())
        qWarning().noquote()
            << QStringLiteral("a server's file paths not kept: %1").arg(file.errorString());
}

} // namespace

bool OtherLibraries::Library::sameFiles(const Library &other) const
{
    return address == other.address && seesDisks == other.seesDisks && here == other.here &&
           there == other.there && rootless == other.rootless && added == other.added;
}

OtherLibraries::OtherLibraries(QString folder)
    : m_folder(std::move(folder))
{
    m_writer.setMaxThreadCount(1);
}

OtherLibraries::~OtherLibraries()
{
    m_writer.waitForDone();
}

QString OtherLibraries::defaultFolder()
{
    return paths::configDir() + QStringLiteral("/libraries");
}

QString OtherLibraries::pathFor(const QString &id) const
{
    return m_folder + QLatin1Char('/') + id + QStringLiteral(".json");
}

QString OtherLibraries::address(const Server &server, bool mapEnabled)
{
    QStringList parts{server.engineSpelling(),
                      server.url.scheme(),
                      server.url.host().toLower(),
                      QString::number(portOf(server.url)),
                      pathOf(server.url),
                      server.daemon};
    if (mapEnabled)
        for (const PathMapping &mapping : server.pathMap)
            parts << mapping.remote << mapping.local;
    return QString::fromLatin1(
        QCryptographicHash::hash(parts.join(QChar(0)).toUtf8(), QCryptographicHash::Sha256)
            .toHex());
}

bool OtherLibraries::isSameServer(const Server &a, const Server &b)
{
    return a.id == b.id ||
           (a.engine == b.engine && a.daemon == b.daemon && portOf(a.url) == portOf(b.url) &&
            pathOf(a.url) == pathOf(b.url) && isSameHost(a, b));
}

bool OtherLibraries::isRootless(const Torrent &torrent)
{
    if (torrent.contentPath.trimmed().isEmpty())
        return false;
    const QString content = SharedData::normalize(torrent.contentPath);
    return content == SharedData::normalize(torrent.savePath) ||
           (!torrent.downloadPath.isEmpty() &&
            content == SharedData::normalize(torrent.downloadPath));
}

bool OtherLibraries::isOneDaemon(const Library &a, const Library &b)
{
    const Library &older = a.at <= b.at ? a : b;
    const Library &newer = a.at <= b.at ? b : a;
    const qint64 then = older.at.toSecsSinceEpoch() - kClockSlack;
    // Past its last one, a full sample says nothing of a hash it lacks.
    const bool whole = older.added.size() < kSample;
    qsizetype same = 0;
    for (auto it = newer.added.cbegin(); it != newer.added.cend(); ++it) {
        const auto known = older.added.constFind(it.key());
        if (known != older.added.cend() && *known == *it) {
            ++same;
            continue;
        }
        // Added since the older list was read, for the first time or again, it tells nothing.
        // Before that, one daemon's older list would hold it, with that time.
        const bool looked = known != older.added.cend() || whole ||
                            (!older.added.isEmpty() && it.key() < older.added.lastKey());
        if (looked && *it < then)
            return false;
    }
    // One torrent added to two servers in the same second is no proof.
    return same > 0 && same * 2 >= std::min(a.added.size(), b.added.size());
}

bool OtherLibraries::isOneServer(const Server &a, const Server &b, bool mapEnabled)
{
    if (isSameServer(a, b))
        return true;
    if (a.engine != b.engine)
        return false;
    const Library *one = find(a, mapEnabled);
    if (one == nullptr)
        return false;
    const Library first = *one; // the next find() may move it
    const Library *two = find(b, mapEnabled);
    return two != nullptr && isOneDaemon(first, *two);
}

QString OtherLibraries::torrentOn(const QString &server)
{
    return QCoreApplication::translate("OtherLibraries", "a torrent on %1").arg(server);
}

QString OtherLibraries::namesText(const QStringList &names)
{
    if (names.size() < 2)
        return names.value(0);
    return QCoreApplication::translate("OtherLibraries", "%1 and %2")
        .arg(names.mid(0, names.size() - 1).join(QStringLiteral(", ")), names.constLast());
}

QString OtherLibraries::unsureText(const QList<Unsure> &servers)
{
    QStringList noList;
    QStringList unseen;
    for (const Unsure &one : servers)
        (one.why == Unsure::Why::NoList ? noList : unseen) << one.name;
    QStringList said;
    if (!noList.isEmpty())
        said << (noList.size() == 1
                     ? QCoreApplication::translate("OtherLibraries",
                                                   "%1 may use these files too: open it once, and "
                                                   "omaseed knows.")
                     : QCoreApplication::translate("OtherLibraries",
                                                   "%1 may use these files too: open each once, "
                                                   "and omaseed knows."))
                    .arg(namesText(noList));
    if (!unseen.isEmpty())
        said << QCoreApplication::translate(
                    "OtherLibraries", "%1 may use these files too: omaseed can't tell from here.")
                    .arg(namesText(unseen));
    return said.join(QLatin1Char(' '));
}

QList<OtherLibraries::Unsure> OtherLibraries::withDoubts(QList<Unsure> servers,
                                                         const QStringList &noList,
                                                         const QStringList &unseen)
{
    const auto add = [&servers](const QStringList &names, Unsure::Why why) {
        for (const QString &name : names)
            if (std::none_of(servers.cbegin(), servers.cend(), [&name](const Unsure &one) {
                    return one.name == name;
                }))
                servers << Unsure{{}, name, why, {}};
    };
    add(noList, Unsure::Why::NoList);
    add(unseen, Unsure::Why::Unseen);
    return servers;
}

OtherLibraries::Library OtherLibraries::read(const TorrentModel *torrents,
                                             const QHash<QString, QStringList> &alsoAt,
                                             const FreeSpaceProbe &probe,
                                             const Server &server,
                                             bool mapEnabled,
                                             const QHash<QString, QStringList> &lists,
                                             const Library *before,
                                             const QDateTime &at)
{
    Library out;
    out.address = address(server, mapEnabled);
    out.at = at;
    if (before != nullptr && before->address != out.address)
        before = nullptr;
    out.seesDisks = probe.seesServerDisks() || (before != nullptr && before->seesDisks);
    QHash<QString, QString> locals;
    const auto localOf = [&](const QString &folder) {
        const auto known = locals.constFind(folder);
        if (known != locals.constEnd())
            return *known;
        const QString local =
            out.seesDisks ? SharedData::normalize(probe.nameHere(folder)) : QString();
        locals.insert(folder, local);
        return local;
    };
    const auto add = [&](const QString &folder, const QString &name) {
        const QString local = localOf(folder);
        (local.isEmpty() ? out.there[folder] : out.here[local]) << name;
    };
    for (int row = 0; row < torrents->count(); ++row) {
        const Torrent &torrent = torrents->torrentAt(row);
        if (torrent.addedOn.isValid() &&
            (out.added.size() < kSample || torrent.hash < out.added.lastKey())) {
            out.added.insert(torrent.hash, torrent.addedOn.toSecsSinceEpoch());
            if (out.added.size() > kSample)
                out.added.erase(std::prev(out.added.end()));
        }
        const QString save = SharedData::normalize(torrent.savePath);
        if (save.isEmpty())
            continue;
        const QString content = torrent.contentPath.trimmed().isEmpty()
                                    ? joined(save, torrent.name)
                                    : SharedData::normalize(torrent.contentPath);
        QStringList saves{save};
        for (const QString &also : alsoAt.value(torrent.hash))
            saves << SharedData::normalize(also);
        if (isRootless(torrent)) {
            if (content != save)
                saves << content;
            saves.removeDuplicates();
            Rootless one;
            for (const QString &folder : std::as_const(saves)) {
                const QString local = localOf(folder);
                (local.isEmpty() ? one.there : one.here) << (local.isEmpty() ? folder : local);
            }
            if (const auto list = lists.constFind(torrent.hash); list != lists.constEnd()) {
                one.files = *list;
                one.listed = true;
            } else if (before != nullptr && before->rootless.contains(torrent.hash)) {
                one.files = before->rootless.value(torrent.hash).files;
                one.listed = before->rootless.value(torrent.hash).listed;
            }
            // A link's list was empty until its details came: that one says nothing now.
            one.listed = one.listed && (!one.files.isEmpty() || torrent.totalSize <= 0);
            out.rootless.insert(torrent.hash, one);
            continue;
        }
        const bool inside = SharedData::isUnder(content, save);
        const QString name = inside ? below(content, save) : lastOf(content);
        // In an incomplete folder: there, and where it ends.
        if (!inside)
            add(content.left(std::max<qsizetype>(1, content.lastIndexOf(QLatin1Char('/')))), name);
        for (const QString &folder : std::as_const(saves))
            add(folder, name);
    }
    for (QMap<QString, QStringList> *folders : {&out.here, &out.there})
        for (QStringList &names : *folders) {
            names.sort();
            names.removeDuplicates();
        }
    return out;
}

const OtherLibraries::Library *OtherLibraries::find(const Server &server, bool mapEnabled)
{
    if (server.id.isEmpty() || server.id.contains(QLatin1Char('/')))
        return nullptr;
    auto at = m_libraries.find(server.id);
    if (at == m_libraries.end())
        at = m_libraries.insert(server.id, loadFrom(pathFor(server.id)));
    return at->has_value() && (*at)->address == address(server, mapEnabled) ? &**at : nullptr;
}

void OtherLibraries::keep(const QString &id, const Library &library)
{
    if (id.isEmpty() || id.contains(QLatin1Char('/')))
        return;
    auto at = m_libraries.find(id);
    if (at == m_libraries.end())
        at = m_libraries.insert(id, loadFrom(pathFor(id)));
    const bool same = at->has_value() && (*at)->sameFiles(library);
    *at = library;
    if (same)
        return; // no write for a newer time alone (C63)
    m_writer.start([path = pathFor(id), library]() { write(path, bytesOf(library)); });
}

void OtherLibraries::forget(const QString &id)
{
    if (id.isEmpty() || id.contains(QLatin1Char('/')))
        return;
    m_libraries.remove(id);
    m_writer.waitForDone(); // one on its way would put it back
    QFile::remove(pathFor(id));
}

QList<OwnershipTorrent>
OtherLibraries::users(const Server &current, const QList<Server> &saved, bool mapEnabled)
{
    QList<OwnershipTorrent> out;
    for (const Server &server : saved) {
        if (isOneServer(server, current, mapEnabled))
            continue;
        const Library *library = find(server, mapEnabled);
        if (library == nullptr)
            continue;
        const QString name = server.name.isEmpty() ? server.url.host() : server.name;
        int count = 0;
        OwnershipTorrent one;
        one.otherServer = name;
        one.name = torrentOn(name); // where a sentence names a torrent ("NAME seeds it")
        const auto add = [&](const QString &folder, const QString &content) {
            one.hash = server.id + QLatin1Char('/') + QString::number(count++);
            one.savePath = folder;
            one.contentPath = content;
            out << one;
        };
        for (auto it = library->here.cbegin(); it != library->here.cend(); ++it)
            for (const QString &content : it.value())
                add(it.key(), joined(it.key(), content));
        for (const Rootless &rootless : library->rootless) {
            one.filesKnown = rootless.listed;
            one.files.clear();
            for (const QString &file : rootless.files)
                one.files.append({file, 0, 0});
            for (const QString &folder : rootless.here)
                add(folder, folder);
        }
    }
    return out;
}

QList<OtherLibraries::Unsure> OtherLibraries::unsure(const Server &current,
                                                     bool currentSeen,
                                                     const QList<Server> &saved,
                                                     bool mapEnabled,
                                                     const QStringList &paths,
                                                     const QStringList &here)
{
    const PathNames names(paths);
    const auto meets = [&names](const QString &folder, const QString &content) {
        return names.meets(folder + QLatin1Char('/') + content);
    };
    const auto anyMeets = [&](const QMap<QString, QStringList> &folders) {
        for (auto it = folders.cbegin(); it != folders.cend(); ++it)
            if (std::any_of(it->cbegin(), it->cend(), [&](const QString &content) {
                    return meets(it.key(), content);
                }))
                return true;
        return false;
    };
    const auto isOnThisMachine = [mapEnabled](const Server &server, bool seen) {
        return seen || (mapEnabled && !server.pathMap.isEmpty()) || isHere(server);
    };

    QList<Unsure> out;
    for (const Server &server : saved) {
        if (isOneServer(server, current, mapEnabled))
            continue;
        const Library *library = find(server, mapEnabled);
        if (!isSameHost(server, current) &&
            !(isOnThisMachine(current, currentSeen) &&
              isOnThisMachine(server, library != nullptr && library->seesDisks)))
            continue; // other disks
        const QString name = server.name.isEmpty() ? server.url.host() : server.name;
        if (library == nullptr) {
            out << Unsure{server.id, name, Unsure::Why::NoList, {}};
            continue;
        }
        // What a torrent with no folder of its own has here isn't known before its file list is.
        if (std::any_of(library->rootless.cbegin(), library->rootless.cend(), [&](const auto &one) {
                return !one.listed &&
                       std::any_of(one.here.cbegin(), one.here.cend(), [&](const QString &folder) {
                           return std::any_of(here.cbegin(), here.cend(), [&](const QString &path) {
                               return SharedData::isUnder(path, folder) ||
                                      SharedData::isUnder(folder, path);
                           });
                       });
            })) {
            out << Unsure{server.id, name, Unsure::Why::NoList, library->at};
            continue;
        }
        const bool rootless = std::any_of(
            library->rootless.cbegin(), library->rootless.cend(), [&](const Rootless &one) {
                const QStringList folders = currentSeen ? one.there : one.here + one.there;
                return std::any_of(folders.cbegin(), folders.cend(), [&](const QString &folder) {
                    return !one.listed ||
                           std::any_of(one.files.cbegin(), one.files.cend(), [&](const auto &file) {
                               return meets(folder, file);
                           });
                });
            });
        if (rootless || anyMeets(library->there) || (!currentSeen && anyMeets(library->here)))
            out << Unsure{server.id, name, Unsure::Why::Unseen, library->at};
    }
    return out;
}

} // namespace omaseed::core
