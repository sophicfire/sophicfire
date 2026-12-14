// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35A: plans in two dimensions for the architecture objects (core/arch/ArchObject.h): the space walls close round
// a point (a room), and the outline round a set of walls (a roof on them). The walls come as their plan polygons; their
// edges are cut where they meet and the faces they make are walked round.

#include <vector>

#include "opennurbs.h"

namespace dn::arch {

using Loop = std::vector<ON_2dPoint>;

double signedArea(const Loop& loop);  // positive: counterclockwise
bool insideLoop(const Loop& loop, const ON_2dPoint& p);
// Without points closer than `tol`, points in a straight line between their neighbours, and spikes (there and back).
Loop simplified(const Loop& loop, double tol);

// The space round `p` outside every polygon of `solids`: the smallest face of their plan holding it.
struct Region {
    bool inSolid = false;  // p lies inside one of the polygons
    bool bounded = false;  // the polygons close round it
    Loop outline;          // counterclockwise, simplified (when bounded)
    double area = 0;
};
Region regionAt(const std::vector<Loop>& solids, const ON_2dPoint& p, double tol);
// The outlines round the polygons, one for each set of polygons touching each other (counterclockwise, simplified),
// largest first.
std::vector<Loop> outerOutlines(const std::vector<Loop>& solids, double tol);
// A point well inside a loop (its centre when that is inside, else a point found on a line across it).
ON_2dPoint pointInside(const Loop& loop);

}  // namespace dn::arch
