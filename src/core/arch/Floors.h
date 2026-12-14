// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51A (docs/commands/batch51_light_bim.md, "51A 切片楼层"): floors cut out of a free form. The form comes first
// (closed polysurfaces, extrusions, SubD, meshes); each level cuts it at a height above its floor (1.2 m by default:
// where people stand, not the line under the slab), giving that floor's outline with its courtyards and holes, its area
// and perimeter. The part of a floor with too little clear height (under a curved roof: below 2.2 m by default) is
// worked out on its own and listed apart (and drawn in a light tone).
//
// The slabs are 35A slabs (core/arch/ArchObject.h) with mode "mass": at the end of every undo step (35A's update) the
// slabs whose mass or levels changed are cut again; a cut giving more pieces gives more slabs, a level the mass no longer
// reaches loses its slab, and the step's message says which floors' areas changed and by how much. Rooms of 35A (mode
// "walls") on such a level are closed by the floor's outline too, and by dividing lines kept on the slab, so a free form
// gets rooms with uses that read_building reads as 35A rooms.
//
// For card 51B (the live schedule) the entry point is floorAreas() (and floorAreasJson()): every mass floor of the
// document with its level, area, low-headroom area and perimeter, read from what the last cut worked out.
//
// Our own code: plane sections of the masses (core/Contour.h for NURBS forms, triangle by triangle for meshes and SubD)
// and the planar arrangement of core/UrbanPlan.h for the region sums and differences.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/UrbanPlan.h"
#include "core/arch/ArchObject.h"
#include "core/nodes/Json.h"

namespace dn::arch {
namespace detail {
struct Model;
}

namespace floors {

using urban::Region;

// ---- cutting (no document)

// Where the plane z = `z` cuts the masses (each a closed brep, extrusion, SubD or mesh): their regions together, outer
// rings counterclockwise and holes clockwise. `why` gets a mass that could not be cut cleanly (an open section).
std::vector<Region> sectionAt(const std::vector<const ON_Geometry*>& masses, double z, double tol, std::string* why = nullptr);

struct Piece {
    Region region;               // the usable outline (cut at floor + cut height), holes inside
    std::vector<Region> low;     // the part of it with less than the headroom above the floor
    double area = 0;             // the whole outline less its holes
    double lowArea = 0;
    double perimeter = 0;        // outline and holes
    double counted() const { return area - lowArea; }
};

struct FloorCut {
    double z = 0;                // the floor
    double cutAt = 0;            // where it was cut
    std::vector<Piece> pieces;   // largest first
    std::string why;             // a mass not cut cleanly
};

struct CutSettings {
    double cut = 1200;           // above the floor (model units)
    double headroom = 2200;      // clear height below which a part is low
    double thickness = 200;      // of the slab above (taken off the storey for the clear height)
    double unit = 1000;          // model units in a metre (the small pieces left out are measured by it)
};

// One floor: cut at z + cut; low where the masses do not reach z + headroom, or everywhere when the next floor
// (`zNext`, + infinity for none) leaves less than the headroom under its slab.
FloorCut cutFloor(const std::vector<const ON_Geometry*>& masses, double z, double zNext, const CutSettings& s, double tol);

// A mass this takes: a closed brep, an extrusion, a SubD or a mesh (closed or not: a mesh's section is what closes).
bool isMass(const ON_Geometry& g);

// A print of a geometry: changes when it changes (a quick check before cutting again).
std::string printOf(const ON_Geometry& g);

// ---- making floors in a document

struct Request {
    std::vector<ObjectId> masses;
    // Levels: existing 35A levels by lasting id (empty with makeLevels: new ones are made).
    std::vector<std::string> levels;
    bool makeLevels = false;
    double ground = 0, first = 4500, typical = 3600;  // model units
    int count = 0;                                     // 0: as many as reach into the masses
    CutSettings cut;
    double slabThickness = 200;
    std::vector<ObjectId> dividers;                    // curves splitting each floor into rooms
    bool rooms = false;                                // a room on every piece (or every part the dividers make)
    std::string use;                                   // the rooms' use
};

struct Result {
    bool ok = false;
    std::string why;
    std::vector<ObjectId> levels;  // made
    std::vector<ObjectId> slabs, rooms;
    std::vector<std::string> empty;  // levels the masses give nothing on
    std::string said;                // the command's answer (several lines)
};

// The slabs (35A, mode "mass") of the masses on each level, inside the caller's undo step.
Result makeFloors(Document& doc, const Request& r);

// ---- 51B's entry point: every mass floor as last cut
struct FloorArea {
    ObjectId slab = 0;
    std::string slabKey, level, levelName;
    double elevation = 0;
    double area = 0, lowArea = 0, counted = 0, perimeter = 0;  // model units (area: units squared)
    int pieces = 1;  // slabs of the same mass on the level
};
std::vector<FloorArea> floorAreas(const Document& doc);  // card 51C: the primary design options' and the shared ones
// Card 51C: only the slabs `counts` takes (a design option's scheme: core/DesignOptions.h, optionFilter).
std::vector<FloorArea> floorAreas(const Document& doc, const std::function<bool(const Object&)>& counts);
// Card 59G: the elevations of the 51A floors cut for this mass (by its lasting id), lowest first.
std::vector<double> massFloorLevels(const Document& doc, const ON_UUID& mass);
// The same as JSON: {"unit": "...", "area_unit_scale": m2 per unit2, "floors": [...], "total": ..., "low_total": ...}.
json::Value floorAreasJson(const Document& doc);
// An area in model units squared as text in square metres ("812.4 m2").
std::string areaText(const Document& doc, double area);

// ---- inside 35A's update (core/arch/ArchObjectUpdate.cpp): mass slabs cut again where their masses or levels
// changed, before the rest is worked out (so rooms see the new outlines). Adds and removes slabs in `m` and the
// document; the lines go into `rep`.
void recut(Document& doc, detail::Model& m, Report& rep);
// Is this item a mass slab (mode "mass")?
bool isMassSlab(const Data& d);
// A room on a level with mass slabs: the part of the floor holding `seed` that the walls (`wallSolids`), the floor's
// outline and holes and its dividing lines close round. False when the level has no mass slab holding the seed.
bool floorRoomAt(const detail::Model& m, const std::string& level, const std::vector<std::vector<ON_2dPoint>>& wallSolids,
                 const ON_2dPoint& seed, std::vector<ON_2dPoint>& outline, double& area);

}  // namespace floors
}  // namespace dn::arch
