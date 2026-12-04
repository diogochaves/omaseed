// DECISIONS C61 FT8 (board 72 §7): the journal's line for each torrent a move lands on the copy
// already there: deleted, kept for a sharer, kept as asked, kept unseen, and a short check.

#include "core/CopyJournal.hpp"

#include <QTest>

namespace CopyJournal = omaseed::core::CopyJournal;

class TestCopyJournal : public QObject
{
    Q_OBJECT

private slots:
    void usedAndDeleted();
    void usedAndKept();
    void checkedShort();
};

namespace {

CopyJournal::Used lantern()
{
    CopyJournal::Used copy;
    copy.name = QStringLiteral("Lantern Festival");
    copy.to = QStringLiteral("/mnt/backup/Archive");
    copy.from = QStringLiteral("/mnt/media/Archive");
    copy.filesDeleted = 12;
    copy.bytesDeleted = qint64(34) << 27; // 4.25 GiB
    return copy;
}

} // namespace

void TestCopyJournal::usedAndDeleted()
{
    CopyJournal::Used copy = lantern();
    QCOMPARE(CopyJournal::used(copy),
             QStringLiteral("move: Lantern Festival used the copy in /mnt/backup/Archive, checked "
                            "100 %; deleted its 12 files (4.25 GB) from /mnt/media/Archive"));
    copy.kept = 2;
    copy.stayed = 1;
    QCOMPARE(CopyJournal::used(copy),
             QStringLiteral("move: Lantern Festival used the copy in /mnt/backup/Archive, checked "
                            "100 %; deleted its 12 files (4.25 GB) from /mnt/media/Archive; kept 2 "
                            "no torrent owns; 1 stayed, its size changed since the move was "
                            "checked"));
}

void TestCopyJournal::usedAndKept()
{
    CopyJournal::Used copy = lantern();
    copy.sharedWith = {QStringLiteral("Night Market")};
    QCOMPARE(CopyJournal::used(copy),
             QStringLiteral("move: Lantern Festival used the copy in /mnt/backup/Archive, checked "
                            "100 %; its copy in /mnt/media/Archive stays: Night Market seeds it"));
    copy.sharedWith.clear();
    copy.keptAsAsked = true;
    QCOMPARE(CopyJournal::used(copy),
             QStringLiteral("move: Lantern Festival used the copy in /mnt/backup/Archive, checked "
                            "100 %; its copy in /mnt/media/Archive kept, as asked"));
    copy.keptAsAsked = false;
    copy.refused = QStringLiteral("omaseed can't see that disk from here");
    QCOMPARE(CopyJournal::used(copy),
             QStringLiteral("move: Lantern Festival used the copy in /mnt/backup/Archive, checked "
                            "100 %; its copy in /mnt/media/Archive stays: omaseed can't see that "
                            "disk from here"));
    // Nothing went: its files were gone already, or each stayed.
    copy.refused.clear();
    copy.filesDeleted = 0;
    copy.bytesDeleted = 0;
    copy.stayed = 1;
    QCOMPARE(CopyJournal::used(copy),
             QStringLiteral("move: Lantern Festival used the copy in /mnt/backup/Archive, checked "
                            "100 %; nothing deleted from /mnt/media/Archive; 1 stayed, its size "
                            "changed since the move was checked"));
}

void TestCopyJournal::checkedShort()
{
    QCOMPARE(CopyJournal::checkedShort(QStringLiteral("Coastal Birdsong"),
                                       QStringLiteral("/mnt/backup/Archive"),
                                       QStringLiteral("/mnt/media/Archive"),
                                       96),
             QStringLiteral("move: Coastal Birdsong: the copy in /mnt/backup/Archive checked 96 %; "
                            "pointed back at /mnt/media/Archive; both kept"));
    QCOMPARE(CopyJournal::checkedShort(QStringLiteral("Coastal Birdsong"),
                                       QStringLiteral("/mnt/backup/Archive"),
                                       QStringLiteral("/mnt/media/Archive"),
                                       -1),
             QStringLiteral("move: Coastal Birdsong: the copy in /mnt/backup/Archive didn't "
                            "check; pointed back at /mnt/media/Archive; both kept"));
    QCOMPARE(
        CopyJournal::stuckShort(QStringLiteral("Coastal Birdsong"),
                                QStringLiteral("/mnt/backup/Archive"),
                                QStringLiteral("/mnt/media/Archive"),
                                30),
        QStringLiteral("move: Coastal Birdsong: the copy in /mnt/backup/Archive was still "
                       "checking after 30 min; pointed back at /mnt/media/Archive; both kept"));
}

QTEST_GUILESS_MAIN(TestCopyJournal)
#include "tst_copyjournal.moc"
