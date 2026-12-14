// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RebuildUV, MakeUniformUV, ConvertToSingleSpans, FitSrf (docs/commands/surface_rebuild_family.md): surfaces' structure
// changed one face at a time. Each works on the face's untrimmed surface; trims stay where they were on it (the
// parameter range is kept). A polysurface is done face by face and joined again.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// What a change to one surface or polysurface made.
struct SurfaceChange {
    std::vector<std::unique_ptr<ON_Brep>> breps;  // usually one; more when faces no longer join
    double deviation = 0;                         // how far the shape moved, at most
    std::string why;                              // when nothing was made
    // The (first) face's new control point counts.
    int uPoints = 0, vPoints = 0;
};

// One face (a single-face brep) changed; null with `why` when it cannot be.
using FaceChange = std::function<std::unique_ptr<ON_Brep>(const ON_Brep& face, double& deviation, std::string& why)>;

// `change` done to every face of `b` and the faces joined again (within tol, widened by the deviation).
SurfaceChange changeEachFace(const ON_Brep& b, const FaceChange& change, double tol);

// A point count for RebuildUV: absolute, or more / fewer than the surface has now ("+2", "-3").
struct PointCount {
    int value = 0;
    bool relative = false;
    // The count for a direction that has `now` points.
    int forNow(int now) const { return relative ? now + value : value; }
    std::string text() const;
};
// "8", "+2", "-3"; false for anything else.
bool parsePointCount(const std::string& s, PointCount& out);

// A surface's free point count in a direction (a periodic one repeats `degree` points).
int freePoints(const ON_NurbsSurface& n, int dir);

// RebuildUV of one face: refitted in `dir` (0 U, 1 V, 2 both) only, degree kept.
std::unique_ptr<ON_Brep> rebuildFaceUV(const ON_Brep& face, int dir, const PointCount& count, double tol, double& deviation,
                                       std::string& why);

// MakeUniformUV of one face: knots evenly spaced in `dir` (0 U, 1 V, 2 both), control points kept.
std::unique_ptr<ON_Brep> makeUniformFaceUV(const ON_Brep& face, int dir, double tol, double& deviation, std::string& why);

// ConvertToSingleSpans: every face cut at each of its surface's interior knots, the pieces joined into one polysurface.
SurfaceChange convertToSingleSpans(const ON_Brep& b, double tol);

// FitSrf: a surface fitted within `fitTol` with few points: from degree + 1 points each way, a knot added in the middle
// of the spans where the fit is furthest off, until it is close enough. `uPoints`, `vPoints`: the counts it ended with.
std::unique_ptr<ON_NurbsSurface> fitSurfaceWithin(const ON_Surface& s, double fitTol, int uDegree, int vDegree,
                                                  double& deviation, std::string& why);
std::unique_ptr<ON_Brep> fitFace(const ON_Brep& face, double fitTol, int uDegree, int vDegree, double tol, double& deviation,
                                 std::string& why);

}  // namespace dn
