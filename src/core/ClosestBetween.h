// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ClosestPt's Object mode (docs/commands/closest_pt_object.md): the nearest pair of points between two objects.

#include <vector>

#include "opennurbs.h"

namespace dn {

struct ClosestPair {
    ON_3dPoint a, b;        // on the first and on the second object
    double distance = 0;
    bool touching = false;  // they meet (within the tolerance): a and b are one of the meeting points
    bool stretch = false;   // the same distance holds along a stretch (parallel lines, parallel faces)
    bool cut = false;       // card CODEGEN2: the time limit stopped the search; a and b are the nearest found by then
};

// The points of `a` and `b` nearest each other. Curves, surfaces and polysurfaces (trimmed faces: what is left of
// them), meshes (their triangles), point clouds and points, in any pairing. Rough samples of both give the best few
// starting pairs; each is improved by projecting onto one object and back onto the other until the distance stops
// dropping (two curves: then Newton steps on both parameters); the nearest pair wins. Curves crossing curves or
// polysurfaces count as touching where they meet within `tol`. False when either kind is not supported.
// Card CODEGEN2: `seconds` > 0 bounds the search (a curve against a SubD's fine limit mesh took minutes): when it runs
// out, the nearest pair found by then, with `cut` set (false when none was found yet).
bool closestBetween(const ON_Geometry& a, const ON_Geometry& b, double tol, ClosestPair& out, double seconds = 0);

// Rough points spread over an object, all on it (at most about `cap`): curve samples per span, surface grids (inside
// the trims) and edges, mesh vertices and face centres, cloud points. Empty for an unsupported kind.
std::vector<ON_3dPoint> spreadPoints(const ON_Geometry& g, size_t cap = 3000);

}  // namespace dn
