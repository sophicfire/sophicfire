// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card FIT-A (docs/commands/fit_to_reference.md): feature lines of a reference mesh. The sharp edges (where the faces
// either side turn more than an angle) and the softer ridges and valleys (where they turn clearly more than round about)
// followed into chains, smoothed, joined where they carry on, and fitted as clean curves, so loops of a SubD can be laid
// along them and creased.
//
// A faceted low-poly mesh turns at every edge, so an edge counts only when it turns clearly more than the edges round it
// (Contrast times their median), not only more than the angle. Chains go on through a point along the straightest way;
// where they turn sharply (a corner) they end. With a mirror plane the lines of one side are mirrored onto the other (and
// merged with the lines found there), so left and right match.
//
// The method (dihedral angles, chains, smoothing, fitting) is the plain one from geometry processing; the code is our own.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct FeatureLineSettings {
    double angle = 30;        // degrees: an edge turning at least this much is a sharp edge
    double contrast = 2.0;    // and at least this times the median turn of the edges round it (faceted meshes)
    bool ridges = true;       // softer lines too: ridges (convex) and valleys (concave) turning at least ridgeAngle
    double ridgeAngle = 12;   // degrees
    double turn = 50;         // degrees: a chain goes on through a point only when it turns less than this there
    double minLength = 0;     // shorter chains dropped; 0: 3 % of the mesh's box diagonal
    int smooth = 4;           // smoothing passes on each chain (ends kept)
    double gap = 0;           // chains whose ends are this near (and carry on) are joined; 0: 1 % of the diagonal
    int symmetryAxis = -1;    // 0 x, 1 y, 2 z: mirror plane (world, through 0), or -1 none
    double symmetryAt = 0;    // the plane's place on that axis
    double kinkAngle = 15;    // degrees: a chain point turning at least this, and twice its neighbours, is a kink
    double fitTolerance = 0;  // the fitted curve stays this near the smoothed chain; 0: 0.2 % of the diagonal
};

enum class FeatureKind { Sharp, Ridge, Valley };
const char* featureKindName(FeatureKind k);

struct FeatureLine {
    FeatureKind kind = FeatureKind::Sharp;
    std::vector<ON_3dPoint> points;  // the smoothed chain
    bool closed = false;
    double length = 0;
    double meanAngle = 0;            // the mean turn of its edges, degrees
    int edges = 0;                   // mesh edges it came from
    bool mirrored = false;           // made by mirroring a line of the other side
    bool onPlane = false;            // lies on the mirror plane (kept once)
    // Kinks: points where the chain turns clearly more than just before and after (a chamfer's corner, not a faceted
    // round's every facet); kept sharp while smoothing, and the curve is made of one piece between each two.
    std::vector<ON_3dPoint> kinks;
};

struct FeatureLineResult {
    std::vector<FeatureLine> lines;
    int candidateEdges = 0;   // edges that counted
    int meshEdges = 0;
    double medianTurn = 0;    // over all inner edges, degrees
    double diagonal = 0;
    int droppedShort = 0;
    int joined = 0;
    int mergedMirror = 0;     // lines of the other side merged with their mirror image
    std::string why;
};

FeatureLineResult extractFeatureLines(const ON_Mesh& mesh, const FeatureLineSettings& s);

// The chain as a smooth curve within `tol` (degree 3; a polyline when it has under 4 points).
std::unique_ptr<ON_Curve> featureCurve(const FeatureLine& line, double tol);

}  // namespace dn
