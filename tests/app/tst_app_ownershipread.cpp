// #346: OwnershipRead always answers. A client that goes away while file lists are in flight
// drops their replies unanswered; the read then calls back with a failure (the delete says
// "the server went away: nothing deleted"), and a read with no client fails at once.
#include "core/TorrentModel.hpp"
#include "core/engines/TorrentPatch.hpp"
#include "core/engines/qbt/QbtEngine.hpp"
#include "ui/app/OwnershipRead.hpp"

#include "FakeHttp.hpp"

#include <QPointer>
#include <QTest>

#include <memory>
#include <optional>

using fakehttp::FakeServer;
using omaseed::app::OwnershipRead;
using omaseed::core::QbtEngine;
using omaseed::core::TorrentModel;
using omaseed::core::TorrentPatch;

class TestAppOwnershipRead : public QObject
{
    Q_OBJECT

private slots:
    void aClientGoneMidReadFails();
    void noClientFails();
    void nothingToReadIsAnswered();
};

void TestAppOwnershipRead::aClientGoneMidReadFails()
{
    TorrentModel model;
    model.applyFullUpdate(
        {TorrentPatch(QStringLiteral("aaaa")), TorrentPatch(QStringLiteral("bbbb"))});
    FakeServer server;
    server.hold = true; // the lists never come back
    QPointer<QbtEngine> client = new QbtEngine;
    client->setBaseUrl(server.url());
    auto read = std::make_shared<OwnershipRead>(&model, QHash<QString, QStringList>());
    std::optional<bool> answer;
    int answers = 0;
    OwnershipRead::fill(read,
                        client.data(),
                        this,
                        {QStringLiteral("aaaa"), QStringLiteral("bbbb")},
                        [&answer, &answers](bool ok) {
                            answer = ok;
                            ++answers;
                        });
    QTRY_VERIFY(server.heldCount() > 0);
    QVERIFY(!answer);
    delete client.data();
    QTRY_VERIFY(answer.has_value());
    QCOMPARE(*answer, false);
    server.release();
    QTest::qWait(50);
    QCOMPARE(answers, 1);
}

void TestAppOwnershipRead::noClientFails()
{
    TorrentModel model;
    model.applyFullUpdate({TorrentPatch(QStringLiteral("aaaa"))});
    auto read = std::make_shared<OwnershipRead>(&model, QHash<QString, QStringList>());
    std::optional<bool> answer;
    OwnershipRead::fill(
        read, nullptr, this, {QStringLiteral("aaaa")}, [&answer](bool ok) { answer = ok; });
    QVERIFY(answer.has_value());
    QCOMPARE(*answer, false);
}

void TestAppOwnershipRead::nothingToReadIsAnswered()
{
    TorrentModel model;
    auto read = std::make_shared<OwnershipRead>(&model, QHash<QString, QStringList>());
    std::optional<bool> answer;
    OwnershipRead::fill(
        read, nullptr, this, {QStringLiteral("zzzz")}, [&answer](bool ok) { answer = ok; });
    QVERIFY(answer.has_value());
    QCOMPARE(*answer, true);
}

QTEST_GUILESS_MAIN(TestAppOwnershipRead)
#include "tst_app_ownershipread.moc"
