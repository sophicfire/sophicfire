// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35B (docs/commands/arch_objects_semantics.md): intent layout. A room programme (names, areas, which rooms must be
// next to which, which must have a door between them, which way a room looks, a corridor) placed as ONE arrangement
// that meets it: no search and no optimisation (section 5, item 5). The arrangement is rooms in two bands either side
// of a corridor running the building's length (a double-loaded plan), or, without a corridor, one or two bands of rooms
// joined by doors; then it is built of card 35A's objects (walls, rooms, doors, optionally windows and room volumes)
// and the programme is checked on what was built with card 35C's semantics (areas, adjacency, doors, outlook, reach).
//
// DNURBS's own simple scheme, written for this card.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::arch::layout {

struct RoomReq {
    std::string name, use;
    double area = 0;                  // square metres wanted (at least); 0: whatever its band gives
    double maxArea = 0;               // square metres at most (0: no limit)
    std::vector<std::string> adjacent;  // rooms it must share a wall with
    std::vector<std::string> connect;   // rooms it must have a door to ("outside": a door out)
    std::string orientation;          // N, S, E, W: a side of it on the outside wall that way
    bool corridor = false;            // the corridor (use "corridor", or the name says corridor / hall / passage)
    double width = 0;                 // a corridor's clear width (model units; 0: from its area or 1800 mm)
    bool stair = false;               // card 36A, storeys: the room the stair stands in (at the same place on every storey)
};

struct Programme {
    std::vector<RoomReq> rooms;
    ON_2dPoint origin = ON_2dPoint::Origin;  // the footprint's corner
    double length = 0, depth = 0;     // the footprint's outer size along x and y (0: worked out from the areas)
    double wallThickness = 0;         // outer walls (0: 200 mm), inside the footprint
    double innerThickness = 0;        // partitions (0: as the outer walls)
    double storey = 0;                // storey height when a level is made (0: 3000 mm)
    double doorWidth = 0, doorHeight = 0;  // 0: 900 x 2100 mm
    double exitWidth = 0;             // doors out (0: 1200 mm)
    int exits = -1;                   // doors out of the corridor's ends (-1: 2 with a corridor, else 1)
    std::string entrance;             // without a corridor: the room with the door out (default: the first)
    std::string level;                // the level it is on (default: the lowest; made when there is none)
    bool volumes = false;             // also each room's volume (a closed solid "Room <name>")
    bool windows = false;             // a window in each room's outside wall(s) (orientation side first)
    double windowWidth = 0, windowHeight = 0, windowSill = 0;  // 0: 1200 x 1500, sill 900 mm
    // Card 36A.
    // shape: "bar" (the bands above), "L" (two wings round the south-west corner) or "courtyard" (four wings round an
    // open court). L and courtyard place the rooms in a chain round the wings, each with a door into the next, the
    // entrance= room with the door out; `wing` is a wing's outer depth (0: from the areas). No corridor in them.
    std::string shape = "bar";
    double wing = 0;
    // Storeys (layout storeys=[...]): the stair room (RoomReq::stair) goes first in the low band with this length along
    // it (so it is at the same place on every storey); the low band's share of the depth fixed (< 0: from the areas);
    // an upper storey has no door out, its rooms are reached from the stair room.
    double stairLength = 0;
    double bandShare = -1;
    bool upper = false;
};

// Reads the intent's arguments (areas in m2, lengths in model units; mm: model units per millimetre); empty `why`: fine.
Programme programmeOf(const json::Value& args, double mm, std::string& why);

struct PlacedRoom {
    std::string name;
    ON_2dPoint lo, hi;                // its clear rectangle (inside the walls); L and courtyard: the box of its wing part(s)
    int band = 0;                     // -1 corridor, 0 the low side (south or west), 1 the high side
    // Card 36A (L, courtyard): a point inside it and its clear area (a room round a corner is not a rectangle).
    std::optional<ON_2dPoint> seed;
    double area = 0;
};
struct PlacedWall {
    ON_2dPoint a, b;                  // its centre line (outer walls: the footprint's edge, the wall inside it)
    bool outer = false;
};
struct PlacedDoor {
    std::string a, b;                 // the rooms it joins ("outside")
    ON_2dPoint at;                    // on the wall's centre line
    double width = 0, height = 0;
    std::string why;                  // "to the corridor", "connect", "exit", "to reach it"
};
struct PlacedWindow {
    std::string room;
    ON_2dPoint at;
    std::string side;
};
struct Arrangement {
    std::string error;
    ON_2dPoint origin;
    double length = 0, depth = 0;
    bool alongY = false;              // the bands run along y (the footprint is deeper than long)
    std::vector<PlacedRoom> rooms;
    // Card 36A: rings of outer walls (each a closed polyline, the walls inside its left: counterclockwise round the
    // footprint, clockwise round a court). Empty: the first four walls are the footprint's rectangle (the bar).
    std::vector<std::vector<ON_2dPoint>> rings;
    std::string shape = "bar";
    double share = -1;                // the low band's share of the depth used (two bands)
    std::vector<PlacedWall> walls;    // outer walls first (counterclockwise from the origin), then partitions
    std::vector<PlacedDoor> doors;
    std::vector<PlacedWindow> windows;
    std::vector<std::string> notes;
};
// One arrangement for the programme (nothing built).
Arrangement arrange(const Programme& p, double mm);
// What the arrangement is, in lines (the dry run's answer: rooms with sizes and areas, walls, doors).
std::vector<std::string> describe(const Arrangement& a, double mm);

struct Requirement {
    std::string what;                 // "Office 1 area >= 12 m2", "Office 1 next to Corridor" ...
    bool met = false;
    std::string measured;             // what 35C read
};
// Builds it of 35A's objects (in the caller's undo step); the room ids by name. Empty `why`: built.
std::vector<std::pair<std::string, ObjectId>> build(Document& doc, const Programme& p, const Arrangement& a, std::string& why);
// The programme checked on the model with 35C's semantics (rooms found by name).
std::vector<Requirement> check(const Document& doc, const Programme& p);

// Card 36A: several storeys (args storeys=[{rooms: [...], ...}, ...] with the shared keys at the top): one programme a
// level on the same footprint, the stair room of each at the same place, a stair from each level to the next in it
// (stair={width, shape}), the upper floors' slabs with the stair holes. What was done, in lines; empty error: built.
struct StoreysResult {
    std::string error;
    std::vector<std::string> lines, notes;
    std::vector<ObjectId> made;
    std::vector<Requirement> requirements;
};
StoreysResult buildStoreys(Document& doc, const json::Value& args);

}  // namespace dn::arch::layout
