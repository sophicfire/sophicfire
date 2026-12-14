// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// BoundingBox (docs/commands/bounding_box.md): the smallest box along a plane's axes holding objects.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The box of the geometries in `frame`'s coordinates (x, y, z measured from its origin along its axes). Tight:
// found from the objects themselves (the extremes of curves, of edges and inside faces), not their control points.
ON_BoundingBox tightBoxIn(const std::vector<const ON_Geometry*>& geometry, const ON_Plane& frame);

struct BoxShape {
    // A closed box (curves: its bottom and top rectangles and four upright edges); a rectangle when flat; a line
    // when along a line.
    std::vector<std::unique_ptr<ON_Geometry>> shapes;
    ON_3dVector size;                    // along the frame's x, y, z
    std::string why;                     // when there is no shape (all at one point)
};

// The shape of `box` (in `frame`'s coordinates): sizes under `tol` count as none. curves: a box as its frame of
// curves instead of a solid.
BoxShape boxShape(const ON_BoundingBox& box, const ON_Plane& frame, double tol, bool curves = false);

}  // namespace dn
