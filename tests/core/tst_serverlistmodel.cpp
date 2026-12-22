// T4.5 — `ServerListModel`, the QML face of `ServerStore` (spec v2 §5 Fig. 16's Servers pane,
// §3 Fig. 9's server sheet). Every role the settings modal draws, the four mutations it can
// make, what a probe writes into a row, and the fact that everything lands in
// `servers.json` under a throwaway XDG_CONFIG_HOME. `ServerStore` itself (the file format,
// the version field) is covered by tests/core/tst_serverstore.cpp.

#include "core/SecretStore.hpp"
#include "core/Server.hpp"
#include "core/ServerListModel.hpp"
#include "core/ServerStore.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantMap>

#include <unistd.h>

using namespace omaseed::core;

namespace {

QVariantMap homeFields()
{
    return QVariantMap{
        {QStringLiteral("name"), QStringLiteral("home")},
        {QStringLiteral("url"), QStringLiteral("http://nas.invalid:9090")},
        {QStringLiteral("authMode"), QStringLiteral("apiKey")},
        {QStringLiteral("pathMapRemote"), QStringLiteral("/downloads")},
        {QStringLiteral("pathMapLocal"), QStringLiteral("/data/torrents")},
    };
}

QVariant roleOf(const ServerListModel &model, int row, ServerListModel::Role role)
{
    return model.data(model.index(row, 0), role);
}

} // namespace

class TestServerListModel : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();

    void pureHelpers();
    void rolesOfOneServer();
    void addUpdateRemove();
    void defaultServer();
    void probeResultsFillTheRow();
    void persistsToJson();
    void secretsFollowTheServer();
    void credentialsInTheUrlNeverReachTheFile();  // INT-11
    void changingTheAuthModeDropsTheOldSecret();  // INT-12
    void trustedCertificateIsKeptUntilReplaced(); // #2
    void anEditKeepsTheOtherPathMappings();       // #394
    void aRemovalThatIsNotSavedKeepsTheSecret();  // #394
    void aNewSecretAloneNeedsNoFileWrite();       // #394
    void lastSeenPerServer();                     // docs/33 D5
    void currentServerState();                    // docs/33 D5, D8, D9
    void whenText();
    void theEngineIsKeptWithTheServer();                     // #84, C25 K12
    void anEngineThisBuildDoesNotKnowIsWrittenBackAsSpelt(); // #179

private:
    QTemporaryDir m_config;
};

void TestServerListModel::initTestCase()
{
    QVERIFY(m_config.isValid());
    qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
}

void TestServerListModel::init()
{
    // Every test starts from an empty servers.json.
    QFile::remove(m_config.path() + QStringLiteral("/omaseed/servers.json"));
}

void TestServerListModel::pureHelpers()
{
    QCOMPARE(ServerListModel::authModeText(AuthMode::ApiKey), QStringLiteral("API key"));
    QCOMPARE(ServerListModel::authModeText(AuthMode::Cookie), QStringLiteral("cookie"));
    QCOMPARE(ServerListModel::authModeText(AuthMode::None), QStringLiteral("none"));

    QCOMPARE(ServerListModel::urlText(QUrl(QStringLiteral("http://nas.invalid:9090"))),
             QStringLiteral("nas.invalid:9090"));
    QCOMPARE(ServerListModel::urlText(QUrl(QStringLiteral("https://sb.example.net"))),
             QStringLiteral("sb.example.net"));
    QCOMPARE(ServerListModel::urlText(QUrl()), QString());

    QCOMPARE(ServerListModel::pathMapText(
                 {PathMapping{QStringLiteral("/downloads"), QStringLiteral("/data/torrents")}}),
             QStringLiteral("/downloads → /data/torrents"));
    QCOMPARE(ServerListModel::pathMapText({}), QString());

    // A host typed without a scheme is still a server; a trailing slash is not part of one.
    const Server bare = ServerListModel::serverFromMap(
        QVariantMap{{QStringLiteral("url"), QStringLiteral("nas.local:9090/")}});
    QCOMPARE(bare.url.toString(), QStringLiteral("http://nas.local:9090"));
    // An unknown auth mode is "none", never a guess.
    const Server odd = ServerListModel::serverFromMap(
        QVariantMap{{QStringLiteral("url"), QStringLiteral("http://a.b")},
                    {QStringLiteral("authMode"), QStringLiteral("magic")}});
    QCOMPARE(odd.authMode, AuthMode::None);
}

void TestServerListModel::rolesOfOneServer()
{
    ServerStore store;
    ServerListModel model(&store);
    const QString id = model.add(homeFields());
    QVERIFY(!id.isEmpty());
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.rowCount(), 1);

    QCOMPARE(roleOf(model, 0, ServerListModel::IdRole).toString(), id);
    QCOMPARE(roleOf(model, 0, ServerListModel::NameRole).toString(), QStringLiteral("home"));
    QCOMPARE(roleOf(model, 0, ServerListModel::UrlRole).toString(),
             QStringLiteral("http://nas.invalid:9090"));
    QCOMPARE(roleOf(model, 0, ServerListModel::UrlTextRole).toString(),
             QStringLiteral("nas.invalid:9090"));
    QCOMPARE(roleOf(model, 0, ServerListModel::AuthModeRole).toString(), QStringLiteral("apiKey"));
    QCOMPARE(roleOf(model, 0, ServerListModel::AuthModeTextRole).toString(),
             QStringLiteral("API key"));
    QCOMPARE(roleOf(model, 0, ServerListModel::PathMapTextRole).toString(),
             QStringLiteral("/downloads → /data/torrents"));
    // The first server ever added becomes the default on its own.
    QVERIFY(roleOf(model, 0, ServerListModel::IsDefaultRole).toBool());
    // Nothing has been probed yet.
    QCOMPARE(roleOf(model, 0, ServerListModel::TorrentCountRole).toInt(), -1);
    QCOMPARE(roleOf(model, 0, ServerListModel::ReachableTextRole).toString(), QString());
    QVERIFY(!roleOf(model, 0, ServerListModel::ReachableRole).toBool());
    QCOMPARE(roleOf(model, 0, ServerListModel::VersionRole).toString(), QString());
    QCOMPARE(roleOf(model, 0, ServerListModel::ApiVersionRole).toString(), QString());
    QCOMPARE(roleOf(model, 0, ServerListModel::VersionTextRole).toString(), QString());

    // roleNames() is the contract the QML delegates bind to.
    const QHash<int, QByteArray> names = model.roleNames();
    for (const char *expected : {"id",
                                 "name",
                                 "url",
                                 "urlText",
                                 "authMode",
                                 "authModeText",
                                 "username",
                                 "isDefault",
                                 "pathMapText",
                                 "reachable",
                                 "reachableText",
                                 "torrentCount",
                                 "lastError",
                                 "version",
                                 "apiVersion",
                                 "versionText"})
        QVERIFY2(names.values().contains(QByteArray(expected)), expected);

    // serverMap() round-trips through the edit fields the sheet uses.
    const QVariantMap map = model.serverMap(id);
    QCOMPARE(map.value(QStringLiteral("pathMapRemote")).toString(), QStringLiteral("/downloads"));
    QCOMPARE(map.value(QStringLiteral("pathMapLocal")).toString(),
             QStringLiteral("/data/torrents"));
    QCOMPARE(model.indexOfId(id), 0);
    QCOMPARE(model.idAt(0), id);
    QCOMPARE(model.idAt(7), QString());
    QVERIFY(model.serverMap(QStringLiteral("nope")).isEmpty());
}

void TestServerListModel::addUpdateRemove()
{
    ServerStore store;
    ServerListModel model(&store);
    QSignalSpy countSpy(&model, &ServerListModel::countChanged);

    // No URL is not a server.
    QVERIFY(model.add(QVariantMap{{QStringLiteral("name"), QStringLiteral("nowhere")}}).isEmpty());
    QCOMPARE(model.count(), 0);

    const QString id = model.add(homeFields());
    QVERIFY(!id.isEmpty());
    QVERIFY(countSpy.count() > 0);

    QVariantMap edited = model.serverMap(id);
    edited[QStringLiteral("name")] = QStringLiteral("nas");
    edited[QStringLiteral("url")] = QStringLiteral("https://nas.local:9090");
    edited[QStringLiteral("authMode")] = QStringLiteral("cookie");
    edited[QStringLiteral("username")] = QStringLiteral("diogo");
    QVERIFY(model.update(edited));
    QCOMPARE(roleOf(model, 0, ServerListModel::NameRole).toString(), QStringLiteral("nas"));
    QCOMPARE(roleOf(model, 0, ServerListModel::AuthModeTextRole).toString(),
             QStringLiteral("cookie"));
    QCOMPARE(roleOf(model, 0, ServerListModel::UsernameRole).toString(), QStringLiteral("diogo"));
    QCOMPARE(roleOf(model, 0, ServerListModel::UrlTextRole).toString(),
             QStringLiteral("nas.local:9090"));

    // An id nobody knows is not an edit.
    QVariantMap unknown = edited;
    unknown[QStringLiteral("id")] = QStringLiteral("nope");
    QVERIFY(!model.update(unknown));

    QVERIFY(!model.remove(QStringLiteral("nope")));
    QVERIFY(model.remove(id));
    QCOMPARE(model.count(), 0);
}

void TestServerListModel::defaultServer()
{
    ServerStore store;
    ServerListModel model(&store);
    const QString first = model.add(homeFields());
    QVariantMap second = homeFields();
    second[QStringLiteral("name")] = QStringLiteral("seedbox");
    second[QStringLiteral("url")] = QStringLiteral("https://sb.example.net");
    const QString other = model.add(second);
    QCOMPARE(model.count(), 2);

    QCOMPARE(model.defaultId(), first);
    QVERIFY(roleOf(model, 0, ServerListModel::IsDefaultRole).toBool());
    QVERIFY(!roleOf(model, 1, ServerListModel::IsDefaultRole).toBool());

    QVERIFY(model.setDefault(other));
    QCOMPARE(model.defaultId(), other);
    QVERIFY(!roleOf(model, 0, ServerListModel::IsDefaultRole).toBool());
    QVERIFY(roleOf(model, 1, ServerListModel::IsDefaultRole).toBool());

    // Removing the default promotes the first one left (ServerStore's own rule), so the app
    // is never left with servers and no server.
    QVERIFY(model.remove(other));
    QCOMPARE(model.defaultId(), first);
    QVERIFY(model.remove(first));
    QCOMPARE(model.defaultId(), QString());
}

void TestServerListModel::probeResultsFillTheRow()
{
    ServerStore store;
    ServerListModel model(&store);
    const QString id = model.add(homeFields());
    QSignalSpy changed(&model, &ServerListModel::dataChanged);

    // The arguments are `App::serverTested()`'s after the id; qBittorrent's "v5.2.3" loses
    // its "v" in `version` and gets it back in `versionText` (Q23's "v5.2.3 · 42 torrents").
    model.setProbeResult(
        id, true, QStringLiteral("v5.2.3"), QStringLiteral("2.15.1"), 142, 3, QString());
    QCOMPARE(changed.count(), 1);
    QVERIFY(roleOf(model, 0, ServerListModel::ReachableRole).toBool());
    QCOMPARE(roleOf(model, 0, ServerListModel::ReachableTextRole).toString(),
             QStringLiteral("yes · 3 ms"));
    QCOMPARE(roleOf(model, 0, ServerListModel::TorrentCountRole).toInt(), 142);
    QCOMPARE(roleOf(model, 0, ServerListModel::VersionRole).toString(), QStringLiteral("5.2.3"));
    QCOMPARE(roleOf(model, 0, ServerListModel::ApiVersionRole).toString(),
             QStringLiteral("2.15.1"));
    QCOMPARE(roleOf(model, 0, ServerListModel::VersionTextRole).toString(),
             QStringLiteral("v5.2.3"));
    // serverMap() is what the sheet reads back after a save.
    const QVariantMap map = model.serverMap(id);
    QCOMPARE(map.value(QStringLiteral("version")).toString(), QStringLiteral("5.2.3"));
    QCOMPARE(map.value(QStringLiteral("apiVersion")).toString(), QStringLiteral("2.15.1"));
    QCOMPARE(map.value(QStringLiteral("versionText")).toString(), QStringLiteral("v5.2.3"));
    // #201 F5: a probe that counted is a sighting: the rail's row shows the count at once.
    QCOMPARE(roleOf(model, 0, ServerListModel::StateRole).toString(), QStringLiteral("seen"));
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(), QStringLiteral("142"));
    QCOMPARE(roleOf(model, 0, ServerListModel::LastCountRole).toInt(), 142);
    QVERIFY(roleOf(model, 0, ServerListModel::LastSeenAtRole).toDateTime().isValid());

    // A failure keeps the last count and versions (they are still what the server had) and
    // says why.
    model.setProbeResult(
        id, false, QString(), QString(), -1, 12, QStringLiteral("connection refused"));
    QVERIFY(!roleOf(model, 0, ServerListModel::ReachableRole).toBool());
    QCOMPARE(roleOf(model, 0, ServerListModel::ReachableTextRole).toString(),
             QStringLiteral("no · connection refused"));
    QCOMPARE(roleOf(model, 0, ServerListModel::LastErrorRole).toString(),
             QStringLiteral("connection refused"));
    QCOMPARE(roleOf(model, 0, ServerListModel::TorrentCountRole).toInt(), 142);
    QCOMPARE(roleOf(model, 0, ServerListModel::VersionRole).toString(), QStringLiteral("5.2.3"));

    // A failed probe is no sighting: the count it had stays.
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(), QStringLiteral("142"));

    // The current server's row keeps its live count; a probe of it is not a sighting.
    model.setCurrent(id, QStringLiteral("live"), 7);
    model.setProbeResult(id, true, QString(), QString(), 150, 3, QString());
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(), QStringLiteral("7"));
    QCOMPARE(roleOf(model, 0, ServerListModel::LastCountRole).toInt(), 142);
    model.setCurrent(QString(), QString(), -1);

    // A version that already has no "v" is taken as it is (demo mode's answer).
    model.setProbeResult(
        id, true, QStringLiteral("5.3.0"), QStringLiteral("2.16.0"), 142, 3, QString());
    QCOMPARE(roleOf(model, 0, ServerListModel::VersionTextRole).toString(),
             QStringLiteral("v5.3.0"));

    // A second server has probes of its own: a fresh id starts empty.
    QVariantMap other = homeFields();
    other.insert(QStringLiteral("name"), QStringLiteral("other"));
    other.insert(QStringLiteral("url"), QStringLiteral("http://other.invalid:9090"));
    const QString otherId = model.add(other);
    QCOMPARE(roleOf(model, model.indexOfId(otherId), ServerListModel::VersionRole).toString(),
             QString());
    QCOMPARE(model.serverMap(otherId).value(QStringLiteral("versionText")).toString(), QString());

    // A probe for a server that is gone is not a crash and not a row.
    model.setProbeResult(QStringLiteral("nope"), true, QString(), QString(), 1, 1, QString());
}

void TestServerListModel::persistsToJson()
{
    QString id;
    {
        ServerStore store;
        ServerListModel model(&store);
        id = model.add(homeFields());
        QVERIFY(!id.isEmpty());
    }

    QVERIFY(QFile::exists(m_config.path() + QStringLiteral("/omaseed/servers.json")));

    ServerStore reopened;
    QVERIFY(reopened.load());
    ServerListModel model(&reopened);
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.idAt(0), id);
    QCOMPARE(roleOf(model, 0, ServerListModel::NameRole).toString(), QStringLiteral("home"));
    QCOMPARE(roleOf(model, 0, ServerListModel::PathMapTextRole).toString(),
             QStringLiteral("/downloads → /data/torrents"));
    QVERIFY(roleOf(model, 0, ServerListModel::IsDefaultRole).toBool());
}

void TestServerListModel::secretsFollowTheServer()
{
    ServerStore store;
    SecretStore secrets(QStringLiteral("io.github.diogochaves.omaseed-t45-test"));
    // The file backend keeps this test off the session's keyring entirely.
    secrets.setForcedBackend(SecretStore::Backend::File);
    ServerListModel model(&store, &secrets);

    const QString id = model.add(homeFields(), QStringLiteral("qbt_secret_value"));
    QVERIFY(!id.isEmpty());
    const QString secretFile =
        m_config.path() + QStringLiteral("/omaseed/secrets/") + id + QStringLiteral(".json");
    QTRY_VERIFY(QFile::exists(secretFile));

    // servers.json must never carry the secret.
    QFile file(m_config.path() + QStringLiteral("/omaseed/servers.json"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(!file.readAll().contains("qbt_secret_value"));
    file.close();

    QVERIFY(model.remove(id));
    QTRY_VERIFY(!QFile::exists(secretFile));
}

namespace {

QString readSecret(SecretStore &secrets, const QString &id, SecretStore::Kind kind, bool *found)
{
    SecretStore::Job *job = secrets.secret(id, kind);
    QSignalSpy spy(job, &SecretStore::Job::finished);
    if (!spy.wait(3000))
        return {};
    *found = spy.constFirst().at(0).toBool();
    return spy.constFirst().at(1).toString();
}

} // namespace

void TestServerListModel::credentialsInTheUrlNeverReachTheFile()
{
    ServerStore store;
    SecretStore secrets(QStringLiteral("io.github.diogochaves.omaseed-t45-test"));
    secrets.setForcedBackend(SecretStore::Backend::File);
    ServerListModel model(&store, &secrets);

    QVariantMap fields = homeFields();
    fields[QStringLiteral("url")] = QStringLiteral("http://bob:hunter2@nas.invalid:9090");
    fields[QStringLiteral("authMode")] = QStringLiteral("cookie");
    const QString id = model.add(fields);
    QVERIFY(!id.isEmpty());

    const Server server = *store.byId(id);
    QCOMPARE(server.url, QUrl(QStringLiteral("http://nas.invalid:9090")));
    QCOMPARE(server.username, QStringLiteral("bob"));
    bool found = false;
    QCOMPARE(readSecret(secrets, id, SecretStore::Kind::Password, &found),
             QStringLiteral("hunter2"));
    QVERIFY(found);

    QFile file(m_config.path() + QStringLiteral("/omaseed/servers.json"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray json = file.readAll();
    QVERIFY(!json.contains("hunter2"));
    QVERIFY(!json.contains("bob@"));

    // Even a Server built by hand with user info is written without it.
    Server manual;
    manual.url = QUrl(QStringLiteral("http://eve:pw@host:1"));
    QCOMPARE(manual.toJson().value(QStringLiteral("url")).toString(),
             QStringLiteral("http://host:1"));
}

void TestServerListModel::trustedCertificateIsKeptUntilReplaced()
{
    const QString pin =
        QStringLiteral("9ce0618d3dba07b6abce06a4c4db2222f6929605a344b4f8ec21789f2761a2a2");
    QString id;
    {
        ServerStore store;
        ServerListModel model(&store);
        QVariantMap fields = homeFields();
        fields[QStringLiteral("url")] = QStringLiteral("https://nas.invalid:9090");
        fields[QStringLiteral("certificateSha256")] = pin.toUpper();
        id = model.add(fields);
        QVERIFY(!id.isEmpty());
        QCOMPARE(roleOf(model, 0, ServerListModel::CertificateRole).toString(), pin);
        QCOMPARE(model.serverMap(id).value(QStringLiteral("certificateSha256")).toString(), pin);

        // An edit that does not mention the certificate keeps it (a caller that predates the
        // field must not forget a trusted certificate).
        QVariantMap edit = homeFields();
        edit[QStringLiteral("id")] = id;
        edit[QStringLiteral("name")] = QStringLiteral("nas");
        QVERIFY(model.update(edit));
        QCOMPARE(roleOf(model, 0, ServerListModel::CertificateRole).toString(), pin);

        // The whole row handed back (the sheet's save) keeps it too.
        QVERIFY(model.update(model.serverMap(id)));
        QCOMPARE(roleOf(model, 0, ServerListModel::CertificateRole).toString(), pin);
    }

    // It is in servers.json.
    {
        ServerStore reopened;
        QVERIFY(reopened.load());
        QCOMPARE(reopened.byId(id)->certificateSha256, pin);
        ServerListModel model(&reopened);

        // Given empty, it is forgotten.
        QVariantMap forget = model.serverMap(id);
        forget[QStringLiteral("certificateSha256")] = QString();
        QVERIFY(model.update(forget));
        QVERIFY(roleOf(model, 0, ServerListModel::CertificateRole).toString().isEmpty());
    }
}

void TestServerListModel::anEditKeepsTheOtherPathMappings()
{
    // The sheet shows and edits the first; servers.json may hold more.
    using omaseed::core::PathMapping;
    const PathMapping downloads{QStringLiteral("/downloads"), QStringLiteral("/home/me/dl")};
    const PathMapping far{QStringLiteral("/far"), QStringLiteral("/mnt/far")};
    ServerStore store;
    ServerListModel model(&store);
    const QString id = model.add(homeFields());
    omaseed::core::Server server = *store.byId(id);
    server.pathMap = {downloads, far};
    QVERIFY(store.update(server));
    const auto maps = [&]() { return store.byId(id)->pathMap; };

    // The whole row handed back: a rename, or "trust this certificate".
    QVariantMap fields = model.serverMap(id);
    fields[QStringLiteral("name")] = QStringLiteral("nas");
    QVERIFY(model.update(fields));
    QCOMPARE(maps(), QList<PathMapping>({downloads, far}));

    // An edit that doesn't mention it.
    fields.remove(QStringLiteral("pathMapRemote"));
    fields.remove(QStringLiteral("pathMapLocal"));
    QVERIFY(model.update(fields));
    QCOMPARE(maps(), QList<PathMapping>({downloads, far}));

    // The first one edited, then cleared.
    fields[QStringLiteral("pathMapRemote")] = QStringLiteral("/downloads");
    fields[QStringLiteral("pathMapLocal")] = QStringLiteral("/mnt/dl");
    QVERIFY(model.update(fields));
    QCOMPARE(maps(),
             QList<PathMapping>({{QStringLiteral("/downloads"), QStringLiteral("/mnt/dl")}, far}));
    fields[QStringLiteral("pathMapRemote")] = QString();
    fields[QStringLiteral("pathMapLocal")] = QString();
    QVERIFY(model.update(fields));
    QCOMPARE(maps(), QList<PathMapping>({far}));
}

void TestServerListModel::aRemovalThatIsNotSavedKeepsTheSecret()
{
    if (::geteuid() == 0)
        QSKIP("root writes every file");
    ServerStore store;
    SecretStore secrets;
    secrets.setForcedBackend(SecretStore::Backend::File);
    ServerListModel model(&store, &secrets);
    const QString id = model.add(homeFields(), QStringLiteral("k"));
    QVERIFY(!id.isEmpty());
    const QString path = m_config.path() + QStringLiteral("/omaseed/servers.json");
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner));
    const bool removed = model.remove(id);
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
    QVERIFY(!removed);
    QCOMPARE(model.count(), 1);
    bool found = false;
    QCOMPARE(readSecret(secrets, id, SecretStore::Kind::ApiKey, &found), QStringLiteral("k"));
}

void TestServerListModel::aNewSecretAloneNeedsNoFileWrite()
{
    // A key the server rotated is stored although servers.json, which hasn't changed, can't be
    // written.
    if (::geteuid() == 0)
        QSKIP("root writes every file");
    ServerStore store;
    SecretStore secrets;
    secrets.setForcedBackend(SecretStore::Backend::File);
    ServerListModel model(&store, &secrets);
    const QString id = model.add(homeFields(), QStringLiteral("k"));
    const QString path = m_config.path() + QStringLiteral("/omaseed/servers.json");
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner));
    const bool updated = model.update(model.serverMap(id), QStringLiteral("new"));
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
    QVERIFY(updated);
    bool found = false;
    QCOMPARE(readSecret(secrets, id, SecretStore::Kind::ApiKey, &found), QStringLiteral("new"));
}

void TestServerListModel::changingTheAuthModeDropsTheOldSecret()
{
    ServerStore store;
    SecretStore secrets(QStringLiteral("io.github.diogochaves.omaseed-t45-test"));
    secrets.setForcedBackend(SecretStore::Backend::File);
    ServerListModel model(&store, &secrets);

    const QString id = model.add(homeFields(), QStringLiteral("old-api-key"));
    QVERIFY(!id.isEmpty());
    bool found = false;
    QCOMPARE(readSecret(secrets, id, SecretStore::Kind::ApiKey, &found),
             QStringLiteral("old-api-key"));

    // API key → cookie: the key goes, the password arrives.
    QVariantMap fields = model.serverMap(id);
    fields[QStringLiteral("authMode")] = QStringLiteral("cookie");
    fields[QStringLiteral("username")] = QStringLiteral("admin");
    QVERIFY(model.update(fields, QStringLiteral("pw")));
    readSecret(secrets, id, SecretStore::Kind::ApiKey, &found);
    QVERIFY(!found);
    QCOMPARE(readSecret(secrets, id, SecretStore::Kind::Password, &found), QStringLiteral("pw"));

    // Cookie → none, without retyping anything: nothing is left.
    fields[QStringLiteral("authMode")] = QStringLiteral("none");
    QVERIFY(model.update(fields));
    readSecret(secrets, id, SecretStore::Kind::Password, &found);
    QVERIFY(!found);
    readSecret(secrets, id, SecretStore::Kind::ApiKey, &found);
    QVERIFY(!found);
}

void TestServerListModel::lastSeenPerServer()
{
    ServerStore store;
    ServerListModel model(&store);
    const QString home = model.add(homeFields());
    QVariantMap second = homeFields();
    second[QStringLiteral("name")] = QStringLiteral("seedbox");
    const QString seedbox = model.add(second);
    QSignalSpy seenSpy(&model, &ServerListModel::lastSeenChanged);

    // Never seen: nothing to print, "unknown".
    QCOMPARE(roleOf(model, 1, ServerListModel::LastCountRole).toInt(), -1);
    QCOMPARE(roleOf(model, 1, ServerListModel::StateRole).toString(), QStringLiteral("unknown"));
    QCOMPARE(roleOf(model, 1, ServerListModel::CountTextRole).toString(), QString());
    QVERIFY(!roleOf(model, 1, ServerListModel::LastSeenAtRole).toDateTime().isValid());
    QCOMPARE(model.busiestOther(), QString());

    const QDateTime now = QDateTime::currentDateTime();
    model.setLastSeen(seedbox, 4, now);
    QCOMPARE(seenSpy.count(), 1);
    QCOMPARE(roleOf(model, 1, ServerListModel::LastCountRole).toInt(), 4);
    QCOMPARE(roleOf(model, 1, ServerListModel::StateRole).toString(), QStringLiteral("seen"));
    QCOMPARE(roleOf(model, 1, ServerListModel::CountTextRole).toString(), QStringLiteral("4"));
    QVERIFY(roleOf(model, 1, ServerListModel::LastSeenRole)
                .toString()
                .startsWith(QStringLiteral("today ")));
    // #73: the status file's `servers[].seen` reads the time itself.
    QCOMPARE(roleOf(model, 1, ServerListModel::LastSeenAtRole).toDateTime(), now);
    model.setCurrent(home, QStringLiteral("live"), 0);
    QCOMPARE(model.busiestOther(), seedbox);

    // A failed try keeps the count, and says why.
    model.setLastFailure(seedbox,
                         QStringLiteral("sign-in refused"),
                         QStringLiteral("wrong username or password"),
                         now);
    QCOMPARE(roleOf(model, 1, ServerListModel::LastCountRole).toInt(), 4);
    QVERIFY(roleOf(model, 1, ServerListModel::LastFailedRole).toBool());
    QCOMPARE(roleOf(model, 1, ServerListModel::LastReasonRole).toString(),
             QStringLiteral("sign-in refused"));
    QCOMPARE(roleOf(model, 1, ServerListModel::StateRole).toString(), QStringLiteral("failed"));
    QCOMPARE(roleOf(model, 1, ServerListModel::CountTextRole).toString(), QStringLiteral("!"));
    // A server that failed is not the one the empty state points at.
    QCOMPARE(model.busiestOther(), QString());

    // Round trip through state.json's shape.
    const QJsonObject json = model.lastSeenJson();
    QVERIFY(json.contains(seedbox));
    QCOMPARE(json.value(seedbox)
                 .toObject()
                 .value(QStringLiteral("lastSeen"))
                 .toObject()
                 .value(QStringLiteral("torrents")),
             QJsonValue(4));
    ServerListModel again(&store);
    again.loadLastSeen(json);
    QCOMPARE(roleOf(again, 1, ServerListModel::LastCountRole).toInt(), 4);
    QCOMPARE(roleOf(again, 1, ServerListModel::LastDetailRole).toString(),
             QStringLiteral("wrong username or password"));

    // Removing the server forgets what was seen on it.
    QVERIFY(model.remove(seedbox));
    QVERIFY(!model.lastSeenJson().contains(seedbox));
}

void TestServerListModel::currentServerState()
{
    ServerStore store;
    ServerListModel model(&store);
    const QString home = model.add(homeFields());
    model.setLastSeen(home, 2, QDateTime::currentDateTime());

    model.setCurrent(home, QStringLiteral("live"), 3);
    QVERIFY(roleOf(model, 0, ServerListModel::IsCurrentRole).toBool());
    QCOMPARE(roleOf(model, 0, ServerListModel::StateRole).toString(), QStringLiteral("live"));
    // The live count, not the remembered one.
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(), QStringLiteral("3"));

    model.setCurrent(home, QStringLiteral("down"), -1);
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(), QStringLiteral("down"));
    // docs/44 D11: a timeout is "waiting", not "down".
    model.setCurrent(home, QStringLiteral("waiting"), -1);
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(),
             QStringLiteral("waiting"));
    model.setCurrent(home, QStringLiteral("down"), -1);
    model.setCurrent(home, QStringLiteral("refused"), -1);
    QCOMPARE(roleOf(model, 0, ServerListModel::CountTextRole).toString(), QStringLiteral("!"));

    model.setCurrent(QString(), QString(), -1);
    QVERIFY(!roleOf(model, 0, ServerListModel::IsCurrentRole).toBool());
    QCOMPARE(roleOf(model, 0, ServerListModel::StateRole).toString(), QStringLiteral("seen"));
}

void TestServerListModel::whenText()
{
    const QDateTime now(QDate(2026, 10, 16), QTime(12, 0));
    QCOMPARE(ServerListModel::whenText(QDateTime(QDate(2026, 10, 16), QTime(9, 5)), now),
             QStringLiteral("today 09:05"));
    QCOMPARE(ServerListModel::whenText(QDateTime(QDate(2026, 10, 15), QTime(23, 26)), now),
             QStringLiteral("yesterday 23:26"));
    QCOMPARE(ServerListModel::whenText(QDateTime(QDate(2026, 10, 2), QTime(8, 0)), now),
             QStringLiteral("2 Oct 08:00"));
    QCOMPARE(ServerListModel::whenText(QDateTime(), now), QString());
}

void TestServerListModel::theEngineIsKeptWithTheServer()
{
    ServerStore store;
    ServerListModel model(&store);
    // A field map without an engine is a qBittorrent, as every server before #84.
    const QString id = model.add(homeFields());
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineRole).toString(),
             QStringLiteral("qbittorrent"));
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineNameRole).toString(),
             QStringLiteral("qBittorrent"));
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineTextRole).toString(),
             QStringLiteral("qBittorrent"));
    QVERIFY(roleOf(model, 0, ServerListModel::EngineVersionRole).toString().isEmpty());

    // A reachable answer with a version is the last contact: kept in servers.json.
    model.setProbeResult(id,
                         true,
                         QStringLiteral("v5.3.0"),
                         QStringLiteral("2.16.2"),
                         3,
                         2,
                         QString(),
                         QStringLiteral("qbittorrent"));
    QCOMPARE(store.byId(id)->engineVersion, QStringLiteral("5.3.0"));
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineTextRole).toString(),
             QStringLiteral("qBittorrent 5.3.0"));
    ServerStore reloaded;
    QVERIFY(reloaded.load());
    QCOMPARE(reloaded.byId(id)->engineVersion, QStringLiteral("5.3.0"));
    // A model over it (a new start) names it before any probe.
    ServerListModel again(&reloaded);
    QCOMPARE(roleOf(again, 0, ServerListModel::EngineTextRole).toString(),
             QStringLiteral("qBittorrent 5.3.0"));

    // A failed probe changes nothing kept.
    model.setProbeResult(id, false, QString(), QString(), -1, 5, QStringLiteral("refused"));
    QCOMPARE(store.byId(id)->engineVersion, QStringLiteral("5.3.0"));

    // An edit without an engine keeps it; one with another engine drops the old version.
    QVariantMap edit = model.serverMap(id);
    edit.remove(QStringLiteral("engine"));
    edit.remove(QStringLiteral("engineVersion"));
    QVERIFY(model.update(edit));
    QCOMPARE(store.byId(id)->engineVersion, QStringLiteral("5.3.0"));
    edit.insert(QStringLiteral("engine"), QStringLiteral("deluge"));
    edit.insert(QStringLiteral("authMode"), QStringLiteral("password"));
    QVERIFY(model.update(edit));
    QCOMPARE(store.byId(id)->engine, EngineKind::Deluge);
    QVERIFY(store.byId(id)->engineVersion.isEmpty());
    QCOMPARE(store.byId(id)->authMode, AuthMode::Password);

    // C25 K10: Deluge's daemon is saved from the sheet, kept by an edit that leaves it out,
    // and in the row's map for the sheet to load.
    edit = model.serverMap(id);
    edit.insert(QStringLiteral("daemon"), QStringLiteral("c0ffee"));
    QVERIFY(model.update(edit));
    QCOMPARE(store.byId(id)->daemon, QStringLiteral("c0ffee"));
    QCOMPARE(model.serverMap(id).value(QStringLiteral("daemon")).toString(),
             QStringLiteral("c0ffee"));
    edit.remove(QStringLiteral("daemon"));
    QVERIFY(model.update(edit));
    QCOMPARE(store.byId(id)->daemon, QStringLiteral("c0ffee"));
}

void TestServerListModel::anEngineThisBuildDoesNotKnowIsWrittenBackAsSpelt()
{
    // #179: a newer build's engine ("aria2" here, invented for this build) is listed under its
    // own spelling, and the sheet's edits write it back unchanged, never as a qBittorrent.
    const QJsonObject entry{
        {QStringLiteral("id"), QStringLiteral("a-1")},
        {QStringLiteral("name"), QStringLiteral("attic")},
        {QStringLiteral("url"), QStringLiteral("http://attic.invalid:6800")},
        {QStringLiteral("authMode"), QStringLiteral("none")},
        {QStringLiteral("username"), QString()},
        {QStringLiteral("pathMap"), QJsonArray()},
        {QStringLiteral("isDefault"), true},
        {QStringLiteral("engine"), QStringLiteral("aria2")},
        {QStringLiteral("engineVersion"), QStringLiteral("1.37.0")},
    };
    {
        QDir().mkpath(m_config.path() + QStringLiteral("/omaseed"));
        QFile file(m_config.path() + QStringLiteral("/omaseed/servers.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), 2},
                                             {QStringLiteral("servers"), QJsonArray{entry}},
                                             {QStringLiteral("defaultId"), QStringLiteral("a-1")}})
                       .toJson());
    }
    const auto storedEngine = [this]() {
        QFile file(m_config.path() + QStringLiteral("/omaseed/servers.json"));
        if (!file.open(QIODevice::ReadOnly))
            return QJsonValue();
        return QJsonDocument::fromJson(file.readAll())
            .object()
            .value(QStringLiteral("servers"))
            .toArray()
            .at(0)
            .toObject()
            .value(QStringLiteral("engine"));
    };

    ServerStore store;
    QVERIFY(store.load());
    ServerListModel model(&store);
    QCOMPARE(store.byId(QStringLiteral("a-1"))->engine, EngineKind::Unknown);
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineRole).toString(), QStringLiteral("aria2"));
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineNameRole).toString(), QStringLiteral("aria2"));
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineTextRole).toString(),
             QStringLiteral("aria2 1.37.0"));
    QCOMPARE(roleOf(model, 0, ServerListModel::StateRole).toString(), QStringLiteral("refused"));

    // A rename from the sheet sends the engine as the role gave it: kept as spelt.
    QVariantMap edit = model.serverMap(QStringLiteral("a-1"));
    QCOMPARE(edit.value(QStringLiteral("engine")).toString(), QStringLiteral("aria2"));
    edit.insert(QStringLiteral("name"), QStringLiteral("loft"));
    QVERIFY(model.update(edit));
    QCOMPARE(storedEngine(), QJsonValue(QStringLiteral("aria2")));
    // Without an engine in the fields, too.
    edit.remove(QStringLiteral("engine"));
    QVERIFY(model.update(edit));
    QCOMPARE(storedEngine(), QJsonValue(QStringLiteral("aria2")));
    {
        ServerStore reloaded;
        QVERIFY(reloaded.load());
        QCOMPARE(reloaded.byId(QStringLiteral("a-1"))->name, QStringLiteral("loft"));
        QCOMPARE(reloaded.byId(QStringLiteral("a-1"))->engine, EngineKind::Unknown);
        QCOMPARE(reloaded.byId(QStringLiteral("a-1"))->engineName(), QStringLiteral("aria2"));
    }

    // Once a test names an engine this build knows, that one is stored and the spelling goes.
    edit.insert(QStringLiteral("engine"), QStringLiteral("qbittorrent"));
    QVERIFY(model.update(edit));
    QCOMPARE(storedEngine(), QJsonValue(QStringLiteral("qbittorrent")));
    QVERIFY(!store.byId(QStringLiteral("a-1"))->extra.contains(QStringLiteral("engine")));
    QCOMPARE(roleOf(model, 0, ServerListModel::EngineRole).toString(),
             QStringLiteral("qbittorrent"));
}

QTEST_MAIN(TestServerListModel)

#include "tst_serverlistmodel.moc"
