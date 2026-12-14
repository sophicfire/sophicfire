// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Line's Perpendicular and Tangent options (docs/commands/line_options_2.md): feet of perpendiculars and lines meeting
// two curves at right angles or touching them.

#include <memory>
#include <optional>

#include "opennurbs.h"

namespace dn {

// The piece of a curve at parameter t (of a polycurve, the segment; of a polyline, the straight span), as its own curve,
// with t on it. The curve itself (copied) for others.
std::unique_ptr<ON_Curve> pieceAt(const ON_Curve& c, double& t);

// Where the line from `p` meets `c` at right angles nearest `p` (from `t` when the nearest point is an end that is not
// such a foot); nothing when there is none.
std::optional<double> perpendicularFoot(const ON_Curve& c, const ON_3dPoint& p, double t);

// The direction across a curve at t in the plane with normal `n` (away from where it bends, else n x tangent), unit.
ON_3dVector acrossCurve(const ON_Curve& c, double t, const ON_3dVector& n);

enum class TwoCurveLine { Perpendicular, Tangent, TangentPerpendicular };

// A line from a point of `a` to a point of `b` that is perpendicular to both, tangent to both, or tangent to `a` and
// perpendicular to `b`, found from the parameters `s` (on a) and `t` (on b) picked. `n`: the normal of the plane tangency
// is judged in. Nothing when none is found near there.
std::optional<ON_Line> lineBetween(const ON_Curve& a, double s, const ON_Curve& b, double t, TwoCurveLine kind, const ON_3dVector& n,
                                   double tol);

}  // namespace dn
