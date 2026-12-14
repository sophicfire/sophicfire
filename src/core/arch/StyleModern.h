// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49D (docs/commands/batch49_styles.md, "49D 做完"): 49B's modern components placed on a 45C building. A style's
// elements.list names them (ids or aliases); Building Rules puts them on its facades, floors and roof:
//   brise-soleil        an egg crate of fins and shelves in front of every sunny facade above the ground storey
//   timber-battens,     screens standing just off the facades above the ground storey: battens on alternate bays
//   perforated-panel    (a checker), a perforated sheet in a gradient (more bays covered higher up); coarser on big
//                       buildings
//   double-skin         a second glass skin with a walkway at each floor, round every storey above the ground
//   cantilever-slab     the floor slabs carried out past the walls as a ring at every floor (horizontal bands)
//   green-balcony       planted balconies on every other bay, staggered storey to storey, on sunny facades
//   space-truss         tube trusses over a flat roof on posts (exposed structure)
//   membrane-canopy     a saddle of fabric on masts over the main entrance
// Kept apart from StylePlace (49B) so the styles cards can grow side by side. Plain C++, no Qt.

#include <functional>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/arch/ComponentType.h"
#include "core/arch/StyleKit.h"

namespace dn::arch::building::styled {

struct Modern {
    dn::component::TypePtr shade, screen, skin, ledge, green, truss, membrane;
    double m = 1;        // model units per metre
    bool full = true;    // full detail
    bool light = false;  // a tall or large building: coarser screens, fewer plants
    bool any() const { return shade || screen || skin || ledge || green || truss || membrane; }
};
// The modern components among a style's element names (ids or aliases, through `types` then the library).
Modern resolveModern(const std::vector<std::string>& names, const std::function<dn::component::TypePtr(const std::string&)>& types, double m, bool full);

// One facade of a storey (its outer face on the plan line a -> b, outwards on the right), the wall from zb up h, the
// slab under it `slab` thick: shading, screens, a second skin and planted balconies. `bearing`: where it looks
// (degrees from north); `storeys`: the building's storey count; `bay`: its bay width; `door`: the entrance door's
// middle along it (-1: none) for the canopy.
void facadeDress(kit::Kit& k, const Modern& s, const Pt& a, const Pt& b, double zb, double h, double slab, int storey, int storeys, double bearing, double bay,
                 double door);
// The floor slab carried out past the walls round a storey's plan: from z up `thick`, reaching out of the wall line.
// False when the style has no cantilever slab.
bool ledgeRing(kit::Kit& k, const Modern& s, const Region& plan, double z, double thick, double wall);
// Card 49E: a flat roof's slab carried out past the walls as a thin plate (Wright's Usonian houses, Neutra, Mies's
// pavilions): round the plan (and into courtyards) from z up `thick`, reaching `reach` out of the wall line, a level
// edge. Plain: no component needed.
void roofPlate(kit::Kit& k, const Region& plan, double z, double thick, double reach, double wall);
// Trusses over a flat roof whose top is at z (above the parapet), along the plan's longest side, on posts.
void roofTruss(kit::Kit& k, const Modern& s, const Region& plan, double z, double parapet);

}  // namespace dn::arch::building::styled
