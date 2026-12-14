// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Splitting curves into their segments and joining curves end to end. Used by Explode and Join;
// see docs/commands/join_explode.md.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The curve's segments as separate curves: a polyline gives lines, a polycurve gives its segments
// (polylines inside it are split further). Any other curve gives one copy of itself.
std::vector<std::unique_ptr<ON_Curve>> explodeCurve(const ON_Curve& c, double tol);

// One curve made from segments that run end to end (the caller has oriented them): a polyline when
// they are all lines, otherwise a polycurve. Lines are moved onto the joints, so small gaps close.
std::unique_ptr<ON_Curve> curveFromSegments(std::vector<std::unique_ptr<ON_Curve>> segs, bool closed);

// ---- free-form curves
// A NURBS curve through these control points: clamped (passing through the first and last point) or,
// when closed, periodic (smooth all round). The degree is lowered when there are too few points for it.
// Null when the points cannot make a curve.
std::unique_ptr<ON_NurbsCurve> curveFromControlPoints(const std::vector<ON_3dPoint>& points, int degree, bool closed);
// InterpCrv (docs/commands/interp_crv.md): a curve through every one of the points, degree 1 or 3, its
// parameters spread by the distances between them. Open: the ends relaxed (no bending there), points + 2
// control points; closed: periodic (smooth all round), as many control points as points. Null when the
// points cannot make one (fewer than 2, or 3 when closed; two in a row at the same place).
std::unique_ptr<ON_NurbsCurve> curveThroughPoints(const std::vector<ON_3dPoint>& points, int degree, bool closed);
// Whether the curve has a segment that is neither a line nor an arc (Trim, Split, Extend and Fillet
// do not handle those yet).
bool isFreeform(const ON_Curve& c, double tol);

// ---- cutting (Trim, later Split)
// A position along a curve counts its segments (as explodeCurve gives them): segment i runs from
// position i to i + 1, so a curve of n segments runs from 0 to n.
int segmentCount(const ON_Curve& c, double tol);
// Positions where `c` meets any of `cutters` (exact 3D intersections), sorted, without duplicates.
std::vector<double> cutPositions(const ON_Curve& c, const std::vector<const ON_Curve*>& cutters, double tol);
// The ellipse `c` is, when it is one exactly: a closed rational quadratic NURBS curve of 9 control points
// (the form ellipses are stored in, by DNURBS and Rhino), checked point by point within `tol`.
std::optional<ON_Ellipse> exactEllipse(const ON_Curve& c, double tol);

// The position of the point of `c` nearest `p`.
double positionNear(const ON_Curve& c, const ON_3dPoint& p, double tol);
// The part of `c` from position `from` to `to`; for a closed curve `from` > `to` wraps past the seam,
// and `from` == `to` gives the whole curve starting there.
std::unique_ptr<ON_Curve> curvePiece(const ON_Curve& c, double from, double to, double tol);
// `c` cut at every position in `cuts` (positions at the ends of an open curve are ignored). A closed
// curve cut once stays one closed curve that starts there.
std::vector<std::unique_ptr<ON_Curve>> splitCurve(const ON_Curve& c, std::vector<double> cuts, double tol);

// ---- extending (Extend)
// `c` with its start (atEnd = false) or end extended along itself (lines straight on, arcs round
// their circle; for polylines and polycurves the first or last segment) to the first point ahead
// where it meets one of `boundaries`. With `straight`, an arc end is extended by a straight line along
// its tangent instead (the result gains a line segment). Null, with `why` set, when nothing lies ahead
// or `c` is closed.
std::unique_ptr<ON_Curve> extendCurve(const ON_Curve& c, bool atEnd, const std::vector<const ON_Curve*>& boundaries,
                                      double tol, std::string& why, bool straight = false);

struct JoinResult {
    std::vector<std::unique_ptr<ON_Curve>> curves;  // one per chain of two or more inputs
    std::vector<std::vector<int>> used;             // for each result, the inputs it was made from
};
// Joins curves whose ends lie within `tol`, in the given order (the first match wins at a branch).
// Closed curves are left alone. Inputs not in any result were not joined.
JoinResult joinCurves(const std::vector<const ON_Curve*>& curves, double tol);
// Joins what touches and keeps the rest as they are: every input ends up in exactly one result.
std::vector<std::unique_ptr<ON_Curve>> joinAll(std::vector<std::unique_ptr<ON_Curve>> curves, double tol);

}  // namespace dn
