// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 77L: sharp edges and corners of a dual contoured mesh made truly sharp without opening it.
//
// Dual contouring keeps each cube's point inside its cube, which keeps the mesh closed, but where a sharp edge of the
// shape runs just outside a cube whose crossings see both of its sides, the point stops at the cube's side: the edge comes
// out as two rows of slanted faces. Here the points are moved to where their planes meet after the mesh is made, one at a
// time, and only where the faces round the point stay a proper fan: none folded over (each face's normal against the
// field's), none without area, no two points at one place, the faces no further from the surface than before. Two points
// asking for the same corner become one (an edge of the mesh taken out, by the usual link condition, so the mesh stays a
// closed manifold); quads are then cut along the diagonal that lies on the surface. What cannot be done stays as it was.
// From the general ideas of feature-sensitive extraction (public literature), written here on our own.
#include <array>
#include <functional>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SharpTarget {
    int vertex = -1;
    ON_3dPoint at;   // where the planes of its cube's crossings meet
    int rank = 0;    // 2: on an edge, 3: a corner
};

struct SharpenResult {
    int moved = 0, merged = 0, flipped = 0, refused = 0;
};

// `targets`: every point whose cube sees a sharp edge or corner, also those on it already (only the faces round these are
// looked at). `pts` and `tris` (triangles facing outwards) are changed in place; triangles taken out are dropped from `tris`. `f` is
// the signed distance (negative inside), `h` the grid's step.
SharpenResult sharpenFeatures(std::vector<ON_3dPoint>& pts, std::vector<std::array<int, 3>>& tris, std::vector<SharpTarget> targets,
                              const std::function<double(const ON_3dPoint&)>& f, double h);

}  // namespace dn
