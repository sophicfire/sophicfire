// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MakeUniform, MakePeriodic, MakeNonPeriodic (docs/commands/curve_structure.md): the knot structure of curves and
// surfaces changed in place. The parameter range always stays the same, so a trimmed face's trims stay where they are on
// its surface.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

// What a change made: the new geometry (null when refused, `why` says why), and how far the shape moved (0 when the
// change keeps the shape exactly).
struct StructureResult {
    std::unique_ptr<ON_Geometry> geometry;
    double deviation = 0;
    std::string why;
};

// MakeUniform: the same control points (and weights), the knots evenly spaced over the same range; clamped ends stay
// clamped, a periodic curve stays periodic. Curves and single surfaces: in `dir` (0 U, 1 V, 2 both; MakeUniformUV).
StructureResult makeUniform(const ON_Geometry& g, double tol, int dir = 2);

// MakePeriodic of a closed curve or a surface closed in `dir` (0 U, 1 V, 2 both). A periodic spline has a single knot
// at its seam, so it is always smooth there. Smooth: of two ways the one that moves the shape less: the control points
// without the one repeated at the seam wrapped round with even knots, or the knots inside the range kept (a single one at
// the seam) with the points fitted. Not smooth: only when the shape stays exactly the same (the seam already smooth in its
// numbers); a corner at the seam is refused with the reason.
StructureResult makePeriodic(const ON_Geometry& g, int dir, bool smooth, double tol);

// MakeNonPeriodic: a periodic curve (or surface, in each periodic direction) clamped at its seam: the same shape exactly,
// more control points.
StructureResult makeNonPeriodic(const ON_Geometry& g, double tol);

// How far apart two curves / surfaces are: the largest distance from points of `b` to `a` (sampled, then nearest points).
double shapeDeviation(const ON_Curve& a, const ON_Curve& b);
double shapeDeviation(const ON_Surface& a, const ON_Surface& b);

}  // namespace dn
