// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NPICK-2 (docs/commands/node_point_pick.md, part B): well-shaped triangles on a flat face. The user, 2026-12-07:
// a flat star meshed by Mesh came out as long thin fans from the outline's corners, so its edges (used as structure lines
// for MultiPipe, and what Loop and the other subdivisions start from) looked bad next to an even, near-equilateral mesh.
//
// refineEven takes a flat face already cut into triangles on its outline's points (counterclockwise, in a frame where
// lengths are true) and adds points inside: a triangular lattice of side `h`, then the circumcentre of every triangle that
// is still poor (an angle under `minAngle` degrees, or a side much longer than h), then a few rounds of moving each inner
// point towards the middle of its neighbours where that makes its triangles no worse, flipping edges to keep the
// triangulation Delaunay. The outline's sides (`fixed`) are never flipped, split or moved, so a face next to it, meshed on
// the same outline points, still matches. A circumcentre that would sit outside the face, or too near its outline (inside
// a side's diametral circle), is not used: the outline is not split, and the smoothing evens those triangles instead.

#include <array>
#include <functional>
#include <set>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Adds points to `pts` (appended) and changes `tris`. `limit`: at most this many points added.
void refineEven(std::vector<ON_2dPoint>& pts, std::vector<std::array<int, 3>>& tris, const std::set<std::pair<int, int>>& fixed, double h,
                size_t limit, double minAngle = 28);

// Card 54-FIX: the same with a size that changes over the face: `sizeAt(p)` the side wanted at p (at least `smallest`).
// No lattice: the poor or too long triangles' circumcentres (against the size at their middle) put in round after round,
// each round smoothed, so the triangles grow from small next to a finely divided stretch of outline to large away from
// it. The outline (`fixed`) is kept as it is, as above.
void refineGraded(std::vector<ON_2dPoint>& pts, std::vector<std::array<int, 3>>& tris, const std::set<std::pair<int, int>>& fixed,
                  const std::function<double(const ON_2dPoint&)>& sizeAt, double smallest, size_t limit, double minAngle = 28);

// The smallest angle (degrees) of the Delaunay triangulation of a simple polygon's own points (counterclockwise, true
// lengths): whether a flat face needs refineEven at all. A rectangle gives 45 (or less when long and thin), a star's or a
// cross's fan much less. 0 for a degenerate polygon.
double outlineDelaunayMinAngle(const std::vector<ON_2dPoint>& poly);

// How well shaped triangles are: the smallest angle of any (degrees), the mean of each triangle's smallest angle, the
// edges' mean length, their spread (standard deviation over the mean) and the longest over the shortest. Degenerate
// triangles count with angle 0.
struct TriangleQuality {
    int triangles = 0;
    double minAngle = 0, meanMinAngle = 0;
    double edgeMean = 0, edgeSpread = 0, edgeMaxOverMin = 0;
};
TriangleQuality triangleQuality(const std::vector<ON_3dPoint>& v, const std::vector<std::array<int, 3>>& t);
// A mesh's faces (quads as two triangles along the shorter diagonal).
TriangleQuality triangleQuality(const ON_Mesh& m);

}  // namespace dn
