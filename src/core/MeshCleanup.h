// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// TriangulateMesh, TriangulateNonPlanarQuads, SplitDisjointMesh, CullDegenerateMeshFaces (docs/commands/mesh_cleanup.md).
// The faces that stay keep their corners; vertices keep their places and normals.

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Cuts quads into two triangles along the shorter diagonal, each in the quad's place in the face list (the second
// right after the first). With `onlyNonPlanar`, only quads whose corners lie further than `tolerance` from their
// average plane. Returns how many quads were cut.
int triangulateMesh(ON_Mesh& mesh, bool onlyNonPlanar, double tolerance);

// How far a quad's corners lie from their average plane (0 for a triangle).
double quadOffPlane(const ON_Mesh& mesh, int face);

// The connected pieces of the mesh: faces sharing a vertex place (same place counts, welded or not) are in one piece.
// One mesh per piece, each with only its own vertices, in the order of their first faces.
std::vector<ON_Mesh> splitDisjointMesh(const ON_Mesh& mesh);

struct CullResult {
    int removed = 0;    // faces deleted: no area within the tolerance, or fewer than three corners at separate places
    int toTriangles = 0;  // quads with two corners at one place, made triangles
    int vertices = 0;   // vertices no face used any more, deleted
};
// Deletes faces with no area (their height across their longest side within `tolerance`) and makes quads with two
// corners at one place (within `tolerance`) triangles; then deletes the vertices no face uses.
CullResult cullDegenerateMeshFaces(ON_Mesh& mesh, double tolerance);

// Card 39Z: what is wrong with a mesh, counted, each with where the first one is (vertices at one place count as one, so
// an unwelded mesh is read as its shape): faces with no area or a corner twice, vertices no face uses, vertices not finite
// numbers, edges more than two faces share (non-manifold), edges two faces run the same way (one of them turned over:
// normals not consistent) and the connected pieces. For telling an AI client why a mesh it made is refused or odd.
struct MeshProblems {
    int degenerateFaces = 0, unusedVertices = 0, notFinite = 0, nonManifoldEdges = 0, flippedEdges = 0, nakedEdges = 0;
    int pieces = 0, faces = 0, vertices = 0;
    ON_3dPoint firstDegenerate = ON_3dPoint::UnsetPoint, firstNonManifold = ON_3dPoint::UnsetPoint, firstFlipped = ON_3dPoint::UnsetPoint;
    int firstDegenerateFace = -1;
    // One line: "2 faces with no area (first: face 17 at 1,2,3); 4 edges shared by more than two faces (first at ...) ...";
    // "no problems found" when there are none.
    std::string text() const;
    bool any() const { return degenerateFaces || unusedVertices || notFinite || nonManifoldEdges || flippedEdges || pieces > 1; }
};
MeshProblems meshProblems(const ON_Mesh& mesh);

}  // namespace dn
