// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Patterns from points (batch 24 card M, docs/commands/mesh_display_nodes.md): convex hulls in 2D and 3D, Voronoi cells
// in a plane and in space, metaball outlines, quadtrees and octrees, nearest-neighbour links, crack patterns
// (substrate) and faceted domes. Our own code from the textbook ideas (monotone chain, incremental hull, half-space
// clipping, marching squares); no third-party code. Nothing here knows the node graph.

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "opennurbs.h"

namespace dn {

// ---- 2D (points already in a plane's coordinates)
// The convex hull, anticlockwise, as indices into `pts` (points at one place counted once). Fewer than 3 corners for
// points in a line (then the two ends) or fewer than three points.
std::vector<int> convexHull2D(const std::vector<ON_2dPoint>& pts);

// A convex polygon (anticlockwise) cut by the half plane where (p - at) . normal <= 0.
std::vector<ON_2dPoint> clipConvex(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& at, const ON_2dVector& normal);

// Each point's Voronoi cell inside the convex `boundary` (anticlockwise), also kept within `radius` of its point when
// radius > 0 (a polygon of 48 sides). Points at one place: the second gets an empty cell. `progress` (0..1) false stops.
std::vector<std::vector<ON_2dPoint>> voronoi2D(const std::vector<ON_2dPoint>& pts, const std::vector<ON_2dPoint>& boundary,
                                               double radius, const std::function<bool(double)>& progress = {});

// The outlines where sum(charge_i / d_i^2) equals `threshold`, worked out on a grid of `cell` size round the points
// (marching squares). Each outline a polyline in plane coordinates; closed ones end where they start.
std::vector<std::vector<ON_2dPoint>> metaballOutlines(const std::vector<ON_2dPoint>& pts, const std::vector<double>& charges,
                                                      double threshold, double cell);
double metaballField(const std::vector<ON_2dPoint>& pts, const std::vector<double>& charges, const ON_2dPoint& at);

// A quadtree: the region (the points' box, squared when `square`) split into four until a leaf holds at most `group`
// points (and no deeper than 16 levels). The leaves (min, max corners) and, per point, its leaf.
struct TreeCells2D {
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> cells;
    std::vector<int> cellOf;
};
TreeCells2D quadTree(const std::vector<ON_2dPoint>& pts, bool square, int group);

// The same in space: an octree of boxes.
struct TreeCells3D {
    std::vector<ON_BoundingBox> cells;
    std::vector<int> cellOf;
};
TreeCells3D ocTree(const std::vector<ON_3dPoint>& pts, bool square, int group);

// Each point's nearest `group` neighbours between minRadius and maxRadius (maxRadius <= 0: no limit), as indices.
std::vector<std::vector<int>> proximity(const std::vector<ON_3dPoint>& pts, int group, double minRadius, double maxRadius);

// A crack pattern inside a polygon (anticlockwise or not): `count` straight cracks, the first few from random points,
// each later one from a random point of an earlier crack at one of `anglesDegrees` to it (plus up to `deviation`
// degrees either way), running until it meets a crack or the border. Seeded, so the same each time.
std::vector<std::array<ON_2dPoint, 2>> substrate(const std::vector<ON_2dPoint>& border, int count,
                                                 const std::vector<double>& anglesDegrees, double deviationDegrees,
                                                 std::uint64_t seed);

// ---- 3D
// The convex hull: triangles (indices into pts) turning anticlockwise seen from outside. Empty when the points lie in
// a plane (or there are fewer than four). `progress` (0..1) false stops (empty).
std::vector<std::array<int, 3>> convexHull3D(const std::vector<ON_3dPoint>& pts, const std::function<bool(double)>& progress = {});

// A convex polyhedron as its faces (loops of corners, anticlockwise seen from outside).
using ConvexCell = std::vector<std::vector<ON_3dPoint>>;
ConvexCell boxCell(const ON_BoundingBox& box);
// The cell cut by the half space where (p - at) . normal <= 0.
ConvexCell clipCell(const ConvexCell& cell, const ON_3dPoint& at, const ON_3dVector& normal);
// Each point's Voronoi cell inside the box (empty for a point at the place of an earlier one).
std::vector<ConvexCell> voronoi3D(const std::vector<ON_3dPoint>& pts, const ON_BoundingBox& box,
                                  const std::function<bool(double)>& progress = {});
// A closed mesh of a cell (its faces fanned into triangles, corners shared).
ON_Mesh cellMesh(const ConvexCell& cell);

// A faceted dome: the points pushed out onto the sphere round `centre` of `radius`, a flat facet on the sphere's
// tangent plane at each, the facets meeting where those planes meet; only what lies above the plane through the centre
// square to `up` is kept. Each facet a closed loop; empty when the points do not spread over the sphere enough.
std::vector<std::vector<ON_3dPoint>> facetDome(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& centre, double radius,
                                               const ON_3dVector& up);

}  // namespace dn
