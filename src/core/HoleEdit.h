// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveHole, CopyHole, RotateHole, ArrayHole, ArrayHolePolar (docs/commands/hole_edit.md): a straight hole in a
// planar face recognised, and the same hole cut again elsewhere.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct HoleShape {
    std::shared_ptr<const ON_Curve> profile;  // where it opens, in the face's plane
    ON_3dVector dir = ON_3dVector::UnsetVector;  // into the solid (unit)
    double depth = 0;                            // blind hole's depth; 0: right through
    ON_Plane plane;                              // the face's plane, normal out of the solid
    ON_3dPoint marker;                           // a point on its edge (to find it again)
    ON_3dPoint centre;                           // middle of its outline
    // Batch 30C (docs/commands/ai_native_schema.md): a round hole in a cylindrical face (a cross hole in a shaft). Its
    // profile is then the circle square to the hole's axis where the hole starts (as RoundHole cut it), `plane` that
    // circle's plane; `curved` set, and `turnAxis` / `axisPoint` the face's own axis, which ArrayHolePolar and
    // RotateHole turn about (a planar face's holes turn about its normal).
    bool curved = false;
    ON_3dVector turnAxis = ON_3dVector::UnsetVector;
    ON_3dPoint axisPoint = ON_3dPoint::UnsetPoint;
};

// The hole one of whose edges is `edge`: a hole in a planar face of a solid whose wall runs straight along the
// face's normal (a through hole, or a blind one with a flat bottom); since batch 30C also a round hole in a cylindrical
// face whose wall is a cylinder. Nothing (why set) for anything else.
std::optional<HoleShape> holeAt(const ON_Brep& b, int edge, double tol, std::string& why);

struct HoleEditResult {
    std::unique_ptr<ON_Brep> brep;  // null when refused (why says so); the object is then left as it was
    int made = 0;                   // holes cut
    int skipped = 0;                // batch 30C: places where the same through hole is already (half a turn round a shaft)
    std::string why;
};

// The holes cut again at each of `places` (transforms of the holes as they are). Without `keep` the holes where
// they are now are filled first (moving); with it they stay (copying, arrays).
HoleEditResult placeHoles(const ON_Brep& b, const std::vector<HoleShape>& holes, const std::vector<ON_Xform>& places,
                          bool keep, double tol);

}  // namespace dn
