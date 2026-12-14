// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Exact intersections between straight segments, circles and arcs. Shared by object snaps and by
// commands that cut curves (Trim). Tolerances are relative, for exact geometry.

#include <optional>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Exact 3D intersection of two segments, if they meet within their lengths.
std::optional<ON_3dPoint> segmentIntersection(const ON_Line& a, const ON_Line& b);
// Whether a point of the arc's circle lies within the arc's angle.
bool onArc(const ON_Arc& arc, const ON_3dPoint& p);
// Points where an infinite line meets a circle (in 3D): 0, 1 or 2, with their line parameters.
std::vector<std::pair<double, ON_3dPoint>> lineCircle(const ON_Line& line, const ON_Arc& arc);
// Intersections of two circles (in 3D).
std::vector<ON_3dPoint> circleCircle(const ON_Arc& a, const ON_Arc& b);

}  // namespace dn
