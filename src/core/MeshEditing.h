// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Small helpers shared by the commands that change a mesh's faces (mesh holes, mesh cleanup): copying a vertex with
// everything it carries, keeping some faces, working the normals out again.

#include <vector>

#include "opennurbs.h"

namespace dn {

// Appends a copy of vertex `source` (its place, double-precision place, normal, texture point, colour ... whichever
// the mesh keeps one per vertex); returns the new vertex's index.
int appendVertexCopy(ON_Mesh& mesh, int source);

// A face's normal from its corners (the diagonals' cross product for a quad), unit length or zero.
ON_3dVector faceNormal(const ON_Mesh& mesh, int face);

// Drops the stored face and vertex normals (and the cached topology) and works them out from the faces as they are.
void freshNormals(ON_Mesh& mesh);

// A mesh of only the faces listed (in that order) and the vertices they use, with what those vertices carry.
ON_Mesh meshOfFaces(const ON_Mesh& mesh, const std::vector<int>& faces);

}  // namespace dn
