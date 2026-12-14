// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Curves lying on surfaces: Pull and InterpCrvOnSrf (docs/commands/pull_interp_on_srf.md), OffsetCrvOnSrf and
// ExtendCrvOnSrf (docs/commands/offset_extend_on_srf.md).
//
// A curve "on" a surface is a cubic through points of the surface, with as many points as keep it within half the
// tolerance of the surface everywhere (checked between every two of them). The points come from a path in the
// surface's (u, v): the nearest points of the curve pulled, an interpolation of the picked points, the far ends of
// walks across the surface (offset), a continuation of the curve's (u, v) direction (extend).

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// A place on a surface along a path, for parameter t: false when there is none.
using UvPath = std::function<bool(double t, ON_2dPoint& uv)>;

// A cubic through the points s(path(t)) that lies within tol / 2 of the surface (and of the path) everywhere, through
// the points at every one of `breaks` (increasing, at least two: the ends, picked points). Closed: periodic, the path
// at the last break coming back to its first place. Null if the path fails somewhere or the points cannot make one.
std::unique_ptr<ON_NurbsCurve> fitCurveOnSurface(const ON_Surface& s, const UvPath& path,
                                                 const std::vector<double>& breaks, bool closed, double tol);

// How far a curve strays from a surface at most (sampled at 64 places and its ends).
double curveOffSurface(const ON_Curve& c, const ON_Surface& s);

// The nearest point of a surface or polysurface to p: its face and (u, v) there. `beyond`: p lies past a naked edge
// (its nearest point is on that edge, not straight below it), so nothing on the brep lies "under" it.
struct BrepNearest {
    int face = -1;
    double u = 0, v = 0;
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    double distance = ON_DBL_MAX;
    bool edge = false;    // the nearest point lies on an edge of the face, p being off to the side of it
    bool beyond = false;
};
BrepNearest nearestOnBrep(const ON_Brep& b, const ON_3dPoint& p, double tol);

// The nearest point of a mesh to p, and the face it lies on (-1 for a mesh with no faces).
struct MeshNearest {
    int face = -1;
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    double distance = ON_DBL_MAX;
};
MeshNearest nearestOnMesh(const ON_Mesh& m, const ON_3dPoint& p);

// Pull: the curve moved, point by point, to the nearest place on the brep, fitted on its faces. Stretches whose
// nearest place lies past a naked edge are left out; on a polysurface each face gives a piece and pieces that meet
// are joined. Empty when nothing of it lies over the brep.
std::vector<std::unique_ptr<ON_Curve>> pullCurve(const ON_Curve& c, const ON_Brep& b, double tol);
// Pull onto a mesh: a polyline with a point where the pulled curve crosses each mesh edge (and its ends).
std::unique_ptr<ON_Curve> pullCurveToMesh(const ON_Curve& c, const ON_Mesh& m, double tol);
// Pull, Loose: each control point moved to its nearest place on the brep or mesh (one of them given); the curve keeps
// its control points (so it lies on the target only roughly).
std::unique_ptr<ON_Curve> pullControlPoints(const ON_Curve& c, const ON_Brep* b, const ON_Mesh* m);

// InterpCrvOnSrf: a smooth curve on the surface through its points at `uv` (in order; at least 2, 3 when closed),
// interpolated in (u, v) (around the surface when it is closed in one direction) and lying on it within tol / 2.
std::unique_ptr<ON_NurbsCurve> interpCurveOnSurface(const ON_Surface& s, const std::vector<ON_2dPoint>& uv, bool closed,
                                                    double tol);
// The same as a quick polyline of `n` points (the preview while points are picked).
std::vector<ON_3dPoint> interpPreviewOnSurface(const ON_Surface& s, const std::vector<ON_2dPoint>& uv, bool closed,
                                               int n = 120);

// A walk on the surface from (u, v) (updated) setting off along `dir` (tangent to it) for `distance` measured on the
// surface, keeping as straight as the surface lets it (a geodesic). False when it runs off a (not closed) edge first.
bool walkOnSurface(const ON_Surface& s, double& u, double& v, ON_3dVector dir, double distance);

// OffsetCrvOnSrf: the curve (lying on s) moved across the surface by `distance` (signed: positive to the side of
// normal x tangent) along the surface. Stretches whose offset would run off the surface's edges are left out
// (`clipped` says so); none left: empty curves and `why`.
struct OffsetOnSurface {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    bool clipped = false;
    std::string why;
};
OffsetOnSurface offsetCurveOnSurface(const ON_Curve& c, const ON_Surface& s, double distance, double tol);
// The signed offset distance (as above) that takes the curve through p on the surface: measured along the surface from
// the curve's nearest point toward p. NaN when it cannot be found.
double offsetDistanceThrough(const ON_Curve& c, const ON_Surface& s, const ON_3dPoint& p);
// Where the offset goes, for the preview arrow: at the middle of the curve, the point and the direction of +distance.
bool offsetSideAt(const ON_Curve& c, const ON_Surface& s, ON_3dPoint& at, ON_3dVector& dir);

// ExtendCrvOnSrf: the curve (lying on s) continued at one end, the way it runs there in (u, v) (direction and bending),
// to the surface's edge, and joined with it into one curve. Null with `why` when it cannot.
std::unique_ptr<ON_Curve> extendCurveOnSurface(const ON_Curve& c, const ON_Surface& s, bool atStart, double tol,
                                               std::string& why);

}  // namespace dn
