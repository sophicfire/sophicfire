// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): flowing forms and shells, real curved surfaces with few
// parameters, each checked before it is handed over:
//   flowLoft     a few sections (or plan curves at their heights) rebuilt to one structure (the same degree, control
//                point count and parameters, seams lined up) and skinned by cubic interpolation across them: one face,
//                curvature-continuous (C2) both ways; capped when the end sections are closed and flat.
//   flowBlob     a few blocks to a SubD mass: subd_from_blocks' cage with its limit surface fitted out to the blocks'
//                size (a one-block cage's smooth surface was ~84 % of it) and the concave corners held so they round
//                into a fillet instead of bulging past the blocks.
//   flowRibbon   one band running ground - wall - roof: a centre curve, a width (to an end width), a thickness and a
//                twist; framed without turning (rotation-minimising), fitted as two cubic edges, ruled across.
//   shellRoof    a thin shell on a few supports and a height: edges arching up between the supports, the middle raised
//                to the height, then moved part of the way (Nudge) toward 52B's compression-only form on the same
//                supports. A given form is never changed: the result is a new surface.
//   ruledSurface the ruled surface between two curves (directions and seams lined up), with how far it is from
//                developable (the turn of the normal along a ruling).
//   crumple      a rough form skinned with panels of a crumpled sheet (a few creases and soft billows of the given
//                amount): each panel a ruled quad when it can be cold bent (its warp within the limit) or folded along
//                a diagonal into two flat triangles when it cannot.
//   planarize    a curved surface as flat panels: quads made planar by moving their corners (a local-global round of
//                plane fits pulled back to the surface), and where a quad cannot be flat within the tolerance it is
//                folded into two triangles (Auto); or all triangles / all quads. Says the largest deviation.
// The quality guard (checkQuality) reads any of them: faces, continuity, self-intersection, the smallest radius of
// curvature (places tighter than the limit marked). Lengths are in model units (millimetres and metres alike: the
// defaults are shares of the object's size). No Qt; nothing here touches a document.

#include <memory>
#include <string>
#include <vector>

#include "core/SubDShape.h"
#include "opennurbs.h"

namespace dn::flow {

// ---- the quality guard
struct QualityOptions {
    double minRadius = 0;      // the smallest radius of curvature allowed (0: 0.5 % of the object's size)
    bool singleFace = false;   // more than one face is a problem
    int samples = 0;           // samples per face each way (0: by size, 24 to 64)
    int maxMarks = 8;          // too-sharp places marked at most
    // Card 59D2: a closed mass should be full and fair: concave places (dents, pinches) are a problem. Off by default (a
    // shell or a sheet may well be concave).
    bool fairness = false;
};
struct Quality {
    int faces = 0;
    int continuity = 2;               // the least inside the faces: 2 (C2: G2), 1, 0
    std::string continuityText;       // "G2 (cubic, single knots)", "G1 at 3 knots" ...
    int extraordinary = -1;           // SubD: points where it is G1 only (-1: not a SubD)
    bool selfIntersects = false;
    std::vector<ON_3dPoint> crossings;  // where it crosses itself (a few)
    double minRadius = 0;             // the smallest radius of curvature found (0 when flat everywhere: then `flat`)
    bool flat = false;
    ON_3dPoint minAt = ON_3dPoint::UnsetPoint;
    double radiusLimit = 0;           // the limit used
    std::vector<ON_3dPoint> sharp;    // places tighter than the limit (spread out, tightest first)
    double size = 0;                  // the object's bounding box diagonal
    // Card 59D2: fairness of a mass. Concave: the share of the samples (by area, above its lowest eighth) where the surface bends inward more
    // tightly than half the object's size (seen from outside: a dent, a pinch); where the worst ones are.
    double concave = 0;
    std::vector<ON_3dPoint> dents;
    std::vector<std::string> problems;  // a problem a line (empty: fine)
    bool ok() const { return problems.empty(); }
    // "1 face, G2, no self-intersection, smallest radius 4.2 (limit 0.35): fine."
    std::string text() const;
};
// Breps (every face), extrusions, surfaces and SubD (its NURBS form). Self-intersection: the faces' sample triangles
// that do not share a point crossing; curvature: the principal curvatures at the samples.
Quality checkQuality(const ON_Geometry& g, const QualityOptions& o, double tol);

// ---- fitting (exposed for the tests)
// `pts` at parameters 0..1 (`closed`: the curve closes and pts[0] is not repeated at the end) fitted by least squares
// with a uniform cubic of `cvs` control points (closed: periodic); the ends held when open. Null when it cannot.
std::unique_ptr<ON_NurbsCurve> fitUniformCubic(const std::vector<ON_3dPoint>& pts, const std::vector<double>& params, int cvs, bool closed);
// A cubic through the points at `params` (strictly rising), curvature zero at its ends (K + 2 control points; two points:
// the straight line as a cubic). Null when it cannot.
std::unique_ptr<ON_NurbsCurve> interpolateCubic(const std::vector<ON_3dPoint>& pts, const std::vector<double>& params);
// `n` points along the curve at even arc length (closed: the start not repeated) with their parameters 0..1.
std::vector<ON_3dPoint> evenPoints(const ON_Curve& c, int n, bool closed);
// Card 59D2: a surface through a grid of points (g[i][j]: i along u at i / (rows - 1), j along v), cubic both ways
// (curvature zero at its edges); domain 0..1 each way. Null when it cannot.
std::unique_ptr<ON_NurbsSurface> surfaceThroughGrid(const std::vector<std::vector<ON_3dPoint>>& g);
double maxDistance(const ON_Curve& c, const std::vector<ON_3dPoint>& pts);

// ---- flowing forms
struct FlowLoftOptions {
    int points = 0;             // control points each section is rebuilt with (0: the fewest within maxDeviation)
    double maxDeviation = 0;    // how far a rebuilt section may be from the original (0: 0.1 % of the sections' size)
    bool cap = true;            // cap flat end sections (closed sections) into a solid
    bool keepOrder = false;     // the sections as given (else ordered along the line through them)
    QualityOptions quality;
};
struct FlowLoftResult {
    std::unique_ptr<ON_Brep> brep;
    std::string error;
    int sections = 0, points = 0;
    double deviation = 0;        // the rebuilt sections' largest distance from the originals
    bool closedSections = false, capped = false, reversed = false, reordered = false;
    int seamsMoved = 0;
    Quality quality;
};
FlowLoftResult flowLoft(const std::vector<const ON_Curve*>& sections, const FlowLoftOptions& o, double tol);

struct BlobOptions {
    int segments = 2;      // each block side cut into at least this many faces
    bool fitSize = true;   // the smooth surface fitted out to the blocks' size (false: subd_from_blocks' cage as it is)
    double softness = -1;  // card 59D: 0 (edges rounded by 8 % of a block's least side) to 1 (by half: a pebble); -1: 18 %
    QualityOptions quality;
};
struct BlobResult {
    std::unique_ptr<ON_SubD> subd;
    std::string error;
    int faces = 0, points = 0, rounds = 0, segments = 0;  // segments: used (FitSize takes 2 at least)
    double shrinkBefore = 0, shrinkAfter = 0;    // the blocks' size the limit surface fell short of, largest share (0.16: 84 %)
    double bulgeBefore = 0, bulgeAfter = 0;      // the farthest the limit surface lay outside the blocks (model units)
    double sizeShare[3] = {1, 1, 1};              // the smooth surface's box over the blocks' box, each way
    double fitShare = 0;                          // how much of the size fit was kept (less than 1: the full fit folded over)
    double fairShare = -1;                        // card 59D2: how far the cage was drawn toward a full dome to be fair (-1: not)
    Quality quality;
};
BlobResult flowBlob(const std::vector<Block>& blocks, const BlobOptions& o, double tol);

struct RibbonOptions {
    double width = 0;          // across the band (required)
    double endWidth = 0;       // at the end (0: the same)
    double thickness = 0;      // 0: a surface; else a closed solid this thick (half each side)
    double twist = 0;          // degrees turned along it (about the centre curve)
    int points = 0;            // control points of the edges (0: by length, within 0.05 % of the width)
    QualityOptions quality;
};
struct RibbonResult {
    std::unique_ptr<ON_Brep> brep;   // the band: one face (thickness 0) or a closed solid
    std::unique_ptr<ON_Brep> surface;  // the middle surface (always)
    std::string error;
    int points = 0;
    double deviation = 0, length = 0;
    bool closed = false;
    Quality quality;
};
RibbonResult flowRibbon(const ON_Curve& centre, const RibbonOptions& o, double tol);

struct ShellRoofOptions {
    double height = 0;        // the top above the supports' mean level (required without a form)
    double edgeRise = 0.3;    // the edges' arch between supports as a share of the height
    double nudge = 0.5;       // 0..1 toward the compression-only form
    double thickness = 0;     // 0: a surface; else a solid this thick
    int density = 700;        // the funicular net's points
    double metersPerUnit = 0.001;
    QualityOptions quality;
    // Card 75C: false leaves the quality check out (a style's shell mass never reads it; meshing the shell and its
    // thickened solid for it took a third of a tower's time). The result's quality is then empty.
    bool checkQuality = true;
};
struct ShellRoofResult {
    std::unique_ptr<ON_Brep> brep;     // the roof (surface or solid)
    std::unique_ptr<ON_Brep> surface;  // its middle surface
    std::string error;
    double p90Before = -1, p90After = -1, maxBefore = -1, maxAfter = -1;  // deviation from the compression-only form, share of the rise
    std::string readingBefore, readingAfter;
    double nudge = 0;
    int supports = 0;
    double ms = 0;
    Quality quality;
    std::vector<std::string> notes;
};
// A roof on these supports (3 or more, in plan order or not: ordered round their middle).
ShellRoofResult shellRoof(const std::vector<ON_3dPoint>& supports, const ShellRoofOptions& o, double tol);
// A given single-face form moved toward the compression form on these supports (empty: where it touches the ground).
ShellRoofResult shellRoofFrom(const ON_Brep& form, const std::vector<ON_3dPoint>& supports, const ShellRoofOptions& o, double tol);

// ---- sheets
struct RuledResult {
    std::unique_ptr<ON_Brep> brep;
    std::string error;
    bool reversed = false, seamMoved = false;
    double twistDeg = 0;     // the largest turn of the normal along a ruling (0: developable)
    bool developable = false;
};
RuledResult ruledSurface(const ON_Curve& a, const ON_Curve& b, double tol);

enum class PanelKind { Flat = 0, Bendable = 1, Fold = 2 };
const char* panelKindKey(PanelKind k);  // "flat", "bendable", "fold"
ON_Color panelKindColor(PanelKind k);
struct SkinPanel {
    std::unique_ptr<ON_Brep> brep;
    PanelKind kind = PanelKind::Flat;
    double warp = 0;       // share of the panel's diagonal its corners are off one plane
    double foldDeg = 0;    // a fold's angle between its two triangles
    int u = 0, v = 0, face = 0;
    int corners = 4;       // 3: a triangle (or, Planarize Triangle, two)
};
struct CrumpleOptions {
    double amount = 0.5;     // 0..1: how crumpled (the creases' depth up to a third of a panel)
    double size = 0;         // panel side (0: a twelfth of the form's size)
    double bendLimit = 0.015;  // warp (share of the diagonal) a panel may be cold bent to
    double gap = -1;         // joint between panels (-1: 1.5 % of the size)
    int seed = 1;
    // Card 59D: the sheet folded in big flat facets along a few long creases running mostly one way (0..1: none to
    // folds about a third of the form's size deep), and billowed in big soft swells over the whole form (0..1).
    double fold = 0;
    double billow = 0;
    double direction = 70;   // the creases' slant on a face, degrees from its first direction (wall faces: from level)
};
struct CrumpleResult {
    std::vector<SkinPanel> panels;
    std::string error;
    int flat = 0, bendable = 0, fold = 0;
    double maxWarp = 0, maxFold = 0, maxOffset = 0, size = 0;
};
CrumpleResult crumple(const ON_Brep& form, const CrumpleOptions& o, double tol);

enum class PlanarMode { Auto = 0, Quad = 1, Triangle = 2 };
struct PlanarizeOptions {
    PlanarMode mode = PlanarMode::Auto;
    double size = 0;        // panel side (0: a twelfth of the surface's size)
    double tolerance = 0;   // a quad is flat when its corners are this close to one plane (0: 0.1 % of the size)
    int rounds = 150;
    // Card 72D: the rounds done by the shared physics solver (Co-planar goals per quad, On Surface per point).
    bool goals = false;
};
struct PlanarizeResult {
    std::vector<SkinPanel> panels;   // Flat: a planar quad; Fold: a quad folded into two triangles; triangles are Flat too
    std::string error;
    int quads = 0, folded = 0, triangles = 0;
    double maxDeviation = 0, meanDeviation = 0;   // panels from the surface
    ON_3dPoint maxAt = ON_3dPoint::UnsetPoint;
    double maxWarpLeft = 0;  // Quad mode: the largest corner distance from a panel's plane before it was flattened
    double size = 0, tolerance = 0;
    int u = 0, v = 0;
};
PlanarizeResult planarize(const ON_Brep& form, const PlanarizeOptions& o, double tol);

}  // namespace dn::flow
