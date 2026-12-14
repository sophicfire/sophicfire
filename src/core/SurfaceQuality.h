// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 34A (docs/commands/ai_freeform.md, "AI 的眼睛"): surface quality as numbers, so an AI client can judge a free-form
// surface without looking at it. What MCP's check (continuity, curvature, fairness, reflection, draft), list_faces'
// curvature and list_edges' continuity are built on. Read only; all on openNURBS surfaces and polysurfaces (a SubD is
// measured on its NURBS form, core/SubD.h subdToBrep).
//
//   seams       how two faces meet along an edge: the gap (G0), the angle between the tangent planes (G1) and the
//               difference of the curvature across the edge (G2), largest values and where; graded G0 / G1 / G2.
//   reflection  the numeric zebra: the reflected view rays on the two sides of a seam (a jump breaks the stripes, a
//               change in how fast they turn kinks them).
//   curvature   a face's Gaussian and mean curvature ranges (convex positive: bulging towards the face's outward
//               normal), its shape (convex, concave, saddle, single-curved, flat, mixed), the smallest radius of
//               curvature and where, and where the curvature changes sign.
//   fairness    section curves' curvature combs: inflections (the comb crossing over) and the total curvature
//               variation (how much the comb goes up and down); one number for how fair a surface or curve is.
//   draft       the smallest angle between a face and the pull direction (two-sided: a mould parted across it).
// Everything is sampled; each result says how many samples and how far apart.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct QualityLimits {
    double distance = 0.001;   // G0: the sides within this (the model's tolerance)
    double angleDegrees = 2;   // G1: the tangent planes within this (as list_edges' tangent)
    double curvature = 0.05;   // G2: the curvature across the seam within this share of the larger one
    double size = 0;           // the model's size (box diagonal): a curvature below 1e-4 / size is flat (0: ignored)
    const ON_3dVector* view = nullptr;  // reflection: the direction looked along (null: head-on at each point)
};

struct SeamQuality {
    int edge = -1, edgeB = -1;  // the edge (list_edges' index); between two objects edgeB is the other's
    int faceA = -1, faceB = -1;
    bool open = false;      // one face only: nothing to compare
    bool measured = false;
    std::string level;      // "G2", "G1", "G0", "gap" (the sides apart more than the distance), "open", "not measured"
    double gap = 0;         // largest distance between the sides
    double angle = 0;       // degrees: largest angle between the tangent planes
    double curvature = 0;   // largest curvature difference across the seam, as a share of the larger (0 .. 2)
    double curvatureAbs = 0;  // the same as 1 / length
    double radiusA = 0, radiusB = 0;  // the radii across the seam where the curvature differs most (0: flat there)
    ON_3dPoint gapAt = ON_3dPoint::UnsetPoint, angleAt = ON_3dPoint::UnsetPoint, curvatureAt = ON_3dPoint::UnsetPoint;
    double reflectionJump = 0;   // degrees: largest angle between the reflected rays on the two sides (stripes break)
    double reflectionTurn = 0;   // degrees per unit length: largest difference in how fast they turn across (kink)
    ON_3dPoint reflectionAt = ON_3dPoint::UnsetPoint;
    int samples = 0;
    double length = 0;
};

// How the faces along polysurface edge `edge` meet (both trims of the edge; a closed face's seam with itself too).
SeamQuality edgeQuality(const ON_Brep& b, int edge, const QualityLimits& lim, int samples = 16);
// Every edge of the polysurface (open ones as "open").
std::vector<SeamQuality> polysurfaceSeams(const ON_Brep& b, const QualityLimits& lim, int samples = 16);
// The seams between two separate surfaces or polysurfaces: each open edge of `a` lying along an open edge of `b` (its
// middle within `reach`), compared there. edge is a's edge, edgeB b's.
std::vector<SeamQuality> seamsBetween(const ON_Brep& a, const ON_Brep& b, const QualityLimits& lim, double reach, int samples = 16);
// "G2" > "G1" > "G0" > "gap": whether `level` is at least `wanted` ("G0", "G1", "G2").
bool levelAtLeast(const std::string& level, const std::string& wanted);

struct FaceCurvature {
    bool measured = false;
    std::string why;
    double gaussMin = 0, gaussMax = 0, meanMin = 0, meanMax = 0;
    ON_3dPoint gaussMinAt = ON_3dPoint::UnsetPoint, gaussMaxAt = ON_3dPoint::UnsetPoint;
    double radiusMin = 0;      // the smallest radius of curvature (0 when flat everywhere)
    double radiusMax = 0;      // the largest of the principal radii (0: some direction is flat: no largest)
    ON_3dPoint radiusMinAt = ON_3dPoint::UnsetPoint;
    std::string shape;         // flat, convex, concave, saddle, single-curved convex / concave / wavy, mixed
    std::string gaussianSign;  // positive, negative, zero, mixed
    double convex = 0, concave = 0, saddle = 0, single = 0, flat = 0;  // shares of the samples
    int signChanges = 0;       // places on the sample grid where the Gaussian or mean curvature changes sign
    std::vector<ON_3dPoint> signChangeAt;  // up to 5 of them
    int samples = 0;
    double spacing = 0;        // about this far apart
};
// A face's curvature on a grid of about `grid` x `grid` points over it (the trimmed part only). `size`: what counts as
// flat (a curvature below 1e-3 / size; 0: the face's own size).
// `outward`: -1 when the brep is a solid whose faces point in, 1 when not, 0: found here (pass it when measuring many faces).
FaceCurvature faceCurvature(const ON_Brep& b, int face, int grid = 12, double size = 0, int outward = 0);
// The `outward` above.
int outwardSign(const ON_Brep& b);
// Faces together (a polysurface): ranges over all, shares weighted by samples, sign changes added.
FaceCurvature combineCurvature(const std::vector<FaceCurvature>& faces);

struct Fairness {
    bool measured = false;
    std::string why;
    int sections = 0;           // section curves read (iso-curves both ways on a face; the curve itself)
    int inflections = 0;        // the curvature comb crossing over, all sections together
    int sectionsWithInflections = 0;
    int mostInflections = 0;    // in one section
    ON_3dPoint mostAt = ON_3dPoint::UnsetPoint;
    std::vector<ON_3dPoint> inflectionAt;  // up to 10
    double variation = 0;       // the mean of each section's total curvature variation x its length (dimensionless; 0: arcs)
    double worstVariation = 0;  // the section where it is largest
    ON_3dPoint worstAt = ON_3dPoint::UnsetPoint;
    int samples = 0;
};
// A face: `sections` iso-curves each way across it, `perSection` points along each (the trimmed part only), the
// normal curvature along them.
Fairness faceFairness(const ON_Brep& b, int face, int sections = 9, int perSection = 80);
// A curve: its curvature at `samples` points along it.
Fairness curveFairness(const ON_Curve& c, int samples = 400);
Fairness combineFairness(const std::vector<Fairness>& parts);

struct DraftResult {
    bool measured = false;
    std::string why;
    double minDraft = 90, maxDraft = 0;  // degrees: 0 a wall along the pull, 90 a face across it
    ON_3dPoint minAt = ON_3dPoint::UnsetPoint;
    int minFace = -1;
    double belowShare = 0;   // the share of the samples under `limit`
    std::vector<int> facesBelow;
    int samples = 0;
};
// Each face's draft against `pull` (unit), two-sided (a face turned away from the pull is drawn by the other half).
DraftResult draftOf(const ON_Brep& b, const ON_3dVector& pull, double limitDegrees, int grid = 10);

// A surface's structure for get_object: degree, control points, rational, kinks (interior knots where the tangent
// plane turns more than the angle limit), trimmed.
struct SurfaceStructure {
    int degreeU = 0, degreeV = 0, pointsU = 0, pointsV = 0;
    bool rational = false, trimmed = false, closedU = false, closedV = false;
    int kinks = 0;             // interior knot lines where the surface is not tangent-continuous
    int spansU = 0, spansV = 0;
};
SurfaceStructure surfaceStructure(const ON_Brep& b, int face);

// Card 67B (docs/commands/batch67_vehicles.md "67B", the reflection check): highlight lines. Strip lights run along
// `along` (unit; a studio's lights along a car); seen from far away a light line shows where the normal points the same
// way round that direction, so the highlight's value at a point is the angle of its normal round `along` (degrees,
// from `up`), and a stripe is every `period` degrees of it. How the lines flow over a face, on a grid of about `grid` x
// `grid` points (the trimmed part only):
//   wobble   along a grid row the value turns back by more than `wobble` degrees and then on again (two turns in a
//            row: the highlight line snakes): a bump or a dent in the panel; where, and how many degrees.
//   break    across an interior knot line of the face's NURBS the tangent plane turns (G1 break: the stripes jump);
//   kink     or the curvature across it jumps by more than `curvatureShare` of the larger (G2 break: the stripes kink);
//            where along the line it is worst.
// The flow is fair when there is none of them; the stripes' count says how much the face turns.
struct HighlightSpot {
    std::string kind;  // "wobble", "break" (G1), "kink" (G2)
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
    double size = 0;   // wobble: degrees turned back; break: degrees between the tangent planes; kink: curvature share
};
struct HighlightFlow {
    bool measured = false;
    std::string why;
    int samples = 0, rows = 0;
    double range = 0;    // degrees the highlight's value runs over the face
    int stripes = 0;     // range / period
    int wobbles = 0, breaks = 0, kinks = 0;
    std::vector<HighlightSpot> spots;  // worst first, at most 12
};
HighlightFlow highlightFlow(const ON_Brep& b, int face, const ON_3dVector& along, const ON_3dVector& up, double period = 10, int grid = 36,
                            double wobble = 1.5, double curvatureShare = 0.25);

}  // namespace dn
