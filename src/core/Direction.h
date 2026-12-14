// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Dir / Flip (docs/commands/dir.md): which way curves run and surfaces face, and turning them round.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A direction mark: an arrow at a point (`size` 1 for the main arrows, smaller for a surface's u and v),
// or, with `start`, the dot where a curve begins.
struct DirMark {
    ON_3dPoint at;
    ON_3dVector dir = ON_3dVector::ZeroVector;
    float size = 1;
    bool start = false;
};
// Curves: arrows along the curve (8, at equal lengths) and a dot at the start. Surfaces and polysurfaces:
// per face, a 5 x 5 grid of normals on the side the face shows outwards (inside its trims), and short u and
// v arrows at the first grid point. Meshes: an arrow along each face's normal (at most 200). Nothing for other objects.
std::vector<DirMark> directionMarks(const ON_Geometry& g);

// `g` turned round: curves run the other way (same shape), surfaces and open polysurfaces face the other
// way, meshes' faces and normals turn round. Null, with `why`, for closed solids (outward normals are what makes them
// solid) and other objects.
std::unique_ptr<ON_Geometry> flipped(const ON_Geometry& g, std::string& why);

}  // namespace dn
