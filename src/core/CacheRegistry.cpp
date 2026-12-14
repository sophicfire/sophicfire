// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card MEM1: the registry of the caches kept beside objects (core/CacheRegistry.h).
#include "core/CacheRegistry.h"

#include <cstdlib>

#include "opennurbs.h"

namespace dn {

namespace {
std::pair<std::mutex, std::vector<CacheSweep>>& registry()
{
    static std::pair<std::mutex, std::vector<CacheSweep>> r;
    return r;
}
std::vector<CacheSweep> registered()
{
    auto& [m, a] = registry();
    std::lock_guard<std::mutex> lock(m);
    return a;
}
// The filter of the sweep running (one at a time).
std::mutex& sweepLock()
{
    static std::mutex m;
    return m;
}
const KeepGeometry*& sweepKeep()
{
    static const KeepGeometry* k = nullptr;
    return k;
}
}  // namespace

bool registerCache(CacheSweep f)
{
    auto& [m, all] = registry();
    std::lock_guard<std::mutex> lock(m);
    all.push_back(std::move(f));
    return true;
}

std::vector<CacheUse> cacheReport()
{
    std::vector<CacheUse> out;
    for (const auto& f : registered()) out.push_back(f(false));
    return out;
}

bool sweepDrops(const ON_Geometry* live)
{
    const KeepGeometry* k = sweepKeep();
    return live && k && *k && !(*k)(live);
}

bool sweepsHeld()
{
    static const bool held = std::getenv("DNURBS_MEM1_HOLD") != nullptr;
    return held;
}

CacheUse sweepCaches(const KeepGeometry& keep)
{
    if (sweepsHeld()) return {"all"};
    std::lock_guard<std::mutex> lock(sweepLock());
    sweepKeep() = &keep;
    CacheUse total;
    total.name = "all";
    for (const auto& f : registered()) {
        const CacheUse u = f(true);
        total.entries += u.entries, total.bytes += u.bytes, total.gone += u.gone, total.goneBytes += u.goneBytes;
    }
    sweepKeep() = nullptr;
    return total;
}

size_t geometryBytes(const ON_Geometry* g) { return g ? size_t(g->SizeOf()) : 0; }

}  // namespace dn
