// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// WireCut (docs/commands/wire_cut.md): a planar curve swept along a direction into a cutter, and that cutter taken
// out of solids (or the solids split by it). An open curve is first extended past the solids, and the side to
// take away is picked; a closed curve takes away what is inside it.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct WireCutSetup {
    ON_Plane plane;              // the curve's plane
    ON_3dVector dir;             // the cut's direction (unit), not along the plane
    double nearEnd = 0, farEnd = 0;  // how far along dir from the plane the solids reach (with a margin), nearEnd < farEnd
    std::vector<std::unique_ptr<ON_Curve>> sides;  // an open curve: the outlines of the regions either side of it; a closed one: itself
    std::string why;             // set when it cannot cut
};

// `dir` unset (zero): square to the curve's plane (a straight curve: the plane holding it nearest the construction plane).
WireCutSetup wireCutSetup(const ON_Curve& c, const ON_3dVector& dir, const std::vector<const ON_Brep*>& solids,
                          const ON_Plane& cplane, double tol);

// How far along the setup's direction from the curve's plane p is.
double wireCutDepth(const WireCutSetup& s, const ON_3dPoint& p);

// The outline that is cut away: for a closed curve the curve; for an open one the region on p's side of it (p taken
// onto the plane along the direction). Null when p is on no side.
const ON_Curve* wireCutRegion(const WireCutSetup& s, const ON_3dPoint& p);

// The region swept from `from` to `to` along the direction (depths as wireCutDepth counts them): a closed solid.
std::unique_ptr<ON_Brep> wireCutter(const WireCutSetup& s, const ON_Curve& region, double from, double to, double tol, std::string& why);

struct WireCutResult {
    std::vector<std::unique_ptr<ON_Brep>> breps;  // what replaces the solid
    bool cut = false;                             // false: the cutter missed it (or `why`)
    std::string why;
};
// The cutter taken out of `solid`; keepAll: the solid split by it instead, both parts kept.
WireCutResult wireCut(const ON_Brep& solid, const ON_Brep& cutter, bool keepAll, double tol);

}  // namespace dn
