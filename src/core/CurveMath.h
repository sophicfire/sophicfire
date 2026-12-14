// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Numerical tools for any curve (free-form NURBS included): closest point, intersections and
// arc length. General methods only: sampling per span to find candidates, then Newton iteration.
// See docs/commands/freeform_intersect.md.

#include <vector>

#include "opennurbs.h"

namespace dn {

// Parameter of the point of `c` closest to `p` (ends included).
double closestParameter(const ON_Curve& c, const ON_3dPoint& p);

struct CurveHit {
    double ta, tb;  // parameters on the first and second curve
    ON_3dPoint point;
};
// Points where `a` and `b` meet within `tol` (crossings and touchings), without duplicates.
std::vector<CurveHit> intersectCurves(const ON_Curve& a, const ON_Curve& b, double tol);

// Length of `c` between two parameters (Gauss-Legendre quadrature per span).
double arcLength(const ON_Curve& c, double t0, double t1);
// The parameter at the middle of the curve by arc length.
double middleParameter(const ON_Curve& c);
// The parameters where the length along `c` from its start reaches each of `lengths` (each clamped to
// 0..the curve's length). Exact to about 1e-10 of the curve's length.
std::vector<double> parametersAtLengths(const ON_Curve& c, const std::vector<double>& lengths);
// Card 38B: the table parametersAtLengths makes first (the length from the start at each sample parameter, 8 a span),
// made once for a curve whose lengths are asked one at a time (a node run per item); the same results.
struct ArcLengthTable {
    std::vector<double> ts, acc;
};
ArcLengthTable arcLengthTable(const ON_Curve& c);
std::vector<double> parametersAtLengths(const ON_Curve& c, const ArcLengthTable& table, const std::vector<double>& lengths);

}  // namespace dn
