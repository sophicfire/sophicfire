// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RoundHole and MakeHole (docs/commands/holes.md): a profile swept into a solid and taken away from it.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct HoleResult {
    std::unique_ptr<ON_Brep> brep;  // the solid with the hole; null when refused (why says so)
    std::string why;
};

// A closed planar profile swept along `dir` into the solid: from where it first meets the solid, `depth` deep
// (depth <= 0: right through). The hole must take something away and leave one solid.
HoleResult cutHole(const ON_Brep& solid, const ON_Curve& profile, ON_3dVector dir, double depth, double tol);

// Batch 33A (docs/commands/ai_native_intents.md): a round hole's mouth: none, a counterbore (a wider flat-bottomed
// step, `diameter` across and `depth` deep from the surface) or a countersink (a cone `diameter` across at the surface,
// `angle` its full angle in degrees).
struct HoleHead {
    enum class Kind { None, Counterbore, Countersink };
    Kind kind = Kind::None;
    double diameter = 0, depth = 0, angle = 90;
};

// A round hole of `diameter` at `at` (on the solid's surface), going along `dir` (into the solid); with its head (the
// head's diameter must be more than the hole's; a counterbore less deep than a blind hole).
HoleResult roundHole(const ON_Brep& solid, const ON_3dPoint& at, ON_3dVector dir, double diameter, double depth,
                     double tol, const HoleHead& head = {});

// The solid less a closed cutter, refused unless it takes something away and leaves one solid.
HoleResult subtractCutter(const ON_Brep& solid, ON_Brep cutter, double tol);

// Where a hole goes on face `face` at `at`: origin there, normal out of the solid, x the construction plane's x
// laid onto the face (its y or z where x runs along the normal).
ON_Plane holeFrame(const ON_Brep& solid, int face, const ON_3dPoint& at, const ON_Plane& cplane);

// PlaceHole: the closed planar outline moved so `base` (on its plane) lands on the frame's origin, laid flat on
// the frame (its own frame taken as for holeFrame, from the construction plane), turned by `rotation` radians
// about the normal, and cut in along the frame's normal (depth <= 0: through).
HoleResult placeHole(const ON_Brep& solid, const ON_Curve& profile, const ON_3dPoint& base, const ON_Plane& target,
                     double rotation, double depth, const ON_Plane& cplane, double tol);

// The outline as PlaceHole lays it on the frame (null when it is not closed and planar), and where a RevolvedHole
// section goes (for previews).
std::unique_ptr<ON_Curve> placedOutline(const ON_Curve& profile, const ON_3dPoint& base, const ON_Plane& target, double rotation,
                                        const ON_Plane& cplane, double tol);
ON_Xform sectionPlacement(const ON_Line& axis, const ON_Plane& target);

// RevolvedHole: half a hole's section (an open planar curve in one plane with the centre line), closed onto the
// centre line and turned round it, set with the centre line's first point on the frame's origin and the line
// running in along the normal, and taken away.
HoleResult revolvedHole(const ON_Brep& solid, const ON_Curve& section, const ON_Line& axis, const ON_Plane& target, double tol);

// The direction into the solid through face `face` at the point nearest `at` (against the face's outward normal).
ON_3dVector inwardAt(const ON_Brep& solid, int face, const ON_3dPoint& at);

// For MakeHole: the normal of the profile's plane, turned towards the solid. Unset when the curve is not planar.
ON_3dVector holeDirection(const ON_Brep& solid, const ON_Curve& profile, double tol);

}  // namespace dn
