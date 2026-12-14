// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 46E (docs/commands/procedural_architecture.md, 46E): a storey of homes split into units by rule, for 45C's
// Building Rules. Three ways in, chosen by the plan:
//  - point access (a compact plan round one core, 45B's point towers): a lobby round the core, the units round it
//    like the pieces of a cake, cut at even lengths of facade (each a corner unit when there are four);
//  - double-loaded (a slab deep enough for homes on both sides): a corridor along the plan's middle line, units either
//    side from the corridor to the facade, full-depth units at the ends;
//  - single-loaded (a shallow slab): a corridor along the north side (the courtyard side of a perimeter block), the
//    units on the sunny side, the cores joined to the corridor by a lobby.
// Units are a whole number of bays wide, sized to the target area. The cut is one planar arrangement (45B's): the plan's
// inside, the cores, the corridor and lobbies, cut lines across the middle line; faces labelled by unit and dissolved.
// Plain C++, no Qt.

#include <string>
#include <vector>

#include "core/UrbanPlan.h"

namespace dn::arch::building::units {

using Pt = ON_2dPoint;
using Ring = std::vector<Pt>;
using Region = dn::urban::Region;

struct Core {
    Pt c;
    ON_2dVector dir;  // along (unit)
    double l = 0, w = 0;
    Ring ring() const;
};

struct Params {
    double m = 1;            // model units per metre
    double wall = 0.3;       // outer wall thickness (model units): units start at its inside face
    double corridor = 1.6;   // corridor width (model units)
    double unitArea = 85;    // aimed for, model units squared
    double bay = 3.6;        // units are a whole number of bays wide (model units)
    double minDouble = 15;   // plans at least this deep (model units) are double-loaded
    std::string access = "auto";  // auto, point, double, single
    std::string type;        // 45B's footprint type when known (point: point access)
};

struct Wall {
    Pt a, b;
    bool corridor = false;   // between a unit and the corridor (a door is left in it)
    bool door = false;       // this piece ends at a door gap
};

struct Layout {
    bool ok = false;
    std::string access;                // point, double, single
    std::vector<Region> units;         // to the walls' centre lines, the outer walls' inside face
    std::vector<Region> corridor;      // corridors, lobbies
    std::vector<Wall> walls;           // centre lines of the inner walls (door gaps already left out)
    double net = 0;                    // inside the outer walls, less the cores
    double corridorArea = 0;
    std::vector<std::string> notes;
};

Layout layout(const Region& plan, const std::vector<Core>& cores, const Params& p);

}  // namespace dn::arch::building::units
