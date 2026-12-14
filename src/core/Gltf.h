// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39N (docs/commands/batch39_plan.md): reading glTF 2.0 (.glb and .gltf), the format image-to-3D services and many
// tools export meshes in. DNURBS's own small reader (no third-party code): the meshes the scene's nodes place, with the
// nodes' transforms; positions, triangles and vertex colours only (no materials or textures: DNURBS has no renderer).

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct GltfMesh {
    std::string name;  // the node's name, else the mesh's
    ON_Mesh mesh;      // in metres (glTF's unit), turned from glTF's +Y up to DNURBS's +Z up
};

// Reads `path` (.glb binary or .gltf text, its buffers inside, in data: URIs or in files beside it). Each node with a mesh
// gives one GltfMesh (its primitives together), placed by the node's transform and its parents'. Triangles, strips and fans
// are read; points and lines are skipped. False with `error` when nothing can be read.
bool readGltf(const std::string& path, std::vector<GltfMesh>& out, std::string* error = nullptr);

// glTF's +Y up to +Z up: (x, y, z) -> (x, -z, y), a quarter turn about +X.
ON_Xform gltfYUpToZUp();

}  // namespace dn
