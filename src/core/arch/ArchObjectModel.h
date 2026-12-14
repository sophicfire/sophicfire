// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35A: the architecture objects of a document read and worked out together (levels, walls with their corners,
// openings, rooms ...), shared by update() and the reading and making in core/arch/ArchObject*.cpp. Not for other code:
// use core/arch/ArchObject.h.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/arch/ArchObject.h"
#include "core/arch/ArchObjectPlan.h"
#include "core/arch/ComponentBuild.h"

namespace dn::arch::detail {

struct Item {
    ObjectId id = 0;
    std::string key;   // lasting id
    std::string name;  // the object's name
    Data d;            // as worked on (a moved one's parameters read from where it was moved to)
    Data before;       // as it was on the object
};

struct LevelR {
    size_t item = 0;
    std::string key, name;
    double elev = 0, storey = 0;
};

struct WallR {
    size_t item = 0;
    std::string level;
    ON_2dPoint a, b;
    ON_2dVector d, n;  // along (unit) and its left
    double len = 0, t = 0, offL = 0, offR = 0, z0 = 0, z1 = 0;
    ON_2dPoint aL, aR, bL, bR;  // the plan's corners at the start and end, left and right
    std::string joinA = "end", joinB = "end";
    Loop plan() const { return {aR, bR, bL, aL}; }
    ON_2dPoint at(double s) const { return a + s * d; }
};

struct OpeningR {
    size_t item = 0;
    int wall = -1;  // index into Model::walls
    bool door = true;
    double along = 0, w = 0, h = 0, sill = 0;
    bool fits = true;
    std::string why;  // when it does not fit
    // Card 50A: its component type (params "type", else arch-door / arch-window) and that type's frame and leaf or pane
    // (model units); typeInSig: the type's values are part of what it is made from (it names a type, or the document
    // has its own copy of the default one; old objects otherwise keep their signature).
    std::string type;
    component::OpeningKit kit;
    bool typeInSig = false;
};

// Card 50A: the component type a door or window uses (`id` empty: the kind's default), checked: a type of the
// document or library, of its kind, made by arch.opening. Null with `why` when not.
component::TypePtr openingType(const Document& doc, bool door, const std::string& id, std::string* why = nullptr);
// A type parameter's default in model units (a length) or as it is; `fallbackMm` when the type has none.
double typeDefault(const Document& doc, const component::Type* t, const char* key, double fallbackMm);

struct RoomR {
    size_t item = 0;
    std::string level;
    double z = 0;
    bool enclosed = true;
    Loop outline;
    ON_2dPoint seed;
};

struct StairR {
    size_t item = 0;
    std::string from, to;
    double z0 = 0, z1 = 0;
    int risers = 0;
    double riser = 0, going = 0, width = 0;
    Loop footprint;  // counterclockwise
};

// Batch 53 (core/arch/ArchObjects53.cpp): a column where it stands now (on its grid lines' crossing, or its point), from
// z0 (its foot) to z1 (its top); a beam's ends (on its columns' middles when it is joined to them) and its top.
struct ColumnR {
    size_t item = 0;
    std::string level, top;  // its level; the level it reaches ("" a fixed height)
    ON_2dPoint at;
    double z0 = 0, z1 = 0;
    bool onGrid = false;
};

struct BeamR {
    size_t item = 0;
    std::string level;
    ON_2dPoint a, b;
    double top = 0;
    int colA = -1, colB = -1;           // index into Model::columns (-1: a free end)
    bool lostA = false, lostB = false;  // joined to a column no longer there (that end stays where it was)
};

// A railing's paths at foot height (a stair's pitch line, a slab's edge set in, or its own points), each a polyline
// (closed: its last point is its first). hostItem: the stair or slab it is on (-1: none).
struct RailingR {
    size_t item = 0;
    int hostItem = -1;
    bool lost = false, letGo = false;  // its host went / it was moved on its own
    std::vector<std::vector<ON_3dPoint>> paths;
};

struct Model {
    const Document* doc = nullptr;
    double tol = 0.001;
    std::vector<Item> items;
    std::map<std::string, size_t> byKey;
    std::vector<LevelR> levels;  // low to high
    std::vector<WallR> walls;
    std::map<size_t, int> wallOfItem;
    std::vector<OpeningR> openings;
    std::vector<RoomR> rooms;
    std::vector<StairR> stairs;
    std::vector<ColumnR> columns;  // batch 53
    std::vector<BeamR> beams;
    std::vector<RailingR> railings;
};

// Reads every architecture object (`withMoves`: a moved one's parameters taken from where it was moved to).
Model readModel(const Document& doc, bool withMoves);
// Works out levels, walls (with their corners), openings, stairs and rooms from the items' data.
void resolve(Model& m);
void resolveLevels(Model& m);
void resolveWalls(Model& m);
void resolveOpenings(Model& m);
void resolveStairs(Model& m);
void resolveRooms(Model& m);
// Batch 53 (ArchObjects53.cpp): columns (after levels and grids), then beams (after the columns).
void resolveColumns(Model& m);
void resolveBeams(Model& m);
// Batch 53: railings (after stairs; a slab's edge is read when needed) and the kinds after them.
void resolveMore53(Model& m);
// Where two grid lines (a JSON array of their two lasting ids) cross in plan; none when they do not.
std::optional<ON_2dPoint> gridCross(const Model& m, const json::Value* refs);

const LevelR* levelByKey(const Model& m, const std::string& key);
// A level by name (any case) or lasting id.
const LevelR* findLevel(const Model& m, const std::string& nameOrKey);
// The level an object at height z belongs to: the highest at or below z (+ a little), else the lowest; null for none.
const LevelR* levelAtHeight(const Model& m, double z);
const LevelR* levelAbove(const Model& m, const std::string& key);
// An object's base height: its level's elevation, or `fallback` without one.
double levelElevation(const Model& m, const std::string& key, double fallback);
std::vector<Loop> wallPlans(const Model& m, const std::string& level);
// Which room (item index) holds a plan point on a level (-1: outside).
int roomAt(const Model& m, const std::string& level, const ON_2dPoint& p);
// The rooms either side of an opening, or "outside": (left side, right side) of its wall.
std::pair<int, int> roomsBeside(const Model& m, const OpeningR& o);

// ---- geometry (null with `why` when it cannot be made)
std::unique_ptr<ON_Geometry> buildGeometry(Model& m, size_t item, std::string& why, json::Value& facts);
// The text an object is made from: made again when it differs from Data::sig.
std::string signature(const Model& m, size_t item);

// Parameter helpers.
double num(const Data& d, const char* key, double fallback);
std::string str(const Data& d, const char* key, const std::string& fallback = {});
bool flag(const Data& d, const char* key, bool fallback);
// A loop of Data::pts by "loops" counts (index 0 the outline; with no counts all the points are the outline).
std::vector<std::vector<ON_3dPoint>> loopsOf(const Data& d, size_t first = 0);
Loop plan(const std::vector<ON_3dPoint>& pts);
std::vector<ON_3dPoint> at(const Loop& l, double z);
// "Kitchen", "Wall 12" ...
std::string label(const Model& m, size_t item);

}  // namespace dn::arch::detail
