// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractMeshFaces and its By... variants (docs/commands/extract_mesh_faces.md): which faces of a mesh to take out, and
// taking them out. Faces are matched across edges by where their corners are (welded or not).

#include <vector>

#include "opennurbs.h"

namespace dn {

struct MeshExtracted {
    ON_Mesh taken;  // the faces taken out, with the vertices they use
    ON_Mesh rest;   // the other faces (no faces: all were taken)
};
// The faces `which` (any order, repeats ignored) split off from the rest. Both keep what their vertices carry.
MeshExtracted extractMeshFaces(const ON_Mesh& mesh, std::vector<int> which);

// The faces reached from `start` across edges (shared by place) whose two faces' normals differ by no more than
// `angleDegrees`; 0 means any angle (the whole connected piece). Sorted.
std::vector<int> connectedMeshFaces(const ON_Mesh& mesh, int start, double angleDegrees);
// A face's area (a quad as its two triangles across the 0-2 diagonal).
double meshFaceArea(const ON_Mesh& mesh, int face);
// The faces with area from `minArea` to `maxArea`.
std::vector<int> meshFacesByArea(const ON_Mesh& mesh, double minArea, double maxArea);
// How long and thin a face is: its longest side over its mean width across that side (area / side for a quad, twice
// that for a triangle). A square is 1, an equilateral triangle 1.15; a face with no area is infinitely thin.
double meshFaceAspectRatio(const ON_Mesh& mesh, int face);
// The faces whose aspect ratio is greater than `ratio`.
std::vector<int> meshFacesByAspectRatio(const ON_Mesh& mesh, double ratio);
// The faces whose draft angle (draftAngle: 90 facing along `pull`, 0 a wall along it, negative turned away) is from
// `minDegrees` to `maxDegrees`. Faces with no area are passed over.
std::vector<int> meshFacesByDraftAngle(const ON_Mesh& mesh, const ON_3dVector& pull, double minDegrees, double maxDegrees);
// The faces lying exactly on another, earlier face (the same corner places, in any order or direction): each one
// after the first of its kind.
std::vector<int> duplicateMeshFaces(const ON_Mesh& mesh);

}  // namespace dn
