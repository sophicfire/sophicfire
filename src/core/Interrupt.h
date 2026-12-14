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
// The memory this process uses now, in MB (macOS: its footprint, as Activity Monitor's Memory column; 0 when unknown).
double processMemoryMB();
// Gives memory freed but still held by the allocator back to the system (after a node stopped by a limit dropped what it
// made); nothing where that cannot be done.
void releaseFreeMemory();

}  // namespace dn
