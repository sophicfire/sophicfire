// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Clash (docs/commands/clash.md): which objects pass into, touch or come near each other, found on their display
// meshes (as close as those are to the surfaces).

#include <memory>
#include <vector>

#include "core/Meshing.h"

namespace dn {

struct ClashObject {
    std::shared_ptr<const DisplayMesh> mesh;
    bool closed = false;  // a closed solid or mesh: one wholly inside it counts as passing into it
};

struct ClashResult {
    // Overlap: faces lying on each other over an area, where neither is a closed solid passing into the other (two flat
    // surfaces on the same plane, say).
    enum class Kind { Intersect, Inside, Touch, Near, Overlap };
    size_t a = 0, b = 0;  // indices into the objects given
    Kind kind = Kind::Intersect;
    double distance = 0;          // 0 for Intersect, Inside and Touch
    // Where they cross (Intersect), the outline of where their faces lie on each other (on a shared plane), or the
    // shortest way between them (Near).
    std::vector<ON_Line> lines;
    std::vector<ON_3dPoint> dots; // where they touch
};

// The pairs between `first` and `second` (indices into `objects`; `second` empty: the pairs within `first`) that cross,
// one inside the other, touch (within `tol`), or come nearer than `distance` (when above 0). `checked`: how many pairs
// there were.
std::vector<ClashResult> findClashes(const std::vector<ClashObject>& objects, const std::vector<size_t>& first,
                                     const std::vector<size_t>& second, double distance, double tol, size_t* checked = nullptr);

}  // namespace dn
