// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35C (docs/commands/arch_objects_semantics.md): building semantics, the relations an AI client reads and measures
// on a building (core/ArchRecognize.h's BuildingModel): the room table, spatial depth and circulation from the
// entrance, human scale against normal ranges, solid and void per facade, order (grid lines, alignment, rhythm),
// composition (symmetry, base / body / top, the main mass), the skin's panels, orientation, daylight, cross
// ventilation and sun shading. Facts and numbers only: nothing here says good or bad; `check` compares them with
// requirements the client gives (buildingChecks).
//
// Read by MCP's read_building and check (checks=["building"]), and by the eval judge (tools/eval/evallib_arch.py reads
// the control channel's `building` answer instead of its own copy of these algorithms).

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/ArchRecognize.h"
#include "core/ObjectInfo.h"

namespace dn::arch {

// A range; either end may be open. `exact` a single value (within 1e-6 relative).
struct Range {
    std::optional<double> lo, hi;
    bool contains(double v) const;
    std::string text() const;  // "850..", "0.3..0.5", "..1200"
};

// ---- circulation (流线) and spatial depth (层次) ---------------------------------------------------------------------
struct RouteOptions {
    Range doorWidth;                 // doors outside this are left out (and listed as narrow)
    std::optional<double> floorTol;  // an opening is a door for a room when its sill is within this of the floor (100 mm)
    std::string entrance;            // walk from this room's doors to the outside (a name or part of one); empty: every exit
};
struct Door {
    int opening = 0;                 // index into BuildingModel::openings
    std::vector<ObjectId> rooms;     // one room: a door to the outside
    bool exit = false;
};
// Card 36A: a stair joining the room at its foot to the room it comes up into (found from its treads: every solid among
// BuildingModel::others with three or more up-facing tread levels, handrail tops left out). Walking up it costs `walk`:
// the plan length along its treads from the foot to the top (its run, landings included).
struct StairLink {
    ObjectId stair = 0;
    ObjectId from = 0, to = 0;       // the rooms at its foot and at its top (0: none found)
    ON_3dPoint foot, top;            // where it is stepped onto and off (one going before its first tread, past its last)
    double walk = 0;                 // plan length walked on it
    double rise = 0;
    std::string why;                 // when from or to is missing
};
std::vector<StairLink> stairLinks(const BuildingModel& m);
struct Circulation {
    std::vector<Door> doors;         // the openings walked through
    std::vector<int> narrow;         // doors left out by doorWidth (openings)
    int exits = 0;                   // doors to the outside
    std::vector<ObjectId> reached, unreached;
    std::map<ObjectId, int> depth;          // doors passed from outside (a room opening to the outside: 1)
    std::map<ObjectId, double> distance;    // walked from the nearest exit (or the entrance's) to the room's middle
    std::map<ObjectId, std::vector<ObjectId>> path;  // the rooms walked through, from the entrance
    std::map<ObjectId, std::vector<int>> missingDoor;  // an unreached room: the openings in its walls that are not doors
    // Card 36A: the stairs read; those with both rooms join them like a door (depth counts one step up a stair as one
    // door; walking includes the stair's own length).
    std::vector<StairLink> stairs;
};
Circulation circulation(const BuildingModel& m, const RouteOptions& o);

// ---- each room's outlook: openings to the outside, daylight, cross ventilation (朝向、采光、通风) -----------------------
struct Outlook {
    ObjectId room = 0;
    std::vector<std::pair<int, std::string>> exterior;  // (opening, the side it looks to from the room)
    std::string sides;               // "NS", "E" ...: the sides with an opening to the outside
    bool daylight = false;           // a window (not a door) to the outside
    bool crossVent = false;          // openings to the outside on two opposite sides
    double windowArea = 0;           // windows to the outside
};
std::vector<Outlook> outlooks(const BuildingModel& m);

// ---- facades: solid and void (虚实), and the openings' order on them (秩序) -------------------------------------------
struct Facade {
    std::string side;                // N, S, E, W; card 36A: also NE, SE, SW, NW (walls off the axes, 8 compass directions)
    double wallArea = 0;             // the outermost upright faces looking that way (within `depth`), openings not in
    double windowArea = 0, doorArea = 0;
    int windows = 0, doors = 0;
    double wwr = 0;                  // (windows + doors) / (wall + windows + doors)
    double wwrWindows = 0;           // windows only
    double lowerShare = 0;           // the share of the openings' area below the facade's middle height
    std::vector<double> columns;     // the openings' centres along the facade, clustered (tol 20 mm)
    std::vector<double> rows;        // their sills, clustered
    std::vector<double> bays;        // between the columns
    std::string rhythm;              // equal, symmetric (A B A), alternating (A B A B), irregular, single, none
    // Card 36A: openings on a storey above the facade's lowest storey with openings, with one on a storey below in the
    // same column (a ground-floor door beside a window no longer makes the window "unaligned"). Without levels: above
    // the facade's lowest row, as card 35C read it.
    int aligned = 0;
    std::vector<int> unaligned;      // those without (openings)
    // Card 36A: the openings storey by storey (the level each one's sill is on): rows as sills over that floor, columns.
    struct Storey {
        int level = -1;              // index into BuildingModel::levels (-1: no levels)
        std::string name;
        int openings = 0;
        std::vector<double> rows, columns;
    };
    std::vector<Storey> storeys;
    ON_2dVector direction = ON_2dVector::ZeroVector;  // the way it looks (unit)
    // Card 37E: its openings (indices into BuildingModel::openings) by their place along it, with that place.
    std::vector<std::pair<int, double>> openingsAlong;
    std::optional<double> symmetry;  // the openings mirrored about the facade's middle: the farthest one is off by
};
std::vector<Facade> facades(const BuildingModel& m, double depth);

// ---- rooms side by side ----------------------------------------------------------------------------------------------
struct Adjacency {
    ObjectId a = 0, b = 0;
    bool sameLevel = false;          // their heights overlap
    double gap[2] = {0, 0};          // along X and Y: how far apart their boxes are (negative: overlapping)
    double shared[2] = {0, 0};       // across: how much of that side they share
    std::vector<int> doors;          // openings joining them
};
std::vector<Adjacency> adjacency(const BuildingModel& m, const std::vector<ObjectId>& among = {});

// ---- order: grid lines, rhythm, stacking (秩序) ----------------------------------------------------------------------
struct GridReading {
    std::vector<double> lines, bays;
    std::string rhythm;
};
// Values along an axis (0 x, 1 y, 2 z) of each solid: its box's "center", "min" or "max".
std::vector<double> valuesAlong(const std::vector<Solid>& solids, int axis, const std::string& at);
GridReading gridOf(const std::vector<double>& values, double tol);
std::string rhythmOf(const std::vector<double>& bays, double tol);
struct Stacked {
    int count = 0;
    std::vector<ObjectId> lone;      // above the lowest with nothing right under them
};
Stacked stacked(const std::vector<Solid>& solids, double tol);

// ---- levels (层次) ---------------------------------------------------------------------------------------------------
// The levels of solids' bottoms (or tops), clustered within tol.
std::vector<double> levelsOf(const std::vector<Solid>& solids, bool tops, double tol);

// ---- stairs and ramps (流线, 尺度) -----------------------------------------------------------------------------------
struct Stair {
    std::vector<ObjectId> ids;
    std::string error;               // "2 treads" ...
    std::vector<double> rises;       // from the bottom, each tread level over the one below
    std::vector<double> goings;      // tread depths (landings left out)
    std::vector<double> landings;    // treads deeper than `landing`
    double meanRise = 0;
    double slope = 0;                // total rise over total going
    double run = 0, rise = 0;
};
// Each solid's treads (up-facing level faces), or all of them taken as one stair (`together`).
std::vector<Stair> stairs(const std::vector<Solid>& solids, bool together, double landing);
struct Ramp {
    ObjectId id = 0;
    double slope = 0;                // rise over run of its steepest up-facing sloping face
};
std::vector<Ramp> ramps(const std::vector<Solid>& solids);

// ---- sun and shading (朝向、遮阳) ------------------------------------------------------------------------------------
struct Sun {
    double azimuth = 180;            // degrees clockwise from north (+Y)
    double altitude = 45;            // degrees above level
    ON_3dVector toward() const;      // a unit vector toward the sun
};
struct Shade {
    int opening = 0;
    std::optional<double> depth;     // how far the deepest shade over it reaches out past the glass
    double under = 0;                // the shade's underside
    std::vector<std::pair<double, double>> shaded;  // (sun altitude, share of the window's height shaded)
    std::vector<std::pair<double, bool>> toSill;    // (sun altitude, the sun kept off the glass down to the sill)
};
// The windows looking to `side` (by the walls' middle) and the shades over them, for suns square to the facade at
// these altitudes (the judge's shading).
std::vector<Shade> shading(const BuildingModel& m, const std::vector<Solid>& shades, const std::string& side,
                           const std::vector<double>& altitudes);
struct SunOnWindow {
    int opening = 0;
    bool facesSun = false;           // the sun is in front of it
    double profile = 0;              // the sun's height seen square to the facade (degrees)
    double shaded = 0;               // the share of its height a shade over it keeps in shadow (1 when facing away)
};
std::vector<SunOnWindow> sunOnWindows(const BuildingModel& m, const std::vector<Solid>& shades, const Sun& sun);

// ---- human scale (尺度) ----------------------------------------------------------------------------------------------
struct ScaleItem {
    std::string what;                // "door height", "stair rise" ...
    std::string element;             // "door 900x2100 Room Hall | outside", "Room Corridor", "stair 12"
    double value = 0;
    Range normal;                    // in model units
    bool outside = false;
};
std::vector<ScaleItem> scaleItems(const BuildingModel& m, const std::vector<Stair>& stairs, const std::vector<Ramp>& ramps);

// ---- composition (构图) ----------------------------------------------------------------------------------------------
struct Composition {
    std::optional<double> symmetryX, symmetryY;  // rooms and openings mirrored across the plan's middle (x: left-right)
    std::vector<double> storeyHeights;
    std::optional<double> base, body, top;       // shares of the height: the lowest storey, the middle ones, the top one
    std::optional<double> mainMass;              // the largest mass's box volume over all of them
    ObjectId mainMassId = 0;
    int masses = 0;
};
Composition composition(const BuildingModel& m);

// ---- skin (表皮): panels' sizes, warp and types ----------------------------------------------------------------------
struct Skin {
    int panels = 0;
    double minSide = 0, maxSide = 0, minArea = 0, maxArea = 0, maxWarp = 0, meanWarp = 0;
    int types = 0;
    std::vector<ObjectId> notPanels;  // given, but not a 3- or 4-cornered face
};
Skin skinOf(const Document& doc, const std::vector<ObjectId>& ids, double typeTol);

// ---- read_building ---------------------------------------------------------------------------------------------------
struct BuildingQuery {
    RecognizeOptions recognize;
    std::set<std::string> include;   // sections; empty: summary, rooms, circulation, facades
    std::string room;                // only rooms whose name has this (case not minded)
    RouteOptions route;
    double facadeDepth = 0;          // model units (0: 50 mm)
    std::optional<Sun> sun;
    std::vector<ObjectId> shades, panels, stairIds, columns;  // empty: found (shades: every other solid)
    // Readings of chosen objects (the judge's storeys, grid, stacked, steps; also for any group an AI picks).
    struct Group {
        std::vector<ObjectId> ids;
        int axis = 0;
        std::string at = "center";
        double tol = 10;
        bool together = false;
        double landing = 800;
    };
    std::optional<Group> grid, levels, stairs, stacked;
    std::vector<ObjectId> among;     // adjacency: every pair of these rooms, side by side or not (the judge's)
    std::optional<std::string> shadingSide;        // with altitudes: the judge's shading
    std::vector<double> altitudes;
    int limit = 60;                  // rows a list (rooms, openings ...)
};
// The sections known (for errors and describe_tool).
const std::vector<std::string>& buildingSections();
Info readBuilding(const Document& doc, const BuildingQuery& q);

// ---- check's building requirements -------------------------------------------------------------------------------------
struct BuildingRequirements {
    RecognizeOptions recognize;
    RouteOptions route;
    bool reach = false;                       // every room reached from outside through doors
    std::optional<Range> exits;
    std::optional<Range> doorWidth;           // every door walked through
    std::optional<double> maxDistance;        // walked from the entrance (or nearest exit) to every room
    std::optional<Range> corridorWidth;       // rooms named corridor / hall / passage / gallery, or long and thin
    std::optional<double> maxSlope;           // stairs (total) and ramps, rise over run
    std::map<std::string, Range> wwr;         // side (N, S, E, W) -> window-to-wall ratio
    std::optional<double> maxSymmetry;        // the plan's symmetry deviation (model units)
    std::string symmetryAxis = "x";
    bool scale = false;                       // no element outside its normal range
    std::optional<std::vector<std::string>> crossVent;  // these rooms (empty list: every room) cross-ventilated
    std::optional<std::vector<std::string>> daylight;   // these rooms (empty: every room) with a window to the outside
    std::map<std::string, Range> depth;       // room (name part) -> doors from outside
    std::map<std::string, Range> area;        // room (name part) -> plan area in square metres
    std::optional<Range> clearHeight;
    // Card 37E: no clashes between architecture objects (a wall ending in a window, a stair into a wall). The row is
    // there whenever the model has architecture objects; asked alone it is a requirement of its own.
    bool clashes = false;
};
struct BuildingCheckRow {
    Info row;
    bool pass = false;
    std::string failLine;
};
std::vector<BuildingCheckRow> buildingChecks(const Document& doc, const BuildingRequirements& r, std::string& error);

}  // namespace dn::arch
