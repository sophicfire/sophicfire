// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66S-2 (docs/commands/batch66_jewelry_language.md, 66S, step 3): six more scale-free tools. Like card 66S-1's
// (core/ScaleTools.h) they work on any curve, surface or solid; every length here is in model units and the scale
// (core/Scales.h, "made") only gives the defaults, the method never changes.
//
//   Ornament  a motif repeated along a curve: milgrain, rope, a bead string, a moulding, egg-and-dart, dentils, a band,
//             or a picked object (a tracery piece of batch 47 too) or profile
//   Relief    a picture as a relief over a surface by its parameters (tiled, seamless), or its traced outlines as curves
//   Lattice   honeycomb or Voronoi openings in a flat shape or over a surface, with a frame and rounded corners
//   TextOn    letters following a surface, grown to solids, raised from it or engraved into it
//   Dome      a dome raised on a closed curve (round, low, pointed, onion or a picked profile), solid or a shell
//   Hinge     knuckles, a pin and clearances between two parts, opened to an angle
//
// Surfaces are worked through a "sheet" (SheetMap): a flat (X, Y) sheet laid over the surface by lengths along its
// parameter lines, Z along its normal. The flat result is built exactly in the plane and then carried onto the surface
// (core/Deform.h's deform), so the same code makes a flat panel and one wrapped round a ring or a vault.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Deform.h"
#include "core/PatchDrape.h"
#include "core/ScaleTools.h"
#include "opennurbs.h"

namespace dn {

struct FieldDef;

namespace scaletools {

// ---------------------------------------------------------------- the sheet over a surface

class SheetMap {
public:
    // The whole surface: X along u from its start, Y along v (lengths along the middle parameter lines).
    static SheetMap fit(std::shared_ptr<const ON_Surface> s, bool flipped);
    // Centred at (u0, v0): X along the surface's parameter `xp` (0 u, 1 v) the way `sx` says (+1 / -1), Y along the
    // other the way `sy` says.
    static SheetMap at(std::shared_ptr<const ON_Surface> s, bool flipped, double u0, double v0, int xp, int sx, int sy);
    // Centred at (u0, v0) for writing: Y (the letters' up) along the parameter direction nearest `up` (else `otherUp`
    // when the surface faces along `up`), X so that the letters read from the front (X x Y along the normal).
    static SheetMap upright(std::shared_ptr<const ON_Surface> s, bool flipped, double u0, double v0, const ON_3dVector& up,
                            const ON_3dVector& otherUp);

    bool ok() const { return bool(m_s); }
    ON_2dPoint uv(double X, double Y) const;
    ON_3dPoint point(double X, double Y, double Z) const;
    ON_3dVector normal(double X, double Y) const;
    Morph morph() const;
    // Over the whole surface: the sheet's X and Y run from start to start + length.
    double startX = 0, startY = 0, lengthX = 0, lengthY = 0;
    bool closedX = false, closedY = false;  // the surface closes round that way (the sheet's ends meet)
    int xParam = 0;                         // which parameter X runs along

private:
    struct Table {
        std::vector<double> t, s;  // parameters and lengths along one parameter line
        bool closed = false;
        double param(double length) const;
        double length(double param) const;
        double total() const { return s.empty() ? 0 : s.back(); }
    };
    static Table table(const ON_Surface& s, int dir, double other);
    std::shared_ptr<const ON_Surface> m_s;
    bool m_flip = false;
    int m_sx = 1, m_sy = 1;
    double m_x0 = 0, m_y0 = 0;  // lengths at the anchor
    Table m_tx, m_ty;
};

// Which way a face's sheet faces (SheetMap's `flipped`): a solid's faces outwards (their own way); a tube's open surface
// (closed round one way: a ring band, a lamp shade) away from its middle; any other surface its own way.
bool sheetFlipped(const ON_Brep& b, int face);

// ---------------------------------------------------------------- Ornament

enum class Motif { Milgrain, Rope, Beads, Moulding, EggDart, Dentil, Band, Object, Profile };
const char* motifName(Motif m);
std::optional<Motif> motifNamed(const std::string& text);  // any case, a unique start
// The ornament's size across as a multiple of the scale's bead (Milgrain 1, Rope 2, Moulding 3 ...).
double motifAcross(Motif m);
// Share of the motif's height below the curve when none is asked for (round motifs sit on the curve's middle).
double motifSink(Motif m);

struct OrnamentSettings {
    Motif motif = Motif::Milgrain;
    double size = 0.5;   // across
    double pitch = 0;    // from one motif to the next (0: the motif's own)
    double sink = -1;    // share of the height below the curve (-1: the motif's)
    int strands = 3;     // Rope
    bool flip = false;   // the side the moulding projects to
    double tol = 0.001;
};
// "Up" at a point of the path (out of the base: a surface's normal, else the curve's plane's).
using UpAt = std::function<ON_3dVector(const ON_3dPoint&, const ON_3dVector& tangent)>;
struct OrnamentResult {
    std::vector<std::unique_ptr<ON_Geometry>> pieces;
    int count = 0;       // motifs along the path
    double pitch = 0;    // as fitted (a whole number along it)
    std::string why;
};
// The motif along `path`. `object` (Motif::Object): the parts of a picked piece, set out by their box (x along the
// path, z up); `profile` (Motif::Profile): a closed planar curve swept along it.
OrnamentResult ornament(const ON_Curve& path, const OrnamentSettings& s, const UpAt& up,
                        const std::vector<std::shared_ptr<const ON_Geometry>>* object = nullptr, const ON_Curve* profile = nullptr);

// ---------------------------------------------------------------- Relief

enum class Seamless { None, Blend, Mirror };
const char* seamlessName(Seamless s);
std::optional<Seamless> seamlessNamed(const std::string& text);
// Built-in pictures (our own, made by formula, each repeating seamlessly): Hammered, Waves, Weave, Scales, Dots.
const std::vector<std::string>& builtinPictures();
std::optional<GrayImage> builtinPicture(const std::string& name, int size = 256);
// The picture's value at sheet point (X, Y) tiled every `tile` (0..1, white 1).
double tiledValue(const GrayImage& img, double X, double Y, double tile, Seamless seam);

struct ReliefSettings {
    double depth = 0.3;   // white stands this far out along the normal (black 0)
    double tile = 8;      // one picture across
    Seamless seam = Seamless::Blend;
    bool invert = false;  // black high (engraved look)
    int samples = 48;     // points across one tile
    int most = 250000;    // points at most (fewer per tile when there would be more)
};
// Card 58G: empty, or why the face takes too many tiles (a millimetre tile over metres): reliefMesh and reliefSurface
// make nothing then, and the caller says this.
std::string reliefTooMany(const SheetMap& map, const ReliefSettings& s);
// The face displaced by the picture: a mesh, or (surface) a NURBS surface through the points.
std::unique_ptr<ON_Mesh> reliefMesh(const SheetMap& map, const GrayImage& img, const ReliefSettings& s, int* perTile = nullptr);
std::unique_ptr<ON_NurbsSurface> reliefSurface(const SheetMap& map, const GrayImage& img, const ReliefSettings& s);
// The picture's outlines where it crosses `threshold` (white inside), as smooth closed curves `width` across (the
// picture's height kept in proportion), through `place` (x, y in 0..width, 0..height) into the model.
std::vector<std::unique_ptr<ON_Curve>> traceOutlines(const GrayImage& img, double threshold, double width,
                                                     const std::function<ON_3dPoint(double, double)>& place, double tol);

// ---------------------------------------------------------------- Lattice

enum class LatticeKind { Hex, Voronoi };
const char* latticeKindName(LatticeKind k);
std::optional<LatticeKind> latticeKindNamed(const std::string& text);
struct LatticeSettings {
    LatticeKind kind = LatticeKind::Voronoi;
    double cell = 2.5;       // across
    double frame = 0.6;      // the bars' width (and the rim)
    double thickness = 0.8;  // the sheet
    double smooth = 0.35;    // corner rounding: 0 sharp, 1 as round as the cell allows
    int seed = 1;            // Voronoi
    bool flip = false;       // the sheet grows against the normal
    double tol = 0.001;
    std::function<double(double, double)> field;  // 0..1 at a sheet point: where 1, cells half as big (Voronoi)
};
// The openings in a sheet region: `boundary` (a closed polygon, counterclockwise), the rim `frame` wide kept; cells
// shrunk by half a frame, corners rounded. `periodicX`: the region wraps in X every `lengthX` (a seam bar instead of a
// rim on those sides). Each opening a closed polygon of the cell before rounding.
std::vector<std::vector<ON_2dPoint>> latticeCells(const std::vector<ON_2dPoint>& boundary, const LatticeSettings& s, bool periodicX,
                                                  double lengthX);
// An opening rounded: a closed quadratic curve in the XY plane at z.
std::unique_ptr<ON_NurbsCurve> roundedLoop(const std::vector<ON_2dPoint>& poly, double smooth, double z = 0);
struct LatticeResult {
    std::unique_ptr<ON_Brep> brep;  // the sheet with its openings, a closed solid
    int openings = 0;
    std::string why;
};
// A flat shape (closed planar curve) in `plane`.
LatticeResult latticeFlat(const ON_Curve& outline, const ON_Plane& plane, const LatticeSettings& s);
// Over a surface (its sheet).
LatticeResult latticeOn(const SheetMap& map, const LatticeSettings& s);
// Given openings (closed curves, e.g. a batch 47 pattern's cells) in a flat shape: each shrunk by half a frame.
LatticeResult latticeFromCells(const ON_Curve& outline, const std::vector<const ON_Curve*>& cells, const ON_Plane& plane,
                               const LatticeSettings& s);

// ---------------------------------------------------------------- TextOn

struct TextOnSettings {
    double raise = 0.5;    // raised letters stand this far out
    double depth = 0.2;    // engraved letters go this deep
    bool engrave = false;
    double tol = 0.001;
};
struct TextOnResult {
    std::vector<std::unique_ptr<ON_Brep>> letters;  // closed solids following the surface (cutters when engraved)
    std::string why;
    double width = 0;  // the line's length along the surface
};
// The letters' outlines (TextRequest::loops: the xy plane, sized), centred on the sheet's anchor, along X.
TextOnResult textOn(const std::vector<std::shared_ptr<const ON_Curve>>& loops, const SheetMap& map, const TextOnSettings& s);

// ---------------------------------------------------------------- Dome

enum class DomeProfile { Round, Low, Pointed, Onion, Pick };
const char* domeProfileName(DomeProfile p);
std::optional<DomeProfile> domeProfileNamed(const std::string& text);
struct DomeSettings {
    DomeProfile profile = DomeProfile::Round;
    double height = 0;  // 0: rise x span
    double rise = 0.35;
    double shell = 0;   // wall; 0: solid
    bool flip = false;  // down instead of up
    double tol = 0.001;
};
struct DomeResult {
    std::unique_ptr<ON_Brep> brep;
    double span = 0, height = 0;
    bool starShaped = true;  // every ring is the base scaled about its centre: false when that crosses itself
    std::string why;
};
// The span of a closed planar curve: 4 x area / perimeter (a circle's diameter, a square's side).
double domeSpan(const ON_Curve& base, const ON_Plane& plane, double tol);
// A dome on `base` (closed, planar), rising along its plane's normal turned to `up`. `profile` (Pick): a curve from the
// base (its lower end) to the top, its own width and height taken as shares.
DomeResult dome(const ON_Curve& base, const ON_3dVector& up, const DomeSettings& s, const ON_Curve* profile = nullptr);

// ---------------------------------------------------------------- Hinge

struct HingeSettings {
    double knuckle = 2.0;    // across
    double pin = 0.8;        // across
    double play = 0.05;      // round the pin, and round the other part's knuckles
    double gap = 0.1;        // between knuckles
    int knuckles = 3;        // in one hinge (odd: the first part gets the ends)
    double length = 0;       // one hinge's length (0: the whole axis, one hinge)
    int sets = 0;            // hinges along the axis (0: Auto)
    double open = 0;         // degrees the second part turns
    double tol = 0.001;
};
// The axis between two parts: along the stretch where they come nearest, in the gap's middle, at the stretch's edge on
// the top (else the back: +y of the construction plane), and the way from the first part across to the second. Null
// when they do not face each other.
struct HingeAxis {
    ON_Line line;
    ON_3dVector across = ON_3dVector::ZAxis;  // from the first part to the second, square to the axis
    ON_3dVector out = ON_3dVector::YAxis;     // the side of the stretch the axis sits on (the leaves go in, away from it)
};
std::optional<HingeAxis> hingeAxis(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b, const ON_Plane& cplane);
// Where the parts are: each knuckle's leaf goes from the axis along `dirA` / `dirB` (square to it) `reachA` / `reachB`
// into its part; the middles say which way the second part opens (away from the first).
struct HingeParts {
    ON_3dVector dirA = -ON_3dVector::ZAxis, dirB = ON_3dVector::ZAxis;
    double reachA = 0, reachB = 0;
    ON_3dPoint midA = ON_3dPoint::Origin, midB = ON_3dPoint::Origin;
};
struct HingeResult {
    std::vector<std::unique_ptr<ON_Brep>> knucklesA, knucklesB;  // each with its leaf, bored for the pin
    // Card 77L: the same without the hole, for joining to the parts: the hole is bored after, through part and knuckle at
    // once (bored knuckles joined first left the bore's wall lying on the cutter's own, and the boolean failed).
    std::vector<std::unique_ptr<ON_Brep>> blanksA, blanksB;
    std::vector<std::unique_ptr<ON_Brep>> sleevesA, sleevesB;    // clearance cut from part A (round B's knuckles), from B
    std::vector<std::unique_ptr<ON_Brep>> bores;                 // the pin's hole through both parts, one per hinge
    std::vector<std::unique_ptr<ON_Brep>> pins;
    ON_Line axis;
    ON_Xform open = ON_Xform::IdentityTransformation;  // the second part's turn
    double openSign = 1;                                // the way round it opens (about the axis's direction)
    int sets = 0;
    std::string why;
};
HingeResult hinge(const ON_Line& axis, const HingeParts& parts, const HingeSettings& s);

}  // namespace scaletools
}  // namespace dn
