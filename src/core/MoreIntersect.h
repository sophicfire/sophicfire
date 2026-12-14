// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// More intersections (docs/commands/more_intersections.md): IntersectSelf, IntersectTwoSets, MeshIntersect and
// MeshOutline. Written from the general methods: curves cut into small pieces tested against each other; surfaces cut
// into patches, the patches that are not neighbours intersected; meshes triangle against triangle, the crossing
// segments chained into polylines; outlines from the mesh edges where the shape turns away from the view, kept where
// one side of them is covered by the shape and the other is not.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// IntersectSelf on a curve: the places where it crosses or touches itself (a closed curve's ends meeting do not count),
// each once.
std::vector<ON_3dPoint> curveSelfIntersections(const ON_Curve& c, double tol);

// IntersectSelf on a surface or polysurface: the curves where a face passes through itself (its surface cut into
// patches, those that are not neighbours intersected; pieces off the face's trims left out), and where two faces of a
// polysurface that share no edge or corner pass through each other. Joined where they meet.
std::vector<std::unique_ptr<ON_Curve>> brepSelfIntersections(const ON_Brep& b, double tol);

// Where two objects meet (curves, surfaces, polysurfaces, meshes in any mix): curves where surfaces and meshes cross,
// points where curves cross each other or pierce a surface or mesh. `warning`: surfaces touching tangentially.
struct ObjectHits {
    std::vector<std::unique_ptr<ON_Curve>> curves;
    std::vector<ON_3dPoint> points;
    std::string warning;
};
ObjectHits intersectObjects(const ON_Geometry& a, const ON_Geometry& b, double tol);

// MeshIntersect: polylines where two meshes cross, every vertex on both meshes (on an edge of one of them), segments
// that meet end to end joined; a loop comes out closed.
std::vector<std::unique_ptr<ON_Curve>> meshIntersections(const ON_Mesh& a, const ON_Mesh& b, double tol);

// Points where a curve passes through a mesh's faces.
std::vector<ON_3dPoint> curveMeshIntersections(const ON_Curve& c, const ON_Mesh& m, double tol);

// The mesh a surface or polysurface is outlined and intersected by (its shape within about tol of the surface).
std::unique_ptr<ON_Mesh> meshOfBrep(const ON_Brep& b, double tol);

// How MeshOutline looks at the objects. Parallel: along `direction`, the outline laid on `plane` (the construction
// plane). Perspective: from `eye`, the outline drawn on `plane` (through the object's middle, across the view).
struct OutlineView {
    ON_Plane plane = ON_xy_plane;
    ON_3dVector direction = -ON_3dVector::ZAxis;
    bool perspective = false;
    ON_3dPoint eye = ON_3dPoint::Origin;
};
// MeshOutline: the outline of the mesh as the view sees it, in `view.plane`: its outer boundary and the boundaries of
// the holes one can see through (closed polylines), straight runs merged.
std::vector<std::unique_ptr<ON_Curve>> meshOutline(const ON_Mesh& m, const OutlineView& view, double tol);

}  // namespace dn
