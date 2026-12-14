// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Paths on surfaces and meshes, and hanging chains (docs/commands/paths_on_surfaces.md): ShortPath, PolylineOnMesh and
// Catenary.
//
// ShortPath: first the shortest route over a grid of the face's (u, v) (each grid point joined to its neighbours, also
// two steps away, by their distance in space; grid points the trims cut away left out), so the route found is the
// shortest way round, not only locally short. Then it is pulled straight: each of its points moved, again and again,
// to the place on the surface nearest the middle of its two neighbours (never into a part the trims cut away), with
// more points each round. Last, it is fitted as a curve on the surface (CrvOnSrf's fitCurveOnSurface).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// ShortPath on one face. Made once per face (the grid), then asked for routes between places on it.
class ShortPathFinder {
public:
    explicit ShortPathFinder(const ON_BrepFace& face);
    ~ShortPathFinder();
    ShortPathFinder(const ShortPathFinder&) = delete;
    ShortPathFinder& operator=(const ShortPathFinder&) = delete;

    // Whether (u, v) lies on what the face keeps.
    bool inside(double u, double v) const;
    // The coarse route over the grid between (u, v) places a and b, as points in space (the preview). Empty when there
    // is none.
    std::vector<ON_3dPoint> coarse(const ON_2dPoint& a, const ON_2dPoint& b) const;
    // The shortest curve on the face from a to b, within tol of it. Null with `why` when there is none.
    std::unique_ptr<ON_NurbsCurve> solve(const ON_2dPoint& a, const ON_2dPoint& b, double tol, std::string& why) const;
    // The straightened route before fitting, (u, v) places (unwrapped across a closed direction's seam).
    std::vector<ON_2dPoint> straightened(const ON_2dPoint& a, const ON_2dPoint& b) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

// PolylineOnMesh between two points on a mesh (on faces fa and fb): straight across each face (in the plane through the
// two points and the faces' normals), with a point where it crosses each mesh edge, from a to b (both included). The
// shorter of the two ways round when both reach. Falls back to the straight line pulled onto the mesh.
std::vector<ON_3dPoint> pathOnMesh(const ON_Mesh& m, const ON_3dPoint& a, int fa, const ON_3dPoint& b, int fb);

// Catenary: the chain hanging from a to b under gravity along `down`, `length` long (more than the distance between the
// ends), as a NURBS curve within tol of the true shape. Null with `why` when it cannot hang so.
std::unique_ptr<ON_NurbsCurve> catenary(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, double length,
                                        double tol, std::string& why);
// The length of the chain from a to b that hangs through p (taken in the vertical plane of a and b): NaN with `why` when
// p does not lie between the ends and below the line joining them.
double catenaryLengthThrough(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, const ON_3dPoint& p,
                             std::string& why);
// Card 39A, Catenary From Parameter: the length of the chain from a to b whose catenary parameter is k (y = k cosh(x/k):
// k is the radius of curvature at its lowest point, the horizontal pull over the weight per length). NaN with `why`.
double catenaryLengthForParameter(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, double k, std::string& why);
// Card 39A, Catenary From Apex: the chain whose lowest point is `apex` and which ends at `end` (above it, off to the
// side): its other end, mirrored across the apex at the same height, and its length. False with `why` when none hangs so.
bool catenaryFromApex(const ON_3dPoint& apex, const ON_3dPoint& end, const ON_3dVector& down, ON_3dPoint& otherEnd, double& length,
                      std::string& why);
// Points along that chain, for the preview (empty when it cannot hang so).
std::vector<ON_3dPoint> catenaryPoints(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, double length, int n);

}  // namespace dn
