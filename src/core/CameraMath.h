// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Lens length and view angle of a camera (docs/commands/camera_views.md), as a 35 mm camera's: its frame is 36 x 24 mm,
// the view angle is measured across its corners.

#include <algorithm>
#include <cmath>

namespace dn {

inline double viewAngleForLens(double mm)
{
    const double halfDiagonal = 0.5 * std::hypot(36.0, 24.0);
    return 2 * std::atan(halfDiagonal / std::max(mm, 1e-6)) * 180.0 / 3.14159265358979323846;
}

inline double lensForViewAngle(double degrees)
{
    const double halfDiagonal = 0.5 * std::hypot(36.0, 24.0);
    const double a = std::clamp(degrees, 0.1, 179.0) * 3.14159265358979323846 / 360.0;
    return halfDiagonal / std::tan(a);
}

}  // namespace dn
