// DECISIONS C56 RF2 (#346): DeleteKeeps on a real folder. check() names a file no torrent owns
// under a deleted torrent's root, and says a folder unseen; deleteOwn() removes only the
// torrent's own files (and the engine's working copies), never a file another torrent still
// owns nor one no torrent has, then the folders that leaves empty and no other.
#include "core/DeleteKeeps.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using omaseed::core::DeleteKeeps;
using omaseed::core::FileOwnership;
using omaseed::core::OwnershipFile;
using omaseed::core::OwnershipTorrent;

namespace {

void write(const QString &path, qsizetype bytes)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(bytes, 'x'));
}

OwnershipTorrent torrent(const QString &hash,
                         const QString &name,
                         const QString &save,
                         const QList<OwnershipFile> &files)
{
    OwnershipTorrent t;
    t.hash = hash;
    t.name = name;
    t.savePath = save;
    t.contentPath = save + QLatin1Char('/') + name;
    t.files = files;
    t.filesKnown = true;
    for (const OwnershipFile &file : files)
        t.size += file.size;
    return t;
}

FileOwnership::LocalFor same()
{
    return [](const QString &path) { return path; };
}

} // namespace

class TestDeleteKeeps : public QObject
{
    Q_OBJECT

private slots:
    void aFileNoTorrentHasIsKept();
    void anotherTorrentsFileIsNeverTouched();
    void anUnseenFolderIsUnchecked();
    void nothingElseIsTheEnginesDelete();
};

// The film's folder holds a subtitle no torrent has: kept, named; the film, its part file and
// its sample folder go, the sample folder (emptied) too, the film's folder stays.
void TestDeleteKeeps::aFileNoTorrentHasIsKept()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Film/film.mkv"), 1000);
    write(save + QStringLiteral("/Film/Sample/sample.mkv.part"), 10);
    write(save + QStringLiteral("/Film/film.srt"), 112);
    const QList<OwnershipTorrent> library{
        torrent(QStringLiteral("a"),
                QStringLiteral("Film"),
                save,
                {{QStringLiteral("Film/film.mkv"), 1000, 1000},
                 {QStringLiteral("Film/Sample/sample.mkv"), 10, 0}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QCOMPARE(check.torrents.size(), 1);
    QCOMPARE(check.torrents.first().kept.size(), 1);
    QCOMPARE(check.torrents.first().kept.first().path, save + QStringLiteral("/Film/film.srt"));
    QVERIFY(!check.unchecked());
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("a")});
    QVERIFY(DeleteKeeps::keptText(check.kept())
                .startsWith(QStringLiteral("1 file not in any torrent (film.srt, ")));

    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(check.library, check.keeping(), same());
    QCOMPARE(deleted.files, 2);
    QCOMPARE(deleted.folders, 1);
    QVERIFY(deleted.failed.isEmpty());
    QVERIFY(!QFile::exists(save + QStringLiteral("/Film/film.mkv")));
    QVERIFY(!QFileInfo::exists(save + QStringLiteral("/Film/Sample")));
    QVERIFY(QFile::exists(save + QStringLiteral("/Film/film.srt")));
    QVERIFY(QFileInfo(save + QStringLiteral("/Film")).isDir());
}

// A cross-seed of one file of the pack, outside the delete: its file stays, and the pack goes
// to omaseed's own delete (the engine's would take the folder with it).
void TestDeleteKeeps::anotherTorrentsFileIsNeverTouched()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Pack/a.bin"), 100);
    write(save + QStringLiteral("/Pack/b.bin"), 100);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("pack"),
                                                  QStringLiteral("Pack"),
                                                  save,
                                                  {{QStringLiteral("Pack/a.bin"), 100, 100},
                                                   {QStringLiteral("Pack/b.bin"), 100, 100}}),
                                          torrent(QStringLiteral("cross"),
                                                  QStringLiteral("b.bin"),
                                                  save + QStringLiteral("/Pack"),
                                                  {{QStringLiteral("b.bin"), 100, 100}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("pack")}, {});
    QVERIFY(check.torrents.first().kept.isEmpty());
    QVERIFY(check.torrents.first().othersInRoots);
    QCOMPARE(check.keeping(), QStringList{QStringLiteral("pack")});
    const DeleteKeeps::Deleted deleted =
        DeleteKeeps::deleteOwn(check.library, check.keeping(), same());
    QCOMPARE(deleted.files, 1);
    QVERIFY(!QFile::exists(save + QStringLiteral("/Pack/a.bin")));
    QVERIFY(QFile::exists(save + QStringLiteral("/Pack/b.bin")));
}

void TestDeleteKeeps::anUnseenFolderIsUnchecked()
{
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Film"),
                                                  QStringLiteral("/srv/unseen"),
                                                  {{QStringLiteral("Film/film.mkv"), 1, 1}})};
    const FileOwnership ownership(library, [](const QString &) { return QString(); });
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QVERIFY(check.unchecked());
    QVERIFY(check.keeping().isEmpty());
}

void TestDeleteKeeps::nothingElseIsTheEnginesDelete()
{
    QTemporaryDir dir;
    const QString save = dir.path();
    write(save + QStringLiteral("/Film/film.mkv"), 10);
    const QList<OwnershipTorrent> library{torrent(QStringLiteral("a"),
                                                  QStringLiteral("Film"),
                                                  save,
                                                  {{QStringLiteral("Film/film.mkv"), 10, 10}})};
    const FileOwnership ownership(library, same());
    const DeleteKeeps check = DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {});
    QVERIFY(!check.unchecked());
    QVERIFY(check.keeping().isEmpty());
    // In the incomplete folder: not checked, the engine's.
    const DeleteKeeps elsewhere =
        DeleteKeeps::check(ownership, library, {QStringLiteral("a")}, {QStringLiteral("a")});
    QVERIFY(elsewhere.unchecked());
    QVERIFY(elsewhere.keeping().isEmpty());
}

QTEST_GUILESS_MAIN(TestDeleteKeeps)
#include "tst_deletekeeps.moc"
