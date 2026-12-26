// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Giving up long geometry work part way (docs/commands/node_editor_gh.md, card N-A): a node's time limit, Stop, or too
// much memory. Whoever starts the work opens an InterruptScope on its thread; long loops deep in the geometry code ask
// interrupted() now and then and stop early (their result is then thrown away by whoever opened the scope). With no
// scope open, interrupted() is always false, so commands run as before.

#include <atomic>
#include <chrono>
#include <string>

namespace dn {

enum class InterruptReason { None, Time, Cancel, Memory };

class InterruptScope {
public:
    using Clock = std::chrono::steady_clock;
    // Gives up at `deadline` (Clock::time_point::max(): never), when `*cancel` turns true (null: never) or when the
    // process uses more than `memoryMB` (0: no limit; looked at about every 50 ms).
    InterruptScope(Clock::time_point deadline, const std::atomic<bool>* cancel, double memoryMB = 0);
    ~InterruptScope();
    InterruptScope(const InterruptScope&) = delete;
    InterruptScope& operator=(const InterruptScope&) = delete;
    // Why it gave up (None: it has not).
    InterruptReason reason() const { return m_reason; }

private:
    friend bool interrupted();
    Clock::time_point m_deadline;
    const std::atomic<bool>* m_cancel;
    double m_memoryMB;
    Clock::time_point m_memoryAt{};
    InterruptReason m_reason = InterruptReason::None;
    InterruptScope* m_outer;
};

// True once the innermost scope open on this thread has given up (and from then on). Cheap: call it in long loops.
bool interrupted();

// True while a scope is open on this thread: the work is someone's step with a time limit (a form language's move, a node
// graph's run). The limit is looked at on this thread alone, so work handed to another thread runs without it: a command
// that computes in the background for a person watching does its work here instead while this is true.
bool interruptScopeOpen();
// The memory this process uses now, in MB (macOS: its footprint, as Activity Monitor's Memory column; 0 when unknown).
double processMemoryMB();
// The machine's memory in MB (0 when unknown).
double physicalMemoryMB();
// 2026-12-23: how much memory a headless Sophicfire (one an AI client runs, nobody at it) may use before it is stopped,
// in MB: three quarters of the machine's memory, 4 GB at the least. DNURBS_HEADLESS_MEMORY_MB sets another (0: no
// limit). One such Sophicfire, left without its client in the middle of a command, grew to 129 GB on a 24 GB machine
// and filled its swap: every program on it slowed to a crawl.
double headlessMemoryLimitMB();
// 2026-12-25: a headless Sophicfire near its memory limit asks the work under way to stop before the limit ends the
// process (and the model with it): from then on interrupted() is true in every open scope (reason Memory), and a
// command that shows its progress is stopped at its next step (MainWindow::showProgress). Asked by the thread that
// watches the memory; read and cleared on the main thread when the request under way has been answered.
void askMemoryStop(double usedMB);
bool memoryStopAsked();
double memoryStopUsedMB();  // what was in use when it was asked (0: not asked)
void clearMemoryStop();
// Gives memory freed but still held by the allocator back to the system (after a node stopped by a limit dropped what it
// made); nothing where that cannot be done.
void releaseFreeMemory();

}  // namespace dn
