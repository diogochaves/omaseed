// Settings › Transmission › Backup's export, in the app (#88; docs/57 §3, §4; docs/DECISIONS.md
// C40 X1, X3): App on a fake Transmission (FakeTransmission) whose torrents are real .torrent
// fixtures kept in a folder of the test's, as the daemon's `torrents` folder would be. The
// export picks Transmission's exporter; whether the .torrent files are read from here is asked
// and said; a folder given for them is checked, remembered with the server and gone with it;
// and the result says which links are links because a file couldn't be read.

#include "FakeTransmission.hpp"

#include "core/GlobalState.hpp"
#include "core/RemovedKeep.hpp"
#include "core/ServerStore.hpp"
#include "core/SyncEngine.hpp"
#include "core/TorrentFile.hpp"
#include "core/TorrentModel.hpp"
#include "core/TorrentsBackup.hpp"
#include "core/engines/qbt/TorrentsImport.hpp"
#include "ui/app/App.hpp"
#include "ui/i18n/Translations.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using omaseed::app::App;
using namespace fakehttp;
using namespace faketransmission;
using namespace omaseed::core;

namespace {

const QString kRecordedPack = QStringLiteral("69d539c673763be3e41ba688df820be7657f1c91");
const QString kRecordedSingle = QStringLiteral("2b86112ae20c6ca831cbfb3e4333c8acc6d21088");
const QString kRecordedMagnet = QStringLiteral("a4f76fd25afb6b9952fa7709154af943f91a793f");
/// Where a daemon on another machine keeps its .torrent files.
const QString kFar = QStringLiteral("/srv/transmission/torrents");

QByteArray torrentBytes(const char *name)
{
    QFile file(QStringLiteral(OMASEED_FIXTURES_DIR "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

} // namespace

class TestAppTransmissionBackup : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();
    void cleanup();

    void theExportIsTransmissionsOwn();
    void filesOutOfSightAreSaidAndGoInAsLinks();
    void aDamagedTorrentFileIsNamed();
    void aFolderGivenIsCheckedAndRemembered();
    void aRememberedFolderThatWentFallsBack();
    void aQbittorrentAsksNothing();
    void oneTorrentIsKeptForAnAgentsRemove();
    void shortTorrentsAreCountedForThePane();
    void theCountIsAskedAgainOnceTheDisksAreSeen();
    void namesBackWithTheSettingHeldOff();
    void namesBackWithTheSettingAlreadyOff();
    void theSwitchOffTouchesNothing();
    void aServerSwitchEndsTheExport();

private:
    /// A recorded row as the torrent of `fixtureName`, its .torrent in `m_folder`, the daemon
    /// saying it is under `daemonFolder`.
    void put(const QString &recorded, const char *fixtureName, const QString &daemonFolder);
    /// Three torrents: a pack and a single file with their .torrent files in `m_folder`, and
    /// the recorded magnet without metadata.
    void fill(const QString &daemonFolder);
    /// Saves the daemon as "seedbox", starts `app` on it and waits for its torrents.
    QString startOn(App &app);
    bool settled(App &app, const QString &reach);
    QString exportTo(App &app, const QString &path, bool nameBack = false);
    /// fill(m_folder) with the single file at 50 %, then `app` on it with the count asked.
    QString startShort(App &app);

    std::unique_ptr<QTemporaryDir> m_home;
    std::unique_ptr<FakeServer> m_server;
    std::unique_ptr<FakeTransmission> m_wire;
    PollAnswers m_library;
    QString m_folder;
    QStringList m_verified;   ///< torrent_verify's ids, in order
    QList<bool> m_settingSet; ///< each rename_partial_files session_set sent
    int m_checkingGets = 0;   ///< torrent_gets until the checks asked end
    QString m_freeLocal;      ///< free_space answered from this folder's drive; "" the fixture's
};

void TestAppTransmissionBackup::initTestCase()
{
    // The `%n` lines read as people read them (DECISIONS C41).
    QVERIFY(omaseed::i18n::installTranslations(QCoreApplication::instance()));
}

void TestAppTransmissionBackup::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    qputenv("XDG_CONFIG_HOME", m_home->path().toUtf8());
    qputenv("XDG_DATA_HOME", m_home->filePath(QStringLiteral("data")).toUtf8());
    m_folder = m_home->filePath(QStringLiteral("daemon/torrents"));
    QVERIFY(QDir().mkpath(m_folder));
    QVERIFY(QDir().mkpath(m_home->filePath(QStringLiteral("empty"))));
    m_library = PollAnswers();
    m_library.sessionGet.insert(QStringLiteral("config_dir"),
                                m_home->filePath(QStringLiteral("daemon")));
    m_server = std::make_unique<FakeServer>();
    m_wire = std::make_unique<FakeTransmission>();
    m_server->setHandler(m_wire->handler());
    m_verified.clear();
    m_settingSet.clear();
    m_checkingGets = 0;
    m_freeLocal.clear();
    m_wire->answer = [this](const QString &method, const QJsonObject &params) {
        const QJsonArray ids = params.value(QStringLiteral("ids")).toArray();
        // The daemon's folder is this machine's, so omaseed sees its disks (C14 E11).
        if (method == QLatin1String("free_space") && !m_freeLocal.isEmpty())
            return QJsonObject{
                {QStringLiteral("path"), params.value(QStringLiteral("path"))},
                {QStringLiteral("size_bytes"), QStorageInfo(m_freeLocal).bytesAvailable()},
                {QStringLiteral("total_size"), QStorageInfo(m_freeLocal).bytesTotal()}};
        // C66 PB2: the setting, and checks that last two torrent_gets.
        if (method == QLatin1String("session_set")) {
            for (auto it = params.begin(); it != params.end(); ++it)
                m_library.sessionGet.insert(it.key(), it.value());
            if (params.contains(QStringLiteral("rename_partial_files")))
                m_settingSet.append(params.value(QStringLiteral("rename_partial_files")).toBool());
            return QJsonObject();
        }
        if (method == QLatin1String("torrent_verify")) {
            for (const QJsonValue &id : ids) {
                m_verified.append(id.toString());
                m_library.byHash(id.toString()).insert(QStringLiteral("status"), 2);
            }
            m_checkingGets = 2;
            return QJsonObject();
        }
        if (method == QLatin1String("torrent_get") && m_checkingGets > 0 && --m_checkingGets == 0) {
            for (const QString &hash : std::as_const(m_verified))
                m_library.byHash(hash).insert(QStringLiteral("status"), 0);
        }
        if (method != QLatin1String("torrent_get") || ids.isEmpty())
            return m_library.answer(method, params);
        // Only those asked for, as Transmission does with hashes for ids.
        PollAnswers some = m_library;
        some.torrents.removeIf([&ids](const QJsonObject &t) {
            return !ids.contains(t.value(QStringLiteral("hash_string")));
        });
        return some.answer(method, params);
    };
}

void TestAppTransmissionBackup::cleanup()
{
    m_wire.reset();
    m_server.reset();
    m_home.reset();
}

void TestAppTransmissionBackup::put(const QString &recorded,
                                    const char *fixtureName,
                                    const QString &daemonFolder)
{
    QJsonObject &json = m_library.byHash(recorded);
    const QByteArray bytes = torrentBytes(fixtureName);
    const TorrentFile parsed = TorrentFile::parse(bytes);
    QVERIFY(parsed.isValid());
    const QString hash = parsed.infoHashV1;
    json.insert(QStringLiteral("hash_string"), hash);
    json.insert(QStringLiteral("name"), parsed.name);
    QJsonArray files;
    QJsonArray stats;
    for (const QString &name : TorrentsBackup::namesUnder(parsed, QStringLiteral("Original"))) {
        files.append(QJsonObject{{QStringLiteral("name"), name}});
        stats.append(
            QJsonObject{{QStringLiteral("wanted"), true}, {QStringLiteral("priority"), 0}});
    }
    json.insert(QStringLiteral("files"), files);
    json.insert(QStringLiteral("file_stats"), stats);
    json.insert(QStringLiteral("magnet_link"),
                QStringLiteral("magnet:?xt=urn:btih:%1&dn=x").arg(hash));
    json.insert(QStringLiteral("torrent_file"),
                daemonFolder + QLatin1Char('/') + hash + QStringLiteral(".torrent"));
    QFile file(QDir(m_folder).filePath(hash + QStringLiteral(".torrent")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

void TestAppTransmissionBackup::fill(const QString &daemonFolder)
{
    m_library.torrents.removeIf([](const QJsonObject &t) {
        const QString hash = t.value(QStringLiteral("hash_string")).toString();
        return hash != kRecordedPack && hash != kRecordedSingle && hash != kRecordedMagnet;
    });
    put(kRecordedPack, "multi_file_v1_unicode.torrent", daemonFolder);
    put(kRecordedSingle, "single_file_v1.torrent", daemonFolder);
    QJsonObject &magnet = m_library.byHash(kRecordedMagnet);
    magnet.insert(QStringLiteral("metadata_percent_complete"), 0);
    magnet.insert(QStringLiteral("magnet_link"),
                  QStringLiteral("magnet:?xt=urn:btih:%1&dn=x").arg(kRecordedMagnet));
}

QString TestAppTransmissionBackup::startOn(App &app)
{
    QUrl url = m_server->url();
    url.setPath(QStringLiteral("/transmission/web/"));
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    const QString id = app.addServer(QVariantMap{
        {QStringLiteral("name"), QStringLiteral("seedbox")},
        {QStringLiteral("url"), url.toString()},
        {QStringLiteral("authMode"), QStringLiteral("none")},
        {QStringLiteral("engine"), QStringLiteral("transmission")},
    });
    if (id.isEmpty() || !QTest::qWaitFor([&app]() { return app.torrents()->count() == 3; }, 5000))
        return {};
    return id;
}

bool TestAppTransmissionBackup::settled(App &app, const QString &reach)
{
    return QTest::qWaitFor([&app, &reach]() { return app.torrentFilesReach() == reach; }, 5000);
}

QString TestAppTransmissionBackup::startShort(App &app)
{
    fill(m_folder);
    for (QJsonObject &t : m_library.torrents)
        t.insert(QStringLiteral("percent_done"), 1.0);
    const QString single = TorrentFile::parse(torrentBytes("single_file_v1.torrent")).infoHashV1;
    m_library.byHash(single).insert(QStringLiteral("percent_done"), 0.5);
    const QString id = startOn(app);
    if (id.isEmpty())
        return {};
    app.setExportPollMs(20);
    app.refreshTorrentFilesReach();
    if (!settled(app, QStringLiteral("readable")) ||
        !QTest::qWaitFor([&app] { return app.torrentsPartialCount() == 1; }, 5000))
        return {};
    return single;
}

QString TestAppTransmissionBackup::exportTo(App &app, const QString &path, bool nameBack)
{
    QSignalSpy finished(&app, &App::torrentsExportFinished);
    app.exportTorrents(path, nameBack);
    if (app.torrentsBackupRunning() != QLatin1String("export"))
        return QStringLiteral("not running: ") + finished.value(0).value(0).toString();
    if (!finished.wait(5000))
        return QStringLiteral("never finished");
    return (finished.at(0).at(1).toBool() ? QStringLiteral("ok: ") : QStringLiteral("failed: ")) +
           finished.at(0).at(0).toString();
}

// C40 X1: the same call, the engine's exporter. A daemon on this machine is the easy case:
// its files are read where it says they are, and the row can say from where.
void TestAppTransmissionBackup::theExportIsTransmissionsOwn()
{
    fill(m_folder);
    App app;
    QVERIFY(!startOn(app).isEmpty());
    QCOMPARE(app.qbtEngine(), nullptr);
    QVERIFY(app.transmissionEngine() != nullptr);
    QCOMPARE(app.torrentFilesReach(), QString());
    QCOMPARE(app.torrentsExportSummary(),
             QStringLiteral("3 torrents with their folders, labels, limits and renames, in one "
                            "private file."));

    app.refreshTorrentFilesReach();
    QCOMPARE(app.torrentFilesReach(), QStringLiteral("asking"));
    QVERIFY(settled(app, QStringLiteral("readable")));
    QCOMPARE(app.torrentFilesDaemonFolder(), m_folder);
    QCOMPARE(app.torrentFilesFolder(), m_folder);
    QCOMPARE(app.torrentFilesRemembered(), QString());
    QCOMPARE(app.torrentFilesNote(), QString());

    const QString path = m_home->filePath(QStringLiteral("out.omaseed-torrents"));
    // The one without metadata is a link on any engine: the words every export has.
    QCOMPARE(exportTo(app, path),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 1 magnet went in as a link."
                            " 1 may have unfinished files named .part: qBittorrent or Deluge "
                            "would not find them.")
                 .arg(path));
    QVERIFY(app.torrentsBackupRunning().isEmpty());
    QString error;
    const std::optional<TorrentsBackup::Contents> contents = TorrentsBackup::read(path, &error);
    QVERIFY2(contents.has_value(), qPrintable(error));
    QCOMPARE(contents->manifest.engine, EngineKind::Transmission);
    QCOMPARE(contents->manifest.serverName, QStringLiteral("seedbox"));
    QCOMPARE(contents->manifest.count, 3);
    QCOMPARE(contents->manifest.magnets, 1);

    // The file read back for an import (tst_app_transmissionimport has the rest): all three
    // are here already, so there is nothing to send.
    QSignalSpy read(&app, &App::torrentsImportRead);
    QCOMPARE(app.readTorrentsImport(path), QString());
    QVERIFY(read.wait(5000));
    const QVariantMap info = read.at(0).at(0).toMap();
    QVERIFY(info.value(QStringLiteral("ok")).toBool());
    QCOMPARE(info.value(QStringLiteral("crossing")).toBool(), false);
    QCOMPARE(info.value(QStringLiteral("importCount")).toInt(), 0);
    app.engine()->stop();
}

// C40 X3: a daemon whose disk this machine doesn't see. The row is told, and an export all the
// same writes each torrent as its link, saying why.
void TestAppTransmissionBackup::filesOutOfSightAreSaidAndGoInAsLinks()
{
    fill(kFar);
    App app;
    QVERIFY(!startOn(app).isEmpty());
    app.refreshTorrentFilesReach();
    QVERIFY(settled(app, QStringLiteral("unreadable")));
    QCOMPARE(app.torrentFilesDaemonFolder(), kFar);
    QCOMPARE(app.torrentFilesFolder(), kFar);

    const QString path = m_home->filePath(QStringLiteral("links.omaseed-torrents"));
    QCOMPARE(exportTo(app, path),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 3 went in as links: omaseed "
                            "couldn't read their .torrent files."
                            " 1 may have unfinished files named .part: qBittorrent or Deluge "
                            "would not find them.")
                 .arg(path));
    const std::optional<TorrentsBackup::Contents> contents = TorrentsBackup::read(path);
    QVERIFY(contents.has_value());
    QCOMPARE(contents->manifest.count, 3);
    QCOMPARE(contents->manifest.magnets, 3);
    app.engine()->stop();
}

// C85 RC6: a .torrent there and damaged is named; its link goes in, as for one out of sight.
void TestAppTransmissionBackup::aDamagedTorrentFileIsNamed()
{
    fill(m_folder);
    const TorrentFile single = TorrentFile::parse(torrentBytes("single_file_v1.torrent"));
    QFile file(QDir(m_folder).filePath(single.infoHashV1 + QStringLiteral(".torrent")));
    QVERIFY(file.resize(file.size() - 20));
    App app;
    QVERIFY(!startOn(app).isEmpty());
    const QString path = m_home->filePath(QStringLiteral("out.omaseed-torrents"));
    QCOMPARE(exportTo(app, path),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 1 magnet went in as a link."
                            " %2 went in as a link: its .torrent is damaged.")
                 .arg(path, single.name));
    QCOMPARE(TorrentsBackup::read(path)->manifest.magnets, 2);
    app.engine()->stop();
}

// C40 X3: "their folder…". A folder that isn't theirs is said and not kept; one that is, is
// remembered in the server's own entry, read by the export, and gone with the server.
void TestAppTransmissionBackup::aFolderGivenIsCheckedAndRemembered()
{
    fill(kFar);
    App app;
    const QString id = startOn(app);
    QVERIFY(!id.isEmpty());
    app.refreshTorrentFilesReach();
    QVERIFY(settled(app, QStringLiteral("unreadable")));

    app.useTorrentFilesFolder(m_home->filePath(QStringLiteral("empty")));
    QCOMPARE(app.torrentFilesReach(), QStringLiteral("asking"));
    QVERIFY(settled(app, QStringLiteral("unreadable")));
    QCOMPARE(app.torrentFilesNote(),
             QStringLiteral("That folder doesn't hold seedbox's .torrent files."));
    QCOMPARE(app.torrentFilesRemembered(), QString());
    QCOMPARE(app.servers()->byId(id)->torrentsFolder, QString());

    app.useTorrentFilesFolder(m_folder);
    QVERIFY(settled(app, QStringLiteral("readable")));
    QCOMPARE(app.torrentFilesNote(), QString());
    QCOMPARE(app.torrentFilesRemembered(), m_folder);
    QCOMPARE(app.torrentFilesFolder(), m_folder);
    QCOMPARE(app.torrentFilesDaemonFolder(), kFar);
    QCOMPARE(app.servers()->byId(id)->torrentsFolder, m_folder);
    // On disk, in servers.json: what another run reads.
    {
        ServerStore again;
        QVERIFY(again.load());
        QCOMPARE(again.byId(id)->torrentsFolder, m_folder);
    }
    // Asked again (the pane shows again), it is still read from there.
    app.refreshTorrentFilesReach();
    QVERIFY(settled(app, QStringLiteral("readable")));
    QCOMPARE(app.torrentFilesFolder(), m_folder);

    const QString path = m_home->filePath(QStringLiteral("seen.omaseed-torrents"));
    QCOMPARE(exportTo(app, path),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 1 magnet went in as a link."
                            " 1 may have unfinished files named .part: qBittorrent or Deluge "
                            "would not find them.")
                 .arg(path));
    QCOMPARE(TorrentsBackup::read(path)->manifest.magnets, 1);

    // Editing the server in its sheet keeps the folder; removing the server takes it along.
    QVERIFY(app.serverList()->update(QVariantMap{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), QStringLiteral("renamed")},
        {QStringLiteral("url"), app.servers()->byId(id)->url.toString()},
        {QStringLiteral("authMode"), QStringLiteral("none")},
    }));
    QCOMPARE(app.servers()->byId(id)->torrentsFolder, m_folder);
    app.engine()->stop();
    QVERIFY(app.servers()->remove(id));
    QFile saved(m_home->filePath(QStringLiteral("omaseed/servers.json")));
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QVERIFY(!saved.readAll().contains("torrentsFolder"));
}

// C40 X3: a remembered folder that no longer holds them is the not-seen state again.
void TestAppTransmissionBackup::aRememberedFolderThatWentFallsBack()
{
    fill(kFar);
    App app;
    const QString id = startOn(app);
    QVERIFY(!id.isEmpty());
    app.useTorrentFilesFolder(m_folder);
    QVERIFY(settled(app, QStringLiteral("readable")));

    QVERIFY(QDir(m_folder).removeRecursively());
    app.refreshTorrentFilesReach();
    QVERIFY(settled(app, QStringLiteral("unreadable")));
    QCOMPARE(app.torrentFilesFolder(), kFar);
    app.engine()->stop();
}

// A qBittorrent sends its .torrent files itself: nothing to ask, nothing to say.
void TestAppTransmissionBackup::aQbittorrentAsksNothing()
{
    App app;
    app.loadDemo(4);
    app.refreshTorrentFilesReach();
    QCOMPARE(app.torrentFilesReach(), QString());
    QCOMPARE(app.transmissionEngine(), nullptr);
    QVERIFY(app.featuresMap().value(QStringLiteral("torrentsExport")).toBool());
    QVERIFY(app.featuresMap().value(QStringLiteral("torrentsImport")).toBool());
}

// DECISIONS C50 GT6 (#295): before an agent's remove, the torrent is kept by this engine's own
// exporter, alone, in the removed folder; one whose .torrent can't be read is not kept (Q11);
// adding back refuses one still here and one from another server (Q12). The add back itself
// runs on the playgrounds (tst_removedkeep_live).
void TestAppTransmissionBackup::oneTorrentIsKeptForAnAgentsRemove()
{
    fill(m_folder);
    App app;
    QVERIFY(!startOn(app).isEmpty());
    const QString single = TorrentFile::parse(torrentBytes("single_file_v1.torrent")).infoHashV1;
    QVERIFY(app.torrents()->indexOfHash(single) >= 0);
    const auto keep = [&app](const QString &hash) {
        QPair<QString, QString> got;
        bool called = false;
        app.keepRemoved(hash, [&](const QString &kept, const QString &why) {
            got = {kept, why};
            called = true;
        });
        if (!QTest::qWaitFor([&called] { return called; }, 5000))
            return QPair<QString, QString>{QStringLiteral("never"), QStringLiteral("no answer")};
        return got;
    };

    // One torrent alone, in the removed folder, the server named.
    const auto [id, error] = keep(single.toUpper());
    QVERIFY2(!id.isEmpty(), qPrintable(error));
    QVERIFY(app.torrentsBackupRunning().isEmpty()); // Backup's row shows nothing for it
    const std::optional<RemovedKeep::Entry> kept = RemovedKeep::entry(id);
    QVERIFY(kept.has_value());
    QCOMPARE(kept->hash, single);
    QCOMPARE(kept->serverName, app.serverName());
    QCOMPARE(kept->engine, EngineKind::Transmission);
    QVERIFY(!kept->link);
    const std::optional<TorrentsBackup::Contents> contents = TorrentsBackup::read(kept->path);
    QVERIFY(contents.has_value());
    QCOMPARE(contents->records.size(), 1);
    QVERIFY(contents->torrents.contains(single));

    // A hash the server lacks: nothing kept.
    const auto missing = keep(QString(40, QLatin1Char('0')));
    QVERIFY(missing.first.isEmpty());
    QVERIFY2(missing.second.contains(QStringLiteral("has no torrent")), qPrintable(missing.second));

    // Adding back what is still on the server: said, and still kept.
    QString back = QStringLiteral("never");
    app.addBackRemoved(id, [&back](const QString &why) { back = why; });
    QVERIFY(QTest::qWaitFor([&back] { return back != QLatin1String("never"); }, 5000));
    QVERIFY2(back.endsWith(QStringLiteral(" already.")), qPrintable(back));
    QVERIFY(app.torrentsBackupRunning().isEmpty());
    QVERIFY(RemovedKeep::entry(id).has_value());

    // Q12: one kept from another server is never added back here.
    TorrentsManifest other = contents->manifest;
    other.serverName = QStringLiteral("attic");
    other.serverUrl = QStringLiteral("http://attic:1/");
    const auto foreign =
        RemovedKeep::keep(other, contents->records.at(0), torrentBytes("single_file_v1.torrent"));
    QVERIFY(foreign.has_value());
    back = QStringLiteral("never");
    app.addBackRemoved(foreign->id, [&back](const QString &why) { back = why; });
    QCOMPARE(back, QStringLiteral("On attic: switch to it first."));

    // Q11: its .torrent out of reach would make it a link: no way back, nothing kept.
    QVERIFY(QFile::remove(QDir(m_folder).filePath(single + QStringLiteral(".torrent"))));
    const auto unreachable = keep(single);
    QVERIFY(unreachable.first.isEmpty());
    QVERIFY2(unreachable.second.startsWith(QStringLiteral("omaseed can't keep a way back for ")),
             qPrintable(unreachable.second));
    QCOMPARE(RemovedKeep::list().size(), 2);
    app.engine()->stop();
}

// DECISIONS C66 PB1: the pane's N, asked with the reach. The fixtures' folders aren't on this
// machine, so it is the short torrents, not counted from the disks; 0 on another engine.
void TestAppTransmissionBackup::shortTorrentsAreCountedForThePane()
{
    App app;
    QSignalSpy changed(&app, &App::torrentsPartialChanged);
    QVERIFY(!startShort(app).isEmpty());
    QCOMPARE(app.torrentsPartialCount(), 1);
    QVERIFY(!app.torrentsPartialDisksSeen());
    QVERIFY(app.torrentsPartialSetting());
    QVERIFY(changed.size() >= 1);
    // Nothing is checked or changed by a count.
    QVERIFY(m_verified.isEmpty());
    QVERIFY(m_settingSet.isEmpty());
    app.engine()->stop();

    App demo;
    demo.loadDemo(4);
    demo.refreshTorrentFilesReach();
    QCOMPARE(demo.torrentsPartialCount(), 0);
}

// C66 PB1: the pane opened before omaseed has read the daemon's free space counts every short
// torrent as unseen; once it reads that it sees the disks (C14 E11), it asks again and finds
// the .part file (found by the partback walk: the pane opened right after a start).
void TestAppTransmissionBackup::theCountIsAskedAgainOnceTheDisksAreSeen()
{
    fill(m_folder);
    for (QJsonObject &t : m_library.torrents)
        t.insert(QStringLiteral("percent_done"), 1.0);
    const QString single = TorrentFile::parse(torrentBytes("single_file_v1.torrent")).infoHashV1;
    QJsonObject &shortOne = m_library.byHash(single);
    shortOne.insert(QStringLiteral("percent_done"), 0.5);
    shortOne.insert(QStringLiteral("download_dir"), QStringLiteral("/srv/data"));
    shortOne.insert(QStringLiteral("files"),
                    QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("short.bin")}}});
    m_library.sessionGet.insert(QStringLiteral("download_dir"), QStringLiteral("/srv/data"));
    // /srv is m_home/srv here, and the unfinished file is named .part there.
    const QString local = m_home->filePath(QStringLiteral("srv"));
    QVERIFY(QDir().mkpath(local + QStringLiteral("/data")));
    QFile part(local + QStringLiteral("/data/short.bin.part"));
    QVERIFY(part.open(QIODevice::WriteOnly));
    part.close();
    Server server;
    server.id = Server::newId();
    server.name = QStringLiteral("seedbox");
    QUrl url = m_server->url();
    url.setPath(QStringLiteral("/transmission/web/"));
    server.url = url;
    server.engine = EngineKind::Transmission;
    server.pathMap.append({QStringLiteral("/srv"), local});
    {
        ServerStore store;
        QVERIFY(store.add(server));
    }
    App app;
    using namespace std::chrono_literals;
    app.engine()->setIntervals(100ms, 100ms, 100ms, 100ms);
    app.start();
    QVERIFY(QTest::qWaitFor([&app]() { return app.torrents()->count() == 3; }, 5000));
    QVERIFY(!app.freeSpaceProbe().seesServerDisks());
    // The pane shows: one short torrent, its folder not seen yet.
    app.refreshTorrentFilesReach();
    QVERIFY(QTest::qWaitFor(
        [&app] { return app.torrentsPartialCount() == 1 && !app.torrentsPartialDisksSeen(); },
        5000));
    // The daemon's free space is this machine's: seen, and counted again from the disk.
    m_freeLocal = local;
    QVERIFY(QTest::qWaitFor([&app]() { return app.freeSpaceProbe().seesServerDisks(); }, 5000));
    QVERIFY(QTest::qWaitFor(
        [&app] { return app.torrentsPartialCount() == 1 && app.torrentsPartialDisksSeen(); },
        5000));
    QVERIFY(m_verified.isEmpty());
    app.engine()->stop();
}

// C66 PB2, PB4: the switch on with the setting on. Off before the check of that one torrent,
// on again after, the running line saying the checks, and the result saying so.
void TestAppTransmissionBackup::namesBackWithTheSettingHeldOff()
{
    App app;
    const QString single = startShort(app);
    QVERIFY(!single.isEmpty());
    QStringList lines;
    connect(&app, &App::torrentsBackupChanged, &app, [&app, &lines] {
        if (!lines.contains(app.torrentsBackupProgress()))
            lines.append(app.torrentsBackupProgress());
    });
    const QString path = m_home->filePath(QStringLiteral("back.omaseed-torrents"));
    QCOMPARE(exportTo(app, path, true),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 1 magnet went in as a link. "
                            "1 torrent has its unfinished files' names back from .part: Add .part "
                            "to unfinished files was off while it was checked and is on again. A "
                            "recheck while it is on names them .part again (Settings › "
                            "Transmission › Downloads and files).")
                 .arg(path));
    QCOMPARE(m_verified, QStringList{single});
    QCOMPARE(m_settingSet, (QList<bool>{false, true}));
    QVERIFY(m_library.sessionGet.value(QStringLiteral("rename_partial_files")).toBool());
    QVERIFY2(lines.contains(QStringLiteral("checking unfinished torrents: 0 of 1 done…")),
             qPrintable(lines.join(QStringLiteral(" | "))));
    QVERIFY(TorrentsBackup::read(path).has_value());
    app.engine()->stop();
}

// C66 PB4: the setting already off. The check alone names the files back, and nothing is set.
void TestAppTransmissionBackup::namesBackWithTheSettingAlreadyOff()
{
    m_library.sessionGet.insert(QStringLiteral("rename_partial_files"), false);
    App app;
    const QString single = startShort(app);
    QVERIFY(!single.isEmpty());
    QVERIFY(!app.torrentsPartialSetting());
    const QString path = m_home->filePath(QStringLiteral("off.omaseed-torrents"));
    QCOMPARE(exportTo(app, path, true),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 1 magnet went in as a link. "
                            "1 torrent has its unfinished files' names back from .part; Add .part "
                            "to unfinished files was already off.")
                 .arg(path));
    QCOMPARE(m_verified, QStringList{single});
    QVERIFY(m_settingSet.isEmpty());
    app.engine()->stop();
}

// C66 PB2: the switch off. The run checks nothing and sets nothing; the result keeps the
// pane's warning.
void TestAppTransmissionBackup::theSwitchOffTouchesNothing()
{
    App app;
    QVERIFY(!startShort(app).isEmpty());
    const QString path = m_home->filePath(QStringLiteral("as-is.omaseed-torrents"));
    QCOMPARE(exportTo(app, path, false),
             QStringLiteral("ok: Exported seedbox's 3 torrents to %1. 1 magnet went in as a link. "
                            "1 may have unfinished files named .part: qBittorrent or Deluge would "
                            "not find them.")
                 .arg(path));
    QVERIFY(m_verified.isEmpty());
    QVERIFY(m_settingSet.isEmpty());
    app.engine()->stop();
}

// #385 (DECISIONS C70): switched away while the unfinished ones check. The rest of the run was the
// other server's: its torrents went into the first one's file. It ends, writes no file, and the
// journal keeps the setting held off on the first.
void TestAppTransmissionBackup::aServerSwitchEndsTheExport()
{
    App app;
    QVERIFY(!startShort(app).isEmpty());
    const QString journal =
        TorrentsImport::Journal::pathFor(app.servers()->servers().constFirst().id);
    FakeServer server;
    FakeTransmission other;
    server.setHandler(other.handler());
    PollAnswers library = m_library; // nothing of it checks
    other.answer = [&library](const QString &method, const QJsonObject &params) {
        return library.answer(method, params);
    };
    QUrl url = server.url();
    url.setPath(QStringLiteral("/transmission/web/"));
    const QString id = app.addServer({{QStringLiteral("name"), QStringLiteral("other")},
                                      {QStringLiteral("url"), url.toString()},
                                      {QStringLiteral("authMode"), QStringLiteral("none")},
                                      {QStringLiteral("engine"), QStringLiteral("transmission")}});
    app.setExportPollMs(400);
    QSignalSpy finished(&app, &App::torrentsExportFinished);
    const QString path = m_home->filePath(QStringLiteral("left.omaseed-torrents"));
    app.exportTorrents(path, true);
    QTRY_VERIFY_WITH_TIMEOUT(app.torrentsBackupProgress().startsWith(QStringLiteral("checking")),
                             5000);
    QVERIFY(app.setDefaultServer(id));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 8000);
    QVERIFY(!finished.at(0).at(1).toBool());
    QVERIFY2(finished.at(0).at(0).toString().startsWith(
                 QStringLiteral("Export stopped; no file was written.")),
             qPrintable(finished.at(0).at(0).toString()));
    QVERIFY(!QFile::exists(path));
    QVERIFY(TorrentsImport::Journal::load(journal).partialNamesOff.isValid());
    app.engine()->stop();
}

QTEST_MAIN(TestAppTransmissionBackup)
#include "tst_app_transmissionbackup.moc"
