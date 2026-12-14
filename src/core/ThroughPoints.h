// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CurveThroughPt, CurveThroughPolyline, LineThroughPt (docs/commands/through_points.md): curves and lines made from
// existing points.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The points in the order a curve should pass them: a nearest-neighbour chain (each next point the nearest one not
// used yet), started at an end. Which end: of the chains started from each point, the shortest (for many points,
// more than 300, only the chain from the point farthest from their centre).
std::vector<ON_3dPoint> chainNearest(const std::vector<ON_3dPoint>& points);

// A curve with the points (in order): through them (`interpolate`, degree 1 or 3: any other degree gives 3) or with
// them as control points; closed: periodic. Null when there are too few (fewer than 2, or 3 when closed) or they
// cannot make one (two in a row at the same place).
std::unique_ptr<ON_NurbsCurve> curveFromPoints(const std::vector<ON_3dPoint>& points, int degree, bool interpolate,
                                               bool closed);

// LineThroughPt: the line nearest the points in the least-squares sense (through their centre, along the direction
// they spread most), from the projection of the first to that of the last along it; `maxOff` the farthest any point
// lies from it. False when the points do not spread along any direction (fewer than 2 distinct).
bool fitLine(const std::vector<ON_3dPoint>& points, ON_Line& line, double& maxOff);

// A polyline's vertices (a closed one's last vertex, the same as the first, left out; `closed` says so). False for
// a curve that is not a polyline (lines count, with two vertices).
bool polylineVertices(const ON_Curve& c, std::vector<ON_3dPoint>& vertices, bool& closed);

}  // namespace dn
