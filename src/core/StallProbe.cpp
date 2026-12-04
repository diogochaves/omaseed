#include "core/StallProbe.hpp"

#include <QFile>

#include <array>
#include <atomic>
#include <cstring>

namespace omaseed::core {

namespace {

// One probe at a time (the app's); note() is a no-op without it.
std::atomic<bool> g_active{false};
// The marks since the last tick: a few literals, kept in order, each once.
std::array<const char *, 6> g_notes{};
int g_noteCount = 0;

} // namespace

StallProbe::StallProbe(const QString &file, int thresholdMs, QObject *parent)
    : QObject(parent)
    , m_file(file)
    , m_thresholdMs(thresholdMs > 0 ? thresholdMs : kDefaultThresholdMs)
{
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &StallProbe::tick);
    m_clock.start();
    m_last = 0;
    g_noteCount = 0;
    g_active.store(true, std::memory_order_relaxed);
    m_timer.start();
}

StallProbe::~StallProbe()
{
    g_active.store(false, std::memory_order_relaxed);
    g_noteCount = 0;
}

StallProbe *StallProbe::fromEnvironment(QObject *parent)
{
    const QString file = qEnvironmentVariable("OMASEED_STALL_LOG");
    if (file.isEmpty())
        return nullptr;
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("OMASEED_STALL_MS", &ok);
    return new StallProbe(file, ok ? ms : kDefaultThresholdMs, parent);
}

void StallProbe::note(const char *what)
{
    if (!g_active.load(std::memory_order_relaxed) || what == nullptr)
        return;
    for (int i = 0; i < g_noteCount; ++i) {
        if (g_notes[i] == what || std::strcmp(g_notes[i], what) == 0)
            return;
    }
    if (g_noteCount < int(g_notes.size()))
        g_notes[g_noteCount++] = what;
}

void StallProbe::tick()
{
    const qint64 now = m_clock.elapsed();
    const qint64 gap = now - m_last;
    m_last = now;
    if (gap > m_thresholdMs) {
        QByteArray line =
            "stall " + QByteArray::number(gap) + " ms at " + QByteArray::number(now) + " ms";
        for (int i = 0; i < g_noteCount; ++i)
            line += (i == 0 ? " · " : ", ") + QByteArray(g_notes[i]);
        line += '\n';
        QFile out(m_file);
        if (out.open(QIODevice::WriteOnly | QIODevice::Append))
            out.write(line);
    }
    g_noteCount = 0;
}

} // namespace omaseed::core
