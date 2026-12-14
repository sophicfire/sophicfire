// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DraftAngleAnalysis (docs/commands/draft_angle.md): each face coloured by its angle to the direction a part is pulled
// out of its mould.

#include <memory>

#include "core/Meshing.h"

namespace dn {

// The angle in degrees between a face (its unit normal, pointing out) and the plane across the pull direction (unit):
// 90 facing along the pull, 0 for a wall parallel to it, negative for one turned against it (an undercut).
double draftAngle(const ON_3dVector& normal, const ON_3dVector& pull);

// Red below `lo` (undercuts too), green above `hi`, red through yellow to green between (r, g, b in 0..1).
void draftColour(double angle, double lo, double hi, float rgb[3]);

// The mesh coloured for an object: a surface's or polysurface's finer mesh (the curvature colours' one), a mesh object's
// own display mesh; null for anything else.
std::shared_ptr<const DisplayMesh> draftMesh(const std::shared_ptr<const ON_Geometry>& g);

}  // namespace dn
