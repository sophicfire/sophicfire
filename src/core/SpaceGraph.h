// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72F (docs/commands/batch72_node_ecosystem.md, "72F"): a building as a complex of cells. Rooms (or masses, or a
// Building Rules building's flats, corridors and cores) are cells; the walls and slabs between two of them, or between
// one and the outside, are faces; doors, windows, stairs and open sides are openings on faces. The graph answers which
// rooms are side by side, which are joined (through a door, a stair or an open side), the shortest walk from the entrance
// to a room, which rooms have no window to the outside, and how long a storey's circulation is.
//
// The idea of a building as a non-manifold cell complex queried as a graph is the one the public description of the
// Topologic add-on gives; nothing of it was looked at beyond that description. The code, names and the way faces are
// found (plan edges of two cells lying on one line within a wall's thickness) are our own.
//
// Three ways in (SpaceGraphDoc.cpp and the space.* nodes):
//   - a building read by card 35C (core/ArchRecognize.h's BuildingModel: card 35A's room, wall, door and window objects,
//     or plain "Room ..." solids with holes in wall solids): cells from the rooms, openings with the rooms they join;
//   - a building made by card 45C's Building Rules (its pieces: units, cores, the storeys' floors, glass, stairs): flats
//     and cores are cells, each storey's floor less them (inside the outer walls) its corridors and lobbies;
//   - any set of masses: each closed solid a cell, faces where they touch; without doors (none given) cells side by side
//     or stacked are taken as open to each other (Options::openPlan), and said so.
//
// Batch 53 hook: when walls, slabs, doors and windows are objects that know the rooms on their two sides, a SpaceSource
// (setSpaceSource below) gives cells and openings with their cells set (OpeningIn::a and b), and the faces between them
// are still found here from the plans; nothing in the queries changes. Card 35A's objects already come in this way
// through the BuildingModel provider (core/ArchRecognize.h, setBuildingProvider).
//
// Plain C++ and openNURBS, no Qt. Lengths in model units; `mm` model units per millimetre for the defaults.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/UrbanPlan.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn {
class Document;
}

namespace dn::space {

using Pt = ON_2dPoint;
using Ring = std::vector<Pt>;
using Region = dn::urban::Region;
using ObjectId = std::uint64_t;  // as everywhere else (Document.h); unsigned long long is another type where long is 64 bits

enum class OpeningKind { Door, Window, Stair, Open };
// "door", "window", "stair", "open" and back (also "opening", "passage" for open; "lift", "elevator" for stair).
const char* openingWord(OpeningKind k);
bool readOpeningKind(const std::string& text, OpeningKind& out);

// A cell as given: its plan (one or more regions at its floor), from z0 up to z1.
struct CellIn {
    std::string name;               // "Living", "Unit 301", "Corridor 3F"
    std::string function;           // residential, office, corridor, core ... (free words)
    std::string kind;               // room, unit, corridor, lobby, core, storey, mass
    int level = -1;                 // -1: from z0 (cells whose floors are within half a metre are one level)
    std::vector<Region> plan;
    double z0 = 0, z1 = 0;
    double area = -1;               // -1: the plan's
    ObjectId source = 0;            // the document object it was read from (0: none)
};

// An opening as given: where it is (on its wall's line in plan; z its bottom), and, when known, the two cells it joins.
struct OpeningIn {
    OpeningKind kind = OpeningKind::Door;
    ON_3dPoint at = ON_3dPoint::Origin;
    double width = 0, height = 0;
    int a = -2, b = -2;             // cell indices (-1: the outside); -2: found from `at` (the face it is on)
    ON_3dPoint to = ON_3dPoint::UnsetPoint;  // a stair: where it arrives; a door out with `at` unset: placed on the
                                             // outside wall nearest this (else the cell's longest looking south)
    double walk = 0;                // a stair: the plan length walked on it (0: from at to to)
    ObjectId source = 0;
    std::string name;
    bool ifShared = false;          // a, b given and `at` unset: made only where the two share a wall (else said as unplaced)
};

struct Options {
    double mm = 0;                  // model units per millimetre (0: 1; graphOf: the document's)
    double gap = 0;                 // two cells' plan edges this far apart (a wall between) share a face (0: 500 mm)
    double minShared = 0;           // shorter shared lengths are no face (0: 300 mm)
    std::string openPlan = "auto";  // yes: cells side by side, or stacked, are open to each other; no; auto: yes when
                                    // no door or stair is given at all
    std::vector<std::string> entrances;  // cells (names or parts of them) entered from outside; empty: those with a door out
};

struct Cell {
    int index = 0;
    std::string name, function, kind;
    int level = 0;                  // index into Graph::levels
    std::vector<Region> plan;
    double z0 = 0, z1 = 0, area = 0;
    ON_3dPoint centre;              // the plan's centre (a point inside it) at the floor
    ObjectId source = 0;
    std::vector<int> faces, openings;
    double outsideWall = 0;         // length of its walls to the outside
    int windows = 0, doorsOut = 0;  // windows and doors to the outside
    bool circulation = false;       // a corridor, hall, lobby, landing, stair or core
};

struct Face {
    int a = -1, b = -1;             // the cells on its two sides (b -1: the outside)
    bool level = false;             // a slab (or roof, ground); false: a wall
    bool above = false;             // a level face to the outside above the cell (a roof); below: the ground
    double area = 0;
    Pt p0, p1;                      // a wall: its line in plan (midway between the two cells' edges)
    double z0 = 0, z1 = 0;          // a wall: from, to; a slab: both its height
    ON_3dPoint mid;
    std::vector<int> openings;
    std::string word() const;       // "wall", "outside wall", "slab", "roof", "ground"
};

struct Opening {
    OpeningKind kind = OpeningKind::Door;
    int face = -1;
    int a = -1, b = -1;
    ON_3dPoint at, to;              // to: a stair's arrival (else at)
    double width = 0, walk = 0;
    ObjectId source = 0;
    std::string name;
    bool assumed = false;           // made by the graph (open plan, 45C's doors), not given
};

struct Level {
    int index = 0;
    double z = 0;
    std::vector<int> cells;
};

struct Route {
    bool ok = false;
    std::string why;
    std::vector<int> cells;         // from the first entered to the room
    std::vector<int> openings;      // walked through (the first: the door in from outside)
    std::vector<ON_3dPoint> path;   // the door in, each opening, the room's centre
    double length = 0;
};

struct CirculationReading {
    int level = 0;
    std::vector<int> cells;         // its circulation cells
    double length = 0;              // walked: through each cell, the shortest tree joining its openings
    double area = 0;
    std::vector<std::vector<ON_3dPoint>> lines;  // that tree's lines
    std::string why;                // when it has none
};

struct Graph {
    std::string source;             // "building", "rules", "masses", or a SpaceSource's word
    double mm = 1;
    bool openPlan = false;
    std::vector<Cell> cells;
    std::vector<Face> faces;
    std::vector<Opening> openings;
    std::vector<Level> levels;
    std::vector<std::string> notes;

    // A cell by name: exact (case not minded), then the only one whose name has it; -1: none (`why` says).
    int find(const std::string& name, std::string* why = nullptr) const;
    // Cells sharing a wall with c (same level), and those above or below it (sharing a slab).
    std::vector<int> beside(int c) const;
    std::vector<int> stacked(int c) const;
    // Cells joined to c through a door, a stair or an open side.
    std::vector<int> connected(int c) const;
    // Openings to the outside that are doors (the way in); and the cells entered by them (Options::entrances first).
    std::vector<int> entrances() const;
    // The shortest walk from outside (from < 0: through any entrance) or from a cell to the cell `to`: from opening
    // to opening in plan, through stairs by their walk.
    Route route(int from, int to) const;
    // Every cell's walk from the entrance (-1: not reached).
    std::vector<double> walks() const;
    // Cells with no window to the outside.
    std::vector<int> noWindow() const;
    CirculationReading circulation(int level) const;

    std::vector<int> entranceCells;  // set by build from Options::entrances (empty: by doors out)
};

Graph build(const std::vector<CellIn>& cells, const std::vector<OpeningIn>& openings, const Options& o);

// ---- 45C's pieces (core/arch/BuildingRules.h's Piece, or the Building Rules node's geometry with its attributes)
struct PieceIn {
    std::string part;               // unit, core, floor, glass, stair, canopy (the rest are left out)
    std::string kind;               // finer (a core's "overrun" on the roof is left out)
    int storey = 0;
    std::string function, unit;
    const ON_Geometry* geometry = nullptr;
    ObjectId source = 0;
};
// The cells and openings of a building by rule: flats ("Unit 301") and cores are cells, each storey's floor inside the
// outer walls (`wall` thick) less them its corridors and lobbies; a door from every flat and core to the corridor or
// lobby it touches, the cores joined storey to storey by their stairs, windows from the glass, a door in from outside on
// the ground storey (by the canopy, else on its longest south-looking wall). `m` model units per metre.
void fromPieces(const std::vector<PieceIn>& pieces, double m, double wall, std::vector<CellIn>& cells, std::vector<OpeningIn>& openings,
                std::vector<std::string>& notes);

// A solid's plan at its foot: the regions of its lowest level faces (a brep, an extrusion); else its box's rectangle.
// z0 and z1 its box's bottom and top.
std::vector<Region> planAtFoot(const ON_Geometry& g, double tol, double& z0, double& z1);

// ---- the answer (MCP relations kind=spaces, the nodes' Graph output)
// query: summary, adjacent, connected, route, no_window, circulation, all; room / from / level as asked.
struct Ask {
    std::string query = "summary";
    std::string room, from;
    int level = -1;                 // circulation: -1 the ground (lowest) level
    bool geometry = false;          // plans, faces' lines, openings' points (to draw it)
    int limit = 80;                 // cells listed
};
json::Value answer(const Graph& g, const Ask& ask, std::string& error);
// The whole graph as JSON (with geometry) and back: the Graph output of space.graph, read by space.query.
json::Value toJson(const Graph& g);
bool fromJson(const json::Value& v, Graph& g, std::string& why);
// A few lines saying what the graph is ("12 cells on 3 levels, 31 faces, 14 doors ...").
std::vector<std::string> summaryLines(const Graph& g);

// ---- from the document (SpaceGraphDoc.cpp)
struct DocOptions {
    Options options;
    std::vector<ObjectId> ids;      // only these objects (empty: found)
    std::string from = "auto";      // auto, rooms, rules, masses
};
// auto: card 35C's rooms when there are any; else the Building Rules buildings (BuildingFromMass runs, made again in
// memory to have their flats and corridors, or baked Building Rules pieces); else the closed solids as masses.
Graph graphOf(const Document& doc, const DocOptions& o, std::string& error);

// Batch 53's hook (see the top): a source asked first; it returns false to leave the document to the ways above.
using SpaceSource = std::function<bool(const Document& doc, const DocOptions& o, std::vector<CellIn>& cells, std::vector<OpeningIn>& openings,
                                       std::string& source, std::vector<std::string>& notes)>;
void setSpaceSource(SpaceSource s);

}  // namespace dn::space
