// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtrudeMesh, MeshPatch, PatchSingleFace, MatchMeshEdge, ExtractControlPolygon (docs/commands/mesh_extrude_patch.md).

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct MeshHole;

// A mesh as a net: its places (vertices at one place are one point) and its faces as loops of those points, in the
// mesh's face order. A mesh of a net: three- and four-sided faces as they are, longer ones as one n-gon (triangles
// grouped by openNURBS's ngon), vertices shared; normals worked out.
struct MeshNet {
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;
};
MeshNet meshNetOf(const ON_Mesh& mesh);
ON_Mesh meshOfNet(const MeshNet& net);

struct ExtrudeMeshResult {
    ON_Mesh mesh;
    bool ok = false;
    std::string why;
};

// ExtrudeMesh of some faces: they move out `distance` along the normals (`vector` unset) or by `vector`, and side faces
// join them to the faces round them (a closed mesh stays closed).
ExtrudeMeshResult extrudeMeshFaces(const ON_Mesh& mesh, const std::vector<int>& faces, double distance, const ON_3dVector& vector);
// ExtrudeMesh of a whole mesh: along the normals a thickening (OffsetMesh's), or by `vector`. `solid`: the mesh where it
// was is kept, so an open mesh becomes closed (faces turned outward); without it the moved mesh and the sides.
ExtrudeMeshResult extrudeWholeMesh(const ON_Mesh& mesh, double distance, const ON_3dVector& vector, bool solid);

// MeshPatch: a mesh spanning a ring of curves and points (each a polyline; a point is one point), taken in the order
// they join end to end. Four curves make a grid between them (`density` faces along each side); anything else a web of
// rings drawn in to the middle and smoothed. Faces turned so they face along `up` where they can. Empty with `why`.
ON_Mesh meshPatch(const std::vector<std::vector<ON_3dPoint>>& pieces, int density, const ON_3dVector& up, std::string& why);

// PatchSingleFace: the hole filled with one n-gon face (its triangles grouped as one ngon) facing the way the faces
// round it do. Gives the triangles added (0: the ring crosses itself laid flat; the mesh is left as it was).
int patchSingleFace(ON_Mesh& mesh, const MeshHole& hole);

enum class MatchMeshMode { Average, ToFirst };
struct MatchMeshResult {
    bool ok = false;
    int moved = 0;     // vertices moved (both meshes)
    int inserted = 0;  // vertices added along the edges (both meshes)
    std::string why;
};
// MatchMeshEdge: the open edges of `a` near `atA` and of `b` near `atB` (rings of naked edges) brought together where
// they lie within `maxMove` of each other: both halfway (Average) or b onto a (ToFirst), and each edge given the
// other's vertices too, so the two edges have their vertices at the same places (Weld then closes the seam).
MatchMeshResult matchMeshEdges(ON_Mesh& a, const ON_3dPoint& atA, ON_Mesh& b, const ON_3dPoint& atB, MatchMeshMode mode,
                               double maxMove, double tol);

// ExtractControlPolygon: a SubD's control net as a mesh (one vertex per control point, a face per SubD face).
ON_Mesh controlPolygonMesh(const ON_SubD& subd);

}  // namespace dn
