// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CutPlane and PlaneThroughPt (docs/commands/cut_plane_through_pt.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A rectangular plane containing the line a-b (taken in the construction plane) and the construction plane's normal,
// covering `box` with a twentieth more on every side. Null, with `why`, when the line has no length in the plane.
std::unique_ptr<ON_Brep> cutPlane(const ON_BoundingBox& box, const ON_3dPoint& a, const ON_3dPoint& b, const ON_Plane& cplane,
                                  std::string& why);

struct PlaneFit {
    std::unique_ptr<ON_Brep> brep;  // null with `why`
    int count = 0;
    double farthest = 0, average = 0;  // the points' distances from the plane
    std::string why;
};
// The plane nearest the points by least squares (its normal the direction they spread least in, facing `up`'s side),
// a rectangle covering the points along the direction they spread most and the one across it.
PlaneFit planeThroughPoints(const std::vector<ON_3dPoint>& pts, const ON_3dVector& up);

}  // namespace dn
