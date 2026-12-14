// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card MEM1 (docs/commands/batch59_curved_architecture.md, MEM1 内存不释放): the caches kept beside objects (display
// meshes, wires, picking meshes ...). Each is keyed by an object's geometry and holds it weakly, so an entry is worth
// nothing once the geometry is gone (its object deleted and no undo step keeping it); but its contents stayed until that
// cache next made something new, so a scene deleted with nothing built after kept every mesh it had. Each cache
// registers here; sweepCaches() lets go of the entries whose geometry is gone (and, given a filter, of those for geometry
// the filter does not keep: a deleted object's meshes while only its undo step holds it); cacheReport() says what each
// holds.

#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class ON_Geometry;

namespace dn {

struct CacheUse {
    std::string name;
    size_t entries = 0;    // entries kept (a report), kept after the sweep (a sweep's totals)
    size_t gone = 0;       // entries for geometry no longer held anywhere (a report), or let go (a sweep)
    size_t bytes = 0;      // about how much memory the entries' contents take
    size_t goneBytes = 0;  // of that, the gone (or let go) entries'
};
// `sweep`: let go of the gone entries (and of those sweepDrops says), and say how many and how much; else only count.
using CacheSweep = std::function<CacheUse(bool sweep)>;
// Registers a cache (once: at static initialisation, or a function's static the first time it runs); always true.
bool registerCache(CacheSweep f);
std::vector<CacheUse> cacheReport();
// Which geometry's entries a sweep keeps (besides gone ones, always let go). Empty: every live one.
using KeepGeometry = std::function<bool(const ON_Geometry*)>;
// Every registered cache swept; the totals (name "all": entries and bytes kept, gone and goneBytes let go).
CacheUse sweepCaches(const KeepGeometry& keep = {});
// DNURBS_MEM1_HOLD set (measuring only: the memory as it was before card MEM1): sweeps do nothing, nothing handed back.
bool sweepsHeld();
// During a sweep: whether the entry for this live geometry goes too (the sweep's filter does not keep it).
bool sweepDrops(const ON_Geometry* live);

// Card PERF-DWG: a cache's gone entries let go as it grows (when it has doubled since the last time), not at every
// miss: a drawing's tens of thousands of objects each missing once made filling it quadratic.
template <class Map, class Gone>
void sweepGoneAsItGrows(Map& map, size_t& sweptAt, Gone gone)
{
    if (map.size() < 2 * sweptAt + 64) return;
    for (auto e = map.begin(); e != map.end();) e = gone(e->second) ? map.erase(e) : std::next(e);
    sweptAt = map.size();
}

// The usual cache: a map from the geometry's address (or a key holding it) to {weak geometry, value}, under a mutex.
// `bytesOf(value)`: about how much the value takes. `filtered` false: only gone entries go, whatever the sweep's filter
// (a cache whose values are handed out as plain pointers good while the geometry lives: the SubD meshes).
template <class Map, class Bytes>
CacheUse sweepWeakMap(const char* name, std::mutex& m, Map& map, bool sweep, Bytes bytesOf, bool filtered = true)
{
    CacheUse u;
    u.name = name;
    std::lock_guard<std::mutex> lock(m);
    for (auto e = map.begin(); e != map.end();) {
        const size_t b = bytesOf(e->second.second);
        bool drop = e->second.first.expired();
        if (!drop && sweep && filtered) drop = sweepDrops(e->second.first.lock().get());
        if (drop) ++u.gone, u.goneBytes += b;
        if (drop && sweep) {
            e = map.erase(e);
            continue;
        }
        ++u.entries, u.bytes += b;
        ++e;
    }
    return u;
}

// About how much memory an openNURBS geometry takes (its SizeOf), 0 for none.
size_t geometryBytes(const ON_Geometry* g);

}  // namespace dn
