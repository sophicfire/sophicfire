// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sketch architectural tools (docs/commands/sketch_1001_*.md): DNURBS's own versions of the tools in the list of the free
// "1001bit tools" SketchUp extension, written from the tool list, the questions its dialogs ask and common architectural
// knowledge. This is the geometry side, on SketchModel (src/core/SketchModel.h); the commands are in
// src/core/commands/Sketch1001Commands.cpp and Sketch1001BuildCommands.cpp.
//
// Builders that make new parts (stairs, frames, roofs ...) add closed solids to an output model, each solid kept apart
// (built in a model of its own and appended), so touching parts do not fuse.

#include <string>
#include <vector>

#include "core/SketchModel.h"

namespace dn::s1001 {

// ---------------------------------------------------------------- spreading points along a length (Divide, LinearArray)

enum class Spread { Count, Distance, MaxLength };
enum class Arrange { Ends, Middles };                  // Count: points at both ends and between, or one in each piece's middle
enum class From { Start, Middle, MiddleSpaced };        // Distance: from the start, one on the middle, or the middle between two
// Distances from the start along a length (sorted, within [0, length]).
std::vector<double> spreadPositions(double length, Spread spread, int count, Arrange arrange, double distance, From from,
                                    double maxLength);
// A point at arc length `s` along a polyline (`horizontal`: lengths measured in plan, ignoring z).
ON_3dPoint pointAlong(const std::vector<ON_3dPoint>& pts, double s, bool horizontal = false);
double polylineLength(const std::vector<ON_3dPoint>& pts, bool horizontal = false);

// ---------------------------------------------------------------- frames and polygons

// Directions on a plane with normal n: x level (world X on a level plane), y "up" in the plane (world Y on a level one).
ON_Plane levelFrame(const ON_3dPoint& origin, const ON_3dVector& n);
// The frame of a face: levelFrame at its first point, with the face's normal.
ON_Plane faceFrame(const SketchModel& m, int f);
// Newell normal of a loop (not unitized when it is degenerate: check the length).
ON_3dVector loopNormal(const std::vector<ON_3dPoint>& loop);
std::vector<ON_3dPoint> facePoints(const SketchModel& m, int f);  // the outer loop
// A polyline moved sideways by d in its plane (normal n): positive to the left (n x direction), corners mitred.
std::vector<ON_3dPoint> offsetPolyline(const std::vector<ON_3dPoint>& pts, bool closed, const ON_3dVector& n, double d);
// Where a line (in a plane, through `at` along `dir`) runs inside a polygon of that plane: parameters along dir, in
// pairs (enter, leave). The polygon's holes count too.
std::vector<std::pair<double, double>> lineInPolygon(const std::vector<std::vector<ON_3dPoint>>& loops, const ON_3dPoint& at,
                                                     const ON_3dVector& dir);

// ---------------------------------------------------------------- solids

// A prism: the polygon `base` (holes optional) swept by `v`, as a closed solid appended to `out`; false when degenerate.
bool addPrism(SketchModel& out, const std::vector<ON_3dPoint>& base, const ON_3dVector& v,
              const std::vector<std::vector<ON_3dPoint>>& holes = {});
// A box from a corner along three edge vectors.
bool addBox(SketchModel& out, const ON_3dPoint& corner, const ON_3dVector& x, const ON_3dVector& y, const ON_3dVector& z);

// ---------------------------------------------------------------- draw / edit (sketch_1001_draw_edit.md)

// Rounds (fillet) or cuts (chamfer) the corner at vertex v of a flat shape: a corner of one face, or of two loose edges.
// Card SK-SIZE: the two edges at a corner (the first one `firstEdge` when it is one of them): their lengths and the
// angle between them; ok when exactly two edges meet there.
struct CornerSize {
    bool ok = false;
    int edges = 0;
    double l1 = 0, l2 = 0, angle = 0;  // radians
    double maxRadius() const;          // the biggest fillet that fits
};
CornerSize cornerSize(const SketchModel& m, int v, int firstEdge = -1);
// Card SK-SIZE: the biggest inset a taper of face f takes before its top folds over itself.
double taperInsetLimit(const SketchModel& m, int f);
bool filletCorner(SketchModel& m, int v, double radius, int segments, std::string* why = nullptr);
// Chamfer: `d1` along `firstEdge` (when given, else the first edge at v), `d2` along the other.
bool chamferCorner(SketchModel& m, int v, double d1, double d2, std::string* why = nullptr, int firstEdge = -1);
// Extends edge e from its end `end` (a vertex of it) to the first edge or face of the model it meets going on along it;
// `length` > 0 extends by that much when nothing is met. Returns the length added (0: nothing).
double extendEdge(SketchModel& m, int e, int end, double length = 0, std::string* why = nullptr);
// The level lines a face is cut by every `spacing` from height `start` up (world z), added as edges; returns how many.
int sliceFace(SketchModel& m, int f, double start, double spacing);
// Lines across face f at height z (world): segments inside it.
std::vector<std::pair<ON_3dPoint, ON_3dPoint>> levelSegments(const SketchModel& m, int f, double z);
// Face f swept along a path keeping its direction (each piece an oblique prism). Returns the faces made (0: refused).
int extrudeAlong(SketchModel& m, int f, const std::vector<ON_3dPoint>& path, std::string* why = nullptr);
// Face f grown by `height` along its normal to a top `inset` in from its outline (negative: out). 0 faces: refused.
int extrudeTaper(SketchModel& m, int f, double height, double inset, std::string* why = nullptr);
// A profile (points; `closed`: a face's outline) turned about an axis by `angleDeg` in `segments` steps, its side
// perpendicular to the start squeezed by `scale`; a new solid or surface appended to `out`.
int revolve(SketchModel& out, const std::vector<ON_3dPoint>& profile, bool closed, const ON_Line& axis, double angleDeg,
            int segments, double scale, std::string* why = nullptr);

// ---------------------------------------------------------------- walls (sketch_1001_walls.md)

enum class Align { Left, Center, Right };
// A wall along a level chain of points, `thickness` on the side `align` says, `height` up. Appended to `out`.
bool wallFromChain(SketchModel& out, const std::vector<ON_3dPoint>& chain, bool closed, Align align, double thickness,
                   double height, std::string* why = nullptr);
// An opening `width` x `height` cut into face f with its bottom middle at `at` (on the face): through the solid when
// there is a far side, else `depth` in.
bool cutOpening(SketchModel& m, int f, const ON_3dPoint& at, double width, double height, double depth,
                std::string* why = nullptr);
// `count` level grooves across face f, the first's bottom at `at`: `outer` wide at the face, `inner` at the bottom, `depth`
// deep, `spacing` apart. Returns how many were cut.
int cutGrooves(SketchModel& m, int f, const ON_3dPoint& at, double outer, double inner, double depth, double spacing,
               int count, std::string* why = nullptr);

// ---------------------------------------------------------------- stairs (sketch_1001_stairs.md)

struct StairParams {
    enum class Style { Solid, Slab, Stringers, Mono };
    Style style = Style::Solid;
    double width = 1200, riser = 170, tread = 280, slab = 150, stringerWidth = 50, stringerDepth = 250;
    int risers = 12;
    bool channel = false;  // stringers of a channel (C) section
    double railOffset = 50, railHeight = 900;
    bool rails = true;
};
// One flight from `base` (the first riser's bottom, its left end) going along `run` (level), the width on the right.
// `floor`: how far below base the solid style reaches (0: base). Appended to `out` (rails as loose edges).
void buildFlight(SketchModel& out, const ON_3dPoint& base, const ON_3dVector& run, const StairParams& p, double floor = 0);
struct StairUParams : StairParams {
    double gap = 100;
    int risers2 = 12;
    bool left = false;  // the second flight on the left of the first
};
void buildStairU(SketchModel& out, const ON_3dPoint& base, const ON_3dVector& run, const StairUParams& p);
struct SpiralParams {
    double width = 900, riser = 180, angleDeg = 30, thickness = 50, pole = 150, railOffset = 50, railHeight = 900;
    int risers = 12;
    bool rails = true, left = false;
};
void buildSpiral(SketchModel& out, const ON_3dPoint& center, const ON_3dVector& start, const SpiralParams& p);
struct EscalatorParams {
    double width = 1000, side = 100, height = 4500;
    double unit = 1;  // model units per millimetre (landings, the truss and the balustrade are sized in mm)
};
void buildEscalator(SketchModel& out, const ON_3dPoint& bottom, const ON_3dVector& run, const EscalatorParams& p);

// ---------------------------------------------------------------- windows, doors, roofs (sketch_1001_windows_roofs.md)

enum class Location { Front, Middle, Back };
enum class FrameStyle { Plain, Bevel, Step };
struct FrameParams {
    double width = 50, depth = 100, width2 = 15, depth2 = 15;
    FrameStyle style = FrameStyle::Plain;
    Location location = Location::Front;
};
// A frame round the outline of face f (door: without its lowest edge). Appended to `out`.
bool buildFrame(SketchModel& out, const SketchModel& m, int f, bool door, const FrameParams& p, std::string* why = nullptr);
// A window or door through a wall (the user, 2026-11-16: open doors and windows straight through the wall; place them
// exactly): an opening `width` x `height` cut through the solid in face f. Across the face it is centred on `at`, or its
// left side `left` from the face's left end, or its right side `right` from the right end (left and right seen from
// outside; below 0: from `at`). A door's bottom is the face's lowest point; a window's is `sill` above it (below 0: at
// `at`'s height). A frame (door: no bottom) in the opening, in the middle of the wall's thickness, appended to `frameOut`
// when `withFrame`. `placed` gets the wall's thickness, the opening's distances from the face's left and right ends and
// its bottom's height above the face's lowest point.
struct Placed {
    double thickness = 0, left = 0, right = 0, sill = 0;
    // Card 50C: where it went: origin the opening's bottom middle on the face, x across (left to right seen from
    // outside), y up, z out of the face.
    ON_Plane frame = ON_Plane::World_xy;
};
bool cutWindowOrDoor(SketchModel& wall, SketchModel& frameOut, int f, const ON_3dPoint& at, double width, double height, bool door,
                     double sill, double left, double right, bool withFrame, const FrameParams& frame, Placed* placed,
                     std::string* why = nullptr);
// A frame with `rows` x `cols` panes (a rectangular face).
bool buildPanelDivide(SketchModel& out, const SketchModel& m, int f, int rows, int cols, double divider, const FrameParams& p,
                      std::string* why = nullptr);
// A panel of the face's shape with a grid of (turned) rectangular holes. Returns how many holes.
int buildScreen(SketchModel& out, const SketchModel& m, int f, double holeW, double holeH, double colSpacing,
                double rowSpacing, double angleDeg, double thickness, Location loc, std::string* why = nullptr);
// Slats across a rectangular face. Returns how many.
int buildLouvres(SketchModel& out, const SketchModel& m, int f, bool vertical, double depth, double thickness,
                 double spacing, double angleDeg, Location loc, std::string* why = nullptr);
// A grille of bars (rectangular: both ways; circular: rings and spokes). Returns how many bars / rings + spokes.
int buildGrille(SketchModel& out, const SketchModel& m, int f, bool circular, double barWidth, double barDepth,
                double spacing, double spacingY, int spokes, Location loc, std::string* why = nullptr);
// Rafters down a roof face (and purlins across them, on top: `purlins`). Returns how many rafters (purlins in `nPurlins`).
int buildRoofFrame(SketchModel& out, const SketchModel& m, int f, double rw, double rd, double rs, bool purlins, double pw,
                   double pd, double ps, int* nPurlins = nullptr, std::string* why = nullptr);
// The whole roof framed at once (docs/commands/sketch_1001_windows_roofs.md, "整个屋顶", and card 75E): the sloped faces
// joined to face `f` by shared edges, and the level faces among them (a flat top, 盝顶). Where two of them meet there is
// a member: a ridge board on a level edge the roof turns down over with the faces sloping away from each other, a curb
// plate on a level edge where both slope the same way or one is flat (a mansard's break, a flat top's rim), a hip
// rafter on a sloped edge the roof turns down over, a valley rafter on one it turns up into. A sloped free edge (a
// gable) gets a verge rafter laid inside it. Rafters are spaced from the corners so the two faces of a hip or valley
// meet it in pairs at the same points; they stop at the members' sides (cut to them) and their ends are plumb. A flat
// face gets joists across its short way, the rafters' size. The low end of a hip or valley is cut to the eave lines (the
// wall lines without tails). With one face standing free (or `whole` off) it is buildRoofFrame.
struct RoofFrameSizes {
    double rw = 50, rd = 150, rs = 600;      // rafter width, depth, spacing
    bool purlins = false;
    double pw = 50, pd = 30, ps = 350;       // purlin width, depth, spacing
    bool whole = true;                       // the whole roof, not only the picked face
    bool members = true;                     // ridge boards, curb plates, hip and valley rafters
    double mw = 50, md = 200;                // their width and depth (at least the rafters' depth)
    // Card 75E. `overhang`: how far (level) the eaves stand out past the wall line (SketchRoof keeps it on the roof).
    // `tails`: rafters run out to the eaves and verges sit on the roof's edge; otherwise all stops at the wall line.
    // `plate`: a wall plate (plw wide, pld deep) inside every eave's wall line under the rafter feet. `ties`: a level tie
    // across each pair of opposite rafters (the two faces of a ridge) at `tieShare` of their rise.
    double overhang = 0;
    bool tails = false;
    bool plate = false;
    double plw = 100, pld = 75;
    bool ties = false;
    double tieShare = 0.33;
};
struct RoofFrameCount {
    int rafters = 0, purlins = 0, ridges = 0, hips = 0, valleys = 0, faces = 0;
    int verges = 0, curbs = 0, joists = 0, plates = 0, ties = 0;  // card 75E
};
// Returns how many rafters and joists.
int buildRoofFrameAll(SketchModel& out, const SketchModel& m, int f, const RoofFrameSizes& s, RoofFrameCount* count = nullptr,
                      std::string* why = nullptr);

// Card 75E (sketch_1001_windows_roofs.md, "SketchRoof"): a roof over any level outline (outer loop first, then
// courtyards; points in model space, all at one height) from the straight-skeleton roofs of arch/Roof.h: hip, gable,
// shed, hip-and-gable, half-hip, flat-top and mansard. The roof surface passes over the outline at its height; the eave
// stands `overhang` out (and lower). The result is a closed solid of planar faces (neighbours lying in one plane
// joined), appended to `out`. `gables`: the outline edges standing as gables (indices through the loops in order);
// empty with `autoGables`: chosen (the short ends of wings).
enum class RoofType { Hip, Gable, Shed, HipAndGable, HalfHip, FlatTop, Mansard };
struct RoofSpec {
    RoofType type = RoofType::Hip;
    double pitch = 30, lowerPitch = 70, overhang = 0, fascia = 0, ridgeLimit = 0;
    std::vector<int> gables;
    bool autoGables = true;
};
struct RoofMade {
    int slopes = 0, gables = 0, flats = 0, faces = 0;
    std::vector<int> gableEdges;  // the edges that stood as gables
    double eaveZ = 0, topZ = 0;
    std::vector<std::string> warnings;
};
// A level face's loops (outer first), points on straight runs taken out (the edge indices buildRoof's gables count).
bool roofLoops(const SketchModel& m, int f, std::vector<std::vector<ON_3dPoint>>& loops, std::string* why = nullptr);
std::vector<std::vector<ON_3dPoint>> straightRunsJoined(const std::vector<std::vector<ON_3dPoint>>& loops, double tol);
bool roofTypeHasGables(RoofType t);
bool buildRoof(SketchModel& out, const std::vector<std::vector<ON_3dPoint>>& loops, const RoofSpec& p, RoofMade* made = nullptr,
               std::string* why = nullptr);
// The gables buildRoof chooses for these loops when none are given.
std::vector<int> roofAutoGables(const std::vector<std::vector<ON_3dPoint>>& loops);
// A hip roof on a level face (since card 75E any outline: buildRoof with RoofType::Hip), `overhang` out, pitched `pitchDeg`.
bool buildHipRoof(SketchModel& out, const SketchModel& m, int f, double pitchDeg, double overhang, std::string* why = nullptr);

}  // namespace dn::s1001
