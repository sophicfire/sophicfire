// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 56D (docs/commands/batch56_plan.md): where start-up time goes. DNURBS_STARTUP_TRACE=1 prints one line a step to
// stderr, "startup <ms since the program began> <+ms since the last mark> <step>", from main() to the first frame a
// viewport draws and the control channel listening. Off: one getenv, once.
#include <cstdio>
#include <cstdlib>

#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>
#elif defined(__linux__)
#include <cstring>
#include <time.h>
#include <unistd.h>
#elif defined(_WIN32)
#include "core/WinPosix.h"
#endif

namespace dn {

inline bool startupTraceOn()
{
    static const bool on = [] {
        const char* s = std::getenv("DNURBS_STARTUP_TRACE");
        return s && *s && *s != '0';
    }();
    return on;
}

// How long the process has been alive (the kernel's start time), ms; negative when it cannot be read.
inline double processAgeMs()
{
#ifdef __APPLE__
    kinfo_proc info{};
    size_t size = sizeof info;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return -1;
    timeval now{};
    gettimeofday(&now, nullptr);
    const timeval& s = info.kp_proc.p_starttime;
    return (double(now.tv_sec - s.tv_sec) * 1000.0) + double(now.tv_usec - s.tv_usec) / 1000.0;
#elif defined(__linux__)
    // The 22nd word of /proc/self/stat, counted after the name in brackets: when it began, in ticks since the start-up.
    char line[1024] = {};
    if (FILE* f = std::fopen("/proc/self/stat", "r")) {
        if (!std::fgets(line, sizeof line, f)) line[0] = 0;
        std::fclose(f);
    }
    const char* p = std::strrchr(line, ')');
    unsigned long long began = 0;
    timespec up{};
    if (!p || std::sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &began) != 1 ||
        clock_gettime(CLOCK_BOOTTIME, &up) != 0)
        return -1;
    return double(up.tv_sec) * 1000.0 + double(up.tv_nsec) / 1e6 - double(began) * 1000.0 / double(sysconf(_SC_CLK_TCK));
#elif defined(_WIN32)
    return winposix::processAgeMs();
#else
    return -1;
#endif
}

// Times are since the process began (loading the program and its libraries, static set-up, then main()).
inline void startupMark(const char* step)
{
    if (!startupTraceOn()) return;
    static double last = 0;
    const double total = processAgeMs();
    std::fprintf(stderr, "startup %8.1f ms  +%7.1f  %s\n", total, total - last, step);
    std::fflush(stderr);
    last = total;
}

}  // namespace dn
