// DECISIONS C85 RC1 (#400): OtherLibraries, each saved server's content paths as last seen. What is
// kept of a torrent and where it is on this machine, the file (private, small, written only when it
// changes), what makes a list another server's, and which servers can't be told.

#include "core/DeleteKeeps.hpp"
#include "core/FreeSpace.hpp"
#include "core/OtherLibraries.hpp"
#include "core/TorrentModel.hpp"
#include "core/engines/TorrentPatch.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <sys/stat.h>

using namespace omaseed::core;

namespace {

struct Item
{
    QString hash;
    QString save;
    QString content;
    QString incomplete = {};
    QString name = {};
};

void fill(TorrentModel &model, const QList<Item> &items)
{
    QList<TorrentPatch> patches;
    for (const Item &item : items) {
        TorrentPatch patch(item.hash);
        patch.set(&Torrent::name, TorrentField::Name, item.name);
        patch.set(&Torrent::savePath, TorrentField::SavePath, item.save);
        patch.set(&Torrent::contentPath, TorrentField::ContentPath, item.content);
        patch.set(&Torrent::downloadPath, TorrentField::DownloadPath, item.incomplete);
        patches << patch;
    }
    model.applyFullUpdate(patches);
}

Server server(const char *id, const char *url, const QList<PathMapping> &map = {})
{
    Server out;
    out.id = QString::fromLatin1(id);
    out.name = out.id;
    out.url = QUrl(QString::fromLatin1(url));
    out.pathMap = map;
    return out;
}

/// A probe that sees the disks of `one` (its default folder there, 100 GB free on both sides) or
/// not.
FreeSpaceProbe probeOf(const Server &one, bool seen)
{
    FreeSpaceProbe probe([seen](const QString &) {
        StorageReading reading;
        reading.valid = reading.exists = seen;
        reading.bytesFree = 100LL << 30;
        return reading;
    });
    PathMap map;
    for (const PathMapping &mapping : one.pathMap)
        map.addMapping(mapping.remote, mapping.local);
    probe.setServer(QStringLiteral("/data"), 100LL << 30, map, true);
    return probe;
}

OtherLibraries::Library readOf(const Server &one,
                               const QList<Item> &items,
                               bool seen = true,
                               const QHash<QString, QStringList> &alsoAt = {},
                               const QHash<QString, QStringList> &lists = {},
                               const OtherLibraries::Library *before = nullptr)
{
    TorrentModel model;
    fill(model, items);
    return OtherLibraries::read(&model,
                                alsoAt,
                                probeOf(one, seen),
                                one,
                                true,
                                lists,
                                before,
                                QDateTime::fromSecsSinceEpoch(1000));
}

using Added = QMap<QString, qint64>;

QString hashOf(int i)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(QByteArray::number(i), QCryptographicHash::Sha1).toHex());
}

/// Torrents `from` to `to` of a library that got one every 1000 s, `late` seconds later.
Added grown(int from, int to, qint64 late = 0)
{
    Added out;
    for (int i = from; i < to; ++i)
        out.insert(hashOf(i), 1000LL * (i + 1) + late);
    return out;
}

/// The list of `one` read at `at`, its torrents added when `added` says, all in one folder.
OtherLibraries::Library readOf(const Server &one,
                               const Added &added,
                               qint64 at,
                               const OtherLibraries::Library *before = nullptr)
{
    TorrentModel model;
    QList<TorrentPatch> patches;
    for (auto it = added.cbegin(); it != added.cend(); ++it) {
        TorrentPatch patch(it.key());
        patch.set(&Torrent::savePath, TorrentField::SavePath, QStringLiteral("/data"));
        patch.set(&Torrent::contentPath, TorrentField::ContentPath, QStringLiteral("/data/Film"));
        patch.set(
            &Torrent::addedOn, TorrentField::AddedOn, QDateTime::fromSecsSinceEpoch(it.value()));
        patches << patch;
    }
    model.applyFullUpdate(patches);
    OtherLibraries::Library out = OtherLibraries::read(
        &model, {}, probeOf(one, true), one, true, {}, before, QDateTime::fromSecsSinceEpoch(at));
    out.here = {{QStringLiteral("/data"), {QStringLiteral("Film")}}}; // one with no torrent too
    return out;
}

using Disks = OtherLibraries::Disks;

const QString a = QStringLiteral("a");
const QString b = QStringLiteral("b");

QStringList contentsOf(const QList<OwnershipTorrent> &users)
{
    QStringList out;
    for (const OwnershipTorrent &one : users)
        out << one.contentPath;
    out.sort();
    return out;
}

} // namespace

class TestOtherLibraries : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_first = server("first", "http://127.0.0.1:18081");
        m_second = server("second", "http://127.0.0.1:18082");
    }

    void keepsWhereEachTorrentsFilesAre_data();
    void keepsWhereEachTorrentsFilesAre();
    void aTorrentWithoutAFolderKeepsItsFiles();
    void disksSeenOnceStaySeen();
    void theFileIsPrivateAndWrittenOnlyWhenItChanges();
    void anotherAddressOrPathMapIsAnotherServer();
    void theSameTorrentOnTwoServersIsTwoOwners();
    void oneServerSavedTwiceIsNoOther_data();
    void oneServerSavedTwiceIsNoOther();
    void oneDaemonAtTwoAddressesIsNoOther_data();
    void oneDaemonAtTwoAddressesIsNoOther();
    void anUnchangedListIsAsNewAsItsLastAnswer();
    void aTorrentWithNoListYetMayUseThem();
    void whatCantBeRuledOut_data();
    void whatCantBeRuledOut();
    void theFilesTheyUseAreCountedOnce();
    void theLineNamesThem();
    void aLargeLibraryIsSmallAndQuick();

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    Server m_first;
    Server m_second;
};

void TestOtherLibraries::keepsWhereEachTorrentsFilesAre_data()
{
    QTest::addColumn<QList<PathMapping>>("map");
    QTest::addColumn<bool>("seen");
    QTest::addColumn<QString>("save");
    QTest::addColumn<QString>("content");
    QTest::addColumn<QString>("incomplete");
    QTest::addColumn<QStringList>("alsoAt");
    QTest::addColumn<QStringList>("here");
    QTest::addColumn<QStringList>("there");
    using S = QStringList;
    using M = QList<PathMapping>;
    const QString no;
    QTest::newRow("a folder") << M() << true << "/data/films/" << "/data/films/Night Train" << no
                              << S() << S{"/data/films|Night Train"} << S();
    QTest::newRow("a file in a folder") << M() << true << "/data" << "/data/Pack/one.mkv" << no
                                        << S() << S{"/data|Pack/one.mkv"} << S();
    QTest::newRow("no content yet")
        << M() << true << "/data" << no << no << S() << S{"/data|NAME"} << S();
    QTest::newRow("in the incomplete folder") << M() << true << "/data" << "/temp/Film" << "/temp"
                                              << S() << S{"/data|Film", "/temp|Film"} << S();
    QTest::newRow("a move under way") << M() << true << "/data" << "/data/Film" << no << S{"/far"}
                                      << S{"/data|Film", "/far|Film"} << S();
    QTest::newRow("mapped") << M{{"/data", "/mnt/nas"}} << true << "/data/films"
                            << "/data/films/Film" << no << S() << S{"/mnt/nas/films|Film"} << S();
    QTest::newRow("outside the map") << M{{"/data", "/mnt/nas"}} << true << "/other"
                                     << "/other/Film" << no << S() << S() << S{"/other|Film"};
    QTest::newRow("disks not seen")
        << M() << false << "/data" << "/data/Film" << no << S() << S() << S{"/data|Film"};
}

void TestOtherLibraries::keepsWhereEachTorrentsFilesAre()
{
    QFETCH(const QList<PathMapping>, map);
    QFETCH(const bool, seen);
    QFETCH(const QString, save);
    QFETCH(const QString, content);
    QFETCH(const QString, incomplete);
    QFETCH(const QStringList, alsoAt);
    QFETCH(const QStringList, here);
    QFETCH(const QStringList, there);
    m_second.pathMap = map;
    const OtherLibraries::Library library =
        readOf(m_second, {{a, save, content, incomplete, "NAME"}}, seen, {{a, alsoAt}});
    const auto flat = [](const QMap<QString, QStringList> &folders) {
        QStringList out;
        for (auto it = folders.cbegin(); it != folders.cend(); ++it)
            for (const QString &name : it.value())
                out << it.key() + u'|' + name;
        return out;
    };
    QCOMPARE(flat(library.here), here);
    QCOMPARE(flat(library.there), there);
    QCOMPARE(library.seesDisks, seen);
    QVERIFY(library.rootless.isEmpty());
}

// Its content is its save folder: only a file list says what in it is its own. Until there is one
// it may use anything there; the one kept before stays while it isn't read again.
void TestOtherLibraries::aTorrentWithoutAFolderKeepsItsFiles()
{
    const QList<Item> items{{a, "/data", "/data"}, {b, "/data", "/temp", "/temp"}};
    OtherLibraries others(m_dir->path());
    others.keep("second", readOf(m_second, items));
    QList<OwnershipTorrent> users = others.users(m_first, {m_first, m_second}, true);
    QCOMPARE(contentsOf(users), (QStringList{"/data", "/data", "/temp"}));
    for (const OwnershipTorrent &one : std::as_const(users))
        QVERIFY(!one.filesKnown);

    const OtherLibraries::Library listed =
        readOf(m_second, items, true, {}, {{a, {"x.mkv"}}, {b, {"y.mkv"}}});
    others.keep("second", readOf(m_second, items, true, {}, {}, &listed));
    users = others.users(m_first, {m_first, m_second}, true);
    QCOMPARE(users.size(), 3);
    for (const OwnershipTorrent &one : std::as_const(users)) {
        QVERIFY(one.filesKnown);
        QCOMPARE(one.files.size(), 1);
    }
}

// A drive not mounted, or a figure read a moment too late: what is kept only ever adds owners.
void TestOtherLibraries::disksSeenOnceStaySeen()
{
    const QList<Item> items{{a, "/data", "/data/Film"}};
    const OtherLibraries::Library before = readOf(m_second, items);
    QVERIFY(!readOf(m_second, items, false).seesDisks);
    const OtherLibraries::Library after = readOf(m_second, items, false, {}, {}, &before);
    QVERIFY(after.seesDisks);
    QVERIFY(after.sameFiles(before));
    // A folder it never had here is as likely another machine's (C95 DM4).
    const QList<Item> moved{
        {a, "/data", "/data/Film"}, {b, "/dl", "/dl/Song"}, {"c", "/flat", "/flat"}};
    const OtherLibraries::Library both = readOf(m_second, moved, false, {}, {}, &before);
    QCOMPARE(both.here.keys(), (QStringList{"/data", "/dl"}));
    QCOMPARE(both.there.keys(), QStringList{"/dl"});
    QCOMPARE(both.rootless.value("c").here, QStringList{"/flat"});
    QCOMPARE(both.rootless.value("c").there, QStringList{"/flat"});
    QVERIFY(readOf(m_second, moved, false, {}, {}, &both).sameFiles(both));
    QVERIFY(readOf(m_second, moved, true, {}, {}, &both).there.isEmpty()); // seen again
    // At another address nothing was seen.
    Server elsewhere = m_second;
    elsewhere.url = QUrl(QStringLiteral("http://127.0.0.1:18099"));
    QVERIFY(!readOf(elsewhere, items, false, {}, {}, &before).seesDisks);
}

void TestOtherLibraries::theFileIsPrivateAndWrittenOnlyWhenItChanges()
{
    const QString folder = m_dir->filePath(QStringLiteral("libraries"));
    const QList<Item> items{{a, "/data", "/data/Film"}, {b, "/data", "/data"}};
    const OtherLibraries::Library library = readOf(m_second, items, true, {}, {{b, {"x.mkv"}}});
    const auto inode = [&]() {
        struct stat info{};
        const QString path = folder + QStringLiteral("/second.json");
        return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? info.st_ino : 0;
    };
    {
        OtherLibraries others(folder);
        others.keep("second", library);
        others.waitForWrites();
        QCOMPARE(QFile::permissions(others.pathFor("second")) & 0x0077, QFileDevice::Permissions());
        QCOMPARE(QFile::permissions(folder) & 0x0077, QFileDevice::Permissions());
        const auto first = inode();
        QVERIFY(first != 0);
        OtherLibraries::Library later = library;
        later.at = later.at.addDays(1);
        others.keep("second", later);
        others.waitForWrites();
        QCOMPARE(inode(), first); // the same files: not written again
        QCOMPARE(others.find(m_second, true)->at, later.at);
    }
    OtherLibraries others(folder); // omaseed started again
    const OtherLibraries::Library *read = others.find(m_second, true);
    QVERIFY(read != nullptr);
    QVERIFY(read->sameFiles(library));
    QCOMPARE(read->at, library.at);
    others.keep("second", readOf(m_second, {{a, "/data", "/data/Other"}}));
    others.waitForWrites();
    QCOMPARE(contentsOf(OtherLibraries(folder).users(m_first, {m_second}, true)),
             QStringList{"/data/Other"});
    others.forget("second");
    QVERIFY(!QFile::exists(others.pathFor("second")));
    QVERIFY(others.find(m_second, true) == nullptr);

    // A damaged file is no list.
    QFile damaged(others.pathFor("second"));
    QVERIFY(damaged.open(QIODevice::WriteOnly));
    damaged.write("{\"version\":1,\"addr");
    damaged.close();
    QVERIFY(OtherLibraries(folder).find(m_second, true) == nullptr);
}

void TestOtherLibraries::anotherAddressOrPathMapIsAnotherServer()
{
    m_second.pathMap = {{"/data", "/mnt/nas"}};
    OtherLibraries others(m_dir->path());
    others.keep("second", readOf(m_second, {{a, "/data", "/data/Film"}}));
    const auto found = [&](const Server &one, bool map = true) {
        return others.find(one, map) != nullptr;
    };
    QVERIFY(found(m_second));
    Server renamed = m_second;
    renamed.name = QStringLiteral("attic");
    renamed.username = QStringLiteral("someone");
    QVERIFY(found(renamed));
    Server port = m_second;
    port.url.setPort(18083);
    QVERIFY(!found(port));
    Server mapped = m_second;
    mapped.pathMap = {{"/data", "/mnt/other"}};
    QVERIFY(!found(mapped));
    QVERIFY(!found(m_second, false)); // path maps turned off
    Server engine = m_second;
    engine.engine = EngineKind::Transmission;
    QVERIFY(!found(engine));
}

// The very case of #400: one torrent on both servers, its files shared. The other's is one owner
// more, never taken for the one being deleted.
void TestOtherLibraries::theSameTorrentOnTwoServersIsTwoOwners()
{
    const QString save = m_dir->filePath(QStringLiteral("films"));
    QVERIFY(QDir().mkpath(save + QStringLiteral("/Film")));
    QFile film(save + QStringLiteral("/Film/film.mkv"));
    QVERIFY(film.open(QIODevice::WriteOnly));
    film.write(QByteArray(100, 'x'));
    film.close();
    OtherLibraries others(m_dir->path());
    others.keep("second", readOf(m_second, {{a, save, save + "/Film"}}));

    OwnershipTorrent own;
    own.hash = a;
    own.name = QStringLiteral("Film");
    own.savePath = save;
    own.contentPath = save + QStringLiteral("/Film");
    own.files = {{QStringLiteral("Film/film.mkv"), 100, 100}};
    own.filesKnown = true;
    const FileOwnership::LocalFor local = [](const QString &path) { return path; };
    const QList<OwnershipTorrent> library =
        QList<OwnershipTorrent>{own} + others.users(m_first, {m_first, m_second}, true);
    const FileOwnership bare(library, local);
    const DeleteKeeps check = DeleteKeeps::check(
        FileOwnership(library, local, bare.readPlacesFor({a})), library, {a}, {});
    QCOMPARE(check.torrents.size(), 1);
    QCOMPARE(check.torrents.first().name, QStringLiteral("Film"));
    QVERIFY(check.torrents.first().sharesFiles);
    QCOMPARE(check.torrents.first().otherServers, QStringList{"second"});
    QCOMPARE(check.keeping(), QStringList{a});
    QCOMPARE(DeleteKeeps::deleteOwn(check.library, {a}, local).files, 0);
    QVERIFY(film.exists());

    // No other server uses it: the engine's delete, as before.
    others.keep("second", readOf(m_second, {{a, save, save + "/Another"}}));
    const QList<OwnershipTorrent> apart =
        QList<OwnershipTorrent>{own} + others.users(m_first, {m_first, m_second}, true);
    const DeleteKeeps free = DeleteKeeps::check(FileOwnership(apart, local), apart, {a}, {});
    QVERIFY(free.keeping().isEmpty());
    QVERIFY(free.torrents.first().otherServers.isEmpty());
    QCOMPARE(DeleteKeeps::deleteOwn(free.library, {a}, local).files, 1);
}

void TestOtherLibraries::oneServerSavedTwiceIsNoOther_data()
{
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("other");
    QTest::newRow("the same address") << "http://127.0.0.1:18081/" << false;
    QTest::newRow("by another name") << "http://localhost:18081" << false;
    QTest::newRow("another port") << "http://localhost:18082" << true;
    QTest::newRow("another machine") << "http://nas.test:18081" << true;
    QTest::newRow("another path") << "http://localhost:18081/two" << true;
}

void TestOtherLibraries::oneServerSavedTwiceIsNoOther()
{
    QFETCH(const QString, url);
    QFETCH(const bool, other);
    m_second.url = QUrl(url);
    OtherLibraries others(m_dir->path());
    others.keep("second", readOf(m_second, {{a, "/data", "/data/Film"}}));
    QCOMPARE(others.users(m_first, {m_first, m_second}, true).size(), other ? 1 : 0);
}

void TestOtherLibraries::oneDaemonAtTwoAddressesIsNoOther_data()
{
    QTest::addColumn<QString>("url");      // the first's
    QTest::addColumn<QString>("otherUrl"); // the second's
    QTest::addColumn<Added>("first");      // read at 1e7; the second's at 2e7
    QTest::addColumn<Added>("before");     // the second's, as read before that
    QTest::addColumn<Added>("second");
    QTest::addColumn<bool>("other");
    const QString nas = QStringLiteral("http://nas.test:18081");
    const QString proxy = QStringLiteral("https://qbt.test/nas");
    const Added few = grown(0, 40);
    const Added many = grown(0, 3000);
    const auto with = [](Added torrents, const Added &more) {
        torrents.insert(more);
        return torrents;
    };
    const auto without = [](Added torrents, int one) {
        torrents.remove(hashOf(one));
        return torrents;
    };
    const Added since = with({{"x1", 15000000}}, {{"x2", 15000300}, {"x3", 16000000}});
    const Added own{{"y1", 5000000}, {"y2", 5000300}, {"y3", 6000000}};
    QTest::newRow("the same torrents") << nas << proxy << few << few << few << false;
    QTest::newRow("by another name, the same port")
        << nas << "http://192.0.2.5:18081" << few << few << few << false;
    QTest::newRow("some more since") << nas << proxy << many << many << with(many, since) << false;
    QTest::newRow("one gone since") << nas << proxy << few << few << without(few, 39) << false;
    QTest::newRow("one gone since, which it never listed")
        << nas << proxy << few << without(few, 39) << without(few, 39) << true;
    QTest::newRow("one added again since")
        << nas << proxy << few << few << with(few, {{hashOf(7), 15000000}}) << false;
    // A profile copied to a second daemon that runs on the same files.
    QTest::newRow("a copy with a few of its own, read last")
        << nas << proxy << many << many << with(many, own) << true;
    QTest::newRow("a copy with a few of its own, read first")
        << nas << proxy << with(many, own) << many << many << true;
    QTest::newRow("a copy with none, on another port here")
        << "http://127.0.0.1:18081" << "http://localhost:18082" << many << many << many << true;
    QTest::newRow("a copy with none, on another port of one machine by two names")
        << nas << "http://192.0.2.5:18082" << many << many << many << true;
    QTest::newRow("a copy with none, on another path")
        << nas << nas + "/two" << many << many << many << true;
    QTest::newRow("two tiny libraries")
        << nas << proxy << grown(0, 3) << grown(0, 3) << grown(0, 3) << true;
    Added burst;
    for (int i = 0; i < 40; ++i)
        burst.insert(hashOf(i), 1000);
    QTest::newRow("all added to both in one second")
        << nas << proxy << burst << burst << burst << true;
    QTest::newRow("some torrents of both, added to each on its own")
        << nas << proxy << few << grown(20, 60, 1) << grown(20, 60, 1) << true;
    QTest::newRow("nothing told") << nas << proxy << Added() << few << few << true;
    QTest::newRow("no torrent in common")
        << nas << proxy << few << Added() << grown(100, 140, 14900000) << true;
}

// C95 DM2: a name and an IP, a VPN or a proxy: nothing in the two addresses says they are one, and
// every file was kept for good for "a torrent on second", which was the very one deleted. Taken for
// one by mistake, though, a delete takes the other one's files with no word: in doubt they are two.
void TestOtherLibraries::oneDaemonAtTwoAddressesIsNoOther()
{
    QFETCH(const QString, url);
    QFETCH(const QString, otherUrl);
    QFETCH(const Added, first);
    QFETCH(const Added, before);
    QFETCH(const Added, second);
    QFETCH(const bool, other);
    m_first.url = QUrl(url);
    m_second.url = QUrl(otherUrl);
    OtherLibraries others(m_dir->path());
    others.keep("first", readOf(m_first, first, 10000000));
    const OtherLibraries::Library known = readOf(m_second, before, 9000000);
    others.keep("second", readOf(m_second, second, 20000000, &known));
    others.waitForWrites();
    const QList<Server> both{m_first, m_second};
    QCOMPARE(others.users(m_first, both, true).size(), other ? 1 : 0);
    OtherLibraries again(m_dir->path()); // as its file has it, and from the other side
    QCOMPARE(again.users(m_second, both, true).size(), other ? 1 : 0);
    QCOMPARE(again.unsure(m_first, Disks::SeenBefore, both, true, {"/data/Film"}).size(),
             other ? 1 : 0);
}

// An unchanged list isn't written again (C63). A copied qBittorrent that had torrents of its own
// while the first one's list stood still then read, after a restart, as one that got them since.
void TestOtherLibraries::anUnchangedListIsAsNewAsItsLastAnswer()
{
    m_first.url = QUrl(QStringLiteral("http://nas.test:18081"));
    m_second.url = QUrl(QStringLiteral("https://qbt.test/nas"));
    OtherLibraries others(m_dir->path());
    others.keep("first", readOf(m_first, grown(0, 40), 50000));
    Added copy = grown(0, 40);
    copy.insert(QStringLiteral("y1"), 3000000);
    others.keep("second", readOf(m_second, copy, 20000000));
    const auto count = [&] { return others.users(m_second, {m_first, m_second}, true).size(); };
    QCOMPARE(count(), 0);
    QDateTime answered;
    others.setLastAnswer(
        [&](const QString &id) { return id == u"first" ? answered : QDateTime(); });
    QCOMPARE(count(), 0); // not known when
    answered = QDateTime::fromSecsSinceEpoch(10000000);
    QCOMPARE(count(), 1);
}

// C95 DM3: "open it once, and omaseed knows", not "uses its files", which nothing says.
void TestOtherLibraries::aTorrentWithNoListYetMayUseThem()
{
    TorrentModel model;
    TorrentPatch patch(b);
    patch.set(&Torrent::savePath, TorrentField::SavePath, QStringLiteral("/data"));
    patch.set(&Torrent::contentPath, TorrentField::ContentPath, QStringLiteral("/data"));
    patch.set(&Torrent::totalSize, TorrentField::TotalSize, 100);
    patch.set(&Torrent::addedOn, TorrentField::AddedOn, QDateTime::fromSecsSinceEpoch(77));
    model.applyFullUpdate({patch});
    const auto read = [&](const QHash<QString, QStringList> &lists) {
        return OtherLibraries::read(&model,
                                    {},
                                    probeOf(m_second, true),
                                    m_second,
                                    true,
                                    lists,
                                    nullptr,
                                    QDateTime::fromSecsSinceEpoch(1000));
    };
    QCOMPARE(read({}).added, (QMap<QString, qint64>{{b, 77}}));
    // A link's list, empty until its details came, is no list of what it has now.
    QVERIFY(!read({{b, {}}}).rootless.value(b).listed);
    QVERIFY(read({{b, {"x.mkv"}}}).rootless.value(b).listed);

    OtherLibraries others(m_dir->path());
    others.keep("second", read({}));
    const QList<Server> both{m_first, m_second};
    const auto unsure = [&](const QString &path) {
        return OtherLibraries::unsureText(
            others.unsure(m_first, Disks::Seen, both, true, {path}, {path}));
    };
    QCOMPARE(unsure("/data/Film"),
             QStringLiteral("second may use these files too: open it once, and omaseed knows."));
    QCOMPARE(unsure("/far/Film"), QString());
    OwnershipTorrent film;
    film.hash = a;
    film.savePath = QStringLiteral("/data");
    film.contentPath = QStringLiteral("/data/Film");
    film.files = {{QStringLiteral("Film/a.mkv"), 5, 5}};
    film.filesKnown = true;
    const FileOwnership::LocalFor local = [](const QString &path) { return path; };
    const auto ownership = [&] {
        return FileOwnership(QList<OwnershipTorrent>{film} + others.users(m_first, both, true),
                             local);
    };
    FileOwnership::Elsewhere used = ownership().usedElsewhere({a});
    QVERIFY(used.servers.isEmpty());
    QCOMPARE(used.maybe.value(a), QStringList{"second"});
    QCOMPARE(used.bytes, 0);
    const QList<OwnershipTorrent> library =
        QList<OwnershipTorrent>{film} + others.users(m_first, both, true);
    const DeleteKeeps check = DeleteKeeps::check(ownership(), library, {a}, {});
    QCOMPARE(check.left(), QStringList{a}); // never deleted on a guess
    QCOMPARE(check.torrents.first().leftReason(),
             QStringLiteral("second may use its files (open it once, and omaseed knows): nothing "
                            "done"));
    // Its list says that it doesn't.
    others.keep("second", read({{b, {"x.mkv"}}}));
    QCOMPARE(unsure("/data/Film"), QString());
    used = ownership().usedElsewhere({a});
    QVERIFY(used.servers.isEmpty() && used.maybe.isEmpty());
}

void TestOtherLibraries::whatCantBeRuledOut_data()
{
    QTest::addColumn<QString>("current");
    QTest::addColumn<Disks>("disks");
    QTest::addColumn<QString>("other");
    QTest::addColumn<QList<PathMapping>>("map");
    QTest::addColumn<int>("list"); // 0: none, 1: its disks not seen, 2: seen
    QTest::addColumn<QString>("content");
    QTest::addColumn<QString>("why");
    using M = QList<PathMapping>;
    const M map{{"/data", "/mnt/nas"}};
    const QString here = QStringLiteral("http://127.0.0.1:18081");
    const QString hereToo = QStringLiteral("http://127.0.0.1:18082");
    const QString far = QStringLiteral("http://seedbox.test:18082");
    const QString film = QStringLiteral("/data/Film");
    QTest::newRow("no list, this machine")
        << here << Disks::Seen << hereToo << M() << 0 << "" << "none";
    QTest::newRow("no list, another machine") << here << Disks::Seen << far << M() << 0 << "" << "";
    QTest::newRow("no list, its folders mapped here")
        << here << Disks::Seen << far << map << 0 << "" << "none";
    QTest::newRow("no list, both on one far machine")
        << "http://seedbox.test:18081" << Disks::Unseen << far << M() << 0 << "" << "none";
    QTest::newRow("a container, the same content")
        << here << Disks::Seen << hereToo << M() << 1 << film << "unseen";
    QTest::newRow("a container, other content")
        << here << Disks::Seen << hereToo << M() << 1 << "/data/Other" << "";
    QTest::newRow("a container, a film in the pack")
        << here << Disks::Seen << hereToo << M() << 1 << "/data/Film/film.mkv" << "unseen";
    QTest::newRow("another machine, the same content")
        << here << Disks::Seen << far << M() << 1 << film << "";
    QTest::newRow("seen on both sides") << here << Disks::Seen << hereToo << M() << 2 << film << "";
    QTest::newRow("this server's disks not seen")
        << here << Disks::Unseen << hereToo << M() << 2 << film << "unseen";
    QTest::newRow("this server's disks seen before, not now")
        << here << Disks::SeenBefore << hereToo << M() << 2 << film << "unseen";
    QTest::newRow("seen before, other content")
        << here << Disks::SeenBefore << hereToo << M() << 2 << "/data/Other" << "";
}

void TestOtherLibraries::whatCantBeRuledOut()
{
    QFETCH(const QString, current);
    QFETCH(const Disks, disks);
    QFETCH(const QString, other);
    QFETCH(const QList<PathMapping>, map);
    QFETCH(const int, list);
    QFETCH(const QString, content);
    QFETCH(const QString, why);
    m_first.url = QUrl(current);
    m_second.url = QUrl(other);
    m_second.pathMap = map;
    OtherLibraries others(m_dir->path());
    if (list > 0)
        others.keep("second", readOf(m_second, {{a, "/data", content}}, list == 2));
    const QList<OtherLibraries::Unsure> unsure =
        others.unsure(m_first, disks, {m_first, m_second}, true, {"/srv/dl/Film"});
    QString said;
    for (const OtherLibraries::Unsure &one : unsure) {
        QCOMPARE(one.name, QStringLiteral("second"));
        said += one.why == OtherLibraries::Unsure::Why::NoList ? QStringLiteral("none")
                                                               : QStringLiteral("unseen");
    }
    QCOMPARE(said, why);
}

// What a delete says stays: the torrent's own files another server's use, each once however many
// servers and torrents do; a file of theirs beside them isn't its own.
void TestOtherLibraries::theFilesTheyUseAreCountedOnce()
{
    const auto torrent = [](const QString &hash, const QString &content, const QString &on) {
        OwnershipTorrent one;
        one.hash = hash;
        one.savePath = QStringLiteral("/data");
        one.contentPath = content;
        one.otherServer = on;
        return one;
    };
    OwnershipTorrent film = torrent(a, QStringLiteral("/data/Film"), QString());
    film.filesKnown = true;
    film.files = {{QStringLiteral("Film/a.mkv"), 5, 5}, {QStringLiteral("Film/b.mkv"), 7, 7}};
    OwnershipTorrent twin = film; // the same files, in the same delete
    twin.hash = b;
    const auto used = [&](const QList<OwnershipTorrent> &others) {
        return FileOwnership(QList<OwnershipTorrent>{film, twin} + others,
                             [](const QString &path) { return path; })
            .usedElsewhere({a, b});
    };
    const QString one = QStringLiteral("one");
    const QString two = QStringLiteral("two");
    QVERIFY(used({}).servers.isEmpty());
    QVERIFY(used({torrent(QStringLiteral("1/0"), QStringLiteral("/data/Film/c.srt"), one)})
                .servers.isEmpty());
    const FileOwnership::Elsewhere part =
        used({torrent(QStringLiteral("1/0"), QStringLiteral("/data/Film/b.mkv"), one),
              torrent(QStringLiteral("2/0"), QStringLiteral("/data/Film/b.mkv"), two)});
    QCOMPARE(part.servers.value(a), QStringList({one, two}));
    QCOMPARE(part.servers.value(b), QStringList({one, two}));
    QCOMPARE(part.bytes, 7);
    QCOMPARE(used({torrent(QStringLiteral("1/0"), QStringLiteral("/data/Film"), one)}).bytes, 12);
}

void TestOtherLibraries::theLineNamesThem()
{
    using Unsure = OtherLibraries::Unsure;
    const Unsure attic{a, QStringLiteral("attic"), Unsure::Why::NoList, {}};
    const Unsure loft{b, QStringLiteral("loft"), Unsure::Why::NoList, {}};
    const Unsure cellar{b, QStringLiteral("cellar"), Unsure::Why::Unseen, {}};
    QCOMPARE(OtherLibraries::unsureText({}), QString());
    QCOMPARE(OtherLibraries::unsureText({attic}),
             QStringLiteral("attic may use these files too: open it once, and omaseed knows."));
    QCOMPARE(OtherLibraries::unsureText({attic, loft}),
             QStringLiteral("attic and loft may use these files too: open each once, and omaseed "
                            "knows."));
    QCOMPARE(
        OtherLibraries::unsureText({attic, cellar}),
        QStringLiteral("attic may use these files too: open it once, and omaseed knows. cellar "
                       "may use these files too: omaseed can't tell from here."));
    QCOMPARE(OtherLibraries::namesText({a, b, QStringLiteral("c")}), QStringLiteral("a, b and c"));
}

// 3,500 torrents on each server: the file stays small, and a delete's check quick (#314, #323).
void TestOtherLibraries::aLargeLibraryIsSmallAndQuick()
{
    constexpr int kTorrents = 3500;
    const auto folderOf = [](int i) { return QStringLiteral("/data/section-%1").arg(i % 40); };
    const auto nameOf = [](int i) {
        return QStringLiteral("A.Fairly.Long.Release.Name.%1.1080p.WEB.x264-GROUP").arg(i);
    };
    QList<Item> items;
    QList<OwnershipTorrent> library;
    for (int i = 0; i < kTorrents; ++i) {
        const QString hash = QString::number(i);
        items << Item{hash, folderOf(i), folderOf(i) + u'/' + nameOf(i)};
        OwnershipTorrent one;
        one.hash = hash;
        one.name = nameOf(i);
        one.savePath = folderOf(i);
        one.contentPath = folderOf(i) + u'/' + nameOf(i);
        library << one;
    }
    TorrentModel model;
    fill(model, items);
    QElapsedTimer timer;
    timer.start();
    const OtherLibraries::Library read = OtherLibraries::read(
        &model, {}, probeOf(m_second, true), m_second, true, {}, nullptr, QDateTime());
    const qint64 readMs = timer.restart();
    OtherLibraries others(m_dir->path());
    others.keep("second", read);
    others.waitForWrites();
    const qint64 bytes = QFileInfo(others.pathFor("second")).size();
    QVERIFY2(bytes < 400 * 1024, qPrintable(QString::number(bytes)));

    timer.restart();
    OtherLibraries again(m_dir->path());
    library += again.users(m_first, {m_second}, true);
    const qint64 usersMs = timer.restart();
    QCOMPARE(library.size(), 2 * kTorrents);
    library[7].filesKnown = true;
    library[7].files = {{nameOf(7) + QStringLiteral("/film.mkv"), 1, 1}};
    const FileOwnership::LocalFor local = [](const QString &path) { return path; };
    const FilePlaces places = FileOwnership(library, local).readPlacesFor({QStringLiteral("7")});
    const FileOwnership ownership(library, local, places);
    // Only this server is asked for lists.
    QCOMPARE(ownership.missingFilesForDelete({QStringLiteral("7")}), QStringList());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("7")}, {});
    const qint64 checkMs = timer.elapsed();
    QVERIFY(check.torrents.first().sharesFiles);
    qInfo("%lld bytes; read %lld ms, load and users %lld ms, check %lld ms",
          bytes,
          readMs,
          usersMs,
          checkMs);
    QVERIFY2(readMs + usersMs < 500, "too slow for the window's thread");
    QVERIFY2(checkMs < 5000, "too slow");
}

QTEST_GUILESS_MAIN(TestOtherLibraries)
#include "tst_otherlibraries.moc"
