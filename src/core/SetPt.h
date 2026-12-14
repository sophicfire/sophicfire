// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SetPt (docs/commands/set_pt.md): chosen coordinates (x, y, z in `frame`) of points set to a target's.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SetPtAxes {
    bool x = false, y = false, z = true;
    bool any() const { return x || y || z; }
};

// p with the chosen coordinates (measured in `frame`) taken from `target`, the others kept.
ON_3dPoint setCoordinates(const ON_3dPoint& p, const ON_3dPoint& target, const SetPtAxes& axes, const ON_Plane& frame);

// `g` after SetPt: with `points`, those control points each set (the shape changes); without, the whole moved so that its
// bounding box's centre is set (it keeps its shape). Null when the control points cannot be applied.
std::unique_ptr<ON_Geometry> setPtGeometry(const ON_Geometry& g, const std::vector<int>* points, const ON_3dPoint& target,
                                           const SetPtAxes& axes, const ON_Plane& frame, double tol);

}  // namespace dn
