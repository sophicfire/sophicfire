// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66E (docs/commands/batch66_jewelry_language.md, 66S's MakeReady): getting a model ready to be made, at any scale.
// The scale (data/scales.json, "make_ready") gives only the defaults - the bed, the sheet, the tree, the wall, how big a
// casting may be, the model scale - never the method. The steps, each a plain geometry function (the 66N nodes
// make.tree and make.layout can share them):
//   - repairMesh: a mesh made ready to print (welded, holes filled, faces turned one way and out, slivers gone), with
//     what was wrong and what is left;
//   - castingTree: pieces on a wax tree (a trunk on its button, each piece on a sprue rising from it, in tiers);
//   - plateLayout: footprints laid out on print beds (rows, turned a quarter when that fits better), more beds when
//     one is full;
//   - nestSheets: flat parts nested on sheets for cutting (our own simple method: each part, largest first, at the
//     lowest then leftmost place it fits on a grid, in four turns, with the kerf and a gap kept);
//   - hollowMesh: a solid made a shell of a given wall, with a drain hole;
//   - gating: a large casting's pour cup, runner, gates into its thickest parts and vents from its high points;
//   - supports: columns under what hangs over (ProductionMesh's supportsUnder) with thin tips.
// Model units throughout unless a field says mm. Plain C++, no Qt.

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/ProductionMesh.h"
#include "core/Scales.h"

namespace dn::production {

// MakeReady's defaults at one scale. Lengths in millimetres of the thing made (for Architecture: of the model, at
// model_scale); steps: which MakeReady does when Process=Auto (print, tree, cut, split, hollow, gating).
struct ReadyDefaults {
    std::vector<std::string> steps = {"print"};
    double modelScale = 1;           // 200: a 1:200 model
    // printing
    std::string printer = "resin";
    double bedX = 130, bedY = 80, bedGap = 3, lift = 2;
    double overhang = 45, supportSpacing = 1.5, supportTip = 0.3, supportColumn = 0.8;
    double minWallPrint = 0.5;
    bool orient = false;             // each part turned the way it needs least support
    // casting
    double minWallCast = 0.6;
    double trunk = 8, button = 30, buttonHeight = 12, sprueLength = 6, sprueAngle = 45, treeGap = 3;
    double sprueMin = 1.2, sprueMax = 3.5;
    double maxPart = 0;              // a casting taller than this is cut into parts (0: never)
    double shell = 0;                // hollowed to this wall (0: solid)
    double drain = 0;                // the drain hole across (0: none)
    double pourCup = 0, runner = 0, gate = 0, vent = 0;  // gating (0: a jewelry tree, no gating)
    // cutting
    double sheetX = 600, sheetY = 400, kerf = 0.2, cutGap = 2, sheetThickness = 3, cutMargin = 5;
    std::string sheetMaterial = "board";
    // what it is made of, for the report (else the scale's material)
    std::string material;
    double density = 0;              // g/cm3 (0: the scale's)
};
// The scale's MakeReady defaults (its "make_ready" in data/scales.json; a scale without one gets these from its size).
ReadyDefaults readyDefaults(const scales::Scale& s);

// ---------------------------------------------------------------- repair

struct RepairReport {
    int welded = 0, holesFilled = 0, facesTurned = 0, degenerateRemoved = 0, pieces = 1;
    bool turnedOut = false, closed = false;
    int selfCrossings = 0, nonManifold = 0;
    std::string text() const;
};
// The mesh made ready to print, in place.
RepairReport repairMesh(ON_Mesh& m, double tol);

// ---------------------------------------------------------------- casting tree

struct TreePiece {
    ON_Mesh mesh;                 // the piece, model units
    ON_3dPoint sprueAt;           // where its sprue joins it
    ON_3dVector sprueOut;         // the way the sprue leaves it (unit)
    double sprueDiameter = 2;     // model units
    int copies = 1;
    std::string name;
};
struct TreeSettings {
    ON_3dPoint base = ON_3dPoint::Origin;  // the button's bottom middle
    double trunk = 8, button = 30, buttonHeight = 12;
    double sprueLength = 6, angleDeg = 45, gap = 3;
    int perTier = 0;  // pieces on one tier (0: as many as fit round the trunk; more: the sprues lengthened to make room)
};
struct CastingTree {
    std::vector<ON_Mesh> pieces, sprues;
    std::vector<std::string> names;
    std::vector<ON_Xform> placed;        // each piece copy's move
    ON_Mesh trunk, button;
    int tiers = 0, perTier = 0;
    double height = 0;                   // the button's bottom to the trunk's top
    double treeVolume = 0;               // trunk, button and sprues (metal in the tree, not the pieces)
    // The same as lines (card 66E-2: make.tree builds its solids from them): each sprue from the trunk to its piece,
    // its radius at the trunk; the trunk's axis.
    std::vector<ON_Line> sprueLines;
    std::vector<double> sprueRadii;
    ON_Line trunkLine;
};
CastingTree castingTree(const std::vector<TreePiece>& pieces, const TreeSettings& s);

// ---------------------------------------------------------------- print beds

struct PlateItem {
    double w = 0, h = 0;  // footprint along x and y
    int copies = 1;
};
struct PlateSettings {
    double bedX = 130, bedY = 80, gap = 3, margin = 3;
    bool turn = true;     // a quarter turn when it fits better
};
struct PlatePlace {
    int item = 0, copy = 0, plate = 0;
    bool turned = false;
    double x = 0, y = 0;  // the footprint's lower left corner on its plate (from the plate's corner)
};
struct PlateLayout {
    std::vector<PlatePlace> places;
    int plates = 0;
    int unplaced = 0;     // larger than the bed
    std::vector<double> fill;  // each plate's footprint share
};
PlateLayout plateLayout(const std::vector<PlateItem>& items, const PlateSettings& s);

// ---------------------------------------------------------------- sheet nesting

struct NestPart {
    std::vector<ON_2dPoint> outline;               // closed, either way round (the last point need not repeat the first)
    std::vector<std::vector<ON_2dPoint>> holes;    // inside it
    int copies = 1;
    std::string name;
};
struct NestSettings {
    double sheetX = 600, sheetY = 400, gap = 2, kerf = 0.2, margin = 5;
    double cell = 0;      // the grid (0: about 1/200 of the sheet's larger side)
    int turns = 4;        // 1, 2 (0 and 180) or 4 (quarter turns)
    int maxSheets = 50;
};
struct NestPlace {
    int part = 0, copy = 0, sheet = 0;
    double angleDeg = 0;
    ON_2dVector move;     // after turning about the part's own outline's lower left, where its lower left goes
    ON_Xform xform() const;  // part's plane (x, y) to the sheet's (in its plane, z 0)
};
struct SheetNest {
    std::vector<NestPlace> places;
    int sheets = 0;
    int unplaced = 0;
    std::vector<double> use;  // each sheet's area used (parts' area over the sheet's)
};
SheetNest nestSheets(const std::vector<NestPart>& parts, const NestSettings& s);

// ---------------------------------------------------------------- hollowing, gating, supports

struct Hollow {
    ON_Mesh mesh;          // the shell (the outer surface and an inner one facing in)
    bool drained = false;  // the drain hole cut
    double savedShare = 0; // of the volume
    std::string why;
};
// The closed mesh as a shell `wall` thick, a drain hole of `drain` across through its lowest wall (0: none).
Hollow hollowMesh(const ON_Mesh& closed, double wall, double drain);

struct Gating {
    std::vector<ON_Mesh> meshes;   // cup, runner, gates, vents
    std::vector<std::string> names;
    int gates = 0, vents = 0;
    double volume = 0;
};
struct GatingSettings {
    double pourCup = 80, runner = 25, gate = 15, vent = 8;
    ON_3dVector side = ON_3dVector::XAxis;  // the side the runner goes down
};
// For one casting: gates into `feeds` (points on its surface, with the way out), vents from its high points.
Gating gating(const SolidMesh& part, const std::vector<std::pair<ON_3dPoint, ON_3dVector>>& feeds, const GatingSettings& s);

// Support columns (tube meshes, a thin tip at the top) under the solids on a bed at `bedZ`.
struct SupportMeshes {
    std::vector<ON_Mesh> meshes;
    int count = 0;
    double volume = 0;
};
SupportMeshes supports(const std::vector<const SolidMesh*>& solids, double overhangDeg, double spacing, double tip, double column, double bedZ, double minHeight);

// Where sprues go on any casting: on its thickest walls, preferring the faces turned `prefer`, `count` of them at least
// `apart` from each other. Each a point, its way out and the wall there.
struct SprueSpot {
    ON_3dPoint at;
    ON_3dVector out;
    double wall = 0;
};
std::vector<SprueSpot> sprueSpots(const SolidMesh& m, const ON_3dVector& prefer, int count, double apart);

// ---------------------------------------------------------------- the whole tool (core/MakeReadyRun.cpp)

// What MakeReady works on: objects with their names and user text (a jewelry piece's roles and piece ids; the gems'
// GemData is on the geometry), in the model's units.
struct ReadyInput {
    std::shared_ptr<const ON_Geometry> geometry;
    std::string name;
    std::vector<std::pair<std::string, std::string>> user;
    std::uint64_t id = 0;
};
struct ReadyRequest {
    std::string scale = "Auto";    // Auto or a scale's id
    std::string process = "Auto";  // Auto (the scale's steps), Cast, Print, MetalPrint, Cut
    std::string hollow = "Auto";   // Auto, Yes, No
    bool supports = true;
    int copies = 1;
    double modelScale = 0;         // 0: the scale's
    double wall = 0;               // mm of the made thing; 0: the scale's and process's
    ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters;
    double tol = 0.001;
};
// One thing made (a mesh, a curve or a point); the command names it "MakeReady / <name>".
struct ReadyMade {
    std::shared_ptr<ON_Geometry> geometry;
    std::string name;  // "print / piece 1", "supports 1", "tree / trunk and sprues", "sheet 1", "thin wall 0.42 mm" ...
    ON_Color color;
    bool mesh = false;
};
struct ReadyResult {
    std::vector<ReadyMade> made;
    std::vector<std::string> report;  // a line a step (lines starting with two spaces: a step's findings)
    std::string why;                  // when nothing could be done
    std::string scale;
    std::vector<std::string> steps;
    // What the steps came to (tests and the node read these).
    int plates = 0, supports = 0, treePieces = 0, tiers = 0, castParts = 0, hollowed = 0, gates = 0, vents = 0, sheets = 0, nested = 0, thin = 0, jewelFails = 0;
    double treeHeight = 0;  // model units
    std::string text() const;
};
// MakeReady on these objects: the steps the scale (or the process asked for) does, the results beside the objects.
ReadyResult makeReady(const std::vector<ReadyInput>& in, const ReadyRequest& r);

}  // namespace dn::production
