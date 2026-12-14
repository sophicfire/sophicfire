// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35L-B (docs/commands/ai_modeling_logic.md, with 34C): numbers that say whether a SubD cage was built as meant.
//   - Euler's count: for one connected piece V - E + F = 2 - 2g - b, g the holes through it (handles) and b its
//     openings (loops of open edges). get_object reports g and b, so an AI client compares them with what it meant
//     to build (a mug: g 1, b 1).
//   - Bridging two openings with four-sided faces only needs the same number of points round each.
//   - Extraordinary points (other than four edges) leave a small unevenness: in a flat transition it does not show,
//     where the cage bends sharply it does.

#include <string>
#include <vector>

#include "core/SubDRegions.h"

namespace dn {

struct CageTopology {
    int vertices = 0, edges = 0, faces = 0;
    int euler = 0;     // V - E + F over the whole cage
    int pieces = 0;    // connected pieces
    int openings = 0;  // loops of open edges (b)
    int genus = 0;     // holes through (g), summed over the pieces
    bool consistent = true;  // every piece's 2 - b - chi is even and not negative (else the cage is not a plain surface)
    std::string text() const;  // "V 26, E 48, F 24: chi 2 = 2 - 2g - b with g 0 (no hole through), b 0 (closed)"
};
CageTopology cageTopology(const PartTopo& t);

// An extraordinary point where the cage bends sharply: the largest angle between neighbouring faces round it (across
// smooth edges; creases are meant to be sharp and are not counted).
struct SharpExtraordinary {
    int vertex = -1;
    int valence = 0;
    double bendDegrees = 0;
    ON_3dPoint point;
};
// The extraordinary points (of `extraordinary`) that sit where the cage bends more than twice as much as it typically
// does and more than 25 degrees; `typical` gets the median bend over all points.
std::vector<SharpExtraordinary> sharpExtraordinary(const PartTopo& t, const std::vector<int>& extraordinary, double* typical = nullptr);

// Bridging two openings of `a` and `b` points: "" when they are equal; otherwise what to change, e.g. for 8 and 12
// "... take out a region with 12 points round it on the first side (2 x 4 faces, or 3 x 3), or one with 8 on the
// second (2 x 2 faces) ...". A region of n x m four-sided faces has 2(n + m) points round it.
std::string bridgeCountAdvice(int a, int b);

}  // namespace dn
