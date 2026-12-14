// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 75D (docs/commands/batch75_leftover_fixes.md): time limits in tests that hold while other builds load the
// machine. One helper for every timed check (the core tests and the panel tests):
//
//   testing::Stopwatch w;            // started here
//   ... the work ...
//   CHECK(w.within(2));              // 2 s on an idle machine
//
// within() compares the time the work itself took, the less of the wall time and this process's CPU time (a thread
// waiting for a core while three builds run is not counted; a run on several threads is measured by the wall), with
// the idle limit stretched by the machine's load (loadFactor(): load average over cores, read at the start and the
// end). A runaway still fails: its CPU time grows too. DNURBS_TEST_TIME_SCALE=x sets the factor (1: idle limits).
//
// Prefer a deterministic trigger where the behaviour is what is tested (a node that gives up: give it a limit only
// the slow part can reach), or a comparison with the same work in the same process; these are for "it is quick".
//
// Card 56A (docs/commands/batch56_plan.md): speed is measured, not asserted, in the everyday run. Unless
// DNURBS_BENCH=1 (the opt-in bench run: `ninja bench`, tools/bench/run_bench.sh), every limit here is only a guard
// against a runaway: four times the idle limit, still stretched by the load. With DNURBS_BENCH=1 the idle limit holds
// (stretched by the load as before). Waiting for something to happen is not timed at all: wait on the event itself
// (tests/panel/panel_wait.h for windows), with a cap only to end a run that is stuck.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <thread>
#include <unistd.h>

#include <stdlib.h>  // getloadavg

namespace testing {

// How many times slower than idle the machine may be now: past the cores, a CPU-bound thread gets about cores / load of
// a core, and on a loaded machine it is more often on a slower core; with headroom (1.5), at least 1, at most 8.
inline double loadFactor()
{
    if (const char* s = std::getenv("DNURBS_TEST_TIME_SCALE")) {
        const double f = std::atof(s);
        if (f > 0) return f;
    }
    double avg[1] = {0};
    if (getloadavg(avg, 1) != 1) return 1;
    const double cores = std::max(1u, std::thread::hardware_concurrency());
    return std::clamp(1.5 * avg[0] / cores, 1.0, 8.0);
}

// Card 56A: the opt-in bench run (DNURBS_BENCH=1): limits are the idle machine's; otherwise they are runaway guards.
inline bool benchRun()
{
    const char* s = std::getenv("DNURBS_BENCH");
    return s && *s && *s != '0';
}
inline double guardFactor() { return benchRun() ? 1.0 : 4.0; }

// An idle machine's limit in seconds, stretched by the load now (and, outside the bench run, the runaway guard's 4).
inline double loadScaled(double idleSeconds) { return idleSeconds * loadFactor() * guardFactor(); }

// This thread's CPU time, seconds (card 56A: how long the window's own thread worked, not counting waiting for a core).
inline double threadCpuSeconds()
{
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

// This process's CPU time (every thread), seconds.
inline double processCpuSeconds()
{
    timespec t{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

struct Stopwatch {
    std::chrono::steady_clock::time_point wall0 = std::chrono::steady_clock::now();
    double cpu0 = processCpuSeconds();
    double load0 = loadFactor();

    void restart() { *this = Stopwatch(); }
    double wall() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - wall0).count(); }
    double cpu() const { return processCpuSeconds() - cpu0; }
    // The time the work took, not counting waiting for a core.
    double work() const { return std::min(wall(), cpu()); }
    // The factor for this run: the load at its start or at its end, whichever is higher.
    double factor() const { return std::max(load0, loadFactor()); }
    double limit(double idleSeconds) const { return idleSeconds * factor() * guardFactor(); }
    // Within an idle machine's limit, stretched by the load; says so when it is not.
    bool within(double idleSeconds, const char* what = nullptr) const
    {
        const double w = wall(), c = cpu(), f = factor() * guardFactor();
        const bool ok = std::min(w, c) <= idleSeconds * f;
        if (!ok || benchRun())
            std::printf("  %s%s%s: %.2f s wall, %.2f s CPU, limit %.2f s (idle %.2f s x load factor %.2f%s)\n", ok ? "bench" : "slow", what ? " " : "",
                        what ? what : "", w, c, idleSeconds * f, idleSeconds, factor(), benchRun() ? "" : " x guard 4");
        return ok;
    }
};

// Card 56A: a temporary folder for this test process alone (two runs side by side no longer clear each other's fixed
// folders under the temporary folder): <the temporary folder>/sf_tests_<pid>, made, and TMPDIR pointed at it (the
// fuzz children and anything else started inherit it). DNURBS_KEEP_TMP=1 keeps it at the end.
inline std::filesystem::path ownTempFolder()
{
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    const std::filesystem::path own = (ec ? std::filesystem::path("/tmp") : base) / ("sf_tests_" + std::to_string(::getpid()));
    std::filesystem::create_directories(own, ec);
    if (ec) return {};
    ::setenv("TMPDIR", (own.string() + "/").c_str(), 1);
#ifdef _WIN32  // the temporary folder there
    ::setenv("TMP", own.string().c_str(), 1);
    ::setenv("TEMP", own.string().c_str(), 1);
#endif
    return own;
}

inline void removeOwnTempFolder(const std::filesystem::path& own)
{
    if (own.empty() || std::getenv("DNURBS_KEEP_TMP")) return;
    std::error_code ec;
    std::filesystem::remove_all(own, ec);
}

}  // namespace testing
