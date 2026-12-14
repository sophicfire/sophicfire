// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Crv2View, ArcBlend, ContinueCurve and OffsetNormal (docs/commands/curve_extras.md).

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A cubic through points of f over [t0, t1], with as many as keep it within tol / 2 of f everywhere (checked halfway
// between every two of them): a fit, not a curve through every point of f. Null when f fails somewhere.
using PointFunction = std::function<bool(double t, ON_3dPoint& p)>;
std::unique_ptr<ON_NurbsCurve> fitPointFunction(const PointFunction& f, double t0, double t1, double tol);

// ---- Crv2View

// The direction a curve was drawn looking along: its plane's normal. A straight line has no plane of its own: the
// world axis square to it that differs most from `other` (another curve's direction, or unset), the construction
// plane's normal first when it is square to the line. Nothing for a curve that is not flat.
std::optional<ON_3dVector> viewDirection(const ON_Curve& c, const ON_3dVector& other, const ON_Plane& cplane, double tol);

// The curve that looks like c1 seen along d1 and like c2 seen along d2: where c1 pulled along d1 meets c2 pulled along
// d2. Only over the stretch both cover (measured along d1 x d2); each curve is cut where it turns back along that
// direction, and every pair of pieces that overlap gives a curve. Empty with `why` when the directions are the same or
// the curves cover nothing in common.
std::vector<std::unique_ptr<ON_Curve>> curveFrom2Views(const ON_Curve& c1, const ON_3dVector& d1, const ON_Curve& c2,
                                                       const ON_3dVector& d2, double tol, std::string& why);

// ---- ArcBlend

// An end of a curve to blend from: the point and the direction leaving the curve there.
struct CurveEnd {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    ON_3dVector out = ON_3dVector::ZeroVector;
    bool atEnd = true;
};
// The end of c nearer `pick`.
CurveEnd curveEndNear(const ON_Curve& c, const ON_3dPoint& pick);

// Two arcs, tangent where they meet, from a's end (leaving along a.out) to b's end (arriving against b.out), so the
// blend goes on smoothly (G1) into both curves. `ratio`: the first arc's tangent length over the second's (1: the same).
// A pair of ends lying in a line makes a straight piece instead of that arc. Null when the ends are the same point.
struct ArcBlendResult {
    std::unique_ptr<ON_PolyCurve> curve;  // the two arcs
    ON_3dPoint join = ON_3dPoint::UnsetPoint;  // where they meet
};
ArcBlendResult arcBlend(const CurveEnd& a, const CurveEnd& b, double ratio);
// The ratio whose join point lies nearest `p` (dragging the join).
double arcBlendRatioNear(const CurveEnd& a, const CurveEnd& b, const ON_3dPoint& p);

// ---- ContinueCurve

// The curve with more control points at one end (its end, or its start), as many as `points`, in order going out; the
// control points it had stay where they are and the degree stays. Null for a closed or periodic curve, or one with no
// NURBS form.
std::unique_ptr<ON_NurbsCurve> continueCurve(const ON_Curve& c, bool atEnd, const std::vector<ON_3dPoint>& points);

// ---- OffsetNormal

// The curve (lying on the face) moved at each point by `distance` along the face's normal there (its front, the face's
// own direction applied), fitted within tol. Null when it cannot be made.
std::unique_ptr<ON_Curve> offsetNormal(const ON_Curve& c, const ON_BrepFace& face, double distance, double tol);
// The ruled surface between two curves (Loft=Yes), as a brep. Null when it cannot be made.
std::unique_ptr<ON_Brep> ruledBetween(const ON_Curve& a, const ON_Curve& b);

}  // namespace dn
