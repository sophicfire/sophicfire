// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Mesh node category (docs/commands/mesh_nodes.md; batch 23 card A): subdivision, changing faces, taking a mesh
// apart and building one. The kinds add themselves (addKindSource) from KindsMesh.cpp.

#include <string>
#include <vector>

namespace dn::nodes {

// A sentence on what a Mesh kind does (English; the window translates), empty for other kinds.
std::string meshKindDescription(const std::string& key);
// The English words the Mesh kinds' names and ports use, each wrapped for translation.
const std::vector<std::string>& meshKindWords();

}  // namespace dn::nodes
