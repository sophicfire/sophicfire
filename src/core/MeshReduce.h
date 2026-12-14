// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Mesh tidying (docs/commands/mesh_reduce_trim.md): ReduceMesh, QuadrangulateMesh, RebuildMesh, MeshToNURB,
// ExtractMeshPart, ExtractMeshEdges, PolygonCount and CollapseMeshFacesByArea / ByEdgeLength / ByAspectRatio.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// ReduceMesh's settings: the number of faces wanted (triangles), whether the open edges and the sharp edges (faces
// turning by more than `creaseAngle` degrees) stay as they are.
struct ReduceSettings {
    int target = 0;
    bool keepBoundary = true;
    bool keepCreases = true;
    double creaseAngle = 30;
    double maxError = 0;  // > 0: also stop before a collapse that moves the shape more than about this far
    bool noFlatFaces = true;  // no face of three points in a line (it draws badly); off for a mesh that is only worked on
};

// What ReduceMesh's window (or its options) asks for: a share of the faces (percent) or a number of faces (`faces` > 0
// wins), and whether open and sharp edges stay.
struct ReduceRequest {
    double percent = 50;
    long faces = 0;
    bool keepBoundary = true;
    bool keepCreases = true;
};

// The mesh with fewer faces: quads cut into triangles, points at one place joined, then edges collapsed one by one, the
// one that changes the shape least first (each point's distance to the planes of the faces it stood in, squared and
// added up: the usual "quadric error"). A collapse that would turn a face over or join the mesh to itself is passed
// over. Kept open edges and sharp edges do not move (their points stay where they are; an edge between two kept points
// is not collapsed). The result is triangles; its sharp edges are split so they shade sharp.
ON_Mesh reduceMesh(const ON_Mesh& mesh, const ReduceSettings& s);

// QuadrangulateMesh: pairs of triangles sharing an edge joined into a quad where they lie flat to each other (normals
// within `angle` degrees) and the quad is convex with its sides no more than `ratio` times apart in length; the best
// pairs first. How many quads were made.
int quadrangulateMesh(ON_Mesh& mesh, double angle = 10, double ratio = 4);

// RebuildMesh: texture coordinates, colours, curvatures, surface parameters and unused points dropped; normals worked
// out again from the faces. What was dropped, as words ("texture coordinates, 4 unused vertices"); empty: nothing.
std::string rebuildMesh(ON_Mesh& mesh);

// MeshToNURB: each face a flat (or, for a quad out of plane, a ruled) surface, the faces joined along the mesh's edges
// into one polysurface. Null when it cannot be made.
std::unique_ptr<ON_Brep> meshToNurb(const ON_Mesh& mesh);

// ExtractMeshPart: the faces that hang together with `face` across welded edges (a mesh's "part": unwelded or open
// edges bound it).
std::vector<int> meshPart(const ON_Mesh& mesh, int face);
// The mesh of these faces only (unused points dropped).
ON_Mesh subMesh(const ON_Mesh& mesh, const std::vector<int>& faces);
// The mesh without these faces (unused points dropped).
ON_Mesh withoutFaces(const ON_Mesh& mesh, const std::vector<int>& faces);

// ExtractMeshEdges: which edges, joined into polylines where they run on.
enum class MeshEdgeKind { All, Naked, NonManifold, Creases };
std::vector<std::vector<ON_3dPoint>> meshEdges(const ON_Mesh& mesh, MeshEdgeKind kind, double creaseAngle = 30);

// PolygonCount: the triangles, quads and points of a mesh (or of what is drawn for another object).
struct PolygonCount {
    long triangles = 0, quads = 0, vertices = 0;
};
PolygonCount polygonCount(const ON_Mesh& mesh);

// CollapseMeshFaces...: the faces found (area below `limit`; an edge shorter than `limit`; longest over shortest side
// above `limit`) lose their shortest edge, its two points joined at its middle, round after round until none is left
// (a small face shrinks to a point); faces left without area are deleted. How many faces were deleted.
enum class CollapseBy { Area, EdgeLength, AspectRatio };
int collapseMeshFaces(ON_Mesh& mesh, CollapseBy by, double limit);

}  // namespace dn
