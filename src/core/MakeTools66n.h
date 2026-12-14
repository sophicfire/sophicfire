// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N items 11 and 13): the general making tools behind the
// nodes, each the same method at any scale (only the sizes change):
//   - pieces (gems by their GemData, anything else by its box): size, flip, raise, resize, a bead in its place, a colour
//     by size, a count; a fancy stone from any closed outline (a girdle, a table, crown facets, a pavilion to a culet);
//   - two views: a front and a side outline (and a top one) give the solid both see;
//   - hollow: walls of a thickness inside a solid, opened on a flat face or vented;
//   - filigree: wire along paths, round, flat or twisted;
//   - a casting tree (parts on sprues round a trunk) and a build-plate layout (parts in rows on a plate);
//   - a human reference (hand, finger, wrist, ear, bust, a standing or seated person, a child) of our own simple
//     proportions, no scanned or third-party models.
// Plain C++ and openNURBS (with the core's Boolean, Shell, Pipe and Sweep); lengths in the model's unit unless said.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::maketools {

// ---------------------------------------------------------------- pieces and gems
struct PieceInfo {
    bool gem = false;
    std::string cut;   // the gem's cut ("Round" ...), else "Piece"
    double size = 0;   // across (a gem's width), in the model's unit
    double length = 0;
    ON_Plane frame;    // a gem's (origin mid girdle, z out of the table); else the box's middle, z up
};
PieceInfo pieceInfo(const ON_Geometry& g);
// The piece turned over (a gem upside down about its girdle).
std::unique_ptr<ON_Geometry> flipped(const ON_Geometry& g);
// Moved `by` along its frame's z.
std::unique_ptr<ON_Geometry> raised(const ON_Geometry& g, double by);
// `by` wider (a gem made again with its proportions; anything else scaled about its middle); null when it would vanish.
std::unique_ptr<ON_Geometry> resized(const ON_Geometry& g, double by);
// A ball as wide as the piece where it is (a gem's middle, the box's middle).
std::unique_ptr<ON_Brep> bead(const ON_Geometry& g);
// Blue (0) through green to red (1).
ON_Color sizeColour(double t);
// One line per cut and size ("Round 1.50 mm x 12"), sizes in mm (`mmPerUnit`: millimetres in one model unit).
std::string countText(const std::vector<PieceInfo>& pieces, double mmPerUnit);

struct FancyGem {
    std::unique_ptr<ON_Brep> brep;
    double volume = 0;  // model units cubed
    std::string why;
};
// A faceted stone on a closed planar outline: `facets` points round it; the girdle `girdle` high, a table `table` of the
// outline (scaled about its middle) `crown` above, a culet `pavilion` below, each a share of the outline's width.
FancyGem gemFromOutline(const ON_Curve& outline, double crown, double pavilion, double table, double girdle, int facets, double tol);

// ---------------------------------------------------------------- two views, hollow, filigree
struct Made {
    std::vector<std::unique_ptr<ON_Brep>> breps;
    std::string why, note;
    double before = 0, after = 0;  // volumes (hollow)
};
// The solid seen as `front` from the front (curves in a plane facing y: x across, z up), as `side` from the side (facing
// x) and, when given, as `top` from above. The largest closed curve of each view is its outline, the others holes in it.
Made twoViews(const std::vector<const ON_Curve*>& front, const std::vector<const ON_Curve*>& side, const std::vector<const ON_Curve*>& top,
              double tol);
// Walls `thickness` thick inside `solid`, opened on its flat face facing `opening` (None, Bottom, Top, Front, Back,
// Left, Right), with `vents` round holes `ventDiameter` across through the bottom.
Made hollow(const ON_Brep& solid, double thickness, const std::string& opening, int vents, double ventDiameter, double tol);
// Wire `wire` across along each path: Round, Flat (1.6 wide, 0.6 high) or Twisted (two strands round each other).
Made filigree(const std::vector<const ON_Curve*>& paths, const std::string& section, double wire, double tol);

// ---------------------------------------------------------------- casting tree, plate layout
struct TreeSettings {
    double trunk = 6;      // across
    double sprue = 2.5;    // across
    double angle = 45;     // degrees between a sprue and the trunk (pointing down to it)
    double gap = 4;        // between levels and round each part
    int around = 6;        // parts on one level
};
struct TreeResult {
    std::vector<std::unique_ptr<ON_Brep>> tree;  // base, trunk, sprues
    std::vector<ON_Xform> moves;                 // each part to its place
    std::vector<ON_3dPoint> attach;              // where each sprue meets its part
    double height = 0;
    int levels = 0;
    std::string why;
};
TreeResult castingTree(const std::vector<ON_BoundingBox>& parts, const ON_3dPoint& base, const TreeSettings& s);

struct LayoutResult {
    std::vector<ON_Xform> moves;
    std::vector<bool> placed;
    int count = 0;
    double used = 0;  // share of the plate's area the parts' footprints take
};
// Parts in rows on a plate `width` by `depth` (its corner at `origin`), `gap` apart and from the edges, bottoms on the
// plate, turned a quarter round when it helps (`turn`); those that do not fit set out in a row beside it.
LayoutResult plateLayout(const std::vector<ON_BoundingBox>& parts, double width, double depth, double gap, bool turn, const ON_3dPoint& origin);

// ---------------------------------------------------------------- human reference
const std::vector<std::string>& humanParts();  // Hand, Finger, Wrist, Ear, Bust, Person, Seated, Child
// The part as simple rounded solids in millimetres, standing on `plane` (a person's feet on it, facing -y; a hand and a
// finger along +y from the wrist; an ear upright), scaled so its overall size is `size` mm (0: our standard adult:
// hand 185 long, person 1750 tall, child 1100). `mmToModel` takes millimetres to the model's unit.
std::vector<std::unique_ptr<ON_Brep>> humanReference(const std::string& part, double size, const ON_Plane& plane, double mmToModel, double* overall = nullptr);

}  // namespace dn::maketools
