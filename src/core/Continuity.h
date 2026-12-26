// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// How smoothly two curves meet at an end (GCon) and two faces meet along an edge (EdgeContinuity)
// (docs/commands/continuity_check.md): the gap, the angle between the directions and the difference in curvature,
// judged G0 / G1 / G2 against a distance, an angle and a share of the curvature.

#include <vector>

#include "opennurbs.h"

namespace dn {

struct ContinuityLimits {
    double distance = 0.001;        // the document's absolute tolerance
    double angle = ON_PI / 180.0;   // radians
    double curvature = 0.05;        // curvature vectors within 5 % of the larger one
};

// -1: not touching; 0, 1, 2: G0, G1, G2.
int continuityLevel(double distance, double angle, double curvature, const ContinuityLimits& lim);

// ---------------------------------------------------------------- GCon

struct ContinuityEnd {
    ON_3dPoint point;
    ON_3dVector out;        // unit direction leaving the meeting point along the curve
    ON_3dVector curvature;  // curvature vector (towards the centre, length 1 / radius); zero when straight there
    bool straight = false;
};

struct CurveEndComparison {
    ContinuityEnd a, b;
    double distance = 0;
    double angle = 0;       // between a's direction into the meeting point and b's direction out of it (radians)
    double curvature = 0;   // |ka - kb| / max(|ka|, |kb|); 0 when both are straight
    double radiusA = 0, radiusB = 0;  // 0 when straight
    int level = -1;
};

// The end of `c` nearer the point at parameter `t` (by length along the curve; for a closed curve too).
bool nearerIsEnd(const ON_Curve& c, double t);
// How the end of `a` (its end when `aEnd`, else its start) meets the end of `b`.
CurveEndComparison compareCurveEnds(const ON_Curve& a, bool aEnd, const ON_Curve& b, bool bEnd, const ContinuityLimits& lim);

// ---------------------------------------------------------------- EdgeContinuity

struct EdgeSample {
    ON_3dPoint a, b;        // the points on each side
    ON_3dVector normal;     // the first side's surface normal there (for drawing)
    double distance = 0, angle = 0, curvature = 0;
    // Batch 34A (check continuity / reflection): each side's face normal, its unit direction across the edge into the
    // face, and its normal curvature vector across the edge (towards the centre, length 1 / radius).
    ON_3dVector normalA, normalB, inwardA, inwardB, curvatureA, curvatureB;
};

struct EdgeComparison {
    bool ok = false;
    std::vector<EdgeSample> samples;  // only where the edges overlap
    int skipped = 0;                  // samples at a degenerate point of a face (a pole)
    double overlap = 1;               // share of the shorter edge compared
    double maxDistance = 0, maxAngle = 0, maxCurvature = 0;
    double length = 0;                // the shorter edge's length
    int level = -1;
};

// Compares the faces of trim `ta` of `a` and trim `tb` of `b` along their edges (`a` and `b` may be the same brep and
// the trims of one joined edge), at `density` points along the shorter edge.
EdgeComparison compareEdges(const ON_Brep& a, int ta, const ON_Brep& b, int tb, int density, const ContinuityLimits& lim);

}  // namespace dn
