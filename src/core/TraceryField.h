// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47D (docs/commands/batch47_tracery.md, docs/commands/tracery.md section 15): pattern fields and cutting them, in
// the plane. A field repeats a cell (a 47A/47C graph's centre lines) by a symmetry group:
//   - rotation: n-fold about a centre, with mirrors when asked (the point groups Cn and Dn), in rings of n, 2n, 3n ...
//     copies round the centre;
//   - wallpaper: a lattice of copies by one of the plane groups p1, p2, pm, pg, pmm, p4, p4m, p3, p6, p6m (each lattice
//     cell holds the group's copies of the cell about its corner);
//   - the strip for roll (a row or rows of copies, rolled into a circle by the log-polar map later) and the rings for
//     unroll (the rotation field, unrolled into a strip).
// Every copy is a similarity (turn, mirror, move), so arcs stay exact arcs and lines lines: the field is still rule
// geometry. Curves copies share (a square cell's sides) are merged into one.
//
// Cutting the field with a closed boundary (loops of arcs and lines; any other curve is followed by short lines and
// said so):
//   - Cut: the bars cut off where the boundary passes, as they are;
//   - Frame: a bar along the boundary, every cut centre line running into it, so the whole is one piece;
//   - Whole: only the cells (copies; a wallpaper lattice cell's copies together) wholly inside, bars and all;
//   - Fade: the bars narrowing to nothing towards the boundary (or towards a point, an attractor), piece by piece.
// Everything here is plane geometry in the field's own coordinates; core/TraceryPattern.h puts it in the document and
// maps it (log-polar, onto surfaces).

#include <optional>
#include <string>
#include <vector>

#include "core/TraceryBars.h"

namespace dn::tracery {

// p -> (a x + b y + tx, c x + d y + ty): a similarity (a turn, a mirror, a uniform scale and a move).
struct Affine2 {
    double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    Vec2 apply(Vec2 p) const { return {a * p.x + b * p.y + tx, c * p.x + d * p.y + ty}; }
    double det() const { return a * d - b * c; }
    Affine2 then(const Affine2& next) const;  // this, then next
    static Affine2 rotation(double radians, Vec2 about = {});
    static Affine2 translation(double x, double y);
    static Affine2 mirrorX();  // x -> -x (across the y axis)
    static Affine2 mirrorY();  // y -> -y
};
ProductCurve transformCurve(const ProductCurve& c, const Affine2& t);

struct FieldSpec {
    std::string symmetry = "wallpaper";  // rotation, wallpaper, roll, unroll
    std::string group = "p1";            // wallpaper (and roll's strip): p1 p2 pm pg pmm p4 p4m p3 p6 p6m
    int count = 6;                       // rotation and unroll: n; roll: the copies round (periods)
    bool mirror = false;                 // rotation: with mirrors (Dn)
    int rings = 1;                       // rotation: rings of copies round the centre (ring k: n·k copies)
    bool centre = true;                  // rotation: copies at the centre too
    double spacing = 0;                  // rotation: from ring to ring (0: the cell's size)
    int nx = 4, ny = 3;                  // wallpaper: lattice cells across and up; roll: ny rows
    double dx = 0, dy = 0;               // wallpaper and roll: the lattice's spacing (0: the cell's size)
    double inner = 0;                    // roll: the inner rim's radius (0: L/2π, the strip's size kept there);
                                         // unroll: the inner radius cut out (0: a quarter of the field's)
    double outer = 0;                    // unroll: the outer radius (0: the field's own)
    double angle = 0;                    // degrees the whole field is turned
};

const std::vector<std::string>& symmetryNames();  // rotation, wallpaper, roll, unroll
const std::vector<std::string>& groupNames();     // p1 p2 pm pg pmm p4 p4m p3 p6 p6m
int groupOrder(const std::string& group);         // copies in a lattice cell: 1 2 2 2 4 4 8 3 6 12
bool groupHexagonal(const std::string& group);    // p3, p6, p6m
bool groupSquare(const std::string& group);       // p4, p4m
std::vector<Affine2> groupOps(const std::string& group, double dx, double dy);  // about the lattice cell's corner

struct Box2 {
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    bool valid() const { return x0 <= x1 && y0 <= y1; }
    void grow(Vec2 p);
    void grow(const ProductCurve& c);
    double width() const { return valid() ? x1 - x0 : 0; }
    double height() const { return valid() ? y1 - y0 : 0; }
};
Box2 boxOf(const std::vector<ProductCurve>& curves);

struct Field {
    std::vector<ProductCurve> raw;  // every copy's curves
    std::vector<int> rawUnit;       // the unit (a copy, or a wallpaper lattice cell) each came from
    std::vector<ProductCurve> curves;  // the field's centre lines, shared ones merged
    std::vector<Affine2> copies;    // every copy's transform of the cell
    int units = 0;
    Box2 cell;                      // the cell's extent
    double dx = 0, dy = 0;          // the lattice used (wallpaper, roll) or the ring step (rotation)
    Vec2 e1, e2;                    // the lattice's vectors (wallpaper, roll)
    std::vector<Affine2> symmetries;  // what leaves the field as it is (away from its edge): rotation's turn (and mirror),
                                      // the lattice's two moves and the group's own turns and mirrors
    std::string why;
    bool ok() const { return why.empty() && !curves.empty(); }
};

// The field of a cell. For roll, the strip from x = -L/periods to L + L/periods (one copy more at each end), with
// L = periods · dx; `xCover` set: the copies of each row cover at least [xCover.x, xCover.y] in x instead.
Field makeField(const std::vector<ProductCurve>& cell, const FieldSpec& s, std::optional<Vec2> xCover = std::nullopt);

// Curves on the same circle or line that overlap or meet end to end as one; `unit` (optional): each input's unit, and
// on return each output's (its first input's).
std::vector<ProductCurve> mergeCurves(const std::vector<ProductCurve>& curves, std::vector<int>* unit = nullptr);
// The parts of `curves` that do not lie on any of `blockers` (on the same circle or line, overlapping).
std::vector<ProductCurve> subtractCurves(const std::vector<ProductCurve>& curves, const std::vector<ProductCurve>& blockers);
// Whether two curve sets are the same (each curve of one on the other, to `tol`), for checking symmetry.
bool sameCurves(const std::vector<ProductCurve>& a, const std::vector<ProductCurve>& b, double tol, const Box2* within = nullptr);

// ---- boundaries
struct Boundary {
    std::vector<BarLoop> loops;  // inside: an odd number of loops round the point (a loop in a loop is a hole)
    int approximated = 0;        // pieces of the given curve followed by short lines (not arcs or lines)
    Box2 box;
    bool ok() const { return !loops.empty(); }
};
Boundary rectangleBoundary(double x0, double y0, double x1, double y1);
Boundary circleBoundary(Vec2 c, double r);
Boundary annulusBoundary(Vec2 c, double r0, double r1);
bool insideBoundary(const Boundary& b, Vec2 p);
double distanceToBoundary(const Boundary& b, Vec2 p);
std::vector<ProductCurve> boundaryCurves(const Boundary& b);
// A closed curve in 3D as a boundary in `plane`'s coordinates: its arcs and lines exact, anything else followed by short
// lines within `tol`. Nothing (with `why`) when it is not closed or not in the plane.
std::optional<Boundary> boundaryFromCurve(const ON_Curve& c, const ON_Plane& plane, double tol, std::string& why);

// Card 47F: a curve in 3D as pieces in `plane`'s coordinates (arcs and lines exact, a polycurve piece by piece, anything
// else followed by short lines within `tol`, counted in `approximated`); `offPlane` the most any point lies off it.
std::vector<ProductCurve> curvePieces(const ON_Curve& c, const ON_Plane& plane, double tol, int* approximated = nullptr, double* offPlane = nullptr);

// The parts of curves inside a boundary (cut where they cross it; parts lying along it left out), merged.
std::vector<ProductCurve> clipCurves(const std::vector<ProductCurve>& curves, const Boundary& b);

// ---- cutting
struct CutSpec {
    std::string mode = "none";          // none, cut, frame, whole, fade
    double frame = 0;                   // Frame: the frame bar's width (0: the bars')
    std::string fadeFrom = "boundary";  // Fade: towards the boundary, or towards a point
    double fadeDistance = 0;            // Fade: over how far from it the bars grow to full width (0: a third of the
                                        // boundary's half size)
    Vec2 fadePoint;                     // Fade from a point
    double fadeMin = 0.15;              // Fade: bars narrower than this part of the full width are left out
};
const std::vector<std::string>& cutModeNames();  // none, cut, frame, whole, fade

struct CutResult {
    std::vector<ProductCurve> skeleton;  // the centre lines kept (the frame's too)
    std::vector<double> halfWidths;      // and their half widths (Fade: each piece its own)
    BarRegions regions;                  // the bars (none, frame, whole, fade)
    std::vector<RegionFace> faces;       // Cut: the pieces of bar left inside
    bool flush = false;                  // the bars are `faces` (Cut)
    int keptUnits = -1, units = 0;       // Whole
    int dropped = 0;                     // Fade: pieces too thin, left out
    int scraps = 0;                      // Fade: small pieces cut loose, left out
    double fadeDistance = 0;
    std::string why;
    bool ok() const { return why.empty() && (flush ? !faces.empty() : regions.ok()); }
    // The bars as loops: their outer edges and, per moulding layer, their openings (Cut: one layer).
    std::vector<BarLoop> outerLoops() const;
    std::vector<std::vector<BarLoop>> openingLoops() const;
    int pieces() const;  // separate pieces of bar
};
CutResult cutField(const Field& f, const Boundary* b, const CutSpec& c, double bar, int layers);

// ---- the log-polar map. A strip L long (x from 0 to L, round once) rolls into a ring: x turns to the angle 2πx/L and
// y to the radius inner·e^(2π(y − y0)/L); it keeps angles (conformal), so the cells keep their shape and grow outwards.
// Unroll is its inverse; the angle taken in [from, from + 2π).
Vec2 rollPoint(Vec2 strip, double L, double inner, double y0);
Vec2 unrollPoint(Vec2 p, double L, double inner, double y0, double from);

// A loop's area centre (by its outline), for picking one of each repeat.
Vec2 loopCentre(const BarLoop& l);

}  // namespace dn::tracery
