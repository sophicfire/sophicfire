// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SoftEditCrv (docs/commands/soft_edit_crv.md): a point of a curve pulled to a new place, the curve round it
// following less and less with the distance along it.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SoftEditResult {
    std::unique_ptr<ON_NurbsCurve> curve;  // null with `why`
    int knotsAdded = 0;
    std::string why;
};

// `c` (as a NURBS curve) with its point nearest `at` moved by `move` exactly, the control points round it moved
// by a share falling smoothly from all at t to nothing at `length` along the curve either way (round the seam of a
// closed curve). `fixEnds`: an open curve's ends stay. Knots are added where spans within reach are longer than a
// quarter of it.
SoftEditResult softEditCurve(const ON_Curve& c, const ON_3dPoint& at, const ON_3dVector& move, double length, bool fixEnds);

// The length of `c`, measured along a fine polyline of it.
double curveLength(const ON_Curve& c);

// SoftEditSrf (docs/commands/soft_edit_srf.md): the single surface `b` (trimmed or not; as a NURBS surface, trims kept)
// with its point nearest `at` moved by `move` exactly, the control points round it moved by the same smooth share of
// their distance on the surface (u and v measured as lengths along the surface's lines through that point; round the
// seam of a closed direction). `fixEdges`: the edges of the surface stay. Rows of knots are added where spans within
// reach are longer than a quarter of it. Null, with `why`, for polysurfaces.
struct SoftEditSrfResult {
    std::unique_ptr<ON_Brep> brep;
    int rowsAdded = 0;
    std::string why;
};
SoftEditSrfResult softEditSurface(const ON_Brep& b, const ON_3dPoint& at, const ON_3dVector& move, double length, bool fixEdges,
                                  double tol);
// A quarter of the shorter of the surface's middle lines (SoftEditSrf's first length).
double defaultSurfaceReach(const ON_Brep& b);
// The surface's normal at its point nearest `at` (as the face shows it).
ON_3dVector surfaceNormalNear(const ON_Brep& b, const ON_3dPoint& at);

}  // namespace dn
