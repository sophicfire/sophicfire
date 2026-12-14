// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 56A (docs/commands/batch56_plan.md): waiting in the panel tests on what is awaited, not on a wall-clock budget.
//
//   panelwait::until(done, busy)   lets events through until done() holds. While busy() says the work is still going
//                                  (a builder thread alive, a preview running) it keeps waiting, however loaded the
//                                  machine; it gives up only when nothing is going on any more, or past a stuck-run cap
//                                  (10 minutes: a hang, not a slow machine).
//   longestCpuMs                   the longest stretch the window's own thread worked inside one event (thread CPU
//                                  time: how long the window could not answer because of its own work; waiting for a core
//                                  on a loaded machine is not counted). "The window answered all the while" is checked
//                                  on that.
#include <QApplication>
#include <QElapsedTimer>

#include <algorithm>
#include <functional>

#include "../timing.h"

namespace panelwait {

struct Result {
    bool done = false;
    qint64 wallMs = 0;
    double longestCpuMs = 0;   // the window's thread, one event at most
    qint64 longestWallMs = 0;  // the same in wall time (printed: on an idle machine about the same)
};

inline Result until(const std::function<bool()>& done, const std::function<bool()>& busy = {}, qint64 stuckMs = 600000)
{
    Result r;
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < stuckMs) {
        if (busy && !busy()) {
            // Nothing going on: give the last events a moment, then decide.
            for (int i = 0; i < 20 && !done(); ++i) QApplication::processEvents(QEventLoop::AllEvents, 10);
            break;
        }
        QElapsedTimer one;
        one.start();
        const double c0 = testing::threadCpuSeconds();
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        r.longestCpuMs = std::max(r.longestCpuMs, 1000 * (testing::threadCpuSeconds() - c0));
        r.longestWallMs = std::max(r.longestWallMs, one.elapsed());
    }
    QApplication::processEvents();
    r.done = done();
    r.wallMs = t.elapsed();
    return r;
}

// How long the window's own thread worked on `f` (milliseconds of its CPU time): for "it hands the work to a thread
// and comes back at once".
inline double cpuMsOf(const std::function<void()>& f)
{
    const double c0 = testing::threadCpuSeconds();
    f();
    return 1000 * (testing::threadCpuSeconds() - c0);
}

}  // namespace panelwait
