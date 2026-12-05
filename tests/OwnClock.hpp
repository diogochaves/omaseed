#pragma once

// OwnClock — a clock for the stall limits (#323, #355) that a busy machine does not move.
//
// The limits guard against the 1–2 s freezes of #323, and wall time catches those. But on a
// loaded machine (a full `ctest -j4` beside compiles) the thread also waits for a CPU, and a
// 100 ms piece of work read 330–450 ms of wall time. This clock is wall time minus the time
// the calling thread spent runnable but waiting for a CPU (the kernel's run-queue wait,
// /proc/thread-self/schedstat's second field). What is left is the thread running or blocked
// of its own accord: a busy loop and a sleep both still count, so a freeze still fails, and
// only the load is taken out. Where schedstat can't be read (a kernel without
// CONFIG_SCHED_INFO) it is plain wall time, as before.
//
// Read it on the thread whose stalls are measured (the GUI thread here): the wait is that
// thread's alone.

#include <QElapsedTimer>

#include <cstdio>

namespace ownclock {

/// Nanoseconds the calling thread has waited for a CPU since it started, or 0 when unknown.
inline long long runQueueWaitNs()
{
    std::FILE *file = std::fopen("/proc/thread-self/schedstat", "r");
    if (!file)
        return 0;
    unsigned long long running = 0;
    unsigned long long waiting = 0;
    const int read = std::fscanf(file, "%llu %llu", &running, &waiting);
    std::fclose(file);
    return read == 2 ? static_cast<long long>(waiting) : 0;
}

/// Milliseconds on this clock for the calling thread: only the difference of two readings on
/// the same thread means anything (it never decreases: the wait grows no faster than the wall).
inline double nowMs()
{
    static QElapsedTimer wall = [] {
        QElapsedTimer timer;
        timer.start();
        return timer;
    }();
    return static_cast<double>(wall.nsecsElapsed() - runQueueWaitNs()) / 1e6;
}

} // namespace ownclock
