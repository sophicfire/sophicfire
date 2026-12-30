// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Linux only: where the running test program is, for the tests that start themselves again.
#include <unistd.h>

#include <cstdint>
inline int _NSGetExecutablePath(char* path, uint32_t* size)
{
    const ssize_t n = readlink("/proc/self/exe", path, *size - 1);
    if (n <= 0) return -1;
    path[n] = 0;
    return 0;
}
