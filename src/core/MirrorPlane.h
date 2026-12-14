// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card CAGE2 (docs/commands/section_cage.md, "CAGE2 完成"): finding an object's mirror plane wherever it stands. check
// base_surface, the plain symmetry check and FitBase used to look only at the world planes through 0, so a symmetric car
// moved to y = -2707 (or turned) had "no mirror plane". The planes tried, in order: the world planes through 0 (as
// before), the planes along the world axes through the object's own box centre (or, for a half model, along its box's
// faces), then the planes along the object's own axes (its points' principal directions, the horizontal ones first)
// through its middle. A half model's plane is fitted to its open edges lying on it.
//
// No Qt.

#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct MirrorPlane {
    bool found = false;
    bool half = false;        // a half model: all on one side, its open edges on the plane
    ON_3dPoint origin = ON_3dPoint::Origin;
    ON_3dVector normal = ON_3dVector::XAxis;  // unit
    int axis = -1;            // the world axis the normal runs along (0 x, 1 y, 2 z), -1 when turned
    double error = 0;         // half: its open edges' points' largest distance from the plane; whole: a point's from its mirror image
    double dist(const ON_3dPoint& p) const { return (p - origin) * normal; }
    ON_3dPoint reflect(const ON_3dPoint& p) const { return p - 2 * dist(p) * normal; }
    // Through 0 and along a world axis (the plane every older check assumed).
    bool world(double tol = 1e-9) const;
    // "y = 0", "y = -2707", or "through 120,-2707,600 with normal 0.5,0.866,0 (turned 30 degrees from y)".
    std::string words() const;
};

struct MirrorSearch {
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> openEdges;  // the object's open edges (for a half model)
    double halfTol = 1e-4;   // a half model's plane points within this share of the diagonal
    double wholeTol = 0.01;  // a whole one: each point's mirror image within this share of the diagonal of a point
    int onlyAxis = -1;       // >= 0: only planes square to this world axis
    bool wholeToo = true;    // look for a whole symmetric object when no half one is found
    size_t maxPoints = 4000; // more points: the whole search is skipped
};
MirrorPlane findMirrorPlane(const std::vector<ON_3dPoint>& pts, const MirrorSearch& how = {});

// The planes worth trying for a whole object, in the order above (for a check that scores them its own way).
std::vector<MirrorPlane> mirrorCandidates(const std::vector<ON_3dPoint>& pts, int onlyAxis = -1);

// The largest distance from a point's mirror image to the nearest point (`limit` and more: stops early and gives a
// number above `limit`).
double mirrorMiss(const std::vector<ON_3dPoint>& pts, const MirrorPlane& plane, double limit);

}  // namespace dn
