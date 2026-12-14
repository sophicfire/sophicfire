// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35C (docs/commands/arch_objects_semantics.md): a building read from plain geometry. Walls, the openings through
// them (door or window), rooms, levels and which rooms each opening joins, put in a small neutral model (BuildingModel)
// that the semantics (core/ArchSemantics.h) read. The recognition is the one batch 33E's judge used
// (tools/eval/evallib_arch.py), moved here so the program and the judge share one algorithm:
//
// - a room is a closed solid named "Room <name>" filling its clear floor area from floor to ceiling;
// - a wall is a polysurface; an opening is a rectangular hole through it, found from its faces: a level face looking
//   down (its head) between two upright jamb faces reaching down from the ends of its long side; a level face looking up
//   just under the head (the same plan box) is the sill, none: a door cut from the floor;
// - compass: +Y is north, +X east (the Top view).
//
// Card 35A's architecture objects (walls, rooms, doors and windows with parameters) fill the same model straight from
// their parameters: see setBuildingProvider below. Nothing here depends on 35A's code.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;
using ObjectId = std::uint64_t;

namespace arch {

// One face of a solid as the recognition reads it: the same numbers list_faces gives (a plane's outward normal at the
// middle of its trimmed area, its tight box, its area).
struct Face {
    bool plane = false;
    ON_3dVector normal = ON_3dVector::ZeroVector;
    ON_BoundingBox box;
    double area = 0;
};

// An object as the recognition reads it: its box, name, whether closed, its volume, and (walls, stairs) its faces.
struct Solid {
    ObjectId id = 0;
    std::string name, kind;
    ON_BoundingBox box;
    bool closed = false;
    std::optional<double> volume;
    bool facesRead = false;
    std::vector<Face> faces;
    // Card 36A: the plan's convex hull of a closed polysurface's vertices, counterclockwise (a room turned off the axes is
    // told from its box).
    std::vector<ON_2dPoint> hull;
};

// An object of the document read as a Solid; faces only when asked (polysurfaces with at most 500 faces, as the judge).
Solid solidOf(const Document& doc, const Object& o, bool withFaces);

// A rectangular hole through a wall: `axis` is the way through (0: along X, 1: along Y); `through` its two ends that
// way, `along` its two jambs along the wall.
struct Opening {
    ObjectId wall = 0;
    int axis = 0;
    double through[2] = {0, 0}, along[2] = {0, 0};
    double width = 0, sill = 0, head = 0, height = 0, area = 0;
    bool door = false;
    ON_3dPoint centre;
    std::string facing;            // N, S, E, W: away from the middle of the walls read together (BuildingModel::box)
    std::vector<ObjectId> low, high;  // the rooms on its low and high side (along `axis`); none on a side: outside
    double sillAboveFloor = 0;     // the sill over the floor of its level (a window's sill height)
    // 35A: the opening object's own id when it is one (0 for a hole found in a wall solid).
    ObjectId object = 0;
    // Card 36A: the way through it in plan, a unit vector with `high` on its side and `low` on the other: +X or +Y for a
    // hole found in an axis-aligned wall (axis 0 or 1), a wall's own normal for one in a wall off the axes (`angled`).
    // Its facing and the side a room looks to through it come from this (compass8), so a wall at 30 degrees looks NE
    // rather than to the nearest axis.
    ON_2dVector normal = ON_2dVector::ZeroVector;
    bool angled = false;
};

// Card 36A: the compass direction of a plan vector in 8 sectors of 45 degrees (+Y north): N, NE, E, SE, S, SW, W, NW
// ("" for a zero vector). Vectors on the axes give N, E, S, W as before.
std::string compass8(const ON_2dVector& v);
// The unit vector of a compass direction (N, NE ... NW; also north, north-east ...); zero when not one.
ON_2dVector compassVector(const std::string& side);

// The openings of one wall solid (the judge's openings_of): `tol` the slack for faces meeting (2 mm in the judge).
std::vector<Opening> openingsOf(const Solid& wall, double tol);
// Card 36A: the openings of a wall solid standing off the X / Y axes (its upright faces' main direction more than half a
// degree off them): the object turned onto the axes about Z, its openings found as openingsOf does and turned back
// (Opening::angled, its normal the wall's own). Empty for a wall on the axes.
std::vector<Opening> angledOpeningsOf(const Document& doc, const Object& o, const Solid& wall, double tol);

struct Room {
    ObjectId id = 0;
    std::string name;              // "Room Living"
    std::string label;             // "Living": the name without "Room "
    ON_BoundingBox box;
    double area = 0;               // plan area: a closed solid's volume over its height, else its box's
    double shortSide = 0, longSide = 0, height = 0;
    int level = -1;                // index into BuildingModel::levels
    bool spansLevels = false;      // reaches past the next level's floor (double height)
    // Card 36A: its plan outline when known (a room object's outline, a room solid's convex hull); empty: its box.
    std::vector<ON_2dPoint> plan;
    bool holds(const ON_2dPoint& p, double slack) const;  // in plan
};

struct Wall {
    Solid solid;                   // its faces (facades read the outer ones)
    std::vector<int> openings;     // indices into BuildingModel::openings
    double thickness = 0;          // its thinnest plan side (a straight wall's thickness; a ring of walls: the ring's)
};

struct Level {
    int index = 0;
    std::string name;              // "Level 1"
    double z = 0;                  // floor
    double height = 0;             // to the next level (the top one: its rooms' clear height)
    std::vector<ObjectId> rooms;
};

struct BuildingModel {
    std::string source = "geometry";  // "geometry": recognised from plain solids; "objects": card 35A's objects
    double tol = 50;                  // the slack for a room meeting an opening (model units)
    double mm = 1;                    // model units per millimetre (the normal ranges are in millimetres)
    std::string units = "mm";
    std::vector<Room> rooms;
    std::vector<Wall> walls;
    std::vector<Opening> openings;
    std::vector<Level> levels;
    std::vector<Solid> others;        // the rest: slabs, stairs, shades, columns, panels (boxes; faces when read)
    ON_BoundingBox box;               // the walls' box (an opening's facing is away from its middle)
    std::vector<std::string> notes;   // what could not be read and why
};

// What to read. Ids left empty are found: rooms are the closed solids named "Room ...", walls the other polysurfaces
// with an opening (or named "Wall ..."), the rest go to `others`.
struct RecognizeOptions {
    std::vector<ObjectId> walls, rooms;
    bool findWalls = true, findRooms = true;  // false: only the ids given
    std::optional<double> tol;          // room-to-opening slack; default 50 mm
    std::optional<double> openingTol;   // faces meeting in an opening; default 2 mm
    bool readOthers = true;             // the rest's boxes (for shades, order, composition)
    std::vector<ObjectId> facesOf;      // others whose faces are read too (stairs)
    // Card OPT-AREA: which objects are read (design options: the shared ones and the primary options by default, see
    // options::modelFilter); null: every object.
    std::function<bool(const Object&)> counts;
};

// Reads the building from the document (or, when card 35A has registered a provider and the document holds its objects,
// from those).
BuildingModel recognize(const Document& doc, const RecognizeOptions& o = {});
// The same from solids already read (tests, and the provider's fallback): rooms and walls as given.
// `angled`: openings found for walls off the axes (angledOpeningsOf), by wall id, used when openingsOf finds none.
BuildingModel recognizeSolids(const std::vector<Solid>& walls, const std::vector<Solid>& rooms, double tol, double openingTol,
                              double mm = 1, const std::string& units = "mm",
                              const std::map<ObjectId, std::vector<Opening>>* angled = nullptr);

// Whether a name is a room's ("Room Living", "room 1"): ^room\b, case not minded.
bool isRoomName(const std::string& name);

// ---- pieces the provider below uses too (card 35B) --------------------------------------------------------------------
// A room read from a closed solid (name, label, box, plan area, sides, height).
Room roomOfSolid(const Solid& s);
// The rooms on an opening's low and high side from their boxes (the judge's _room_sides).
void roomSides(Opening& op, const std::vector<Room>& rooms, double tol);
// After rooms, walls and openings are in: the walls' box, each opening's facing, the sides of openings found in wall
// solids (Opening::object 0; a provider's own openings keep theirs), the walls' thickness, and levels: from the rooms'
// floors, or (levelsGiven) as the model has them, rooms' level indices set; then each opening's sill over its floor.
void completeModel(BuildingModel& m, bool levelsGiven);

// ---- the hook for card 35A ------------------------------------------------------------------------------------------
// 35A's architecture objects (walls, slabs, rooms, doors / windows, stairs, roofs, levels with their parameters) know
// what they are, so they fill a BuildingModel directly: rooms with their names and levels, walls with their solids (for
// the facades' faces), openings with their wall, size, sill and the rooms on either side (Opening::object set to the
// door's or window's own id), levels from the level objects. Register a provider once at start-up; recognize() asks it
// first and uses its model when it returns true (it may also add to `model.notes`), else recognises plain geometry as
// above. The semantics read only the BuildingModel, so they work the same on both.
using BuildingProvider = std::function<bool(const Document& doc, const RecognizeOptions& options, BuildingModel& model)>;
void setBuildingProvider(BuildingProvider provider);

// Values clustered as the judge does: sorted, a new group when the next is more than `tol` past the group's last;
// each group's mean.
std::vector<double> clusters(std::vector<double> values, double tol);

}  // namespace arch
}  // namespace dn
