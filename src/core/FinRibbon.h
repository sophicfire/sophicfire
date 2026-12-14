// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Fin and Ribbon (docs/commands/fin_ribbon.md): strips of surface grown from a curve.

#include <memory>
#include <string>

#include "core/Offset.h"
#include "opennurbs.h"

namespace dn {

struct StripResult {
    std::unique_ptr<ON_Brep> brep;  // null with `why`
    std::string why;
};

// Fin: from the curve `c` on face `face` of `b` (or the face nearest it, -1), a strip `d` long standing on the surface
// along its normal at every point (the side the face shows; `flip` the other; `bothSides` d each way). The outer edge
// is fitted within tol of the true one; the strip is ruled between the curve and it.
StripResult finSurface(const ON_Curve& c, const ON_Brep& b, int face, double d, bool bothSides, bool flip, double tol);

// Ribbon: the planar curve `c` offset by `distance` (signed as Offset takes it), and flat faces between the curve and
// the offset, one per piece of the curve (and one per round corner), joined.
StripResult ribbonSurface(const ON_Curve& c, double distance, OffsetCorner corner, const ON_Plane& cplane, double tol);

}  // namespace dn
