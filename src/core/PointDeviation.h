// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PointDeviation (docs/commands/point_deviation.md): how far points lie from curves, surfaces and polysurfaces.

#include <vector>

#include "opennurbs.h"

namespace dn {

// The point of a curve, surface or polysurface nearest `p` (a face's trimmed-away part does not count: then the nearest
// point of its edges). False for other geometry.
bool nearestPointOn(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& nearest);

enum class PointGrade { Good, Close, Bad, Ignored };

struct PointDistance {
    ON_3dPoint point, nearest;
    double distance = 0;
    bool found = false;
};

// Each point measured to the nearest of the targets.
std::vector<PointDistance> pointDistances(const std::vector<const ON_Geometry*>& targets, const std::vector<ON_3dPoint>& points);

// Good within `good`, Bad beyond `bad`, Close between; Ignored beyond `ignore` (when above 0).
PointGrade gradeOf(double distance, double good, double bad, double ignore);

}  // namespace dn
