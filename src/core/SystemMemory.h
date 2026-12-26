// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Roadmap 15, item 3 (docs/路线图.md, 2026-12-25): large arrays that live for a moment (a batch of lines worked out for
// the card, a mesh's points laid out for it) taken straight from the system and handed straight back.
//
// Why: a block the general allocator frees stays with the process (macOS keeps freed blocks from about 128 KB up in a
// cache of its own; measured 2026-12-25: 240 MB of 2 MB blocks freed, the footprint as before 10 s later, and
// malloc_zone_pressure_relief gives back nothing). A model of 500,000 faces left 250 MB of such blocks behind. Memory
// from here is the system's again the moment it is let go. What it costs: the pages are new each time (filled about
// three to four times slower than a reused block), so this is for arrays made once and sent on, not for loops.
#pragma once

#include <cstddef>
#include <new>
#include <vector>

namespace dn {

// `bytes` of zeroed memory from the system (whole pages); null when it cannot be had. systemFree takes the same count.
void* systemAllocate(std::size_t bytes);
void systemFree(void* p, std::size_t bytes);

// An allocator for std::vector: 1 MB and more from the system, less from the general allocator as usual. Pages of a
// reserve never written to cost nothing, so a generous reserve is free.
template <typename T>
struct ScratchAllocator {
    using value_type = T;
    static constexpr std::size_t kFromSystem = std::size_t(1) << 20;
    ScratchAllocator() = default;
    template <typename U>
    ScratchAllocator(const ScratchAllocator<U>&) {}
    T* allocate(std::size_t n)
    {
        const std::size_t bytes = n * sizeof(T);
        if (bytes >= kFromSystem) {
            if (void* p = systemAllocate(bytes)) return static_cast<T*>(p);
            throw std::bad_alloc();
        }
        return static_cast<T*>(::operator new(bytes));
    }
    void deallocate(T* p, std::size_t n)
    {
        const std::size_t bytes = n * sizeof(T);
        if (bytes >= kFromSystem)
            systemFree(p, bytes);
        else
            ::operator delete(p);
    }
    template <typename U>
    bool operator==(const ScratchAllocator<U>&) const { return true; }
    template <typename U>
    bool operator!=(const ScratchAllocator<U>&) const { return false; }
};
template <typename T>
using ScratchVector = std::vector<T, ScratchAllocator<T>>;

}  // namespace dn
