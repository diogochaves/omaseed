#include "core/StallProbe.hpp"

#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <memory>

using omaseed::core::StallProbe;

class TestStallProbe : public QObject
{
    Q_OBJECT

private:
    static QStringList lines(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    }

    /// Lets the event loop run for `ms` (the probe ticks freely).
    static void spin(int ms)
    {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms)
            QTest::qWait(5);
    }

private slots:
    void unsetMakesNothing()
    {
        qunsetenv("OMASEED_STALL_LOG");
        const std::unique_ptr<StallProbe> probe(StallProbe::fromEnvironment());
        QVERIFY(!probe);
        StallProbe::note("ignored"); // no probe: a no-op
    }

    void environmentPicksFileAndThreshold()
    {
        qputenv("OMASEED_STALL_LOG", "/nonexistent/stalls.log");
        qputenv("OMASEED_STALL_MS", "350");
        std::unique_ptr<StallProbe> probe(StallProbe::fromEnvironment());
        QVERIFY(probe);
        QCOMPARE(probe->thresholdMs(), 350);
        probe.reset();
        qunsetenv("OMASEED_STALL_MS");
        probe.reset(StallProbe::fromEnvironment());
        QCOMPARE(probe->thresholdMs(), StallProbe::kDefaultThresholdMs);
        qunsetenv("OMASEED_STALL_LOG");
    }

    void blockedLoopWritesOneLine()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("stalls.log"));
        StallProbe probe(path, 200);
        spin(100); // ticking, nothing over the threshold

        StallProbe::note("sync");
        StallProbe::note("plan");
        StallProbe::note("sync"); // once
        QThread::msleep(300);     // the loop held
        spin(100);

        const QStringList written = lines(path);
        QCOMPARE(written.size(), 1);
        const QRegularExpression shape(
            QStringLiteral("^stall (\\d+) ms at (\\d+) ms · sync, plan$"));
        const QRegularExpressionMatch match = shape.match(written.constFirst());
        QVERIFY2(match.hasMatch(), qPrintable(written.constFirst()));
        const int ms = match.captured(1).toInt();
        QVERIFY2(ms >= 300 && ms < 1000, qPrintable(written.constFirst()));
        QVERIFY(match.captured(2).toInt() >= ms);
    }

    void spansAreTimed()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("stalls.log"));
        StallProbe probe(path, 200);
        spin(50);
        {
            const StallProbe::Span quick("quick"); // under kSpanMinMs: not written
        }
        {
            const StallProbe::Span slow("slow");
            QThread::msleep(260);
        }
        spin(100);
        const QStringList written = lines(path);
        QCOMPARE(written.size(), 1);
        const QRegularExpression shape(
            QStringLiteral("^stall \\d+ ms at \\d+ ms · slow (\\d+) ms$"));
        const QRegularExpressionMatch match = shape.match(written.constFirst());
        QVERIFY2(match.hasMatch(), qPrintable(written.constFirst()));
        QVERIFY(match.captured(1).toInt() >= 260);
    }

    void belowThresholdWritesNothing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("stalls.log"));
        StallProbe probe(path, 200);
        spin(50);
        StallProbe::note("sync");
        QThread::msleep(120);
        spin(100);
        QVERIFY(!QFile::exists(path));
    }
};

QTEST_GUILESS_MAIN(TestStallProbe)
#include "tst_stallprobe.moc"
