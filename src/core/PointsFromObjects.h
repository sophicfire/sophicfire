// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractPt, CrvStart, CrvEnd, ClosestPt (docs/commands/points_from_objects.md): places on objects made into points.

#include <vector>

#include "opennurbs.h"

namespace dn {

// ExtractPt: the points of an object as a whole. Curves and surfaces: their control points (as PointsOn shows them, see
// controlPoints); meshes: their vertices, each place once (vertices split at a crease count once); point clouds: their
// points. Empty for anything else.
std::vector<ON_3dPoint> extractablePoints(const ON_Geometry& g);

// CrvStart / CrvEnd: where a curve starts or ends (on a closed curve both are the same place).
ON_3dPoint curveEndPoint(const ON_Curve& c, bool end);

// ClosestPt: the point of `g` nearest `p`. Curves; surfaces and polysurfaces (trimmed faces: only what is left of them);
// meshes (on their faces); point clouds (their nearest point); points (themselves). False for anything else.
bool closestPointOn(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& nearest);

// The point of triangle (a, b, c) nearest p. A triangle of (nearly) no area: the nearest point of its sides.
ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c);

}  // namespace dn
