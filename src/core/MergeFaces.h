// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MergeAllCoplanarFaces (docs/commands/merge_coplanar_faces.md): neighbouring planar faces of a brep
// that lie in one plane, facing the same way, become one face; straight edges then running on in one
// line through a corner nothing else meets become one edge.

#include <memory>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct MergeFacesResult {
    std::unique_ptr<ON_Brep> brep;  // null when nothing was merged (or the result could not be built)
    int merged = 0;                 // faces gone (merged into others)
};
// With `onlyA` and `onlyB` (face indices) only those two faces are merged (MergeCoplanarFace).
MergeFacesResult mergeCoplanarFaces(const ON_Brep& b, double tol, int onlyA = -1, int onlyB = -1);
// Only the pairs of faces given are merged (each pair joined across a shared edge; faces joined through a common
// one become one face).
MergeFacesResult mergeCoplanarFaces(const ON_Brep& b, double tol, const std::vector<std::pair<int, int>>& pairs);

}  // namespace dn
