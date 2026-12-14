// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Squish and Smash (docs/commands/squish.md): a surface that cannot be unrolled (curved both ways) pressed flat with as
// little stretch as it goes, and told how much.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class SquishMode {
    Squish,  // every triangle of a grid on the surface kept as near its own shape as the whole allows
    Smash,   // only the lengths along the surface's two directions kept (quicker, coarser; more stretch across)
};

struct SquishResult {
    std::vector<std::unique_ptr<ON_Brep>> faces;  // one flat face per face, trims kept, in a row in the XY plane
    std::unique_ptr<ON_Mesh> mesh;                // for a mesh: the same mesh laid flat
    std::vector<std::unique_ptr<ON_Curve>> curves;
    std::vector<ON_3dPoint> points;
    int curvesSkipped = 0, pointsSkipped = 0;
    int folded = 0;                    // triangles turned over in the flat layout (0 when it worked)
    double areaBefore = 0, areaAfter = 0;
    double longer = 0, shorter = 0;    // the most any edge of the grid got longer / shorter, as a share of it
    double average = 0;                // the average change of the edges' lengths, as a share
    std::string why;                   // nothing made
};

// Each face of `b` pressed flat on its own, on the same (u, v) parameters (so its trims are kept); the curves and points
// lying on the faces laid out with them. The faces lie in a row in the world XY plane from the origin, each seen from
// the side its normal points to.
SquishResult squishBrep(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, const std::vector<ON_3dPoint>& points,
                        SquishMode mode, double tol);

// A mesh pressed flat over its own triangles (Squish only); the result has the same vertices and faces.
SquishResult squishMesh(const ON_Mesh& m, double tol);

}  // namespace dn
