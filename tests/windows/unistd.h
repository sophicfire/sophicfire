// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Windows only (on the tests' include path there): the POSIX calls the tests use.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include <direct.h>
#include <io.h>
#include <process.h>

#include "core/WinPosix.h"

inline int setenv(const char* name, const char* value, int) { return _putenv_s(name, value); }
inline int unsetenv(const char* name) { return _putenv_s(name, ""); }
inline FILE* popen(const char* cmd, const char* mode) { return _popen(cmd, mode); }
inline int pclose(FILE* f) { return (_pclose(f) & 0xff) << 8; }
inline char* mkdtemp(char* name) { return _mktemp_s(name, std::strlen(name) + 1) == 0 && _mkdir(name) == 0 ? name : nullptr; }
inline int getloadavg(double*, int) { return -1; }  // not kept by Windows

#ifndef CLOCK_PROCESS_CPUTIME_ID
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
#endif
// The process's time for both (a thread's alone is only used for the bench run's figures).
inline int clock_gettime(int, timespec* t)
{
    const double s = dn::winposix::cpuSeconds(_getpid());
    t->tv_sec = time_t(s);
    t->tv_nsec = long((s - double(time_t(s))) * 1e9);
    return 0;
}

inline int usleep(unsigned us) { return dn::winposix::usleep(us); }
inline int kill(pid_t pid, int sig) { return dn::winposix::kill(pid, sig); }
