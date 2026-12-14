// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): the scale-free tools. They work on "pieces" and
// "surfaces": a piece is any object or block (a gem is one kind); a surface any surface, polysurface, SubD or mesh.
// Every length here is in model units; the scale (core/Scales.h) only gives the defaults, the method never changes.
//
//   PlaceAlong  pieces along curves and curve networks, on their crossings, with a size gradient, avoiding objects
//   Pack        pieces packed over a surface: several sizes, density by a field, mirrored halves
//   Hold        prongs, a bezel, a basket or a seat holding any piece
//   CutFor      cutters with clearance for any piece
//   ScaleKeep   resize while chosen parts keep their size
//   Balance     centre of mass, does it stand, how does it hang
//   ScaleTo     scale to a target weight, volume, area or footprint
//
// Batch 18's GemsOnCurve, Pave, Prongs, Bezel and GemCutter stay as they were; on gems these tools call the same
// functions (core/Jewelry.h, core/JewelryPave.h), so at the Jewelry scale they are those commands.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Jewelry.h"
#include "core/JewelryPave.h"
#include "opennurbs.h"

namespace dn {

struct FieldDef;

namespace scaletools {

// ---------------------------------------------------------------- pieces

// What the tools read from any piece.
struct PieceShape {
    ON_Plane frame = ON_xy_plane;        // origin: the middle of its widest section; z: the way it faces
    std::vector<ON_2dPoint> outline;     // seen along z: convex, counterclockwise, about the origin (model units)
    double top = 0, bottom = 0;          // its top and bottom along z
    double waistTop = 0;                 // where holders reach over from (a gem's girdle top; else 0, the widest section)
    std::optional<GemInfo> gem;          // when the piece is a gem
    double across() const;               // the outline's largest extent
};
// Points standing for a geometry (its mesh's vertices, a curve's samples, a point cloud's points), at most `most`.
std::vector<ON_3dPoint> pointsOf(const ON_Geometry& g, double tol, size_t most = 6000);
// A piece's shape from its points. `frame`: its own directions (a gem's, an object turned or placed by these tools);
// null: from its box in `axes` (z along its thinnest side when it is clearly flat, else along axes' z).
std::optional<PieceShape> shapeOf(const std::vector<ON_3dPoint>& points, const ON_Plane* frame, const ON_Plane& axes);
// A gem's shape (exact, from its GemData).
PieceShape shapeOfGem(const GemInfo& g);

// Where one piece goes: on `at`, standing along `normal`, its x along `along`, `size` across.
struct Placement {
    ON_3dPoint at;
    ON_3dVector normal = ON_3dVector::ZAxis;
    ON_3dVector along = ON_3dVector::XAxis;
    double size = 1;
};

// What is placed: a gem made new at each size, a default piece of the scale, or a copy of an object (or block).
struct PieceSource {
    enum class Kind { Gem, Disc, Dome, Ball, Object };
    Kind kind = Kind::Gem;
    GemSpec gem;                 // Gem: cut and proportions (its width set to each size)
    double heightRatio = 0.6;    // Disc, Dome: height as a share of the size
    double sink = 0;             // share of the piece's height below the surface (gems: of their crown to culet)
    double mmScale = 1;          // model units per mm (gems keep their GemData in mm)
    // Object: its shape (frame, outline, top, bottom) and its geometry; a block instance's definition and placement.
    PieceShape shape;
    std::vector<std::shared_ptr<const ON_Geometry>> parts;
    ON_UUID block = ON_nil_uuid;
    ON_Xform blockXf = ON_Xform::IdentityTransformation;
};
const char* pieceKindName(PieceSource::Kind k);
std::optional<PieceSource::Kind> pieceKindNamed(const std::string& text);  // gem, disc, dome, ball
// The transform taking an Object source onto a placement (scaled to its size, its bottom on the surface less the sink).
ON_Xform placementXform(const PieceSource& src, const Placement& p);
// The frame a placed piece gets (z out of the surface, x along); its origin where the piece's middle lands.
ON_Plane placedFrame(const PieceSource& src, const Placement& p);
// The geometry of one placed piece (gems with their GemData; a block source gives nothing here: add an instance with
// placementXform * blockXf).
std::vector<std::unique_ptr<ON_Geometry>> makePiece(const PieceSource& src, const Placement& p);

// ---------------------------------------------------------------- PlaceAlong

enum class AlongAt { Along, Crossings, Both };
const char* alongAtName(AlongAt a);
std::optional<AlongAt> alongAtNamed(const std::string& text);
struct AlongSettings {
    double size = 1.5, sizeTo = 0;  // sizeTo 0: the same all along (else a gradient from size to sizeTo)
    double gap = 0.2;
    int count = 0;                  // 0: as many as fit
    AlongAt at = AlongAt::Along;
    double tol = 0.001;
};
// Pieces along each curve (GemsOnCurve's layout, one curve after another), on the points where curves cross, or both
// (crossings first; pieces along a curve too near one left out). Standing on `surface` when there is one, else along
// `up`. Pieces nearer the `avoid` objects than half their size and the gap are left out (`left` counts them).
std::vector<Placement> placeAlong(const std::vector<const ON_Curve*>& curves, const ON_Geometry* surface, const AlongSettings& s,
                                  const ON_3dVector& up, const std::vector<const ON_Geometry*>& avoid, int* left = nullptr);
// Where curves cross (each crossing once).
std::vector<ON_3dPoint> crossings(const std::vector<const ON_Curve*>& curves, double tol);

// ---------------------------------------------------------------- Pack

struct PackSettings {
    double minSize = 1.0, maxSize = 1.5, gap = 0.2, margin = 0.1, step = 0.05;
    bool flip = false;
    int symmetry = 0;                   // 0 none, 1 mirrored across `mirror` (its normal)
    ON_Plane mirror = ON_yz_plane;      // the mirror plane
    const FieldDef* field = nullptr;    // where it is 1 the pieces are smallest (or largest with fieldGrows)
    bool fieldGrows = false;
    double tol = 0.001;
};
enum class PackMethod { Hex, Front };
const char* packMethodName(PackMethod m);
// Pieces packed over `target`: one face (`face` >= 0) or every face of a surface or polysurface, a SubD or a mesh.
// A face without a field or mirror is packed as Pave packs (hexagonal at the largest size, relaxed, the room filled
// with smaller ones); otherwise, and on SubDs and meshes, from a front over the surface (each piece set tight against
// those already placed, its size from the field), which also mirrors. `boundary` (a closed curve) keeps them inside it
// on a face. `along`: the pieces' x. `used` says which way it went.
std::vector<Placement> pack(const ON_Geometry& target, int face, const ON_Curve* boundary, const PackSettings& s, const ON_3dVector& along,
                            std::string* why = nullptr, PackMethod* used = nullptr);

// ---------------------------------------------------------------- Hold

enum class HoldStyle { Prongs, Bezel, Basket, Seat };
const char* holdStyleName(HoldStyle h);
std::optional<HoldStyle> holdStyleNamed(const std::string& text);
struct HoldSettings {
    HoldStyle style = HoldStyle::Prongs;
    int count = 4;
    double diameter = 0.7;   // prongs and the basket's rail
    double height = 0;       // prongs above the waist (0: a gem's 60% of the crown; other pieces just over their top)
    double below = -1;       // prongs below the bottom (-1: gems 0, other pieces one diameter)
    ProngShape shape = ProngShape::Round;
    bool shared = false;     // gems in pavé share prongs
    double angle = 0;        // degrees
    double wall = 0.5, lip = 0.2;  // bezel, seat
    double floor = 0.6;      // seat's floor
};
// The holders for these pieces (gems through batch 18's prongs and bezels, in their millimetres).
std::vector<std::unique_ptr<ON_Brep>> hold(const std::vector<PieceShape>& pieces, const HoldSettings& s, std::string* why = nullptr);

// ---------------------------------------------------------------- CutFor

struct CutSettings {
    double clearance = 0.05, above = 1, through = 3, holeRatio = 0.5;
};
// Cutters for one piece: a gem's stepped seat (GemCutter's), other pieces their outline grown by the clearance from
// below their bottom to `above` past their top, and a hole of `holeRatio` of the outline `through` on below (1: one
// straight opening; through 0: a pocket).
std::vector<std::unique_ptr<ON_Brep>> cutterFor(const PieceShape& piece, const CutSettings& s);
// A prism: the outline grown by `grow` (mitred corners), standing in `frame` from z0 to z1.
std::unique_ptr<ON_Brep> outlinePrism(const std::vector<ON_2dPoint>& outline, double grow, const ON_Plane& frame, double z0, double z1);

// ---------------------------------------------------------------- ScaleKeep

// Scaling about `base` by fx, fy, fz along its axes.
ON_Xform axesScale(const ON_Plane& base, double fx, double fy, double fz);
// Where a part that keeps its size sits on the rest: the mean of its points nearest the other geometry (inside a closed
// solid counts as touching it).
ON_3dPoint contactAnchor(const std::vector<ON_3dPoint>& kept, const std::vector<const ON_Geometry*>& others);
// The transform of each object (its points, its geometry): the scaling for the others; for a kept one, a move taking
// its anchor to where the scaling takes it.
std::vector<ON_Xform> scaleKeeping(const std::vector<std::vector<ON_3dPoint>>& points, const std::vector<std::vector<const ON_Geometry*>>& geometry,
                                   const std::vector<bool>& keep, const ON_Xform& scale);

// ---------------------------------------------------------------- Balance

struct MassPart {
    ON_3dPoint centroid;
    double volume = 0;   // model units^3
    double density = 1;  // g/cm3
};
struct BalanceResult {
    ON_3dPoint com = ON_3dPoint::UnsetPoint;
    double mass = 0;                        // g
    double volume = 0;
    // Standing: on the plane `ground` (its z up), the support's outline there (convex, in the plane's x, y) and the
    // centre of mass's distance inside it (negative outside), the support's width across the side it is nearest (the
    // way it would tip), their share, the centre's height and the angle it tips over at.
    std::vector<ON_2dPoint> support;
    double margin = 0, width = 0, ratio = 0, height = 0, tipAngle = 0;
    bool stands = false;
    // Hanging from `hang`: how far it swings from the way it is drawn (degrees) and the turn that hangs it.
    bool hanging = false;
    ON_3dPoint hang = ON_3dPoint::UnsetPoint;
    double tilt = 0;
    ON_Xform pose = ON_Xform::IdentityTransformation;
};
ON_3dPoint centreOfMass(const std::vector<MassPart>& parts, double* mass = nullptr, double* volume = nullptr, double modelToCm = 0.1);
// Standing on `ground`: the support is the points within `contact` of it (their hull).
BalanceResult standing(const std::vector<MassPart>& parts, const std::vector<ON_3dPoint>& points, const ON_Plane& ground, double contact,
                       double modelToCm);
// Hanging from `hang`, with `down` the way gravity pulls.
BalanceResult hanging(const std::vector<MassPart>& parts, const ON_3dPoint& hang, const ON_3dVector& down, double modelToCm);
// The convex hull of points in a plane (counterclockwise).
std::vector<ON_2dPoint> hull2d(std::vector<ON_2dPoint> pts);

// ---------------------------------------------------------------- ScaleTo

enum class Target { Weight, Volume, Area, Footprint, Length };
const char* targetName(Target t);
std::optional<Target> targetNamed(const std::string& text);
// The factor for a measure that goes as factor^power (weight and volume 3, area 2, length 1; fewer axes, fewer).
double factorFor(double now, double target, double power);

}  // namespace scaletools
}  // namespace dn
