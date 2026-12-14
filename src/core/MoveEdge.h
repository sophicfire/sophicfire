// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveEdge (docs/commands/move_edge.md): edges of a solid made of flat faces with straight edges moved. Their end points
// move; every face with a moved corner is made again through its corners: flat if they still lie in a plane, a
// twisted face (straight lines between opposite edges) if it has four corners, otherwise refused.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct MoveEdgesResult {
    std::unique_ptr<ON_Brep> brep;  // null when refused
    std::string why;
};

MoveEdgesResult moveEdges(const ON_Brep& b, const std::vector<int>& edges, const ON_3dVector& move, double tol);

// SolidPtOn (docs/commands/solid_pt_on.md): the same with the corners (b.m_V) put at `corners` (one per vertex).
// flatOnly: a face whose corners leave its plane is split into flat parts (the corners that stayed, then triangles
// through the ones that moved) instead of a twisted four-cornered face (FoldFace: a fold creases, it does not twist).
MoveEdgesResult moveCorners(const ON_Brep& b, const std::vector<ON_3dPoint>& corners, double tol, bool flatOnly = false);

// MoveUntrimmedFace (docs/commands/move_untrimmed_face.md): every corner of `faces` moved by `move`.
MoveEdgesResult moveFaceCorners(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& move, double tol);

// Whether b is a closed solid of flat faces with straight edges (what MoveEdge and SolidPtOn change); why not, if not.
bool flatSolid(const ON_Brep& b, double tol, std::string* why = nullptr);

}  // namespace dn
