// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Contour and Section (docs/commands/contour.md): where planes cut objects.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct PlaneCut {
    std::vector<std::unique_ptr<ON_Curve>> curves;  // on surfaces and polysurfaces, joined where they meet
    std::vector<ON_3dPoint> points;                 // where curves pass through the plane
};
// Where `plane` cuts the objects (surfaces, polysurfaces, curves, meshes: a terrain is a mesh, card 58E). Where a face lies in the plane itself (a
// contour at a box's top), its outline is the cut.
PlaneCut cutWithPlane(const std::vector<const ON_Geometry*>& objects, const ON_Plane& plane, double tol);

// The distances from `start` along unit `dir` of contour planes `spacing` apart: every multiple of `spacing`
// from start that reaches the objects (both ways). Empty, with `why`, for a spacing of zero or less, or when
// that would be more than 1000 planes.
std::vector<double> contourOffsets(const std::vector<const ON_Geometry*>& objects, const ON_3dPoint& start,
                                   const ON_3dVector& dir, double spacing, double tol, std::string& why);

}  // namespace dn
