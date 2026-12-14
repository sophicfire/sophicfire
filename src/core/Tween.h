// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TweenCurves (docs/commands/tween_curves.md): curves spread evenly between two curves.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// How the two curves are matched before the curves between them are taken: their control points as they are (made
// compatible: exact), both refitted to one count of points, or points sampled by length (cut where either curve has a
// corner). Auto: None when both curves are built alike (degree, knots, weights: two circles, a curve and an edited copy),
// else SamplePoints (control points of unlike curves blended make corners in the middle of sides).
enum class TweenMatch { Auto, None, Refit, SamplePoints };

struct TweenResult {
    std::vector<std::unique_ptr<ON_NurbsCurve>> curves;  // the k-th of n at k / (n + 1) from `a` to `b`
    std::string why;
    bool sampled = false;  // Auto chose SamplePoints
};

// Whether the two curves are built alike: the same degree, control point count, weights and (scaled) knots.
bool sameStructure(const ON_Curve& a, const ON_Curve& b);

TweenResult tweenCurves(const ON_Curve& a, const ON_Curve& b, int count, TweenMatch match, int samples, double tol);

}  // namespace dn
