// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Even triangles (docs/commands/remesh_retopo.md, VoxelRemesh's last step): a triangle mesh made of triangles of about
// one edge length. Our own code after the published incremental idea: edges longer than 4/3 of the length split, shorter
// than 4/5 collapsed, edges flipped towards six edges a point, points slid along the surface to the mean of their
// neighbours and put back on a reference surface; a few rounds.

#include <functional>

#include "opennurbs.h"

namespace dn {

struct IsoRemeshSettings {
    double length = 1;  // the edge length wanted
    int rounds = 5;
    // Where a point slid along the surface belongs (the reference surface's nearest point); none: left where it is.
    std::function<ON_3dPoint(const ON_3dPoint&)> project;
    // Card 39W2: edges whose two faces' normals turn more than this many degrees are feature edges. Their points only
    // slide along the feature line (and are put back on the input's line), the lines' corners (where three or more feature
    // edges meet, or a line ends or turns more than 35 degrees) stay where they are, feature edges are never flipped, and
    // no edge collapses across a feature line. 0 (the default): no features, as before.
    double featureAngle = 0;
};

// The mesh as even triangles; open edges stay where they are (their points are not moved or collapsed). The input's
// points should be shared between its faces (welded). `progress` (0..1) gives false to stop (an empty mesh then).
ON_Mesh isotropicRemesh(const ON_Mesh& in, const IsoRemeshSettings& s, const std::function<bool(double)>& progress = {});

}  // namespace dn
