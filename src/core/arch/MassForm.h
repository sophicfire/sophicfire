// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59A (docs/commands/batch59_curved_architecture.md, "59A 体块形操作：非正交的盒子"): masses that are not upright
// boxes, as true geometry. A plan (a footprint region, or closed curves) and a height go through operations in the
// order written:
//   twist     every height turned a bit more (total or per storey; about the centre or a corner): twisted ruled faces
//   lean      the whole, or the part above a storey, leaning toward a side: sloped planar walls
//   taper     the top smaller (or larger) than the foot; pyramid: up to a point; inverted: wider at the top
//   bend      the upright axis bent over a radius (or along a curve)
//   round     the plan's corners rounded, or the plan made a capsule, an ellipse or a given closed curve
//   ramp      the roof a plane rising toward a side at a slope (1:12 and less said walkable); pull: a corner or side
//             pulled up from a low end (a pyramid pull)
//   pixel     cut into cells (a grid of storeys), cells removed by rules (random, sun terraces, a view through, by hand),
//             pushed out, alternate storeys slid; each cell coloured
//   stack     boxes stacked turned against each other, each resting on the one below
//   path      the plan a band along a ring, a snake or a given curve
// Combinations that cannot be made (a fold, a bend tighter than the block, a box that rests on nothing) are refused
// with the reason; nothing is quietly changed. Lengths in the operations are metres (Request::m model units each); the
// node and the command read theirs in model units (parseOps). Plain C++ and openNURBS, no Qt.

#include <memory>
#include <string>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"

namespace dn::arch::mass {

using building::Pt;
using building::Region;
using building::Ring;
using Op = building::Rules::MassOp;

// The 59A operation names (twist, lean, taper, pyramid, inverted, bend, round, ramp, pull, pixel, stack, path).
const std::vector<std::string>& formOps();
bool isFormOp(const std::string& op);

// Operations written as text: one per line or ';', each its name, then values: "twist 90 about=NE", "lean 8 toward=N
// from=10", "taper=0.6", "ramp 1:12 toward=S", "pixel 7.5 rule=random/sun share=0.15 seed=3". A bare number is the
// op's main value (twist, lean, bend: angle; taper, pyramid, inverted: scale; round: radius; ramp: slope; pull: low;
// pixel: cell; stack: count; path: width); a bare compass word its direction; with no spaces in an op, commas part its
// values ("lean=8,toward=N"). Lists inside a value take '/'. Lengths are in model units (unitsPerMetre of them in a
// metre; converted to metres). A JSON array is read as a style's massing.ops (lengths in metres). False with `why`.
bool parseOps(const std::string& text, double unitsPerMetre, std::vector<Op>& out, std::string& why);
// One op's 59A fields from a style's JSON object (lengths in metres); the 49A fields are read by the caller.
void readFormFields(const dn::json::Value& o, Op& op);
// The op written back as text (model units), as parseOps reads it.
std::string opText(const Op& op, double unitsPerMetre);

struct Request {
    Region plan;                                           // model units (outer counterclockwise, holes clockwise)
    std::vector<std::shared_ptr<const ON_Curve>> curves;   // or the plan as closed curves (outer first, then holes)
    std::shared_ptr<const ON_Curve> path;                  // path=curve's band, bend along=path, round shape=curve
    double z0 = 0;                                         // the foot
    double height = 0;                                     // model units
    std::vector<double> levels;                            // each storey's foot above z0, then the top (empty: even storeys)
    int storeys = 0;                                       // (0: from the height and storeyHeight)
    double storeyHeight = 0;                               // (0: 3.5 m)
    double m = 1;                                          // model units in a metre
    double tol = 0.001;
    std::vector<Op> ops;                                   // lengths in metres
    building::Rules::FormSpec form;                        // card 59D: the form made over the ops' result (MassFlow.h)
};

struct Piece {
    std::unique_ptr<ON_Brep> brep;
    std::string kind;                         // mass, box (stack), cell (pixel)
    ON_Color colour = ON_Color::UnsetColor;   // pixel cells
    int storey = -1;                          // a cell's or a box's lowest storey
    std::string label;                        // cell i:j:k, box 2
    // Card 59D (MassFlow.h): whether the storeys are cut from it (planAt), and whether it is shown (a crumpled skin's
    // rough form is cut, not shown; the skin, a shell, a ribbon, capsules are shown, not cut).
    bool cut = true, shown = true;
};

struct Form {
    bool ok = false;
    std::string why;                          // when nothing was made
    std::vector<std::string> notes;           // what was done on the way (sizes fitted, a slope not walkable ...)
    std::vector<Piece> pieces;
    double height = 0;                        // model units, to the highest point
    int storeys = 0;
    std::vector<double> levels;               // storey feet above z0, then the top
    double slope = -1;                        // a ramp's or pull's roof slope (rise over run), -1 none
    bool walkable = false;                    // that slope is at most the walkable one
    int faces = 0;
    // A storey's plan at height z (model units): the section through the pieces (pixel: the union of that storey's
    // cells). False when nothing is there.
    bool planAt(double z, Region& out) const;
    // Internals for planAt: pixel cells as rectangles on their storeys.
    struct CellRect {
        double z0 = 0, z1 = 0;
        Ring ring;
    };
    std::vector<CellRect> cellRects;
    bool unionPlans = false;                  // card 59D: overlapping pieces (shards): a storey's plan is their union
    std::vector<std::vector<ON_3dPoint>> lines;  // card 59D: lines drawn on the form (a warped roof's straight rulings)
    double tol = 0.001, m = 1;
};

Form makeForm(const Request& rq);

// A footprint from a closed planar curve (its plan; z0 its height) or a closed solid (its plan cut just above its foot,
// z0 its foot and height its height when rq.height is 0). False with why.
bool planFromGeometry(const ON_Geometry& g, double tol, Request& rq, std::string& why);

// The plan's polygon from closed curves (sampled), for callers that need a Region.
Region regionOfCurves(const std::vector<std::shared_ptr<const ON_Curve>>& curves, double m);

}  // namespace dn::arch::mass
