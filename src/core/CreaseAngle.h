// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DimCreaseAngle (docs/commands/analysis_annotation.md): at a point of a polysurface's edge, the two faces' directions
// away from the edge in the plane square to it, and the angle between them (a box's edge: 90 degrees).

#include <memory>
#include <optional>
#include <string>

#include "opennurbs.h"

namespace dn {

struct CreaseAt {
    ON_3dPoint at;            // on the edge, nearest the point given
    ON_3dVector tangent;      // the edge's direction there (unit)
    ON_3dVector dir1, dir2;   // into each face, square to the tangent (unit)
    double angle = 0;         // between dir1 and dir2, degrees
};

// Nothing (with `why`) for an edge with one face, or where the faces meet smoothly (within half a degree of 180).
std::optional<CreaseAt> creaseAt(const ON_Brep& b, int edge, const ON_3dPoint& near, std::string& why);

// The angle dimension of the crease, its arc through `arcPoint` (taken onto the plane square to the edge): which of the
// angles the point lies in is the one dimensioned. Null when the point is on the edge.
std::unique_ptr<ON_DimAngular> creaseDimension(const CreaseAt& c, const ON_3dPoint& arcPoint);

}  // namespace dn
