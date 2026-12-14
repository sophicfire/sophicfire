// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Smooth and SoftMove (docs/commands/smooth_softmove.md).
//
// Smooth: each control point (a mesh's vertices) moves toward the middle of its neighbours: (1 − f) · itself +
// f · their average, a number of times, only along the axes asked for (world or construction plane). A curve's
// neighbours are the points before and after it; a surface's the points beside it in its grid; a mesh vertex's those
// joined to it by an edge. With FixBoundaries the ends of an open curve, the edges of a surface's grid and a mesh's naked
// edges stay.
//
// SoftMove: the control points within a radius of a base point move with it, by a share falling smoothly from 1 at
// the base point to 0 at the radius (a bell, flat at both ends: (1 − (d/r)²)², d the distance in space).

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SmoothSettings {
    double factor = 0.5;
    int steps = 1;
    bool x = true, y = true, z = true;
    bool fixBoundaries = true;
    bool cplane = false;  // X, Y and Z of the construction plane rather than the world
    bool operator==(const SmoothSettings&) const = default;
};

// The control points of a curve, surface or mesh with each one's neighbours and whether it lies on the boundary.
// False for anything else (points, solids' corners, annotations).
struct PointNet {
    std::vector<ON_3dPoint> points;           // as controlPoints(g)
    std::vector<std::vector<int>> neighbours;
    std::vector<char> boundary;
};
bool pointNet(const ON_Geometry& g, PointNet& net);

// The points after smoothing; only those in `which` move (all when empty). `frame`: the construction plane, used with
// SmoothSettings::cplane.
std::vector<ON_3dPoint> smoothPoints(const PointNet& net, const std::vector<int>& which, const SmoothSettings& s,
                                     const ON_Plane& frame);
// `g` smoothed (null when it has no points to smooth or could not be remade).
std::unique_ptr<ON_Geometry> smoothed(const ON_Geometry& g, const std::vector<int>& which, const SmoothSettings& s,
                                      const ON_Plane& frame, double tol);

// SoftMove's share at `distance` from the base point.
double softMoveWeight(double distance, double radius);
// `g` with its control points (those in `which`; all when empty) moved by `move` times their share. Null when none is
// within the radius or it could not be remade; `moved` (if given) gets how many moved.
std::unique_ptr<ON_Geometry> softMoved(const ON_Geometry& g, const std::vector<int>& which, const ON_3dPoint& base,
                                       const ON_3dVector& move, double radius, double tol, int* moved = nullptr);

}  // namespace dn
