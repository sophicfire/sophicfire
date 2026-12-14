// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MultiPipe (docs/commands/subd_multipipe_friendly.md): curves that cross or meet wrapped in one SubD pipe.
//
// The curves are cut where they meet (and polylines at their corners) into pieces between nodes. At a node where two or
// more pieces meet, each gets a ring of control points a little way out along it; the joint is the convex hull of those
// rings without the rings' own faces, so the joint's faces join the rings edge to edge. Between nodes each piece is a
// tube of rings carried along it without needless twist (the twist left at the far ring spread evenly). A free end is
// left open, closed with a flat face (its edges creases) or rounded with a smaller ring and a face on it.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"
#include "core/SubDSweep.h"

namespace dn {

struct MultiPipeOptions {
    double radius = 1;
    int sides = 4;                  // points round each ring (4: a square net, smooth it is round)
    int strutSegments = 1;          // rings between the two ends of each piece (0: the end rings joined straight)
    SubDEnd cap = SubDEnd::Round;   // free ends
    bool fit = true;                // the smooth surface runs through the tubes' rings (else the rings are made wider
                                    // so the smooth pipe has about the radius); the joints are never fitted, so their
                                    // crotches blend smoothly
    std::vector<std::pair<ON_3dPoint, double>> nodeRadii;  // a node's own radius (by its point)
    double tol = 0.001;             // curves this close meet
};

struct MultiPipeMade {
    std::unique_ptr<ON_SubD> subd;
    std::string error;
    std::vector<ON_3dPoint> nodes;  // every node (ends included)
    std::vector<int> degree;        // how many pieces meet at each
    int onAnother = 0;              // curves (or polyline sides) left out: they lie along one taken already
    std::vector<std::pair<ON_3dPoint, double>> thinned;  // nodes made thinner to be joined, with the radius they got
    std::vector<ON_3dPoint> unjoined;  // nodes that could not be joined (too small an angle or too short for the radius):
                                       // their pieces end there as free ends
    std::vector<ON_3dPoint> skipped;   // pieces left out (too short for the joints at their ends), by their middle
};

MultiPipeMade multiPipe(const std::vector<const ON_Curve*>& curves, const MultiPipeOptions& o);

// The faces of the convex hull of the points, each a loop of point indices turning anticlockwise seen from outside
// (points on one plane in one face). Empty when the points lie on one plane.
std::vector<std::vector<int>> convexHullFaces(const std::vector<ON_3dPoint>& pts, double eps);

}  // namespace dn
