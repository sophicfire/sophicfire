// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Loft: a surface through a row of section curves. See docs/commands/loft.md. Written from the general
// method (make the sections compatible, then interpolate their control points across the sections).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

enum class LoftStyle {
    Normal,    // smooth through every section (cubic across them; straight with two)
    Straight,  // ruled between neighbouring sections
    // Batch 19 (docs/commands/loft.md 第 11 节):
    Loose,        // the sections' control points are the surface's: smoother, passes through the first and last only
    Tight,        // like Normal, spaced by the square root of the distances (hugs the sections where they turn)
    Uniform,      // like Normal, the sections evenly spaced in the surface's parameter whatever their distances
    Developable,  // one ruled surface between each two neighbours whose rulings keep the tangent plane (it unrolls flat)
};
// The name shown on the command line, and the order Style steps through.
const char* loftStyleName(LoftStyle s);
LoftStyle nextLoftStyle(LoftStyle s);

struct LoftResult {
    std::unique_ptr<ON_Brep> brep;  // one face
    std::string error;              // why there is none
    std::vector<double> params;     // the surface's v at each section
    // Batch 34B (docs/commands/ai_freeform.md, gap 4): smooth sections chained from pieces (lines and blends joined) whose
    // joins do not line up: lofted as they are, the surface folds a little at every join (29 sliver faces, no Cap). They
    // are then refitted as smooth curves within a looser deviation (a millionth of their length or so): how far, else 0.
    double refitDeviation = 0;
};
// The user's say over the sections' seams and directions (Loft; the user, 2026-11-16: the seam could not be moved). Per
// section: a seam point (closed sections; UnsetPoint: worked out) and whether to turn it round from what would be chosen.
// `natural`: the curves' own seams and directions kept (only what is given here changes them).
struct SeamControl {
    bool natural = false;
    std::vector<ON_3dPoint> seams;
    std::vector<char> flip;
};

// Sections in order. Open sections are turned to run the same way as the first; closed ones get their
// seams lined up with the previous section's start and run the same way round. `closed` joins the last
// section back to the first (needs at least three).
// Batch 19: points the loft starts and / or ends at (UnsetPoint: none); not with `closed`.
struct LoftEnds {
    ON_3dPoint start = ON_3dPoint::UnsetPoint;
    ON_3dPoint end = ON_3dPoint::UnsetPoint;
};
LoftResult loftCurves(const std::vector<const ON_Curve*>& sections, LoftStyle style, bool closed, double tol,
                      const SeamControl* seams = nullptr, const LoftEnds* ends = nullptr);

// Developable (batch 19): a ruled surface between two matched sections whose rulings join points where the two curves'
// tangents and the ruling lie in one plane, so the surface's tangent plane does not turn along a ruling. Sections in
// one plane give the straight loft. Null with `error` when no such rulings run from end to end.
std::unique_ptr<ON_NurbsSurface> developableBetween(const ON_NurbsCurve& a, const ON_NurbsCurve& b, double tol, std::string& error);

// The two halves of loftCurves, for other commands (Sweep1):
// Sections as NURBS curves that match up: one direction, seams lined up (closed ones), one degree, all
// rational or none, one knot vector (corners keep full multiplicity). False with `error` set if not.
bool matchSections(const std::vector<const ON_Curve*>& sections, std::vector<ON_NurbsCurve>& out, std::string& error,
                   const SeamControl* seams = nullptr);
// A surface through sections that already match up (as matchSections leaves them).
LoftResult loftMatched(const std::vector<ON_NurbsCurve>& sections, LoftStyle style, bool closed);

// The rebuild of smooth sections behind loftCurves' fallback, for callers that loft them themselves: rebuilt as cubic
// curves within `within` (twice: once, then again from their lined-up seams), all with as many control points (at
// most `most`), matched with their seams lined up (loft them with natural seams). False when the sections have corners
// or cannot be. `points`, `deviation` (at most that far from the sections): when asked.
bool smoothMatched(const std::vector<const ON_Curve*>& sections, const SeamControl* seams, double within, int most,
                   std::vector<ON_NurbsCurve>& out, int* points = nullptr, double* deviation = nullptr);

// Card 59E-1 (docs/commands/batch59_curved_architecture.md; a_fluid_01, a_fluid_05): Loft's default (Simplify=Auto)
// first brings smooth sections that do not share one structure (ellipses whose seams are moved to line up, chains of
// arcs and lines, curves with their own knots) to one, so their loft is one smooth face: chains of as many pieces each
// matched piece to piece (exact), else rebuilt as cubic curves with as many control points each, lined up seam to seam,
// within `maxDeviation` of them. Kept as drawn when that is no lighter than their own one-face loft. Sections with corners, and sections that already share one
// structure (circles, copies of one curve), are kept as they are (`curves` empty, `kept` says why).
struct OneStructure {
    std::vector<std::unique_ptr<ON_Curve>> curves;  // matched, seams lined up: loft them with natural seams
    int points = 0;                                 // control points each
    double deviation = 0;                           // at most this far from the sections
    std::string kept;                               // why they were kept as they are, when they were
    bool joinToJoin = false;  // chains of as many pieces each, matched piece to piece exactly (not rebuilt)
};
OneStructure oneStructure(const std::vector<const ON_Curve*>& sections, double maxDeviation, const SeamControl* seams = nullptr);
// Its default limit: a share of the longest section's length (kOneStructureShare), at least the tolerance.
constexpr double kOneStructureShare = 1e-5;
double oneStructureDeviation(const std::vector<const ON_Curve*>& sections, double tol);

// Card 59E-1: how far the inner sections (all but the first and last) lie from the loft at most (sampled, 48 points
// each, against its faces). Style=Loose passes through the first and last only: this is how far it misses the others.
double innerSectionsMiss(const ON_Brep& loft, const std::vector<const ON_Curve*>& sections);

// Whether any section has a corner (a break in its direction, a closed one's seam included). N-G2: Loft's message.
bool sectionsHaveCorners(const std::vector<const ON_Curve*>& sections);

// An order for sections chosen together (e.g. by a box): from one end of the row, always to the nearest
// remaining one. Indices into `curves`.
std::vector<size_t> spatialOrder(const std::vector<const ON_Curve*>& curves);

}  // namespace dn
