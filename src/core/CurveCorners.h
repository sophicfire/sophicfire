// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FilletCorners (docs/commands/crv_fillet_corners.md): every sharp corner of a curve rounded with one radius.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct CornersResult {
    std::unique_ptr<ON_Curve> curve;  // null when nothing was filleted
    int corners = 0;                  // sharp corners found
    int filleted = 0, skipped = 0;
    double largest = 0;               // when some were skipped: the largest radius that fits them (0: none does)
    double tightest = 0;              // curvature-continuous corners: the smallest radius of curvature in them
    std::string why;
};

// The curve's pieces (its segments, as explodeCurve gives them), each split further where it turns by more than
// `angleTol` (a degree-1 NURBS, a kinked curve) and, with `bendJumps`, where its bending jumps (a line running into an
// arc inside one NURBS curve).
std::vector<std::unique_ptr<ON_Curve>> piecesAtCorners(const ON_Curve& c, double tol, double angleTol, bool bendJumps);

// `c` (a polyline, polycurve, or a curve with kinks, split there) with each corner where the direction turns by more
// than `angleTol` (radians) replaced by an arc of `radius` tangent to both sides. A corner whose arc does not fit (its
// sides too short, or the arcs at both ends of a side overlapping) is left sharp and counted as skipped.
// Card 34D (docs/commands/ai_freeform.md, gap 10): with `curvature`, each corner is a curvature-continuous (G2) blend
// instead of the arc: a quintic from the same two tangent points whose curvature at each end matches the side it leaves
// (none along a line), so no seam shows in a reflection; it bends tighter than the arc in its middle (`tightest`).
CornersResult filletCorners(const ON_Curve& c, double radius, double tol, double angleTol, bool curvature = false);
// The quintic from p0 (leaving along t0, with curvature vector k0) to p1 (arriving along t1, curvature vector k1),
// curvature-continuous at both ends; reach0 / reach1 set how far its control points run along the tangents (each end's
// first two inner points at 0.35 and 0.7 of it).
std::unique_ptr<ON_NurbsCurve> curvatureBlend(const ON_3dPoint& p0, const ON_3dVector& t0, const ON_3dVector& k0, const ON_3dPoint& p1,
                                              const ON_3dVector& t1, const ON_3dVector& k1, double reach0, double reach1);

}  // namespace dn
