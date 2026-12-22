#include "core/AutoBackup.hpp"
#include "core/OmaseedBackup.hpp"
#include "core/SeedLedger.hpp"
#include "core/ServerStore.hpp"
#include "core/StateFile.hpp"
#include "core/TarArchive.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

using omaseed::core::AutoBackup;
using omaseed::core::OmaseedBackup;
using omaseed::core::SeedLedger;
using omaseed::core::Server;
using omaseed::core::ServerStore;
using omaseed::core::StateFile;
using omaseed::core::TarArchive;

namespace {

constexpr qint64 kNow = 1759500000; // 2025-10-03, a fixed "now"
constexpr qint64 kDay = 86400;

/// A ledger at `path` that began at `start` and has a minute of upload.
void makeLedger(const QString &path,
                qint64 start,
                bool keepOpen = false,
                SeedLedger *ledger = nullptr)
{
    SeedLedger own;
    SeedLedger &l = ledger ? *ledger : own;
    QVERIFY(l.open(path));
    l.observe(start, 0, 0, {});
    l.observe(start + 60, 6000, 0, {});
    l.flush(start + 60);
    if (!keepOpen)
        l.close();
}

/// Writes `bytes` to `path`, its folders made.
void writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

Server server(const QString &id, const QString &name, const QString &url)
{
    Server s;
    s.id = id;
    s.name = name;
    s.url = QUrl(url);
    return s;
}

} // namespace

class TstOmaseedBackup : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    OmaseedBackup::Sources m_sources;

    /// A fresh, empty omaseed (config and data) under its own folder, the real paths pointed
    /// there by XDG_CONFIG_HOME / XDG_DATA_HOME.
    void freshHome(const QString &name)
    {
        const QString home = m_root.filePath(name);
        QDir().mkpath(home);
        qputenv("XDG_CONFIG_HOME", (home + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (home + QStringLiteral("/data")).toUtf8());
        m_sources = OmaseedBackup::defaultSources();
        m_sources.machine = QStringLiteral("desk");
        m_sources.appVersion = QStringLiteral("0.1.0");
    }

    /// Settings, two servers, history for the first: the backup tests' library.
    QByteArray backupOfALibrary(qint64 historyStart)
    {
        StateFile::writeSection(
            QStringLiteral("appearance"),
            QJsonObject{{QStringLiteral("speedsAlignment"), QStringLiteral("right")}});
        ServerStore store;
        Server home = server(QStringLiteral("home-id"),
                             QStringLiteral("home"),
                             QStringLiteral("http://192.168.1.10:8080/"));
        home.pathMap = {{QStringLiteral("/data"), QStringLiteral("/mnt/media")}};
        store.add(home);
        store.add(server(QStringLiteral("box-id"),
                         QStringLiteral("seedbox"),
                         QStringLiteral("https://box.example:443")));
        store.setDefault(QStringLiteral("home-id"));
        makeLedger(m_sources.ledgerPath(QStringLiteral("home-id")), historyStart);
        QString error;
        const QByteArray archive = OmaseedBackup::create(m_sources, kNow, &error);
        [&] { QVERIFY2(!archive.isEmpty(), qPrintable(error)); }();
        return archive;
    }

private slots:
    void initTestCase() { QVERIFY(m_root.isValid()); }

    void roundTrip()
    {
        freshHome(QStringLiteral("roundtrip"));
        // A plain-file secret must never travel.
        QDir().mkpath(m_root.filePath(QStringLiteral("roundtrip/config/omaseed/secrets")));
        QFile secret(m_root.filePath(QStringLiteral("roundtrip/config/omaseed/secrets/home-id")));
        QVERIFY(secret.open(QIODevice::WriteOnly));
        secret.write("hunter2");
        secret.close();
        m_sources.extras = [] {
            return QList<TarArchive::Entry>{
                {QStringLiteral("qbittorrent/home-id.json"), "{}", kNow}};
        };

        const QByteArray archive = backupOfALibrary(kNow - 200 * kDay);
        QVERIFY(!archive.contains("hunter2"));
        QString error;
        const auto contents = OmaseedBackup::parse(archive, &error);
        QVERIFY2(contents.has_value(), qPrintable(error));
        QCOMPARE(contents->machine, QStringLiteral("desk"));
        QCOMPARE(contents->appVersion, QStringLiteral("0.1.0"));
        QCOMPARE(contents->created.toSecsSinceEpoch(), kNow);
        QVERIFY(contents->hasSettings);
        QCOMPARE(contents->state.value(QStringLiteral("appearance"))
                     .toObject()
                     .value(QStringLiteral("speedsAlignment"))
                     .toString(),
                 QStringLiteral("right"));
        QCOMPARE(contents->servers.size(), 2);
        QCOMPARE(contents->defaultId, QStringLiteral("home-id"));
        QVERIFY(contents->servers.at(0).hasLedger);
        QCOMPARE(contents->servers.at(0).history.start, kNow - 200 * kDay);
        QCOMPARE(contents->servers.at(0).history.days(kNow), 200);
        QVERIFY(!contents->servers.at(1).hasLedger);
        QCOMPARE(contents->servers.at(0).server.pathMap.size(), 1);
        QCOMPARE(contents->extras.size(), 1);
        QCOMPARE(contents->extras.constFirst().name, QStringLiteral("qbittorrent/home-id.json"));
    }

    void copiesAnOpenLedger()
    {
        // The app keeps its ledger open and writing; VACUUM INTO copies it whole anyway.
        freshHome(QStringLiteral("open"));
        ServerStore store;
        store.add(server(QStringLiteral("home-id"),
                         QStringLiteral("home"),
                         QStringLiteral("http://10.0.0.2:8080")));
        SeedLedger ledger;
        makeLedger(m_sources.ledgerPath(QStringLiteral("home-id")), kNow - 3 * kDay, true, &ledger);
        const auto contents = OmaseedBackup::parse(OmaseedBackup::create(m_sources, kNow));
        QVERIFY(contents.has_value());
        const QString copy = m_root.filePath(QStringLiteral("open/copy.sqlite"));
        QFile out(copy);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(contents->ledgers.value(QStringLiteral("home-id")));
        out.close();
        QCOMPARE(OmaseedBackup::historyOf(copy).start, kNow - 3 * kDay);
        ledger.close();
    }

    void refusesWhatIsNotABackup()
    {
        freshHome(QStringLiteral("refuse"));
        const QByteArray good = backupOfALibrary(kNow - 10 * kDay);
        QString error;

        QVERIFY(!OmaseedBackup::parse(QByteArray("just some bytes"), &error));
        QVERIFY(error.contains(QStringLiteral("not an omaseed backup")));

        // Another app's tar.
        QVERIFY(!OmaseedBackup::parse(TarArchive::write({{QStringLiteral("readme.txt"), "hi", 0}}),
                                      &error));
        QVERIFY(error.contains(QStringLiteral("no manifest")));
        QVERIFY(
            !OmaseedBackup::parse(TarArchive::write({{QStringLiteral("manifest.json"),
                                                      R"({"format":"something-else","version":1})",
                                                      0}}),
                                  &error));

        // A newer omaseed's.
        QVERIFY(
            !OmaseedBackup::parse(TarArchive::write({{QStringLiteral("manifest.json"),
                                                      R"({"format":"omaseed-backup","version":9})",
                                                      0}}),
                                  &error));
        QVERIFY(error.contains(QStringLiteral("newer")));

        // Damaged: cut short, and a history that is not SQLite.
        QVERIFY(!OmaseedBackup::parse(good.left(good.size() / 2), &error));
        auto entries = *TarArchive::read(good);
        for (auto &entry : entries) {
            if (entry.name.startsWith(QStringLiteral("ledger/")))
                entry.data = "garbage";
        }
        QVERIFY(!OmaseedBackup::parse(TarArchive::write(entries), &error));
        QVERIFY(error.contains(QStringLiteral("damaged")));
    }

    void addressKeys()
    {
        QCOMPARE(OmaseedBackup::addressKey(QUrl(QStringLiteral("http://192.168.1.10:8080/"))),
                 OmaseedBackup::addressKey(QUrl(QStringLiteral("http://192.168.1.10:8080"))));
        QCOMPARE(OmaseedBackup::addressKey(QUrl(QStringLiteral("https://Box.Example/"))),
                 OmaseedBackup::addressKey(QUrl(QStringLiteral("https://box.example:443"))));
        QVERIFY(OmaseedBackup::addressKey(QUrl(QStringLiteral("http://a:8080"))) !=
                OmaseedBackup::addressKey(QUrl(QStringLiteral("http://a:8081"))));
        QVERIFY(OmaseedBackup::addressKey(QUrl(QStringLiteral("http://a/qbt"))) !=
                OmaseedBackup::addressKey(QUrl(QStringLiteral("http://a/"))));
    }

    void restoresIntoAnotherMachine()
    {
        // Made on "desk", restored on a machine that knows home under another id and has 4 days
        // of its history: home is kept and takes the backup's path maps, seedbox is added, the
        // backup's 200 days replace the 4.
        freshHome(QStringLiteral("desk"));
        const QByteArray archive = backupOfALibrary(kNow - 200 * kDay);
        const auto contents = OmaseedBackup::parse(archive);
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("laptop"));
        StateFile::writeSection(
            QStringLiteral("appearance"),
            QJsonObject{{QStringLiteral("speedsAlignment"), QStringLiteral("left")}});
        ServerStore store;
        store.add(server(QStringLiteral("laptop-home"),
                         QStringLiteral("my home"),
                         QStringLiteral("http://192.168.1.10:8080")));
        makeLedger(m_sources.ledgerPath(QStringLiteral("laptop-home")), kNow - 4 * kDay);

        const auto matches = OmaseedBackup::match(*contents, store.servers(), m_sources);
        QCOMPARE(matches.size(), 2);
        QCOMPARE(matches.at(0).localId, QStringLiteral("laptop-home"));
        QCOMPARE(matches.at(0).local.days(kNow), 4);
        QVERIFY(matches.at(0).backupLonger);
        QVERIFY(matches.at(1).localId.isEmpty());

        OmaseedBackup::Plan plan;
        plan.history = {QStringLiteral("home-id")};
        QString error;
        const auto outcome =
            OmaseedBackup::restore(*contents, plan, store, m_sources, kNow + 60, &error);
        QVERIFY2(outcome.has_value(), qPrintable(error));

        // The safety copy came first and holds what was here.
        QVERIFY(QFileInfo::exists(outcome->safetyCopy));
        QVERIFY(QFileInfo(outcome->safetyCopy)
                    .fileName()
                    .startsWith(QStringLiteral("before-restore-")));
        const auto before = OmaseedBackup::parseFile(outcome->safetyCopy);
        QVERIFY(before.has_value());
        QCOMPARE(before->servers.size(), 1);
        QCOMPARE(before->servers.constFirst().history.start, kNow - 4 * kDay);

        // Settings replaced.
        QCOMPARE(StateFile::readSection(QStringLiteral("appearance"))
                     .value(QStringLiteral("speedsAlignment"))
                     .toString(),
                 QStringLiteral("right"));
        // Servers: one kept (name kept, path map taken), one added under its own id.
        QCOMPARE(outcome->keptServers, QStringList{QStringLiteral("laptop-home")});
        QCOMPARE(outcome->addedServers, QStringList{QStringLiteral("box-id")});
        QCOMPARE(store.count(), 2);
        QCOMPARE(store.byId(QStringLiteral("laptop-home"))->name, QStringLiteral("my home"));
        QCOMPARE(store.byId(QStringLiteral("laptop-home"))->pathMap.size(), 1);
        QVERIFY(store.byId(QStringLiteral("box-id")).has_value());
        // History: the longer one won and opens as a ledger.
        QCOMPARE(outcome->historyRestored, QStringList{QStringLiteral("laptop-home")});
        SeedLedger reopened;
        QVERIFY(reopened.open(m_sources.ledgerPath(QStringLiteral("laptop-home"))));
        QCOMPARE(reopened.start(), kNow - 200 * kDay);
    }

    void longerHistoryHereStays()
    {
        freshHome(QStringLiteral("short-backup"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 5 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("long-here"));
        ServerStore store;
        store.add(server(QStringLiteral("home-id"),
                         QStringLiteral("home"),
                         QStringLiteral("http://192.168.1.10:8080")));
        makeLedger(m_sources.ledgerPath(QStringLiteral("home-id")), kNow - 300 * kDay);
        const auto matches = OmaseedBackup::match(*contents, store.servers(), m_sources);
        QVERIFY(!matches.at(0).backupLonger);

        OmaseedBackup::Plan plan;
        plan.history = {QStringLiteral("home-id")};
        const auto outcome = OmaseedBackup::restore(*contents, plan, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QCOMPARE(outcome->historyKept, QStringList{QStringLiteral("home-id")});
        QCOMPARE(OmaseedBackup::historyOf(m_sources.ledgerPath(QStringLiteral("home-id"))).start,
                 kNow - 300 * kDay);
    }

    void onlyTheTickedParts()
    {
        freshHome(QStringLiteral("parts-from"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("parts-to"));
        StateFile::writeSection(
            QStringLiteral("appearance"),
            QJsonObject{{QStringLiteral("speedsAlignment"), QStringLiteral("left")}});
        ServerStore store;
        OmaseedBackup::Plan plan;
        plan.settings = false;
        plan.servers = false;
        plan.history = {QStringLiteral("home-id")}; // its server is neither here nor restored
        const auto outcome = OmaseedBackup::restore(*contents, plan, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QCOMPARE(store.count(), 0);
        QVERIFY(outcome->historyRestored.isEmpty());
        QCOMPARE(StateFile::readSection(QStringLiteral("appearance"))
                     .value(QStringLiteral("speedsAlignment"))
                     .toString(),
                 QStringLiteral("left"));
        QVERIFY(!QFileInfo::exists(m_sources.ledgerPath(QStringLiteral("home-id"))));
    }

    void anIdTakenHereGetsANewOne()
    {
        freshHome(QStringLiteral("ids-from"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("ids-to"));
        ServerStore store;
        store.add(server(QStringLiteral("home-id"),
                         QStringLiteral("other"),
                         QStringLiteral("http://elsewhere:9090")));
        OmaseedBackup::Plan plan;
        plan.history = {QStringLiteral("home-id")};
        const auto outcome = OmaseedBackup::restore(*contents, plan, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QCOMPARE(store.count(), 3);
        QCOMPARE(store.byId(QStringLiteral("home-id"))->name, QStringLiteral("other"));
        QCOMPARE(outcome->addedServers.size(), 2);
        const QString newHome = outcome->addedServers.constFirst();
        QVERIFY(newHome != QStringLiteral("home-id"));
        QCOMPARE(outcome->historyRestored, QStringList{newHome});
        // The existing server's own history file was left alone.
        QVERIFY(!QFileInfo::exists(m_sources.ledgerPath(QStringLiteral("home-id"))));
    }

    void tableLayoutsFollowTheirServers_data()
    {
        QTest::addColumn<bool>("servers");
        QTest::newRow("servers restored") << true;
        QTest::newRow("settings only") << false;
    }

    void tableLayoutsFollowTheirServers()
    {
        // #34: state.json's `tables` is keyed by server id, and ids differ between machines.
        // Each layout goes to its server here; a server here the backup has none for keeps its.
        QFETCH(bool, servers);
        const auto layout = [](const QString &sortRole) {
            return QJsonObject{{QStringLiteral("sortRole"), sortRole}};
        };
        const auto sortOf = [](const QJsonObject &tables, const QString &id) {
            return tables.value(id).toObject().value(QStringLiteral("sortRole")).toString();
        };
        freshHome(QStringLiteral("tables-from-") + QString::number(servers));
        StateFile::writeSection(QStringLiteral("tables"),
                                QJsonObject{{QStringLiteral("home-id"), layout("size")},
                                            {QStringLiteral("box-id"), layout("ratio")},
                                            {QStringLiteral("gone-id"), layout("eta")}});
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("tables-to-") + QString::number(servers));
        ServerStore store;
        // home under another id; another server under the id seedbox had; one of its own.
        store.add(server(QStringLiteral("laptop-home"),
                         QStringLiteral("home"),
                         QStringLiteral("http://192.168.1.10:8080")));
        store.add(server(QStringLiteral("box-id"),
                         QStringLiteral("other"),
                         QStringLiteral("http://elsewhere:9090")));
        store.add(server(
            QStringLiteral("keep-id"), QStringLiteral("kept"), QStringLiteral("http://kept:1")));
        StateFile::writeSection(QStringLiteral("tables"),
                                QJsonObject{{QStringLiteral("laptop-home"), layout("name")},
                                            {QStringLiteral("box-id"), layout("hash")},
                                            {QStringLiteral("keep-id"), layout("tracker")}});

        OmaseedBackup::Plan plan;
        plan.servers = servers;
        const auto outcome = OmaseedBackup::restore(*contents, plan, store, m_sources, kNow);
        QVERIFY(outcome.has_value());

        const QJsonObject tables = StateFile::readSection(QStringLiteral("tables"));
        QCOMPARE(sortOf(tables, QStringLiteral("laptop-home")), QStringLiteral("size"));
        QCOMPARE(sortOf(tables, QStringLiteral("box-id")), QStringLiteral("hash"));
        QCOMPARE(sortOf(tables, QStringLiteral("keep-id")), QStringLiteral("tracker"));
        QVERIFY(!tables.contains(QStringLiteral("gone-id")));
        if (servers) {
            QCOMPARE(outcome->addedServers.size(), 1);
            const QString newBox = outcome->addedServers.constFirst();
            QVERIFY(newBox != QStringLiteral("box-id"));
            QCOMPARE(store.byId(newBox)->name, QStringLiteral("seedbox"));
            QCOMPARE(sortOf(tables, newBox), QStringLiteral("ratio"));
            QCOMPARE(tables.size(), 4);
        } else {
            QVERIFY(outcome->addedServers.isEmpty());
            QCOMPARE(tables.size(), 3);
        }
        // The rest of the settings came whole.
        QCOMPARE(StateFile::readSection(QStringLiteral("appearance"))
                     .value(QStringLiteral("speedsAlignment"))
                     .toString(),
                 QStringLiteral("right"));
    }

    // #362: the person's skins and layouts ride along, and come back with the settings.
    void whatBelongsToThisMachineStays()
    {
        // #394: a restore of the settings brought the backup's agents' gate, its paused list and
        // its running burst, and took this machine's newer moves and stories away.
        const auto fixes = [](const QString &level) {
            return QJsonObject{{QStringLiteral("fixes"), level}};
        };
        const auto of = [](const QString &id, const QJsonObject &entry) {
            return QJsonObject{{id, entry}};
        };
        const QString home = QStringLiteral("home-id");
        const QString laptop = QStringLiteral("laptop-home");
        const QString burst = QStringLiteral("burstDl");
        const QString running = QStringLiteral("running");
        freshHome(QStringLiteral("mine-from"));
        StateFile::writeSection(QStringLiteral("agents"), fixes(QStringLiteral("allow")));
        StateFile::writeSection(
            QStringLiteral("pauseHold"),
            of(home, QJsonObject{{QStringLiteral("hashes"), QJsonArray{QStringLiteral("aa")}}}));
        StateFile::writeSection(
            QStringLiteral("altPresets"),
            of(home,
               QJsonObject{{burst, 7000}, {running, QJsonObject{{QStringLiteral("dl"), 1}}}}));
        StateFile::writeSection(
            QStringLiteral("moves"),
            of(home, QJsonObject{{QStringLiteral("recent"), QJsonArray{QStringLiteral("/old")}}}));
        const QByteArray archive = backupOfALibrary(kNow - 50 * kDay);
        const auto contents = OmaseedBackup::parse(archive);
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("mine-to"));
        ServerStore store;
        store.add(
            server(laptop, QStringLiteral("home"), QStringLiteral("http://192.168.1.10:8080")));
        StateFile::writeSection(QStringLiteral("agents"), fixes(QStringLiteral("off")));
        StateFile::writeSection(
            QStringLiteral("altPresets"),
            of(laptop, QJsonObject{{burst, 1}, {running, QJsonObject{{QStringLiteral("dl"), 2}}}}));
        StateFile::writeSection(
            QStringLiteral("moves"),
            of(laptop,
               QJsonObject{{QStringLiteral("recent"), QJsonArray{QStringLiteral("/new")}}}));
        const auto outcome =
            OmaseedBackup::restore(*contents, OmaseedBackup::Plan{}, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QCOMPARE(StateFile::readSection(QStringLiteral("agents")), fixes(QStringLiteral("off")));
        QVERIFY(outcome->agentsKept);
        QVERIFY(StateFile::readSection(QStringLiteral("pauseHold")).isEmpty());
        QCOMPARE(StateFile::readSection(QStringLiteral("altPresets")),
                 of(laptop,
                    QJsonObject{{burst, 7000}, {running, QJsonObject{{QStringLiteral("dl"), 2}}}}));
        QCOMPARE(StateFile::readSection(QStringLiteral("moves")),
                 of(laptop,
                    QJsonObject{{QStringLiteral("recent"), QJsonArray{QStringLiteral("/new")}}}));

        // A machine with nothing of its own yet: the moves come, the gate stays at its defaults.
        freshHome(QStringLiteral("mine-empty"));
        ServerStore empty;
        const auto fresh =
            OmaseedBackup::restore(*contents, OmaseedBackup::Plan{}, empty, m_sources, kNow);
        QVERIFY(fresh.has_value());
        QVERIFY(StateFile::readSection(QStringLiteral("agents")).isEmpty());
        QVERIFY(fresh->agentsKept);
        QCOMPARE(StateFile::readSection(QStringLiteral("altPresets")),
                 of(home, QJsonObject{{burst, 7000}}));
        QCOMPARE(
            StateFile::readSection(QStringLiteral("moves")),
            of(home, QJsonObject{{QStringLiteral("recent"), QJsonArray{QStringLiteral("/old")}}}));
    }

    void skinsAndLayoutsRoundTrip()
    {
        freshHome(QStringLiteral("looks-from"));
        writeFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json"), R"({"skin":"warm"})");
        writeFile(m_sources.skinsDir + QStringLiteral("/warm/faces/a.ttf"), "font");
        writeFile(m_sources.skinsDir + QStringLiteral("/cool.v2/skin.json"), R"({"skin":"c"})");
        writeFile(m_sources.skinsDir + QStringLiteral("/.hidden/skin.json"), "{}");
        writeFile(m_sources.skinsDir + QStringLiteral("/empty/notes.txt"), "x");
        writeFile(m_sources.layoutsDir + QStringLiteral("/mine/layout.json"), R"({"version":1})");
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());
        QStringList names;
        for (const TarArchive::Entry &entry : contents->skinsAndLayouts)
            names << entry.name;
        names.sort();
        QCOMPARE(names,
                 (QStringList{QStringLiteral("layouts/mine/layout.json"),
                              QStringLiteral("skins/cool.v2/skin.json"),
                              QStringLiteral("skins/warm/skin.json")}));
        QVERIFY(contents->extras.isEmpty());

        freshHome(QStringLiteral("looks-to"));
        ServerStore store;
        QString error;
        const auto outcome = OmaseedBackup::restore(
            *contents, OmaseedBackup::Plan{}, store, m_sources, kNow, &error);
        QVERIFY2(outcome.has_value(), qPrintable(error));
        QCOMPARE(outcome->skinsRestored,
                 (QStringList{QStringLiteral("cool.v2"), QStringLiteral("warm")}));
        QCOMPARE(outcome->layoutsRestored, QStringList{QStringLiteral("mine")});
        QVERIFY(outcome->skinsKept.isEmpty());
        QVERIFY(outcome->layoutsKept.isEmpty());
        QCOMPARE(readFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json")),
                 QByteArray(R"({"skin":"warm"})"));
        QCOMPARE(readFile(m_sources.layoutsDir + QStringLiteral("/mine/layout.json")),
                 QByteArray(R"({"version":1})"));
        QVERIFY(!QFileInfo::exists(m_sources.skinsDir + QStringLiteral("/warm/faces")));
        QVERIFY(!QFileInfo::exists(m_sources.skinsDir + QStringLiteral("/.hidden")));

        // The safety copy of a machine with skins holds them too (it reuses the writer).
        freshHome(QStringLiteral("looks-again"));
        writeFile(m_sources.skinsDir + QStringLiteral("/own/skin.json"), "{}");
        ServerStore again;
        const auto second = OmaseedBackup::restore(
            *contents, OmaseedBackup::Plan{}, again, m_sources, kNow, &error);
        QVERIFY(second.has_value());
        const auto before = OmaseedBackup::parseFile(second->safetyCopy);
        QVERIFY(before.has_value());
        QCOMPARE(before->skinsAndLayouts.size(), 1);
        QCOMPARE(before->skinsAndLayouts.constFirst().name, QStringLiteral("skins/own/skin.json"));
    }

    void aFileHereIsNeverOverwritten()
    {
        freshHome(QStringLiteral("keep-from"));
        writeFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json"), "backup's");
        writeFile(m_sources.layoutsDir + QStringLiteral("/mine/layout.json"), "backup's");
        writeFile(m_sources.layoutsDir + QStringLiteral("/wide/layout.json"), "backup's");
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("keep-to"));
        writeFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json"), "mine");
        writeFile(m_sources.layoutsDir + QStringLiteral("/mine/layout.json"), "mine too");
        ServerStore store;
        const auto outcome =
            OmaseedBackup::restore(*contents, OmaseedBackup::Plan{}, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QCOMPARE(outcome->skinsKept, QStringList{QStringLiteral("warm")});
        QCOMPARE(outcome->layoutsKept, QStringList{QStringLiteral("mine")});
        QVERIFY(outcome->skinsRestored.isEmpty());
        QCOMPARE(outcome->layoutsRestored, QStringList{QStringLiteral("wide")});
        QCOMPARE(readFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json")),
                 QByteArray("mine"));
        QCOMPARE(readFile(m_sources.layoutsDir + QStringLiteral("/mine/layout.json")),
                 QByteArray("mine too"));
        QCOMPARE(readFile(m_sources.layoutsDir + QStringLiteral("/wide/layout.json")),
                 QByteArray("backup's"));

        // Without the settings ticked, none of them comes back.
        freshHome(QStringLiteral("keep-unticked"));
        ServerStore other;
        OmaseedBackup::Plan plan;
        plan.settings = false;
        const auto none = OmaseedBackup::restore(*contents, plan, other, m_sources, kNow);
        QVERIFY(none.has_value());
        QVERIFY(none->layoutsRestored.isEmpty());
        QVERIFY(!QFileInfo::exists(m_sources.layoutsDir));
    }

    void badSkinAndLayoutNamesAreRefused()
    {
        // The tar reader already refuses `..`, `.` and a backslash in any entry name.
        QVERIFY(!TarArchive::isSafeName(QStringLiteral("skins/../escape/skin.json")));
        QVERIFY(!TarArchive::isSafeName(QStringLiteral("layouts/a\\b/layout.json")));

        // What it lets through, OmaseedBackup refuses: a hidden folder, one level too deep or
        // too shallow, another file than the feature's.
        freshHome(QStringLiteral("crafted"));
        auto entries = *TarArchive::read(backupOfALibrary(kNow - 50 * kDay));
        const QStringList bad{
            QStringLiteral("skins/.hidden/skin.json"),
            QStringLiteral("skins/a/b/skin.json"),
            QStringLiteral("skins/skin.json"),
            QStringLiteral("skins/warm/other.json"),
            QStringLiteral("skins/warm/layout.json"),
            QStringLiteral("layouts/mine/skin.json"),
            QStringLiteral("layouts/.config/layout.json"),
        };
        for (const QString &name : bad)
            entries.append({name, "crafted", kNow});
        entries.append({QStringLiteral("skins/fine/skin.json"), "{}", kNow});
        const QByteArray archive = TarArchive::write(entries);
        QVERIFY(!archive.isEmpty());
        const auto contents = OmaseedBackup::parse(archive);
        QVERIFY(contents.has_value());
        QCOMPARE(contents->skinsAndLayouts.size(), 1);
        QCOMPARE(contents->skinsAndLayouts.constFirst().name,
                 QStringLiteral("skins/fine/skin.json"));
        for (const TarArchive::Entry &extra : contents->extras)
            QVERIFY2(!bad.contains(extra.name), qPrintable(extra.name));

        freshHome(QStringLiteral("crafted-to"));
        ServerStore store;
        const auto outcome =
            OmaseedBackup::restore(*contents, OmaseedBackup::Plan{}, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QCOMPARE(outcome->skinsRestored, QStringList{QStringLiteral("fine")});
        QVERIFY(outcome->layoutsRestored.isEmpty());
        QCOMPARE(QDir(m_sources.skinsDir)
                     .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{QStringLiteral("fine")});
        QVERIFY(!QFileInfo::exists(m_sources.layoutsDir));
    }

    void aBackupWithoutThemRestoresAsBefore()
    {
        freshHome(QStringLiteral("old-from"));
        const QByteArray good = backupOfALibrary(kNow - 50 * kDay);
        const auto entries = *TarArchive::read(good);
        for (const TarArchive::Entry &e : entries)
            QVERIFY(!e.name.startsWith(QStringLiteral("skins/")) &&
                    !e.name.startsWith(QStringLiteral("layouts/")));
        const auto contents = OmaseedBackup::parse(good);
        QVERIFY(contents.has_value());
        QVERIFY(contents->skinsAndLayouts.isEmpty());

        freshHome(QStringLiteral("old-to"));
        writeFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json"), "mine");
        ServerStore store;
        const auto outcome =
            OmaseedBackup::restore(*contents, OmaseedBackup::Plan{}, store, m_sources, kNow);
        QVERIFY(outcome.has_value());
        QVERIFY(outcome->skinsRestored.isEmpty() && outcome->skinsKept.isEmpty());
        QVERIFY(outcome->layoutsRestored.isEmpty() && outcome->layoutsKept.isEmpty());
        QCOMPARE(outcome->addedServers.size(), 2);
        QCOMPARE(readFile(m_sources.skinsDir + QStringLiteral("/warm/skin.json")),
                 QByteArray("mine"));
    }

    void aDamagedStateGoesIntoTheCopyAsItIs()
    {
        // #394: the copy made before a restore left a state.json that doesn't parse out, and
        // the restore then wrote over it.
        freshHome(QStringLiteral("damaged-from"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("damaged-to"));
        const QByteArray damaged = R"({"version": 1, "agents": {"fixes": "ask"},})";
        writeFile(m_sources.statePath, damaged);
        ServerStore store;
        QString error;
        const auto outcome = OmaseedBackup::restore(
            *contents, OmaseedBackup::Plan{}, store, m_sources, kNow, &error);
        QVERIFY2(outcome.has_value(), qPrintable(error));
        const auto copy = OmaseedBackup::parseFile(outcome->safetyCopy, &error);
        QVERIFY2(copy.has_value(), qPrintable(error));
        QVERIFY(!copy->hasSettings);
        QCOMPARE(copy->extras.size(), 1);
        QCOMPARE(copy->extras.constFirst().name, QStringLiteral("state.json.unreadable"));
        QCOMPARE(copy->extras.constFirst().data, damaged);
    }

    void aStateThatCannotBeReadStopsTheRestore()
    {
        if (::geteuid() == 0)
            QSKIP("root reads every file");
        freshHome(QStringLiteral("locked-from"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("locked-to"));
        const QByteArray whole = R"({"version": 1, "agents": {"fixes": "ask"}})";
        writeFile(m_sources.statePath, whole);
        QVERIFY(QFile::setPermissions(m_sources.statePath, {}));
        ServerStore store;
        QString error;
        QVERIFY(!OmaseedBackup::restore(
            *contents, OmaseedBackup::Plan{}, store, m_sources, kNow, &error));
        QVERIFY2(error.contains(QStringLiteral("Nothing was restored")), qPrintable(error));
        QVERIFY(QFile::setPermissions(m_sources.statePath, QFile::ReadOwner | QFile::WriteOwner));
        QFile file(m_sources.statePath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), whole);
    }

    void serversThatCannotBeSavedAreNotCalledRestored()
    {
        if (::geteuid() == 0)
            QSKIP("root writes every file");
        freshHome(QStringLiteral("unsaved-from"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());
        freshHome(QStringLiteral("unsaved-to"));
        ServerStore store;
        store.add(server(
            QStringLiteral("mine"), QStringLiteral("mine"), QStringLiteral("http://mine:1")));
        QVERIFY(QFile::setPermissions(m_sources.serversPath, QFile::ReadOwner));
        QString error;
        QVERIFY(!OmaseedBackup::restore(
            *contents, OmaseedBackup::Plan{}, store, m_sources, kNow, &error));
        QVERIFY2(error.contains(m_sources.serversPath), qPrintable(error));
        QCOMPARE(store.count(), 1);
    }

    void nothingChangesWhenTheSafetyCopyFails()
    {
        freshHome(QStringLiteral("nosafety-from"));
        const auto contents = OmaseedBackup::parse(backupOfALibrary(kNow - 50 * kDay));
        QVERIFY(contents.has_value());

        freshHome(QStringLiteral("nosafety-to"));
        StateFile::writeSection(
            QStringLiteral("appearance"),
            QJsonObject{{QStringLiteral("speedsAlignment"), QStringLiteral("left")}});
        // The backups "folder" is a file: no copy can be written there.
        QDir().mkpath(QFileInfo(m_sources.backupsDir).absolutePath());
        QFile blocker(m_sources.backupsDir);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        ServerStore store;
        QString error;
        QVERIFY(!OmaseedBackup::restore(
            *contents, OmaseedBackup::Plan{}, store, m_sources, kNow, &error));
        QVERIFY(error.contains(QStringLiteral("Nothing was restored")));
        QCOMPARE(store.count(), 0);
        QCOMPARE(StateFile::readSection(QStringLiteral("appearance"))
                     .value(QStringLiteral("speedsAlignment"))
                     .toString(),
                 QStringLiteral("left"));
    }

    void automaticCopiesKeepFour()
    {
        freshHome(QStringLiteral("auto"));
        backupOfALibrary(kNow - 30 * kDay);
        AutoBackup copies;
        copies.setSources(m_sources);
        QCOMPARE(copies.mode(), QStringLiteral("weekly"));
        int flushed = 0;
        copies.setBeforeCopy([&flushed] { ++flushed; });
        QSignalSpy copied(&copies, &AutoBackup::copied);

        // A safety copy is not one of the automatic ones and is never removed.
        QDir().mkpath(m_sources.backupsDir);
        const QString safety =
            OmaseedBackup::datedName(m_sources.backupsDir, QStringLiteral("before-restore"), kNow);
        QFile safetyFile(safety);
        QVERIFY(safetyFile.open(QIODevice::WriteOnly));
        safetyFile.close();

        QVERIFY(copies.runIfDue(kNow));
        QVERIFY(!copies.runIfDue(kNow + kDay)); // weekly: not yet
        qint64 t = kNow;
        for (int i = 0; i < 5; ++i) {
            t += 7 * kDay;
            QVERIFY(copies.runIfDue(t));
        }
        QCOMPARE(copied.count(), 6);
        QCOMPARE(flushed, 6);
        const QStringList kept = copies.copies();
        QCOMPARE(kept.size(), AutoBackup::kKeep);
        QCOMPARE(copies.lastCopyTime().toSecsSinceEpoch(), t);
        QVERIFY(QFileInfo(kept.constFirst()).fileName() > QFileInfo(kept.constLast()).fileName());
        QVERIFY(QFileInfo::exists(safety));
        QVERIFY(OmaseedBackup::parseFile(kept.constFirst()).has_value());

        copies.setMode(QStringLiteral("daily"));
        QVERIFY(copies.runIfDue(t + kDay));
        copies.setMode(QStringLiteral("off"));
        QVERIFY(!copies.runIfDue(t + 30 * kDay));
        copies.setMode(QStringLiteral("hourly")); // unknown: weekly
        QCOMPARE(copies.mode(), QStringLiteral("weekly"));
    }

    // #32, D3 a: each server's qBittorrent settings ride along in the copies, through
    // `extras`; App asks `isDue` before it reads them from the server.
    void copiesCarryEachServersQbittorrentSettings()
    {
        freshHome(QStringLiteral("autoqbt"));
        backupOfALibrary(kNow - 30 * kDay);
        OmaseedBackup::Sources sources = m_sources;
        sources.extras = [] {
            return QList<TarArchive::Entry>{
                {QStringLiteral("qbittorrent/abc.json"), QByteArray(R"({"format":1})"), kNow},
                {QStringLiteral("state.json"), QByteArray("{}"), kNow}}; // never over omaseed's
        };
        AutoBackup copies;
        copies.setSources(sources);
        QVERIFY(copies.isDue(kNow));
        QVERIFY(copies.runIfDue(kNow));
        QVERIFY(!copies.isDue(kNow + kDay));
        QVERIFY(copies.isDue(kNow + 7 * kDay));
        QVERIFY(copies.isDue(kNow - kDay)); // the clock stepped back
        copies.setMode(QStringLiteral("off"));
        QVERIFY(!copies.isDue(kNow + 70 * kDay));

        const std::optional<OmaseedBackup::Contents> contents =
            OmaseedBackup::parseFile(copies.copies().constFirst());
        QVERIFY(contents.has_value());
        QCOMPARE(contents->extras.size(), 1);
        QCOMPARE(contents->extras.constFirst().name, QStringLiteral("qbittorrent/abc.json"));
        QCOMPARE(contents->extras.constFirst().data, QByteArray(R"({"format":1})"));
        QVERIFY(contents->hasSettings);
    }

    void aFailedCopyIsReportedOnceAndCostsNothing()
    {
        freshHome(QStringLiteral("autofail"));
        backupOfALibrary(kNow - 30 * kDay);
        AutoBackup copies;
        copies.setSources(m_sources);
        QVERIFY(copies.runIfDue(kNow));
        const QStringList before = copies.copies();

        // The folder turns read-only (as good as a full disk for QSaveFile).
        QFile::setPermissions(m_sources.backupsDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        QSignalSpy failed(&copies, &AutoBackup::failed);
        QVERIFY(!copies.runIfDue(kNow + 8 * kDay));
        QVERIFY(!copies.runIfDue(kNow + 9 * kDay));
        QCOMPARE(failed.count(), 1);
        QFile::setPermissions(m_sources.backupsDir,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                  QFileDevice::ExeOwner);
        QCOMPARE(copies.copies(), before);

        // A copy that works clears the report, so the next failure is told again.
        QVERIFY(copies.runIfDue(kNow + 10 * kDay));
        QFile::setPermissions(m_sources.backupsDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        QVERIFY(!copies.runIfDue(kNow + 18 * kDay));
        QCOMPARE(failed.count(), 2);
        QFile::setPermissions(m_sources.backupsDir,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                  QFileDevice::ExeOwner);
    }
};

QTEST_GUILESS_MAIN(TstOmaseedBackup)
#include "tst_omaseedbackup.moc"
