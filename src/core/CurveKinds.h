// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What kind of curve something is, how big it is, whether it shows in a view (docs/commands/sel_curve_kinds.md):
// for SelLine, SelPolyline, SelSmall, SelVisible and SelSelfIntersectingCrv.

#include "core/Make2D.h"
#include "opennurbs.h"

namespace dn {

// A straight line: a line, a polyline or degree-1 curve of two points, or any other single open curve that is
// straight within `tol` (a polycurve counts when it is one such piece).
bool isLineCurve(const ON_Curve& c, double tol);
// A polyline: straight pieces, at least two of them (a polyline, a degree-1 curve of three or more points, a polycurve
// of lines).
bool isPolylineCurve(const ON_Curve& c, double tol);
// Whether `c` crosses or touches itself, other than a closed curve's ends meeting.
bool curveSelfIntersects(const ON_Curve& c, double tol);
// Whether some of `box` lies in what `view` shows (true when the view's size is not known). Box against the view's
// sides: a box beside a corner of the view may count as in it.
bool boxInView(const Make2DView& view, const ON_BoundingBox& box);

}  // namespace dn
