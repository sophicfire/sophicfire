// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ProjectToCPlane (docs/commands/project_to_cplane.md): objects pressed flat onto a plane, along its normal.

#include <memory>

#include "opennurbs.h"

namespace dn {

enum class Flattened { Done, Skipped, Point };

// `g` pressed onto `plane` along its normal. Curves stay curves in the plane (a circle or arc parallel to it stays
// one; one that falls onto a line becomes that line segment; a polyline loses the points that now coincide); points,
// texts, dimensions, dots, hatches and meshes are moved onto it. Surfaces and polysurfaces are Skipped (nothing
// made); a curve that falls onto a single point gives Point (nothing made).
Flattened flattenOnto(const ON_Geometry& g, const ON_Plane& plane, double tol, std::unique_ptr<ON_Geometry>& out);

}  // namespace dn
