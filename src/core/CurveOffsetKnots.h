// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetMultiple, RibbonOffset, CSec, RemoveMultiKnot, RebuildCrvNonUniform, InsertLineIntoCrv and FitCurveToSurface
// (docs/commands/curve_offset_knots_more.md).

#include <memory>
#include <string>
#include <vector>

#include "core/Offset.h"
#include "opennurbs.h"

namespace dn {

// ---- OffsetMultiple

// `count` offsets of c at distance, 2 x distance ... to the side `side` (+1 left, -1 right, see offsetSideOf), and
// with `both` as many to the other side too. A side stops at the first step that gives nothing (a small circle
// offset inwards); `made` counts the steps made on each side ([0] the side asked for, [1] the other).
struct MultipleOffsets {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    int made[2] = {0, 0};
    std::string why;  // set when a side stopped early
};
MultipleOffsets offsetMultiple(const ON_Curve& c, const ON_Plane& plane, double distance, int count, double side, bool both,
                               double tol);

// ---- RibbonOffset

// The offset of c by `distance` (signed as above) with, on request, the two lines joining their ends (an open curve
// only) and the ruled surface between them. `offset` null (and `why`) when the offset cannot be made.
struct Ribbon {
    std::unique_ptr<ON_Curve> offset;
    std::vector<std::unique_ptr<ON_Curve>> connectors;
    std::unique_ptr<ON_Brep> surface;
    std::string why;
};
Ribbon ribbonOffset(const ON_Curve& c, const ON_Plane& plane, double distance, bool connect, bool surface, double tol);

// ---- CSec

// Where c crosses the plane (parameters, increasing), found by sampling and refining.
std::vector<double> curvePlaneHits(const ON_Curve& c, const ON_Plane& plane, double tol);
// The section through the rails (in order) cut by the plane holding the segment a-b and the view direction `view`:
// one point on each rail (the crossing nearest the segment), a cubic through them (a line for two rails). Null with
// `missed` the (0-based) rails the plane does not cross.
std::unique_ptr<ON_Curve> crossSection(const std::vector<const ON_Curve*>& rails, const ON_3dPoint& a, const ON_3dPoint& b,
                                       const ON_3dVector& view, double tol, std::vector<int>& missed);

// ---- RemoveMultiKnot

// The curve with every interior knot that repeats taken down to a single knot, each one only when the curve stays
// within tol of the original (otherwise that knot keeps its copies and counts as kept).
struct MultiKnotResult {
    std::unique_ptr<ON_NurbsCurve> curve;  // null when nothing was removed
    int removed = 0;   // knot copies taken away
    int kept = 0;      // repeated knots left as they were (the shape would move too much)
    double deviation = 0;
    std::string why;
};
MultiKnotResult removeMultiKnots(const ON_Curve& c, double tol);

// ---- RebuildCrvNonUniform

// A cubic refitted by its length with knots added only where the fit strays more than tol (so dense where it bends,
// sparse where it is straight), at most `maxPoints` control points in all; ends and sharp corners stay.
struct NonUniformResult {
    std::unique_ptr<ON_Curve> curve;
    int points = 0;
    double deviation = 0;
    bool withinTolerance = true;  // false when maxPoints stopped it first
    std::string why;
};
NonUniformResult rebuildNonUniform(const ON_Curve& c, int maxPoints, double tol, double docTol);

// ---- InsertLineIntoCrv

// The curve with the stretch between t0 and t1 replaced by the straight line between its points there. With `blend`
// the curve runs into and out of the line smoothly (tangent): a short stretch on each side becomes a cubic blend.
// A closed curve keeps its other side (from t1 round to t0). Null with `why`.
std::unique_ptr<ON_Curve> insertLineIntoCurve(const ON_Curve& c, double t0, double t1, bool blend, double tol, std::string& why);

// ---- FitCurveToSurface

// The curve brought onto the surface (its nearest points) and fitted there with few points (a cubic through points
// of the surface, more only where it strays), within tol / 2 of the surface.
struct FitToSurfaceResult {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    double deviation = 0;  // the farthest any of them lies from the surface
    std::string why;
};
FitToSurfaceResult fitCurveToSurface(const ON_Curve& c, const ON_Surface& s, double tol);

}  // namespace dn
