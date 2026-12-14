// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Slab (docs/commands/slab.md): a planar curve given a thickness (offset to one side, or half to each) and a height,
// as a closed solid; an open curve's two sides are joined at the ends, a closed curve makes a ring.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SlabResult {
    std::unique_ptr<ON_Brep> brep;  // null when refused (why says so)
    std::string why;
};

// The outline(s) seen from above: for an open curve one closed outline, for a closed curve the two rings.
// `thickness` positive: to the curve's left (seen from the plane's normal, as Offset counts sides); negative: right.
// `cplane` picks the plane of a straight curve.
std::vector<std::unique_ptr<ON_Curve>> slabOutline(const ON_Curve& c, double thickness, bool bothSides, const ON_Plane& cplane,
                                                   double tol, std::string& why);

// The outline swept by `height` along the construction plane's normal into a solid.
SlabResult slab(const ON_Curve& c, double thickness, bool bothSides, double height, const ON_Plane& cplane, double tol);

}  // namespace dn
