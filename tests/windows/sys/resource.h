// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "../unistd.h"
#define RUSAGE_SELF 0
#define RUSAGE_CHILDREN -1
struct rusage {
    long long ru_maxrss;
};
inline int getrusage(int, rusage* u)
{
    u->ru_maxrss = (long long)(dn::winposix::residentBytes());
    return 0;
}
