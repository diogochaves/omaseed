// PaddingFiles: the zero-filled pad files a .torrent names, written beside its data so a
// Transmission's check passes (docs/73 §2, DECISIONS C62 XC2 b; #257). Every check is made in
// a temporary folder (TMPDIR) with files of a few KiB, written sparse (C63 W1).

#include "core/PaddingFiles.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

using omaseed::core::PaddingFiles;
using omaseed::core::TorrentFileEntry;

namespace {

TorrentFileEntry pad(qint64 size)
{
    return {QStringLiteral(".pad/%1").arg(size), size};
}

bool put(const QString &file, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile out(file);
    return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size();
}

qint64 blocksOf(const QString &file)
{
    struct stat st = {};
    return ::stat(QFile::encodeName(file).constData(), &st) == 0 ? qint64(st.st_blocks) : -1;
}

} // namespace

class TestPaddingFiles : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init();
    void writtenZeroFilled();
    void alreadyFineIsLeftAlone();
    void conflictBySize();
    void conflictByData();
    void nothingWrittenOnAnyConflict();
    void pathsOutsideTheTopFolderAreConflicts();
    void anUnseenTopFolderIsAConflict();
    void writtenSparse();

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_top;
};

void TestPaddingFiles::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
    m_top = m_dir->filePath(QStringLiteral("Pack"));
    QVERIFY(QDir().mkpath(m_top));
}

void TestPaddingFiles::writtenZeroFilled()
{
    const QList<TorrentFileEntry> pads{pad(1000), pad(3000)};
    const PaddingFiles::Check check = PaddingFiles::check(m_top, pads);
    QVERIFY(check.ok());
    QCOMPARE(check.write, pads);
    QVERIFY(check.alreadyFine.isEmpty());
    QString error;
    QVERIFY2(PaddingFiles::write(m_top, check, &error), qPrintable(error));
    for (const TorrentFileEntry &p : pads) {
        QFile in(m_top + QLatin1Char('/') + p.path);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QCOMPARE(in.readAll(), QByteArray(int(p.size), '\0'));
    }
    // Checked again: all fine, nothing left to write.
    const PaddingFiles::Check again = PaddingFiles::check(m_top, pads);
    QVERIFY(again.ok());
    QVERIFY(again.write.isEmpty());
    QCOMPARE(again.alreadyFine, pads);
}

void TestPaddingFiles::alreadyFineIsLeftAlone()
{
    const QString file = m_top + QStringLiteral("/.pad/2000");
    QVERIFY(put(file, QByteArray(2000, '\0')));
    const QDateTime before = QFileInfo(file).lastModified();
    const QList<TorrentFileEntry> pads{pad(2000), pad(500)};
    const PaddingFiles::Check check = PaddingFiles::check(m_top, pads);
    QVERIFY(check.ok());
    QCOMPARE(check.alreadyFine, QList<TorrentFileEntry>{pad(2000)});
    QCOMPARE(check.write, QList<TorrentFileEntry>{pad(500)});
    QVERIFY(PaddingFiles::write(m_top, check));
    QCOMPARE(QFileInfo(file).lastModified(), before);
    QCOMPARE(QFileInfo(m_top + QStringLiteral("/.pad/500")).size(), 500);
}

void TestPaddingFiles::conflictBySize()
{
    const QString file = m_top + QStringLiteral("/.pad/2000");
    QVERIFY(put(file, QByteArray(1999, '\0')));
    const PaddingFiles::Check check = PaddingFiles::check(m_top, {pad(2000)});
    QVERIFY(!check.ok());
    QCOMPARE(check.conflict, QList<TorrentFileEntry>{pad(2000)});
    QVERIFY(check.write.isEmpty());
}

void TestPaddingFiles::conflictByData()
{
    QByteArray bytes(2000, '\0');
    bytes[1500] = 'x'; // past the first read's start: the whole file is read
    const QString file = m_top + QStringLiteral("/.pad/2000");
    QVERIFY(put(file, bytes));
    const PaddingFiles::Check check = PaddingFiles::check(m_top, {pad(2000)});
    QCOMPARE(check.conflict, QList<TorrentFileEntry>{pad(2000)});
    // And a folder where the pad would be.
    QVERIFY(QDir().mkpath(m_top + QStringLiteral("/.pad/700")));
    QCOMPARE(PaddingFiles::check(m_top, {pad(700)}).conflict, QList<TorrentFileEntry>{pad(700)});
}

void TestPaddingFiles::nothingWrittenOnAnyConflict()
{
    const QString taken = m_top + QStringLiteral("/.pad/2000");
    QByteArray data(2000, '\0');
    data[0] = 1;
    QVERIFY(put(taken, data));
    const QList<TorrentFileEntry> pads{pad(1000), pad(2000), pad(3000)};
    const PaddingFiles::Check check = PaddingFiles::check(m_top, pads);
    QCOMPARE(check.write, (QList<TorrentFileEntry>{pad(1000), pad(3000)}));
    QCOMPARE(check.conflict, QList<TorrentFileEntry>{pad(2000)});
    QString error;
    QVERIFY(!PaddingFiles::write(m_top, check, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!QFileInfo::exists(m_top + QStringLiteral("/.pad/1000")));
    QVERIFY(!QFileInfo::exists(m_top + QStringLiteral("/.pad/3000")));
    QFile in(taken);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QCOMPARE(in.readAll(), data); // never opened for writing

    // A file that appears between the check and the write: what was written is taken back.
    QDir(m_top).removeRecursively();
    QVERIFY(QDir().mkpath(m_top));
    const PaddingFiles::Check clean = PaddingFiles::check(m_top, {pad(1000), pad(3000)});
    QVERIFY(clean.ok());
    QVERIFY(put(m_top + QStringLiteral("/.pad/3000"), QByteArray(3000, 'y')));
    QVERIFY(!PaddingFiles::write(m_top, clean));
    QVERIFY(!QFileInfo::exists(m_top + QStringLiteral("/.pad/1000")));
    QCOMPARE(QFileInfo(m_top + QStringLiteral("/.pad/3000")).size(), 3000);
}

void TestPaddingFiles::pathsOutsideTheTopFolderAreConflicts()
{
    const QList<TorrentFileEntry> bad{{QStringLiteral("../escape"), 10},
                                      {QStringLiteral("/abs/pad"), 10},
                                      {QStringLiteral(".pad//10"), 10},
                                      {QString(), 10}};
    const PaddingFiles::Check check = PaddingFiles::check(m_top, bad);
    QCOMPARE(check.conflict, bad);
    // A link on the way would put the pad elsewhere.
    const QString elsewhere = m_dir->filePath(QStringLiteral("elsewhere"));
    QVERIFY(QDir().mkpath(elsewhere));
    QVERIFY(QFile::link(elsewhere, m_top + QStringLiteral("/.pad")));
    QCOMPARE(PaddingFiles::check(m_top, {pad(10)}).conflict, QList<TorrentFileEntry>{pad(10)});
    QVERIFY(QDir(elsewhere).isEmpty());
}

void TestPaddingFiles::anUnseenTopFolderIsAConflict()
{
    const QString missing = m_dir->filePath(QStringLiteral("not there"));
    const PaddingFiles::Check check = PaddingFiles::check(missing, {pad(10)});
    QVERIFY(!check.ok());
    QVERIFY(!PaddingFiles::write(missing, check));
    QVERIFY(!QFileInfo::exists(missing));
    QVERIFY(!PaddingFiles::check(QString(), {pad(10)}).ok());
}

void TestPaddingFiles::writtenSparse()
{
    const qint64 size = 64 * 1024;
    QVERIFY(PaddingFiles::write(m_top, PaddingFiles::check(m_top, {pad(size)})));
    // The same length written out, for what this file system says of real data.
    const QString dense = m_dir->filePath(QStringLiteral("dense"));
    QVERIFY(put(dense, QByteArray(int(size), '\0')));
    const qint64 denseBlocks = blocksOf(dense);
    if (denseBlocks <= 0)
        QSKIP("this file system reports no blocks");
    QVERIFY(blocksOf(m_top + QStringLiteral("/.pad/65536")) < denseBlocks);
}

QTEST_GUILESS_MAIN(TestPaddingFiles)
#include "tst_paddingfiles.moc"
