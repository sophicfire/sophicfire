// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Interrupt.h"

#include <algorithm>
#include <cstdlib>

#if defined(__APPLE__)
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <cstdio>
#include <malloc.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <malloc.h>
#include "core/WinPosix.h"
#endif

namespace dn {

namespace {
thread_local InterruptScope* t_scope = nullptr;
std::atomic<bool> g_memoryStop{false};
std::atomic<double> g_memoryStopUsed{0.0};
}

void askMemoryStop(double usedMB)
{
    g_memoryStopUsed.store(usedMB);
    g_memoryStop.store(true);
}
bool memoryStopAsked() { return g_memoryStop.load(std::memory_order_relaxed); }
double memoryStopUsedMB() { return g_memoryStop.load() ? g_memoryStopUsed.load() : 0.0; }
void clearMemoryStop() { g_memoryStop.store(false); }

InterruptScope::InterruptScope(Clock::time_point deadline, const std::atomic<bool>* cancel, double memoryMB)
    : m_deadline(deadline), m_cancel(cancel), m_memoryMB(memoryMB), m_outer(t_scope)
{
    t_scope = this;
}

InterruptScope::~InterruptScope() { t_scope = m_outer; }

bool interrupted()
{
    InterruptScope* s = t_scope;
    if (!s) return false;
    if (s->m_reason != InterruptReason::None) return true;
    if (s->m_cancel && s->m_cancel->load(std::memory_order_relaxed)) s->m_reason = InterruptReason::Cancel;
    else if (g_memoryStop.load(std::memory_order_relaxed)) s->m_reason = InterruptReason::Memory;  // the whole process near its limit
    else {
        const auto now = InterruptScope::Clock::now();
        if (now >= s->m_deadline) s->m_reason = InterruptReason::Time;
        else if (s->m_memoryMB > 0 && now >= s->m_memoryAt) {
            s->m_memoryAt = now + std::chrono::milliseconds(50);
            if (processMemoryMB() > s->m_memoryMB) s->m_reason = InterruptReason::Memory;
        }
    }
    return s->m_reason != InterruptReason::None;
}

bool interruptScopeOpen() { return t_scope != nullptr; }

double processMemoryMB()
{
#if defined(__APPLE__)
    task_vm_info_data_t info;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return double(info.phys_footprint) / (1024.0 * 1024.0);
#elif defined(__linux__)
    long pages = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
        std::fclose(f);
    }
    return double(resident) * double(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
#elif defined(_WIN32)
    return winposix::privateBytes() / (1024.0 * 1024.0);
#else
    return 0;
#endif
}

double physicalMemoryMB()
{
#if defined(__APPLE__)
    unsigned long long bytes = 0;
    size_t size = sizeof bytes;
    if (sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) != 0) return 0;
    return double(bytes) / (1024.0 * 1024.0);
#elif defined(__linux__)
    const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGESIZE);
    return pages > 0 && page > 0 ? double(pages) * double(page) / (1024.0 * 1024.0) : 0;
#elif defined(_WIN32)
    return winposix::physicalBytes() / (1024.0 * 1024.0);
#else
    return 0;
#endif
}

double headlessMemoryLimitMB()
{
    if (const char* set = std::getenv("DNURBS_HEADLESS_MEMORY_MB"); set && *set) {
        char* end = nullptr;
        const double v = std::strtod(set, &end);
        if (end != set && v >= 0) return v;
    }
    const double all = physicalMemoryMB();
    return all > 0 ? std::max(4096.0, 0.75 * all) : 0;
}

void releaseFreeMemory()
{
#if defined(__APPLE__)
    malloc_zone_pressure_relief(nullptr, 0);
#elif defined(__GLIBC__)
    malloc_trim(0);
#elif defined(_WIN32)
    _heapmin();
#endif
}

}  // namespace dn
