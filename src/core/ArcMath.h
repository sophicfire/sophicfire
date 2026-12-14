// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Arcs from points, shared by Arc and (later) Polyline's arc mode and Fillet. Each returns nullopt
// when the input gives no arc (points on one line, a radius too small, and so on).

#include <optional>

#include "opennurbs.h"

namespace dn {

// From `start` through `through` to `end`.
std::optional<ON_Arc> arcStartPointEnd(const ON_3dPoint& start, const ON_3dPoint& through, const ON_3dPoint& end,
                                       double tol);
// From `start`, leaving in direction `dir`, to `end`.
std::optional<ON_Arc> arcStartDirEnd(const ON_3dPoint& start, const ON_3dVector& dir, const ON_3dPoint& end,
                                     double tol);
// From `start` to `end` with radius `r`: the shorter arc, bulging towards `side`. The arc lies in the
// plane through the chord that holds the construction plane's normal's perpendicular, so an arc
// drawn in the construction plane stays in it.
std::optional<ON_Arc> arcStartEndRadius(const ON_3dPoint& start, const ON_3dPoint& end, double r,
                                        const ON_3dPoint& side, const ON_Plane& cplane, double tol);
// Around `center`, starting at the direction of `start` (measured in the plane with normal `normal`),
// sweeping `angle` radians (negative: clockwise seen from the normal). |angle| must be in (0, 2*pi).
std::optional<ON_Arc> arcCenterStartAngle(const ON_3dPoint& center, const ON_3dPoint& start, double angle,
                                          const ON_3dVector& normal, double tol);

}  // namespace dn
