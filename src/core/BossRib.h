// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Boss, Rib and MirrorHole (docs/commands/solid_boss_rib.md): a closed planar curve grown into the solid as a post, an
// open curve thickened into a rib that reaches the solid's faces, and a hole cut again mirrored. Each result is joined
// into the solid as one closed solid, or nothing changes.

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct BossRibResult {
    std::unique_ptr<ON_Brep> brep;   // the solid with the boss / rib / hole; null when refused (why says so)
    std::unique_ptr<ON_Brep> added;  // the boss or rib itself, before joining (for previews); may be set when brep is not
    std::string why;
};

enum class BossMode { ToBoundary, Distance };

struct BossOptions {
    BossMode mode = BossMode::ToBoundary;
    double distance = 5;  // Distance: the boss's height above the face it stands on
    double draft = 0;     // degrees; positive: the boss narrows away from the face it stands on
    bool flip = false;    // grow the other way from the one towards the solid
};

// The way from the curve's plane to the solid: the plane's normal turned towards where the solid is met first (unset
// when the curve is not planar or the solid lies on neither side).
ON_3dVector bossDirection(const ON_Brep& solid, const ON_Curve& profile, double tol);

// The boss alone (not joined): the closed planar `profile` grown along `dir` until it stands in the solid's face (a
// little way into it), its outline at the free end the curve's own.
BossRibResult bossShape(const ON_Brep& solid, const ON_Curve& profile, ON_3dVector dir, const BossOptions& opt, double tol);
// The boss joined into the solid.
BossRibResult makeBoss(const ON_Brep& solid, const ON_Curve& profile, const BossOptions& opt, double tol);

enum class RibDirection { Normal, Plane };
enum class RibOffset { Center, Side };

struct RibOptions {
    double thickness = 1;
    RibDirection direction = RibDirection::Normal;  // grow along the curve plane's normal / in that plane
    RibOffset offset = RibOffset::Center;           // the curve in the middle of the rib / on one side of it
    bool flip = false;
};

// The rib alone (not joined): the open planar curve drawn on at both ends until it reaches the solid, made `thickness`
// thick, and grown towards the solid until it stands in its faces. `cplane` picks a straight curve's plane.
BossRibResult ribShape(const ON_Brep& solid, const ON_Curve& curve, const RibOptions& opt, const ON_Plane& cplane, double tol);
BossRibResult makeRib(const ON_Brep& solid, const ON_Curve& curve, const RibOptions& opt, const ON_Plane& cplane, double tol);

// MirrorHole: the hole one of whose faces (its wall) is `face` cut again mirrored in `mirror` (the hole stays).
BossRibResult mirrorHole(const ON_Brep& solid, int face, const ON_Plane& mirror, double tol);
// Which edge of face `face` a straight hole is recognised by (-1 with why when none).
int holeEdgeOfFace(const ON_Brep& solid, int face, double tol, std::string& why);

}  // namespace dn
