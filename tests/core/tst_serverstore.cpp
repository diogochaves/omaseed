#include "core/ServerStore.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

using omaseed::core::AuthMode;
using omaseed::core::EngineKind;
using omaseed::core::Server;
using omaseed::core::ServerStore;

namespace {

Server makeServer(const QString &name, const QUrl &url)
{
    Server server;
    server.id = Server::newId();
    server.name = name;
    server.url = url;
    server.authMode = AuthMode::ApiKey;
    server.addedAt = QDateTime::currentDateTimeUtc();
    return server;
}

} // namespace

class TestServerStore : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void startsEmptyWithNoFile();
    void addUpdateRemoveAndDefault();
    void savesAndReloads();
    void aFileThisBuildStartsIsVersion2();
    void anEnginesBuildFileIsReadAndKept(); // C28, #84
    void aStoreThatIsNotPersistentWritesNothing();
    void filePermissionsAreOwnerOnly();
    void corruptJsonFailsWithoutLosingTheFile();
    void futureVersionFailsWithoutLoading();
    void anAddAfterAFailedLoadKeepsTheUnreadableFile_data();
    void anAddAfterAFailedLoadKeepsTheUnreadableFile();
    void anUnmovableFileIsKeptInPlaceUntilASaveCanMoveIt();
    void aChangeThatCannotBeWrittenIsNotMade(); // #394
    void aVersionOneFileOpensUnchanged();       // #84
    void aSaveWritesVersionTwoWithEachEngine();

private:
    QTemporaryDir m_dir;
    QByteArray m_previousXdgConfigHome;
    bool m_hadPreviousXdgConfigHome = false;
};

void TestServerStore::init()
{
    QVERIFY(m_dir.isValid());
    m_hadPreviousXdgConfigHome = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
    if (m_hadPreviousXdgConfigHome)
        m_previousXdgConfigHome = qgetenv("XDG_CONFIG_HOME");
    qputenv("XDG_CONFIG_HOME", m_dir.path().toUtf8());
}

void TestServerStore::cleanup()
{
    if (m_hadPreviousXdgConfigHome)
        qputenv("XDG_CONFIG_HOME", m_previousXdgConfigHome);
    else
        qunsetenv("XDG_CONFIG_HOME");
}

void TestServerStore::startsEmptyWithNoFile()
{
    ServerStore store;
    QVERIFY(store.load());
    QCOMPARE(store.count(), 0);
    QVERIFY(!store.defaultServer().has_value());
}

void TestServerStore::addUpdateRemoveAndDefault()
{
    ServerStore store;
    QSignalSpy addedSpy(&store, &ServerStore::added);
    QSignalSpy updatedSpy(&store, &ServerStore::updated);
    QSignalSpy removedSpy(&store, &ServerStore::removed);

    Server playground =
        makeServer(QStringLiteral("Playground"), QUrl(QStringLiteral("http://127.0.0.1:8081")));
    Server strict =
        makeServer(QStringLiteral("Strict"), QUrl(QStringLiteral("http://127.0.0.1:8082")));

    QVERIFY(store.add(playground));
    QCOMPARE(addedSpy.count(), 1);
    QCOMPARE(store.count(), 1);
    // The first server added becomes the default.
    QVERIFY(store.defaultServer().has_value());
    QCOMPARE(store.defaultServer()->id, playground.id);

    QVERIFY(store.add(strict));
    QCOMPARE(store.count(), 2);
    // Adding a second server does not steal the default.
    QCOMPARE(store.defaultId(), playground.id);

    // Adding the same id twice fails.
    QVERIFY(!store.add(playground));
    QCOMPARE(store.count(), 2);

    QVERIFY(store.setDefault(strict.id));
    QCOMPARE(store.defaultId(), strict.id);
    QVERIFY(store.byId(strict.id)->isDefault);
    QVERIFY(!store.byId(playground.id)->isDefault);

    Server renamed = playground;
    renamed.name = QStringLiteral("Playground (renamed)");
    QVERIFY(store.update(renamed));
    QCOMPARE(updatedSpy.count(), 1);
    QCOMPARE(store.byId(playground.id)->name, renamed.name);

    // Updating an unknown id fails.
    Server unknown =
        makeServer(QStringLiteral("Ghost"), QUrl(QStringLiteral("http://127.0.0.1:9999")));
    QVERIFY(!store.update(unknown));

    QVERIFY(store.remove(strict.id));
    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(store.count(), 1);
    // Removing the default falls back to whatever is left.
    QCOMPARE(store.defaultId(), playground.id);

    QVERIFY(!store.remove(strict.id)); // already gone
}

void TestServerStore::savesAndReloads()
{
    {
        ServerStore store;
        store.add(makeServer(QStringLiteral("Playground"),
                             QUrl(QStringLiteral("http://127.0.0.1:8081"))));
        store.add(
            makeServer(QStringLiteral("Strict"), QUrl(QStringLiteral("http://127.0.0.1:8082"))));
    }

    ServerStore reloaded;
    QVERIFY(reloaded.load());
    QCOMPARE(reloaded.count(), 2);
    QVERIFY(reloaded.defaultServer().has_value());
}

namespace {

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// servers.json as the engines build (#84) writes it: version 2, each server's engine and
/// last-contact version, a qBittorrent and a Transmission. Generic test data only.
QJsonObject engineBuildFile()
{
    const auto entry = [](const QString &id,
                          const QString &name,
                          const QString &url,
                          const QString &engine,
                          const QString &version) {
        return QJsonObject{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), name},
            {QStringLiteral("url"), url},
            {QStringLiteral("authMode"), QStringLiteral("none")},
            {QStringLiteral("username"), QString()},
            {QStringLiteral("pathMap"), QJsonArray()},
            {QStringLiteral("isDefault"), id == QStringLiteral("q-1")},
            {QStringLiteral("addedAt"), QStringLiteral("2026-10-22T09:00:00Z")},
            {QStringLiteral("engine"), engine},
            {QStringLiteral("engineVersion"), version},
        };
    };
    return QJsonObject{
        {QStringLiteral("version"), 2},
        {QStringLiteral("servers"),
         QJsonArray{entry(QStringLiteral("q-1"),
                          QStringLiteral("public"),
                          QStringLiteral("http://127.0.0.1:8081"),
                          QStringLiteral("qbittorrent"),
                          QStringLiteral("5.1.2")),
                    entry(QStringLiteral("t-1"),
                          QStringLiteral("seedbox"),
                          QStringLiteral("http://127.0.0.1:9091"),
                          QStringLiteral("transmission"),
                          QStringLiteral("4.1.0"))}},
        {QStringLiteral("defaultId"), QStringLiteral("q-1")},
    };
}

} // namespace

void TestServerStore::aFileThisBuildStartsIsVersion2()
{
    const QString filePath = m_dir.path() + QStringLiteral("/omaseed/servers.json");
    QFile::remove(filePath);
    ServerStore store;
    QVERIFY(store.load());
    QVERIFY(store.add(makeServer(QStringLiteral("one"), QUrl(QStringLiteral("http://nas:8080")))));
    const QJsonObject root = QJsonDocument::fromJson(readAll(filePath)).object();
    // #84: v2, each server with its engine.
    QCOMPARE(root.value(QStringLiteral("version")).toInt(), 2);
    QCOMPARE(root.value(QStringLiteral("servers"))
                 .toArray()
                 .at(0)
                 .toObject()
                 .value(QStringLiteral("engine"))
                 .toString(),
             QStringLiteral("qbittorrent"));
}

void TestServerStore::anEnginesBuildFileIsReadAndKept()
{
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    QVERIFY(QDir().mkpath(configDir));
    const QString filePath = configDir + QStringLiteral("/servers.json");
    const QByteArray written = QJsonDocument(engineBuildFile()).toJson(QJsonDocument::Indented);
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(written);
    }

    ServerStore store;
    QVERIFY(store.load());
    QVERIFY(store.loadError().isEmpty());
    QCOMPARE(store.count(), 2);
    QVERIFY(store.byId(QStringLiteral("q-1"))->isQbittorrent());
    QVERIFY(!store.byId(QStringLiteral("t-1"))->isQbittorrent());
    QCOMPARE(store.byId(QStringLiteral("t-1"))->engineName(), QStringLiteral("Transmission"));
    QCOMPARE(store.defaultId(), QStringLiteral("q-1"));

    // A save writes back exactly what the engines build wrote: version 2, every key.
    QVERIFY(store.save());
    QCOMPARE(readAll(filePath), written);

    // A change keeps them too: the Transmission server stays one, and the file stays v2.
    Server renamed = *store.byId(QStringLiteral("t-1"));
    renamed.name = QStringLiteral("renamed");
    QVERIFY(store.update(renamed));
    QVERIFY(store.setDefault(QStringLiteral("t-1")));
    const QJsonObject root = QJsonDocument::fromJson(readAll(filePath)).object();
    QCOMPARE(root.value(QStringLiteral("version")).toInt(), 2);
    const QJsonArray servers = root.value(QStringLiteral("servers")).toArray();
    QCOMPARE(servers.size(), 2);
    QCOMPARE(servers.at(0).toObject().value(QStringLiteral("engine")).toString(),
             QStringLiteral("qbittorrent"));
    QCOMPARE(servers.at(0).toObject().value(QStringLiteral("engineVersion")).toString(),
             QStringLiteral("5.1.2"));
    const QJsonObject seedbox = servers.at(1).toObject();
    QCOMPARE(seedbox.value(QStringLiteral("name")).toString(), QStringLiteral("renamed"));
    QCOMPARE(seedbox.value(QStringLiteral("engine")).toString(), QStringLiteral("transmission"));
    QCOMPARE(seedbox.value(QStringLiteral("engineVersion")).toString(), QStringLiteral("4.1.0"));
    QVERIFY(seedbox.value(QStringLiteral("isDefault")).toBool());

    // A new server added to a v2 file is written without an engine (read as qBittorrent).
    QVERIFY(store.add(makeServer(QStringLiteral("new"), QUrl(QStringLiteral("http://nas:8080")))));
    ServerStore reread;
    QVERIFY(reread.load());
    QCOMPARE(reread.count(), 3);
    QVERIFY(reread.servers().at(2).isQbittorrent());
    QFile::remove(filePath);
}

// A --demo run keeps its servers in memory (batch-2 P5).
void TestServerStore::aStoreThatIsNotPersistentWritesNothing()
{
    const QString file = m_dir.path() + QStringLiteral("/omaseed/servers.json");
    QFile::remove(file); // the directory is shared with the cases before this one

    ServerStore store;
    QVERIFY(store.isPersistent());
    store.setPersistent(false);
    QVERIFY(store.add(
        makeServer(QStringLiteral("Playground"), QUrl(QStringLiteral("http://127.0.0.1:8081")))));
    QCOMPARE(store.count(), 1);
    QVERIFY(store.save());
    QVERIFY(!QFile::exists(file));

    ServerStore reloaded;
    QVERIFY(reloaded.load());
    QCOMPARE(reloaded.count(), 0);
}

void TestServerStore::filePermissionsAreOwnerOnly()
{
    ServerStore store;
    store.add(
        makeServer(QStringLiteral("Playground"), QUrl(QStringLiteral("http://127.0.0.1:8081"))));

    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    const QString filePath = configDir + QStringLiteral("/servers.json");

    QFileInfo dirInfo(configDir);
    QCOMPARE(dirInfo.permissions() &
                 (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                  QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther),
             QFileDevice::Permissions());
    QVERIFY(dirInfo.permissions() & QFileDevice::ReadOwner);
    QVERIFY(dirInfo.permissions() & QFileDevice::WriteOwner);
    QVERIFY(dirInfo.permissions() & QFileDevice::ExeOwner);

    QFileInfo fileInfo(filePath);
    QVERIFY(fileInfo.exists());
    QCOMPARE(fileInfo.permissions() &
                 (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                  QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther),
             QFileDevice::Permissions());
    QVERIFY(fileInfo.permissions() & QFileDevice::ReadOwner);
    QVERIFY(fileInfo.permissions() & QFileDevice::WriteOwner);
}

void TestServerStore::corruptJsonFailsWithoutLosingTheFile()
{
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    QVERIFY(QDir().mkpath(configDir));
    const QString filePath = configDir + QStringLiteral("/servers.json");

    const QByteArray corrupt = "{ this is not valid json ";
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(corrupt);
    }

    ServerStore store;
    QSignalSpy failedSpy(&store, &ServerStore::loadFailed);
    QVERIFY(!store.load());
    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(store.count(), 0);

    // Moved aside at once (Q9), so the first-run page can name where it went.
    QVERIFY(!QFile::exists(filePath));
    QVERIFY(store.keptPath().startsWith(filePath + QStringLiteral(".unreadable-")));
    QFile file(store.keptPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), corrupt);
}

void TestServerStore::futureVersionFailsWithoutLoading()
{
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    QVERIFY(QDir().mkpath(configDir));
    const QString filePath = configDir + QStringLiteral("/servers.json");

    const QByteArray futureFile = R"({"version":99,"servers":[],"defaultId":""})";
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(futureFile);
    }

    ServerStore store;
    QSignalSpy failedSpy(&store, &ServerStore::loadFailed);
    QVERIFY(!store.load());
    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(store.count(), 0);

    // Moved aside at once (Q9), so the first-run page can name where it went.
    QVERIFY(!QFile::exists(filePath));
    QVERIFY(store.keptPath().startsWith(filePath + QStringLiteral(".unreadable-")));
    QFile file(store.keptPath());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), futureFile);
}

void TestServerStore::anAddAfterAFailedLoadKeepsTheUnreadableFile_data()
{
    QTest::addColumn<QByteArray>("unreadable");
    QTest::newRow("corrupt") << QByteArray("{ \"version\": 1, \"servers\": [ oops");
    // 2 is the engines build's own (#84); 3 is beyond it.
    QTest::newRow("newer version") << QByteArray(R"({"version":3,"servers":[{"id":"x"}]})");
}

void TestServerStore::anAddAfterAFailedLoadKeepsTheUnreadableFile()
{
    QFETCH(QByteArray, unreadable);
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    QVERIFY(QDir().mkpath(configDir));
    const QString filePath = configDir + QStringLiteral("/servers.json");
    for (const QString &old : QDir(configDir).entryList({QStringLiteral("servers.json*")}))
        QFile::remove(configDir + QLatin1Char('/') + old);
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(unreadable);
    }

    ServerStore store;
    QVERIFY(!store.load());
    QVERIFY(!store.loadError().isEmpty());
    const QString aside = store.keptPath();
    QVERIFY(aside.startsWith(filePath + QStringLiteral(".unreadable-")));

    // First run then adds a server: the new list is saved, the old bytes survive beside it,
    // and a second save leaves the new file where it is.
    QVERIFY(store.add(makeServer(QStringLiteral("new"), QUrl(QStringLiteral("http://nas:8080")))));
    QVERIFY(store.add(makeServer(QStringLiteral("two"), QUrl(QStringLiteral("http://nas:8081")))));
    QCOMPARE(QDir(configDir).entryList({QStringLiteral("servers.json.unreadable-*")}).size(), 1);
    QCOMPARE(store.keptPath(), aside);
    QFile kept(aside);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), unreadable);

    ServerStore reread;
    QVERIFY(reread.load());
    QCOMPARE(reread.count(), 2);
}

void TestServerStore::anUnmovableFileIsKeptInPlaceUntilASaveCanMoveIt()
{
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    QVERIFY(QDir().mkpath(configDir));
    const QString filePath = configDir + QStringLiteral("/servers.json");
    for (const QString &old : QDir(configDir).entryList({QStringLiteral("servers.json*")}))
        QFile::remove(configDir + QLatin1Char('/') + old);
    const QByteArray corrupt = "{ oops";
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(corrupt);
    }

    // A directory the rename cannot write to: the file stays, and keptPath says so.
    QVERIFY(QFile::setPermissions(configDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    ServerStore store;
    QVERIFY(!store.load());
    QVERIFY(QFile::setPermissions(
        configDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    QCOMPARE(store.keptPath(), filePath);

    // The next save moves it first, then writes the new list.
    QVERIFY(store.add(makeServer(QStringLiteral("new"), QUrl(QStringLiteral("http://nas:8080")))));
    QVERIFY(store.keptPath().startsWith(filePath + QStringLiteral(".unreadable-")));
    QFile kept(store.keptPath());
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), corrupt);
}

void TestServerStore::aChangeThatCannotBeWrittenIsNotMade()
{
    if (::geteuid() == 0)
        QSKIP("root writes every file");
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    const QString filePath = configDir + QStringLiteral("/servers.json");
    for (const QString &old : QDir(configDir).entryList({QStringLiteral("servers.json*")}))
        QFile::remove(configDir + QLatin1Char('/') + old);
    ServerStore store;
    const Server one = makeServer(QStringLiteral("one"), QUrl(QStringLiteral("http://nas:8080")));
    const Server two = makeServer(QStringLiteral("two"), QUrl(QStringLiteral("http://nas:8081")));
    QVERIFY(store.add(one));
    QVERIFY(store.add(two));
    QCOMPARE(store.defaultId(), one.id); // the first one's, through a second add
    QVERIFY(store.saveError().isEmpty());
    QVERIFY(QFile::setPermissions(filePath, QFileDevice::ReadOwner));

    const QList<Server> before = store.servers();
    QSignalSpy changed(&store, &ServerStore::changed);
    QVERIFY(!store.add(makeServer(QStringLiteral("new"), QUrl(QStringLiteral("http://nas:8082")))));
    QVERIFY2(store.saveError().contains(filePath), qPrintable(store.saveError()));
    Server renamed = one;
    renamed.name = QStringLiteral("renamed");
    QVERIFY(!store.update(renamed));
    QVERIFY(!store.remove(one.id));
    QCOMPARE(store.servers(), before);
    QCOMPARE(store.defaultId(), one.id);
    QCOMPARE(changed.count(), 0);

    // The default is the server omaseed is on: a switch goes on, unsaved until a save lands.
    QVERIFY(!store.setDefault(two.id));
    QVERIFY(!store.saveError().isEmpty());
    QCOMPARE(store.defaultId(), two.id);
    QVERIFY(QFile::setPermissions(filePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    QVERIFY(store.setDefault(two.id));
    QVERIFY(store.saveError().isEmpty());
    ServerStore reread;
    QVERIFY(reread.load());
    QCOMPARE(reread.defaultId(), two.id);
    QCOMPARE(reread.count(), 2);
}

// #84's "done when": an old servers.json opens unchanged. Every server in it is a
// qBittorrent, and nothing is written back until the user changes something.
void TestServerStore::aVersionOneFileOpensUnchanged()
{
    const QString configDir = m_dir.path() + QStringLiteral("/omaseed");
    QVERIFY(QDir().mkpath(configDir));
    const QString filePath = configDir + QStringLiteral("/servers.json");
    const QByteArray v1 = R"({
    "defaultId": "a",
    "servers": [
        {"id": "a", "name": "home", "url": "http://127.0.0.1:8080", "authMode": "cookie",
         "username": "admin", "pathMap": [], "isDefault": true},
        {"id": "b", "name": "box", "url": "https://box.example:8443", "authMode": "apiKey",
         "username": "", "pathMap": [{"remote": "/downloads", "local": "/data"}],
         "isDefault": false}
    ],
    "version": 1
})";
    {
        QFile file(filePath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(v1);
    }

    ServerStore store;
    QVERIFY(store.load());
    QCOMPARE(store.count(), 2);
    for (const Server &server : store.servers()) {
        QCOMPARE(server.engine, EngineKind::Qbittorrent);
        QVERIFY(server.engineVersion.isEmpty());
    }
    QCOMPARE(store.byId(QStringLiteral("a"))->authMode, AuthMode::Cookie);
    QCOMPARE(store.byId(QStringLiteral("b"))->pathMap.size(), 1);
    QCOMPARE(store.defaultId(), QStringLiteral("a"));

    QFile file(filePath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), v1);
}

void TestServerStore::aSaveWritesVersionTwoWithEachEngine()
{
    {
        ServerStore store;
        Server plain = makeServer(QStringLiteral("home"), QUrl(QStringLiteral("http://h:8080")));
        Server seen = makeServer(QStringLiteral("box"), QUrl(QStringLiteral("http://b:8080")));
        seen.engineVersion = QStringLiteral("5.3.0");
        QVERIFY(store.add(plain));
        QVERIFY(store.add(seen));
    }
    QFile file(m_dir.path() + QStringLiteral("/omaseed/servers.json"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    QCOMPARE(root.value(QStringLiteral("version")).toInt(), 2);
    const QJsonArray servers = root.value(QStringLiteral("servers")).toArray();
    QCOMPARE(servers.size(), 2);
    for (const QJsonValue &value : servers)
        QCOMPARE(value.toObject().value(QStringLiteral("engine")).toString(),
                 QStringLiteral("qbittorrent"));
    QVERIFY(!servers.at(0).toObject().contains(QStringLiteral("engineVersion")));
    QCOMPARE(servers.at(1).toObject().value(QStringLiteral("engineVersion")).toString(),
             QStringLiteral("5.3.0"));

    ServerStore reloaded;
    QVERIFY(reloaded.load());
    QCOMPARE(reloaded.servers().at(1).engineVersion, QStringLiteral("5.3.0"));
}

QTEST_APPLESS_MAIN(TestServerStore)

#include "tst_serverstore.moc"
