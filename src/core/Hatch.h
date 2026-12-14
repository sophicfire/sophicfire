// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Hatch (docs/commands/hatch.md): closed planar curves filled with a pattern, kept as openNURBS hatches (Rhino edits
// them as they are). The patterns are openNURBS's standard ones; a hatch names its pattern by its index in the
// document's pattern table (Document::hatchPatterns).

#include <memory>
#include <string>
#include <vector>

#include "core/Meshing.h"
#include "opennurbs.h"

namespace dn {

// The standard patterns, in the order a new document's table has them: Solid, Hatch1, Hatch2, Hatch3, Dash, Grid,
// Grid60, Plus, Squares (each with its index there set).
const std::vector<ON_HatchPattern>& standardHatchPatterns();

// Hatches for these curves: closed planar ones only (`skipped` counts the rest). Curves in one plane are sorted by
// how they nest: a loop inside an outline is a hole in it, a loop inside a hole is a new piece, and so on; each
// piece is one hatch. `cplane` gives the pattern's directions where the curves lie parallel to it.
std::vector<std::unique_ptr<ON_Hatch>> makeHatches(const std::vector<const ON_Curve*>& curves, const ON_Plane& cplane,
                                                   int patternIndex, double rotationRadians, double scale, double tol,
                                                   int* skipped = nullptr);

// A hatch's loops in 3d as points (outline first, then holes), for drawing and picking.
std::vector<std::vector<ON_3dPoint>> hatchLoops(const ON_Hatch& h);
// Its pattern's lines clipped to its region (with their dashes), in 3d. Empty for a solid pattern. At most about
// `maxLines` pattern lines are drawn: a pattern too fine for its region is thinned out.
std::vector<std::vector<ON_3dPoint>> hatchLines(const ON_Hatch& h, const ON_HatchPattern& pattern, int maxLines = 4000);
// The same, worked out once per hatch and pattern.
std::shared_ptr<const std::vector<std::vector<ON_3dPoint>>> cachedHatchLines(const std::shared_ptr<const ON_Geometry>& g,
                                                                               const ON_HatchPattern& pattern);
// Its region as triangles (for a solid fill), worked out once per hatch.
std::shared_ptr<const DisplayMesh> cachedHatchMesh(const std::shared_ptr<const ON_Geometry>& g);
// Whether a pattern fills solid (solid and gradient patterns), not with lines.
bool fillsSolid(const ON_HatchPattern& p);
// The region's area (outline less holes).
double hatchArea(const ON_Hatch& h);

}  // namespace dn
