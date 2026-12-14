// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Parsing typed point input. All forms are relative to the construction plane, as in Rhino:
//   x,y        absolute, z = 0
//   x,y,z      absolute
//   rx,y[,z]   relative to the last point (also @x,y[,z])
//   d<a        distance and angle in degrees, from the last point (from the origin if there is none)
//   r d<a      same, explicitly relative

#include <optional>
#include <string>

#include "opennurbs.h"

namespace dn {

std::optional<ON_3dPoint> parsePoint(const std::string& text, const ON_Plane& cplane,
                                     const std::optional<ON_3dPoint>& last);

// Ortho: `p` moved so it lies straight along the construction plane's x or y direction from `base`
// (whichever is nearer to p), at base's height above the plane.
ON_3dPoint orthoPoint(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane);
// Ortho for the opposite corner of a rectangle: `p` moved onto the nearest 45-degree diagonal from `base` in the
// construction plane, so the rectangle is a square (at base's height above the plane).
ON_3dPoint squarePoint(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane);

// A plain number such as "25" or "-3.5"; nothing else may follow.
std::optional<double> parseNumber(const std::string& text);

}  // namespace dn
