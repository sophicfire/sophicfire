// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39N (docs/commands/batch39_plan.md): reading glTF 2.0 (.glb and .gltf), the format image-to-3D services and many
// tools export meshes in. DNURBS's own small reader (no third-party code): the meshes the scene's nodes place, with the
// nodes' transforms; positions, triangles and vertex colours only (no materials or textures).

#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct GltfMesh {
    std::string name;  // the node's name, else the mesh's
    ON_Mesh mesh;      // in metres (glTF's unit), turned from glTF's +Y up to DNURBS's +Z up
    int material = -1;  // readGltfScene: its material in GltfScene::materials (-1: none)
};

// Card UVMAT, batch 3: the materials and images of a glTF file.
struct GltfImage {
    std::string name;   // the image's name in the file, else its file's name, else "image<n>"
    std::string file;   // a file on disk the glTF names (beside it); empty: the image is inside the file
    std::string bytes;  // the image itself when it is inside (a buffer view or a data: URI)
    bool missing = false;  // the file named is not there
};
struct GltfMaterial {
    std::string name;
    double r = 1, g = 1, b = 1;  // base colour (linear, as glTF says it)
    double opacity = 1;          // the base colour's alpha with alphaMode BLEND, else 1
    double metallic = 1, roughness = 1;
    int map = -1, normalMap = -1, roughnessMap = -1, aoMap = -1;  // in GltfScene::images; the roughness image is glTF's packing
    bool cutout = false;  // alphaMode MASK with a colour image: its alpha cuts holes
    std::vector<std::string> notes;  // what of it is not read (another set of coordinates, a texture transform ...)
};
struct GltfScene {
    std::vector<GltfMesh> meshes;  // one for each node and material (a node's primitives of one material together)
    std::vector<GltfMaterial> materials;
    std::vector<GltfImage> images;
};
// As readGltf, with the materials: a node whose primitives have several materials gives a mesh for each (named
// "node (material)"), so that each object has one material.
bool readGltfScene(const std::string& path, GltfScene& out, std::string* error = nullptr);

// Reads `path` (.glb binary or .gltf text, its buffers inside, in data: URIs or in files beside it). Each node with a mesh
// gives one GltfMesh (its primitives together), placed by the node's transform and its parents'. Triangles, strips and fans
// are read; points and lines are skipped. False with `error` when nothing can be read.
bool readGltf(const std::string& path, std::vector<GltfMesh>& out, std::string* error = nullptr);

// glTF's +Y up to +Z up: (x, y, z) -> (x, -z, y), a quarter turn about +X.
ON_Xform gltfYUpToZUp();

}  // namespace dn
