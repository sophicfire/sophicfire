// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35L-B (docs/commands/ai_modeling_logic.md): an intent checks what is clearly impossible before it acts, and
// refuses with the reason and a value that works, instead of failing half way (a fillet bigger than the face beside it,
// a pocket deeper than the wall, a hole wider than its face, a shell thicker than half the wall). Each check gives ""
// when the request can work (or when it cannot tell), the refusal's sentence otherwise.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// How thick the solid is under point p of face `face` (straight in along the face's inward normal, to where the ray
// leaves the solid); negative when it cannot tell.
double thicknessUnder(const ON_Brep& b, int face, const ON_3dPoint& p);

// A value comfortably inside a limit, for "give at most ..." (0.9 of it, rounded down to two figures).
double workableBelow(double limit);

// Fillet (or chamfer) of `size` on these edges: each convex edge's neighbouring face must be wider across than the
// size (half as wide when the same rounding takes from its other side too).
std::string checkEdgeRounding(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer);
// Card 77L: the same, measured once for any size (a size is refused at `limit` and above; 1e300: no limit known). The
// measuring takes rays through the solid, and asking again for each smaller size took minutes on a grooved body.
struct EdgeRoundingLimit {
    int edge = -1;       // as given
    double limit = 1e300;
    std::string why;     // "face 3 beside edge 7 is only 2.4 across (from x,y,z)"
};
std::vector<EdgeRoundingLimit> edgeRoundingLimits(const ON_Brep& b, const std::vector<int>& edges);
std::string edgeRoundingRefusal(const std::vector<EdgeRoundingLimit>& limits, double size, bool chamfer);

// A round (diameter) or rectangular (width x length along the frame's x and y) footprint at the frame's origin on a
// planar face: every point of its outline must lie on the face. `what` names it ("the hole", "the pocket").
std::string checkFootprint(const ON_Brep& b, int face, const ON_Plane& frame, bool round, double width, double length, const std::string& what);

// A blind cut `depth` deep into face `face` at p: less than the solid is thick there. `through` names what to use instead.
std::string checkDepth(const ON_Brep& b, int face, const ON_3dPoint& p, double depth, const std::string& what, const std::string& through);

// A shell's wall `thickness` against the solid's thinnest part (measured by the caller, 0 when unknown): under half of
// it for a closed shell, under all of it with faces left open.
std::string checkShell(double thickness, double thinnest, const ON_3dPoint& at, bool open);

}  // namespace dn
