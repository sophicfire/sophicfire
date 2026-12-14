// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OffsetMesh (docs/commands/offset_mesh.md): every place of a mesh moved along the mesh's normal there, the faces kept;
// optionally closed into a solid between the original and the offset.

#include <vector>

#include "opennurbs.h"

namespace dn {

// How far each place of the mesh moves (as a multiple of the distance) along its normal so that the faces round it
// move the full distance: 1 over the mean cosine between the place's normal and its faces' normals (weighted by the
// faces' angles there), at most 3. The normal is the faces' normals averaged the same way. One entry per mesh vertex
// (vertices at one place get the same).
struct MeshOffsetDirections {
    std::vector<ON_3dVector> normal;  // unit
    std::vector<double> scale;        // 1 to 3
};
MeshOffsetDirections meshOffsetDirections(const ON_Mesh& mesh);

// The mesh with every vertex moved `distance` (negative: against the normals) as above; normals worked out again.
// `flipped` (if given) gets how many faces turned round (the offset went past the centre of curvature there).
ON_Mesh offsetMeshLayer(const ON_Mesh& mesh, double distance, int* flipped = nullptr);

struct MeshOffsetResult {
    std::vector<ON_Mesh> meshes;  // the offset (two with BothSides and no Solid: the + side first), or the solid
    int flipped = 0;              // faces turned round in the offset layers
};
// OffsetMesh. `bothSides`: half the distance to each side. `solid`: an open mesh gets the two layers joined by walls
// along its open edges, a closed one the two layers (the inner one turned inward); one closed mesh, faces outward.
MeshOffsetResult offsetMesh(const ON_Mesh& mesh, double distance, bool solid, bool bothSides);

}  // namespace dn
