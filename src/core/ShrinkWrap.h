// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ShrinkWrap (docs/commands/remesh_ngons.md): pieces (meshes, surfaces, points; open, holed, crossing each other) wrapped
// in one closed mesh.
//
// How (our own code): a grid of points over the pieces (half the target edge length apart); the grid points near the
// pieces found; from the grid's outside, everything that can be reached while staying further than a closing radius
// from the pieces is "outside" (so holes and gaps narrower than the radius are not entered); the wrap is where the
// distance to that outside is the closing radius less Offset, found cube by cube (each cube cut into six tetrahedra, so
// the surface closes up), smoothed, and reduced to about TargetEdgeLength.

#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct ShrinkWrapSettings {
    double targetEdgeLength = 0;  // 0: a fortieth of the pieces' size (their box's diagonal; batch 29B)
    double offset = 0;            // how far out the wrap lies from the pieces
    bool fillHoles = true;        // holes and gaps up to a few edge lengths across are wrapped over
    int smoothing = 3;            // smoothing passes
};

// A fortieth of the box's diagonal (batch 29B; a hundredth before).
double shrinkWrapDefaultEdge(const ON_BoundingBox& box);

// The wrap of these meshes and points; empty with `why` when there is nothing to wrap (or cancelled). `progress` (0..1)
// gives false to stop.
ON_Mesh shrinkWrap(const std::vector<const ON_Mesh*>& meshes, const std::vector<ON_3dPoint>& points,
                   const ShrinkWrapSettings& s, std::string& why, const std::function<bool(double)>& progress = {});

}  // namespace dn
