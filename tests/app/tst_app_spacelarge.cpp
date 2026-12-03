// #314: Space on a large library. Opening it, and every poll while it is open, must hand the
// event loop back quickly: the window froze for 10+ s on a real library of ~3,500 torrents.
// The whole window (MainView) on a 10,000-torrent demo library spread over a few hundred
// folders, offscreen; a heartbeat timer measures the longest the event loop was held.

#include "integration/Theme.hpp"
#include "integration/ThemeReader.hpp"
#include "ui/app/App.hpp"
#include "ui/app/DemoData.hpp"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTimer>
#include <QtTest>

#include <algorithm>
#include <memory>

using omaseed::app::App;

namespace {

/// OMASEED_SPACE_TORRENTS overrides it, to see how a pass scales.
const int kTorrents = qEnvironmentVariableIntValue("OMASEED_SPACE_TORRENTS") > 0
                          ? qEnvironmentVariableIntValue("OMASEED_SPACE_TORRENTS")
                          : 10000;
constexpr int kFolders = 300;
/// What CI may take, generously: the target is ~200 ms on a desk machine, Debug.
constexpr qint64 kStallBoundMs = 1500;

/// The longest the event loop was held while `step` ran and the next `settleMs` passed.
class Heartbeat
{
public:
    Heartbeat()
    {
        m_timer.setInterval(2);
        QObject::connect(&m_timer, &QTimer::timeout, [this] { beat(); });
    }

    qint64 measure(const std::function<void()> &step, int settleMs = 400)
    {
        m_worst = 0;
        m_clock.start();
        m_last = 0;
        m_timer.start();
        step();
        beat(); // a synchronous step counts whole
        QTest::qWait(settleMs);
        m_timer.stop();
        return m_worst;
    }

private:
    void beat()
    {
        const qint64 now = m_clock.elapsed();
        m_worst = std::max(m_worst, now - m_last);
        m_last = now;
    }

    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
    qint64 m_worst = 0;
};

/// The demo library, its torrents spread over `kFolders` folders, the first ones the fullest
/// (a real library's few big folders and long tail), sizes from a few MB to tens of GB.
QJsonObject library()
{
    QJsonObject data = omaseed::app::DemoData::maindata(kTorrents);
    QJsonObject torrents = data.value(QStringLiteral("torrents")).toObject();
    QJsonObject spread;
    int i = 0;
    for (auto it = torrents.constBegin(); it != torrents.constEnd(); ++it, ++i) {
        QJsonObject row = it.value().toObject();
        // i % (1 + i % kFolders) leans towards the low folders.
        const int folder = (i * 7919) % (1 + (i % kFolders));
        const QString path =
            QStringLiteral("/data/library/folder-%1").arg(folder, 3, 10, QLatin1Char('0'));
        const qint64 size = qint64(1 + (i * 104729) % 4000) * 1024 * 1024 * (1 + i % 7);
        row.insert(QStringLiteral("save_path"), path);
        row.insert(QStringLiteral("content_path"),
                   path + QLatin1Char('/') + row.value(QStringLiteral("name")).toString());
        row.insert(QStringLiteral("size"), size);
        row.insert(QStringLiteral("total_size"), size);
        spread.insert(it.key(), row);
    }
    data.insert(QStringLiteral("torrents"), spread);
    return data;
}

/// A poll: every 7th torrent's speeds and seeds change (scattered rows, as a real poll's).
QJsonObject poll(const QJsonObject &full, int rid, int tick)
{
    QJsonObject torrents;
    const QJsonObject all = full.value(QStringLiteral("torrents")).toObject();
    int i = 0;
    for (auto it = all.constBegin(); it != all.constEnd(); ++it, ++i) {
        if (i % 7 != tick % 7)
            continue;
        torrents.insert(it.key(),
                        QJsonObject{{QStringLiteral("upspeed"), 1000 + tick * 13 + i},
                                    {QStringLiteral("num_complete"), (i + tick) % 40}});
    }
    return QJsonObject{{QStringLiteral("full_update"), false},
                       {QStringLiteral("rid"), rid},
                       {QStringLiteral("torrents"), torrents}};
}

/// The blocks the map has made, in its `spaceMap`.
QList<QQuickItem *> blocksOf(const QQuickItem *space)
{
    QList<QQuickItem *> blocks;
    const auto *map = space->findChild<QQuickItem *>(QStringLiteral("spaceMap"));
    for (QQuickItem *item : map != nullptr ? map->childItems() : QList<QQuickItem *>()) {
        if (item->objectName().startsWith(QLatin1String("spaceTile_")))
            blocks.append(item);
    }
    return blocks;
}

} // namespace

class TestAppSpaceLarge : public QObject
{
    Q_OBJECT

private slots:
    void spaceNeverHoldsTheWindow();
};

void TestAppSpaceLarge::spaceNeverHoldsTheWindow()
{
    omaseed::integration::ThemeReader reader;
    omaseed::integration::Theme::setDefaultReader(&reader);
    App app;
    App::setDefaultInstance(&app);
    const QJsonObject full = library();
    app.applyDemoData(full);
    QCOMPARE(app.filtered()->rowCount(), kTorrents);

    QQuickView view;
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(1360, 820);
    view.loadFromModule("Omaseed.Views", "MainView");
    QVERIFY2(view.status() == QQuickView::Ready,
             qPrintable(view.errors().isEmpty() ? QString() : view.errors().first().toString()));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    Heartbeat heartbeat;
    // Long enough for every block to be made: a batch a turn (#314).
    const qint64 open =
        heartbeat.measure([&app] { app.setDisplay(QStringLiteral("space")); }, 1500);
    QCOMPARE(app.filtered()->groupBy(), omaseed::core::TorrentFilterModel::BySpace);
    auto *space = view.rootObject()->property("librarySpace").value<QQuickItem *>();
    QVERIFY(space != nullptr);
    QVERIFY(space->isVisible());
    // The map is drawn: blocks, and the specks' line.
    const QVariantMap layout = space->property("layout").toMap();
    QVERIFY(!layout.value(QStringLiteral("tiles")).toList().isEmpty());
    QVERIFY(!layout.value(QStringLiteral("chips")).toList().isEmpty());
    QCOMPARE(layout.value(QStringLiteral("count")).toInt(), kTorrents);
    const int tiles = int(layout.value(QStringLiteral("tiles")).toList().size());
    QTRY_COMPARE(blocksOf(space).size(), tiles);
    const QPointer<QQuickItem> block = blocksOf(space).first();
    QVERIFY(block != nullptr);

    qint64 worstPoll = 0;
    for (int tick = 0; tick < 5; ++tick) {
        const QJsonObject diff = poll(full, 2 + tick, tick);
        const qint64 held = heartbeat.measure([&app, &diff] { app.applyDemoData(diff); }, 200);
        worstPoll = std::max(worstPoll, held);
    }
    // No size moved: the blocks were kept, not made again.
    QVERIFY(!block.isNull());
    QCOMPARE(blocksOf(space).size(), tiles);
    const qint64 close = heartbeat.measure([&app] { app.setDisplay(QStringLiteral("table")); });

    qInfo("space on %d torrents in %d folders: open held the loop %lld ms, a poll %lld ms, "
          "leaving %lld ms",
          kTorrents,
          kFolders,
          open,
          worstPoll,
          close);
    QVERIFY2(open < kStallBoundMs, qPrintable(QStringLiteral("open held %1 ms").arg(open)));
    QVERIFY2(worstPoll < kStallBoundMs,
             qPrintable(QStringLiteral("a poll held %1 ms").arg(worstPoll)));
    QVERIFY2(close < kStallBoundMs, qPrintable(QStringLiteral("leaving held %1 ms").arg(close)));
    App::setDefaultInstance(nullptr);
}

QTEST_MAIN(TestAppSpaceLarge)
#include "tst_app_spacelarge.moc"
