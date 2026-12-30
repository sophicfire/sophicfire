// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Linux only: a test program that crashes says where, in one line (tests/windows/run_tests.py writes it down).
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

namespace testing {
inline void onCrash(int sig)
{
    static char line[8192];
    size_t n = size_t(std::snprintf(line, sizeof line, "\nCRASH signal %d from", sig));
    void* frames[40];
    const int count = backtrace(frames, 40);
    for (int i = 2; i < count && n < sizeof line - 300; ++i) {  // 0 and 1: this and the signal's own
        Dl_info at{};
        const char* name = dladdr(frames[i], &at) && at.dli_sname ? at.dli_sname : "?";
        n += size_t(std::snprintf(line + n, 240, " %s", name));
        n = strnlen(line, sizeof line);
    }
    line[n++] = '\n';
    std::fflush(stdout);
    if (write(STDOUT_FILENO, line, n) < 0) {}
    signal(sig, SIG_DFL);
    raise(sig);
}

// On a stack of its own, so an overflow of the program's is said too.
inline void sayCrashes()
{
    static char own[1 << 17];
    stack_t s{};
    s.ss_sp = own;
    s.ss_size = sizeof own;
    sigaltstack(&s, nullptr);
    void* first[1];
    backtrace(first, 1);  // loads what it needs now, not in the crash
    struct sigaction a{};
    a.sa_handler = onCrash;
    a.sa_flags = SA_ONSTACK | SA_RESETHAND;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &a, nullptr);
}
}  // namespace testing
