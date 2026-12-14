// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Helix and Spiral (docs/commands/helix_spiral.md): a curve winding round an axis, as a cubic NURBS curve fitted to the
// true curve: 8 spans a turn, doubled until it stays within half the tolerance of it.

#include <memory>

#include "opennurbs.h"

namespace dn {

struct HelixSpec {
    ON_Plane frame;          // origin: where the axis starts; z axis: along it; x axis: towards where the curve starts
    double length = 0;       // along the axis (0 for a flat spiral)
    double r0 = 1, r1 = 1;   // radius at the start and at the end (equal for a helix), changing evenly with the turning
    double turns = 1;        // more than 0; may be fractional
    bool left = false;       // left-handed: clockwise looking along the axis
};

// The point at `t` in [0, 1] of the true curve.
ON_3dPoint helixPoint(const HelixSpec& s, double t);
// Null when the spec makes no curve (no turns, no radius at either end, or neither length nor change of radius).
std::unique_ptr<ON_NurbsCurve> helixCurve(const HelixSpec& s, double tol = 0.001);
// The fit with this many spans a turn (at least 4 spans in all), with no check of how close it is.
std::unique_ptr<ON_NurbsCurve> helixFit(const HelixSpec& s, int spansPerTurn);

}  // namespace dn
