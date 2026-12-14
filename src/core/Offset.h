// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Offsetting planar curves (docs/commands/offset.md): every point moved the same distance square to
// the curve, in its plane. Lines stay lines and arcs stay arcs; free-form pieces are fitted within
// tolerance. Corners are closed sharp or round; parts that would cross themselves are cut away.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class OffsetCorner { Sharp, Round };

// The plane a curve is offset in: its own, facing the construction plane's way; for a straight curve
// (which lies in many planes) the one holding it that faces most like the construction plane. False
// when the curve does not lie in a plane.
bool offsetPlane(const ON_Curve& c, const ON_Plane& cplane, double tol, ON_Plane& out);

// Which side of the curve p lies on in `plane`: +1 left of the curve's direction (seen from the
// plane's normal), -1 right; and the distance from p to the curve.
struct OffsetSide {
    double side = 1;
    double distance = 0;
};
OffsetSide offsetSideOf(const ON_Curve& c, const ON_Plane& plane, const ON_3dPoint& p);

struct OffsetResult {
    std::vector<std::unique_ptr<ON_Curve>> curves;  // usually one; more when the offset falls apart
    std::string why;                                // set when nothing is left
};
// `c` offset by `distance` (positive: to the left, see offsetSideOf).
OffsetResult offsetCurve(const ON_Curve& c, const ON_Plane& plane, double distance, OffsetCorner corner, double tol);

// How free-form pieces are fitted: within `tol` of the exact offset (never tighter than the model
// tolerance; 0: the model tolerance), and with `evenKnots` their knots spread evenly when that fits
// as well (fewer bunched structure lines). Slab uses a looser fit than Offset.
struct OffsetFit {
    double tol = 0;
    bool evenKnots = false;
};
OffsetResult offsetCurve(const ON_Curve& c, const ON_Plane& plane, double distance, OffsetCorner corner, double tol, OffsetFit fit);

}  // namespace dn
