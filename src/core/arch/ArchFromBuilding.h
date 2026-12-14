// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 53D (docs/commands/batch53_plan.md, "53D"): a building made by rule (BuildingFromMass, or the Building Rules
// node's baked pieces) made into architecture objects (core/arch/ArchObject.h) once: a level for each storey and the
// roof (card 51A's levels at that height are used as they are), a slab for each floor (51A's mass floors used where
// they are), the flats, corridors, lobbies and cores as rooms (the cells card 72F reads from the building), the cores'
// stairs as U stairs, the structure's columns and beams (card 52C's lines, or a regular grid), and the curtain walls
// (card 59F's record on its pieces) as curtain wall objects, storeys over storeys on the same plan in one, and the outside
// walls with their windows and doors as wall, window and door objects (FacadeWalls.h: a storey whose walls are all upright
// and flat with rectangular openings; the others stay pieces). The pieces made into objects are taken out; the balconies,
// partitions, trims and roof stay pieces. A BuildingFromMass run no
// longer follows its mass afterwards (nor does its structure): changing the mass needs BuildingFromMass again.
// Inside the caller's undo step. Our own code.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn::arch::frombuilding {

struct Options {
    std::string parts = "all";          // all, or some of: levels slabs rooms stairs structure curtain walls (space or comma)
    std::string columns = "structure";  // structure (52C's lines; a grid when there are none), grid, none
    double spacing = 0;                 // a grid's spacing (model units; 0: 8.4 m)
};

struct Result {
    bool ok = false;
    std::string why;
    std::string said;                   // the answer (a paragraph)
    int buildings = 0;
    int levels = 0, levelsKept = 0, slabs = 0, slabsKept = 0, rooms = 0, stairs = 0, columns = 0, beams = 0, curtainWalls = 0;
    int walls = 0, windows = 0, doors = 0;
    int removed = 0;                    // pieces (and structure lines) taken out
    std::vector<std::string> left;      // what was not made into objects, and why
    std::vector<ObjectId> objects;      // made or kept as objects
    double seconds = 0;
};

// The buildings one of whose pieces (or masses) is in `among` (empty: every building of the document).
Result convert(Document& doc, const std::vector<ObjectId>& among, const Options& o);

}  // namespace dn::arch::frombuilding

namespace dn::arch {
// Card 53E (ArchSpace53.cpp): card 72F's space graph reads the architecture objects first (source "objects") when the
// model has batch 53's objects or rooms made by ArchFromBuilding. Installed with card 35A's building provider.
void installSpaceSource53();
}  // namespace dn::arch
