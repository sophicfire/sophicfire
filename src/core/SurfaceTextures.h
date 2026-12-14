// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N items 8 and 10): surface textures and basic sections.
//
// Textures are pictures made by formula, each repeating seamlessly, laid over a surface by 66S-2's Relief (white stands
// out along the normal): Hammered (66S-2's dents), Pitted (small deep pits, seeded), Nugget (rounded lumps with cracks
// between, seeded), Triangles, Hexagons, Squares and Diamonds (faceted pyramids, each facet flat), Raised points (sharp
// cones). Any picture file can be used instead.
//
// Basic sections are closed planar curves for sweeps (a ring's shank, a bangle, a handrail, a moulding, a mullion),
// `width` across and `height` high, standing on the x axis and centred on the y axis of a plane.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/PatchDrape.h"
#include "opennurbs.h"

namespace dn::textures {

const std::vector<std::string>& textureNames();  // Hammered, Pitted, Nugget, Triangles, Hexagons, Squares, Diamonds, RaisedPoints
// The texture's picture (size x size, white high), seamless; nothing for a name not in the list.
std::optional<GrayImage> texturePicture(const std::string& name, int size = 256, int seed = 1);

const std::vector<std::string>& profileNames();  // Round, Oval, Square, Rounded, HalfRound, Comfort, Drum, Knife, Bevel, Diamond, Trapezoid, Heart, Egg, Ogee, Channel
// The section on `plane` (x across, y up); null for an unknown name or a size not above 0.
std::unique_ptr<ON_Curve> basicProfile(const std::string& name, double width, double height, const ON_Plane& plane = ON_xy_plane);

}  // namespace dn::textures
