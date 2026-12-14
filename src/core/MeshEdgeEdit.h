// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Edits of one mesh edge, face or vertex (docs/commands/mesh_edge_edits.md): CollapseMeshEdge, CollapseMeshFace,
// CollapseMeshVertex, SplitMeshEdge, SwapMeshEdge, WeldEdge, UnweldEdge, WeldVertices, UnweldVertex.
//
// Edges and vertices are the mesh's topology edges and vertices (ON_Mesh::Topology()): a place, whatever number of
// mesh vertices sit there. Each function changes the mesh in place only when it can do the edit; otherwise it leaves
// the mesh as it was and says why.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct MeshEditResult {
    bool ok = false;
    std::string why;  // when not ok: one sentence for the command history
    explicit operator bool() const { return ok; }
};

// The topology edge between the places nearest `a` and `b` (each within `tolerance`), or -1.
int findMeshEdge(const ON_Mesh& mesh, const ON_3dPoint& a, const ON_3dPoint& b, double tolerance);
// The topology vertex at `p` (within `tolerance`), or -1.
int findMeshVertex(const ON_Mesh& mesh, const ON_3dPoint& p, double tolerance);
// The face whose corners are at these places (any order, within `tolerance`), or -1.
int findMeshFace(const ON_Mesh& mesh, const std::vector<ON_3dPoint>& corners, double tolerance);
// Where a topology edge's ends are, and a face's corners.
ON_Line meshEdgeLine(const ON_Mesh& mesh, int topEdge);
std::vector<ON_3dPoint> meshFaceCorners(const ON_Mesh& mesh, int face);

// The edge shrinks to its middle: its two ends become one vertex there, the triangles along it go and quads along it
// become triangles. Refused when the mesh would fold over itself or stop being a simple surface there (the ends share
// another neighbour, an inner edge joins two boundary points, faces would lie on each other or turn over).
MeshEditResult collapseMeshEdge(ON_Mesh& mesh, int topEdge);
// The face shrinks to its centre: its corners become one vertex there.
MeshEditResult collapseMeshFace(ON_Mesh& mesh, int face);
// The vertex and the vertices joined to it by edges become one, at their centre.
MeshEditResult collapseMeshVertex(ON_Mesh& mesh, int topVertex);
// The vertices become one at their centre (faces that would have fewer than three corners left go).
MeshEditResult weldMeshVertices(ON_Mesh& mesh, const std::vector<int>& topVertices);
// Groups of the vertices each within `distance` of another of its group (a chain), each group welded at its centre.
// Returns how many groups were welded through `welded`.
MeshEditResult weldMeshVerticesWithin(ON_Mesh& mesh, const std::vector<int>& topVertices, double distance, int* welded);
// A new vertex at the point of the edge nearest `at`; each face along the edge is cut in two there (a triangle into
// two triangles, a quad into a triangle and a quad).
MeshEditResult splitMeshEdge(ON_Mesh& mesh, int topEdge, const ON_3dPoint& at);
// The edge between two triangles is replaced by the other diagonal of the quad they make.
MeshEditResult swapMeshEdge(ON_Mesh& mesh, int topEdge);
// The faces on both sides of the edge share its vertices (one normal there: the edge shows smooth).
MeshEditResult weldMeshEdge(ON_Mesh& mesh, int topEdge);
// The faces on each side of the edge get vertices of their own along it (each its own normal: the edge shows sharp).
MeshEditResult unweldMeshEdge(ON_Mesh& mesh, int topEdge);
// Every face at the vertex gets a vertex of its own there.
MeshEditResult unweldMeshVertex(ON_Mesh& mesh, int topVertex);

// Whether the faces along the edge share mesh vertices at both its ends.
bool meshEdgeWelded(const ON_Mesh& mesh, int topEdge);

}  // namespace dn
