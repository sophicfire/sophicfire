// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BlendSrf (docs/commands/blend_srf.md): a surface joining one open edge to another.

#include <memory>
#include <string>

#include "core/Blend.h"
#include "opennurbs.h"

namespace dn {

struct BlendSrfEdge {
    const ON_Brep* brep = nullptr;
    int edge = -1;
    Continuity continuity = Continuity::Curvature;
    double bulge = 1;
};

// Why this edge cannot be blended from; empty when it can.
std::string blendEdgeRefusal(const ON_Brep& b, int edge);

// The blend between the two edges, one untrimmed surface, its edges within `tol` of theirs.
// Null with `why` when it cannot be made.
std::unique_ptr<ON_Brep> blendSurfaces(const BlendSrfEdge& a, const BlendSrfEdge& b, double tol, std::string& why);

}  // namespace dn
