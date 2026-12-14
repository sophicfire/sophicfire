// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// EndBulge (docs/commands/end_bulge.md): how far a curve's end, or a surface along one of its own edges, goes before it
// turns: the second control point (row) moved along the end's tangent by a ratio, and (keepCurvature) the third moved so
// the bending at the end stays as it was. The end (edge) itself and its tangent direction do not move.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct BulgeResult {
    std::unique_ptr<ON_Geometry> geometry;  // the curve (NURBS) or the brep; null with `why`
    bool curvatureKept = false;             // kept as asked (false when only the tangent could be kept)
    std::string why;
};

// The end of a curve (atEnd: its end, else its start), the ratio > 0 (1: as it is).
BulgeResult bulgeCurveEnd(const ON_Curve& c, bool atEnd, double ratio, bool keepCurvature);
// Along edge `edge` of brep b (one of the surface's own sides on a face that is its whole surface).
BulgeResult bulgeSurfaceEdge(const ON_Brep& b, int edge, double ratio, bool keepCurvature);

// The handle: the end (for an edge, the middle of its control points' row) and its second control point. False when
// there is nothing to adjust (`why`).
bool bulgeHandle(const ON_Curve& c, bool atEnd, ON_3dPoint& end, ON_3dPoint& second, std::string& why);
bool bulgeHandle(const ON_Brep& b, int edge, ON_3dPoint& end, ON_3dPoint& second, std::string& why);

}  // namespace dn
