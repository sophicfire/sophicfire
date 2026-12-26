// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Finishing the partly done drawing commands (docs/commands/draw_partials_finish.md): the geometry behind Circle's and
// Arc's tangent ways, Circle Around Curve / Fit Points / Deformable, Extend's Arc and Smooth types and its arc
// extensions, ContinueInterpCrv, CurveThroughPtConvert, MoveCrv and CullControlPolygon. The commands are in
// src/core/commands/DrawPartialsCommands.cpp.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// ---------------------------------------------------------------- circles touching curves

// One thing a circle is to touch: a curve (tangent to it, near `at`), or with no curve, the point `at` it passes through.
struct TangentPick {
    const ON_Curve* curve = nullptr;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
};

// A circle in `plane` (its normal; the circle lies in the plane through the solution) that touches each pick: with a
// radius given, two picks; without, three. Of the solutions near the picks, the one whose touching points lie nearest
// the picked points. `touch` gets the touching points (a point pick's own point), in order. Nothing when none is found.
std::optional<ON_Circle> tangentCircle(const std::vector<TangentPick>& picks, std::optional<double> radius,
                                       const ON_Plane& plane, double tol, std::vector<ON_3dPoint>* touch = nullptr);

// The arc of `circle` from `from` to `to` (both on it): the shorter one, or with `through` set, the one passing it.
std::optional<ON_Arc> arcBetween(const ON_Circle& circle, const ON_3dPoint& from, const ON_3dPoint& to,
                                 const ON_3dPoint* through, double tol);

// The circle nearest the points in the least-squares sense: in the plane they lie nearest, round the centre that fits
// best. `maxOff`: the farthest a point lies from the circle. Nothing for fewer than 3 points or points on a line.
std::optional<ON_Circle> fitCircle(const std::vector<ON_3dPoint>& points, double* maxOff = nullptr);

// Circle, Deformable: a periodic NURBS curve of `degree` with `count` control points, evenly round, close to `c`
// (exactly its radius at the knots' points). Null when count < degree + 1.
std::unique_ptr<ON_NurbsCurve> deformableCircle(const ON_Circle& c, int degree, int count);

// Rectangle, Rounded with Corner=Conic: the rational quadratic from `a` to `b` with `corner` its middle control point,
// of shape `rho` (0 < rho < 1; rho = sqrt(2) - 1 is the quarter circle of a square corner, 0.5 a parabola).
std::unique_ptr<ON_NurbsCurve> conicCorner(const ON_3dPoint& a, const ON_3dPoint& corner, const ON_3dPoint& b, double rho);

// ---------------------------------------------------------------- extending

// Extend's Type=Arc (on along the end's circle of curvature: an arc keeps its own, a straight end goes straight) and
// Type=Smooth (the end span's own polynomial carried on: as smooth as the curve; lines and arcs as Natural) up to the
// first of `boundaries` ahead. Null, with `why`, when nothing lies ahead or `c` is closed.
enum class ExtendToKind { Arc, Smooth };
std::unique_ptr<ON_Curve> extendCurveTo(const ON_Curve& c, bool atEnd, const std::vector<const ON_Curve*>& boundaries,
                                        double tol, std::string& why, ExtendToKind kind);

// The Extend flyout's arc buttons: an arc leaving the chosen end tangent to it. ToPoint: ending at `p`; KeepRadius: on
// the end's circle of curvature, ending where the ray from its centre through `p` meets it; Center: round `center`
// (moved square to the end's tangent), ending likewise. The curve with the arc joined on; null with `why`.
enum class ArcExtension { ToPoint, KeepRadius, Center };
std::unique_ptr<ON_Curve> extendByArc(const ON_Curve& c, bool atEnd, ArcExtension how, const ON_3dPoint& p,
                                      const ON_3dPoint& center, double tol, std::string& why,
                                      std::optional<ON_Arc>* arcOut = nullptr);

// The end of `c` (atEnd: its end, else its start) and the direction leaving it (outward, unit).
void endAndDirection(const ON_Curve& c, bool atEnd, ON_3dPoint& p, ON_3dVector& out);

// ---------------------------------------------------------------- through-point curves

// The points an interpolated curve passes (its points at its distinct knots: InterpCrv puts its knots at them); for a
// closed (periodic) curve the first is not repeated.
std::vector<ON_3dPoint> throughPointsOf(const ON_Curve& c);

// ContinueInterpCrv: the curve through its own points and then `more` from its end (atEnd) or its start, cubic (degree 1
// stays 1). Null for a closed curve or when the points do not make a curve.
std::unique_ptr<ON_NurbsCurve> continueThroughPoints(const ON_Curve& c, bool atEnd, const std::vector<ON_3dPoint>& more);

// CurveThroughPtConvert: a curve through the control points of `c` (in order; closed stays closed), of its degree when
// that is 1, else 3. Null when it has too few.
std::unique_ptr<ON_NurbsCurve> curveThroughControlPoints(const ON_Curve& c);

// ---------------------------------------------------------------- MoveCrv

// The plane a curve lies in, its normal turned to face +Z of `cplane` (or kept, when square to it). False when the curve
// is not planar (a straight line is planar in any plane holding it: then the construction plane's normal, made square
// to the line).
bool curvePlane(const ON_Curve& c, const ON_Plane& cplane, double tol, ON_Plane& plane);

// ---------------------------------------------------------------- CullControlPolygon

// CullControlPolygon (off by default): whether the control polygons of shown control points leave out the parts
// facing away from the viewer.
bool& cullControlPolygon();
// The control polygon of `g` (as controlPolygons gives it), without the segments of a surface's net facing away: a
// segment goes when the surface at both its ends faces away from the viewer (`eye`: the viewer's position, or with
// `parallel`, `eye` is the direction the view looks in). Curves keep all of theirs.
std::vector<std::vector<ON_3dPoint>> frontControlPolygons(const ON_Geometry& g, const ON_3dPoint& eye, bool parallel,
                                                          const ON_3dVector& viewDir);

// ---------------------------------------------------------------- ShowEnds kept

// ShowEnds' marks kept shown after it ends, until ShowEndsOff (not part of the undo history or the file): the curves'
// ids. ShowEnds adds to it; ShowEndsOff empties it.
std::vector<std::uint64_t>& keptShowEnds();

}  // namespace dn
