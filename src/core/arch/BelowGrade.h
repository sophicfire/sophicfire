// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C8 (docs/commands/batch74_design_moves_library.md "74C8 完成"): below grade. A metro entrance is a hole going
// down plus one cover; without the going down it reads as a kiosk. Three style moves (StyleMoves.h; BelowGrade.cpp,
// BelowGradeCover.cpp):
//   - ground_plane: a thin paving slab round the building over the plot it uses, open where something goes down (a
//     stair hole, a sunken court, a sunken ring, a pool's basin, a path). The site elements that sink (74C4) remake it;
//     once made, every later site element remakes it so it reaches under that one too.
//   - below_grade: storeys under the ground (a hall or platform level, a box under a deck), stair holes cut through the
//     ground with stairs and escalator bands down to the level, a sunken court with stairs or a ramp, lightwells over the
//     hall, or the building itself set down (a sunken hall, its roof a plaza when it is set down its whole height).
//   - entrance_cover: the iconic cover over each stair hole: a canopy (on posts or a row of umbrella columns), a disc, a
//     shell landing on its corners, a vault (a groin vault where two cross, or one barrel), a wavy wall with no roof, or
//     walkable planted terraces round the hole; open or glazed.
// Pieces are Building Rules' part Site (glass part Glass): site_ground; below_* under the ground (below_roof the deck
// over the hall, below_wall, below_floor, below_stairs, below_escalator, below_hole the parapet round a stair hole,
// below_court ...); cover_* the covers. Measures below_grade_depth, stair_hole_count, ground_open_share.

#include <string>

#include "opennurbs.h"

namespace dn::arch::belowgrade {

// The material key (paving, stone, metal, brick, planting, cover) and plain colour of the site kinds this card makes;
// null / false for any other kind (BuildingRules' siteMaterial and siteColour ask here first).
const char* materialOf(const std::string& kind);
bool colourOf(const std::string& kind, ON_Color& out);
// The pieces the architecture measures leave out (the ground plane and what is under it: they would be read as the
// building's floors and walls); this card's own measures read them.
bool underground(const std::string& kind);

// below_grade_depth, stair_hole_count, ground_open_share (core/arch/ArchFit.h's parts measures); once.
void registerMeasures();

}  // namespace dn::arch::belowgrade
