#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

namespace omaseed::core {

/// A main-thread stall probe for walks (#314, #323): with `OMASEED_STALL_LOG=FILE` set, a
/// timer on the thread it lives on ticks every 20 ms and measures the gap with a monotonic
/// clock; every gap over `OMASEED_STALL_MS` (default 200) appends one line to FILE:
///
///     stall 412 ms at 15230 ms · sync
///
/// the gap, the ms since the probe started (when the gap ended), and what code marked with
/// note() during it, if anything. Unset, nothing is made: no timer, no cost (note() is one
/// load of a flag).
class StallProbe : public QObject
{
    Q_OBJECT

public:
    static constexpr int kTickMs = 20;
    static constexpr int kDefaultThresholdMs = 200;

    StallProbe(const QString &file, int thresholdMs, QObject *parent = nullptr);
    ~StallProbe() override;

    /// A probe for OMASEED_STALL_LOG (and OMASEED_STALL_MS), or nullptr when it is unset.
    static StallProbe *fromEnvironment(QObject *parent = nullptr);

    /// Marks what the thread is doing, for the next stall line (`what` a string literal).
    /// Several marks in one gap are written in order, each once.
    static void note(const char *what);

    int thresholdMs() const { return m_thresholdMs; }

private:
    void tick();

    QString m_file;
    int m_thresholdMs;
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
};

} // namespace omaseed::core
