// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Export (docs/commands/mesh_and_export.md): objects written as meshes to STL (binary) or OBJ.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// The mesh an object is exported as: a mesh object as it is; a surface or polysurface meshed at
// `quality` (0 coarse, 1 medium, 2 fine) with closed solids closed. Empty for anything else.
ON_Mesh exportMesh(const ON_Geometry& g, int quality);

// Writes these objects to `path` (STL when it ends in .stl, OBJ when .obj). `report`: a line for the
// command history (what was written and what was left out), or why it failed.
bool exportFile(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, int quality,
                std::string& report);

}  // namespace dn
