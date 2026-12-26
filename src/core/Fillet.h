// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Fillet and chamfer between two straight segments. See docs/commands/fillet.md, chamfer_curves.md.

#include <memory>
#include <optional>
#include <string>

#include "opennurbs.h"

namespace dn {

// A segment to fillet and a point on the side of it to keep (the part beyond the lines'
// intersection, seen from that point, is cut off).
struct FilletEdge {
    ON_Line line;
    ON_3dPoint keep;
};

struct LineFilletResult {
    ON_Line a, b;               // the segments trimmed or extended to the tangent points, same direction as given
    std::optional<ON_Arc> arc;  // from a's tangent point to b's; none for radius 0
    std::optional<ON_Line> chamfer;  // chamferLines: from a's cut point to b's; none for distances 0
    // Set when there is no fillet: why, and for a radius that is too large, the largest that fits.
    std::string error;
    double maxRadius = 0;
    double maxDistance[2] = {0, 0};  // chamferLines: the longest distance each kept part allows
    bool ok() const { return error.empty(); }
};

LineFilletResult filletLines(const FilletEdge& a, const FilletEdge& b, double radius, double tol);

// A straight chamfer from `da` along a's kept part to `db` along b's (measured from where the lines meet).
// A distance too large gives the error "The distance is too large." with maxDistance set.
LineFilletResult chamferLines(const FilletEdge& a, const FilletEdge& b, double da, double db, double tol);

// Between any two open curves in one plane (lines, arcs, free-form; docs/commands/fillet_chamfer_curves_2.md):
// each keeps the part on `keepA` / `keepB`'s side of where they meet (the meeting nearest `near`), trimmed,
// or extended along its own course, to the fillet or chamfer.
struct CurveCorner {
    std::unique_ptr<ON_Curve> a, b;  // the curves trimmed or extended, same direction as given
    std::unique_ptr<ON_Curve> link;  // the fillet arc or chamfer line between them; none for 0
    std::string error;
    double maxDistance[2] = {0, 0};  // chamfer: the longest distance each kept part allows
    bool ok() const { return error.empty(); }
};
CurveCorner filletCurves(const ON_Curve& a, const ON_3dPoint& keepA, const ON_Curve& b, const ON_3dPoint& keepB,
                         const ON_3dPoint& near, double radius, double tol);
CurveCorner chamferCurves(const ON_Curve& a, const ON_3dPoint& keepA, const ON_Curve& b, const ON_3dPoint& keepB,
                          const ON_3dPoint& near, double da, double db, double tol);

}  // namespace dn
