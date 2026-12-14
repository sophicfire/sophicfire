// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35L-B (docs/commands/ai_modeling_logic.md): a closed solid whose normals face inward has a negative volume. It
// looks exactly right on screen, but Booleans, weights and 3D printing go wrong. The commands that make solids (Cap,
// ExtrudeCrv Solid=Yes, OffsetSrf Solid=Yes, Loft, Revolve, Sweep1, Sweep2, ToNURBS) turn such a solid outward before
// adding it and say so; check valid reports one that is still inward (it does not change it).

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SolidOrientation {
    bool solid = false;    // a closed polysurface (the rest is not judged)
    bool flipped = false;  // it came out inward and was turned outward
    double volume = 0;     // signed, after any flip (positive: normals out); 0 when not a solid
};

// The brep's signed volume measured on its display mesh (positive: normals face out); NaN when it has no mesh.
double signedSolidVolume(const ON_Brep& b);
// Turns a closed brep whose normals face inward outward (Flip) and marks it as outward. Not a solid: left as it is.
SolidOrientation orientSolidOutward(ON_Brep& b);
// A sentence for a command's message about the solids it made: " Volume +240 (normals out)." for one, " 3 solids,
// volumes positive (normals out)." for more; when any came out inward: " 1 came out inside out (volume -240, normals
// in): turned outward." Empty when none is a solid.
std::string orientationNote(const std::vector<SolidOrientation>& made);

}  // namespace dn
