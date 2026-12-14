// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35A (docs/commands/arch_objects_semantics.md): architecture objects. Levels, grid lines, walls, doors and
// windows, rooms, slabs, stairs and roofs are ordinary document objects (curves and polysurfaces any program can read)
// whose parameters ride on their geometry as DNURBS's own user data: the 3dm file saves them, undo keeps them, Copy
// copies them, Move and Rotate move their points. The geometry is always made again from the parameters and from what
// the object hangs on (its level, its wall, the walls round a room ...):
//   - at the end of every undo step (core/History.h, runStepEndHooks) everything that depends on something changed in
//     the step is made again, in the same step: change a level's storey height and its walls, windows and stairs follow;
//     move a wall and its doors stay on it, the rooms beside it change their area; delete a wall between two rooms and
//     they become one.
//   - an object made again only when what it is made from changed (Data::sig), so a step that touches nothing of them
//     changes none of them.
// Everything here is DNURBS's own design (no other program's objects or formats were looked at).
//
// For card 35B (MCP intents) the entry points are create(), setParams(), update(), details() and the add*() helpers
// below; for card 35C (recognising plain geometry) adopt() turns a recognised plain object into one of these.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/nodes/Json.h"

namespace dn::arch {

// Batch 53 (docs/commands/batch53_plan.md) adds columns and beams (53A), railings (53B) and curtain walls (53C) after the
// first nine, so the numbers files keep stay as they were.
enum class Kind { None, Level, Grid, Wall, Door, Window, Room, Slab, Stair, Roof, Column, Beam, Railing, CurtainWall };
constexpr Kind kLastKind = Kind::CurtainWall;
// "level", "grid", "wall", "door", "window", "room", "slab", "stair", "roof", "column", "beam", "railing",
// "curtain_wall" ("" for None).
const char* kindName(Kind k);
Kind kindFromName(const std::string& name);  // any case; None when unknown

// What an architecture object keeps.
//   params: numbers in the model's units (angles in degrees); other objects by their lasting id (Object::uuid as text).
//   pts: the points it is placed by (Move, Rotate, Mirror and Copy transform them):
//     level   [0] (x0, y0, elevation)  [1] (x1, y1, elevation): the rectangle drawn for it
//     grid    [0] start  [1] end
//     wall    [0] start  [1] end of its location line (z is its level's)
//     door, window  [0] its bottom middle on the wall's centre line (moved: the door slides along its wall)
//     room    mode "walls": [0] a point inside, then its last outline; mode "outline": the outline
//     slab    the outline, then its own holes (params "loops": the number of points in each)
//     stair   [0] the first riser's left end  [1] a point the stair goes up towards
//     roof    the outline (on walls: the outline it last had)
//     column  [0] the middle of its foot (z its level's)
//     beam    [0] start  [1] end of its centre line in plan (z its level's)
//     railing its path at foot height (on a stair or a slab: where its host puts it; params "breaks": points per path)
//     curtain_wall  its base line in plan (z its level's)
struct Data {
    Kind kind = Kind::None;
    json::Value params = json::Value::object();
    std::vector<ON_3dPoint> pts;
    bool moved = false;  // transformed since it was last made
    std::string sig;     // what it was last made from
    // What was worked out when it was last made (a room's area, a wall's length, a stair's risers ...): a change
    // report compares them before and after.
    json::Value facts = json::Value::object();
};

std::optional<Data> dataOf(const ON_Geometry& g);
std::optional<Data> dataOf(const Object& o);
Kind kindOf(const Object& o);
inline bool isArch(const Object& o) { return kindOf(o) != Kind::None; }
// The kind's name for an object ("" when it is no architecture object); get_scene shows it.
std::string kindNameOf(const Object& o);
void setData(ON_Geometry& g, const Data& d);
void dropData(ON_Geometry& g);

// A length of `mm` millimetres in the document's units.
double mm(const Document& doc, double v);
// An object's lasting id as text, and the object with that id.
std::string key(const ON_UUID& id);
const Object* byKey(const Document& doc, const std::string& k);

// ---- what made-again objects and a change report
struct Report {
    std::vector<ObjectId> made;     // added
    std::vector<ObjectId> rebuilt;  // made again (same id)
    std::vector<ObjectId> removed;  // taken out (a door whose wall went, a room merged into another)
    std::vector<std::string> notes; // what the user should hear ("Rooms Kitchen and Dining became one: Kitchen.")
    // Numbers that changed: "Level 1 storey_height: 3300 -> 3600", "Stair risers: 19 -> 21", "Kitchen area: 12.5 -> 14 m2".
    std::vector<std::string> changes;
    std::string summary() const;    // one line
};

// Brings every architecture object of the document up to date with what it hangs on (made again where needed).
// Called at the end of every undo step; callers changing parameters call it themselves (setParams does). Changes go
// into the open undo step.
Report update(Document& doc);

// ---- making them. Each adds the object to the document's current layer (inside the caller's undo step), brings what
// depends on it up to date, and returns its id (0 with `why` when refused). `params` take the keys details() lists;
// missing ones get their defaults (millimetre sizes in the model's units). A level, a wall's level, a stair's levels
// can be given by name or lasting id; a wall's host by object id (number) or lasting id.
ObjectId create(Document& doc, Kind kind, const json::Value& params, const std::vector<ON_3dPoint>& pts, std::string* why = nullptr,
                Report* report = nullptr);

// Batch 53D: many at once, brought up to date together (a building's worth: one update instead of one each). In order,
// so a later one may name an earlier one (a beam its columns: their ids are known only after; give them as
// "#<index>" in the list, e.g. "start_column": "#12": it becomes that one's lasting id). The ids in order (0 where one
// was refused; `whys` says why).
struct NewObject {
    Kind kind = Kind::None;
    json::Value params;
    std::vector<ON_3dPoint> pts;
    int layer = -1;  // -1: the current layer
};
std::vector<ObjectId> createMany(Document& doc, const std::vector<NewObject>& list, std::vector<std::string>* whys = nullptr, Report* report = nullptr);

// Helpers on top of create():
// Levels stacked from `elevation`: `count` of them, each `storey` high (names "Level n" unless `name` is given for one).
std::vector<ObjectId> addLevels(Document& doc, int count, double elevation, double storey, const std::string& name = {},
                                std::string* why = nullptr);
// One wall per segment of the chain (closed: back to the first point too); they join at their corners.
std::vector<ObjectId> addWalls(Document& doc, const std::vector<ON_3dPoint>& chain, bool closed, const json::Value& params,
                               std::string* why = nullptr);
// Walls round a room's outline (location "outside" unless params say otherwise: the room keeps its size).
std::vector<ObjectId> addWallsRound(Document& doc, ObjectId room, const json::Value& params, std::string* why = nullptr);
// A door or window in a wall: at `along` (params "along": its middle's distance from the wall's start) or nearest `at`.
ObjectId addOpening(Document& doc, Kind kind, ObjectId wall, const json::Value& params, const std::optional<ON_3dPoint>& at,
                    std::string* why = nullptr);
// A room: the space the walls round `inside` close (on the level at that height), or an outline.
ObjectId addRoomAt(Document& doc, const ON_3dPoint& inside, const json::Value& params, std::string* why = nullptr);
ObjectId addRoomOutline(Document& doc, const std::vector<ON_3dPoint>& outline, const json::Value& params, std::string* why = nullptr);

// ---- changing them
// Sets parameters (a JSON object: {"thickness": 250, "storey_height": 3600, "name": "Kitchen" ...}); keys a kind does not
// have are refused. A level's storey height moves the levels above by the change; its elevation keeps the storey of
// the level below. Everything depending on it follows (update). False with `why` when refused (nothing changed).
bool setParams(Document& doc, ObjectId id, const json::Value& patch, std::string* why = nullptr, Report* report = nullptr);
// The parameter keys a kind takes (as setParams and create read them), with what each is.
std::vector<std::pair<std::string, std::string>> paramKeys(Kind kind);
// Plain geometry again: the parameters taken off (a wall's doors and windows too). The number released.
int release(Document& doc, const std::vector<ObjectId>& ids);

// ---- card 35C: a plain object recognised as one of these (a wall box with its openings cut ...): the parameters and
// points put on it and its geometry made from them (its id, layer, name and colour kept). False with `why`.
bool adopt(Document& doc, ObjectId id, Kind kind, const json::Value& params, const std::vector<ON_3dPoint>& pts,
           std::string* why = nullptr);

// Card 35B: 35A's objects read straight into card 35C's BuildingModel (core/ArchRecognize.h's setBuildingProvider):
// read_building, check building and the judge read rooms, walls, openings and levels from the objects' parameters
// (core/arch/ArchBuilding.cpp). Installed at start-up (ArchObjectUpdate.cpp); plain geometry is recognised as before.
void installBuildingProvider();

// ---- reading
// get_object's "arch" entry: the kind, its parameters, its level and what is worked out (a wall's length and openings and
// the rooms either side, a room's area and clear height, a door's two rooms, a stair's risers ...). Null for others.
Info details(const Document& doc, const Object& o);
// Rooms of the document with their outlines worked out now: (room id, outline) (for 35C and checks).
std::vector<std::pair<ObjectId, std::vector<ON_3dPoint>>> roomOutlines(const Document& doc);

}  // namespace dn::arch
