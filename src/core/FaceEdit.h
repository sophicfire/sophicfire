// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// DeleteFaces, UnjoinEdge, MergeCoplanarFace, SplitFace (docs/commands/face_edge_edit.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct FaceEditResult {
    std::vector<std::unique_ptr<ON_Brep>> breps;  // the result (UnjoinEdge: one per piece that no longer touches the rest)
    std::string why;                              // set when refused (breps empty)
};

// The faces taken away; what is left stays one object.
FaceEditResult deleteFaces(const ON_Brep& b, const std::vector<int>& faces);

// The faces on the two sides of each edge no longer joined there; pieces that no longer touch come apart.
FaceEditResult unjoinEdges(const ON_Brep& b, const std::vector<int>& edges, double tol);

// Two neighbouring faces in one plane (facing the same way) made one.
FaceEditResult mergeTwoFaces(const ON_Brep& b, int faceA, int faceB, double tol);

// A planar face cut in two along the line through p0 and p1 (laid on the face, carried to its edges).
FaceEditResult splitPlanarFace(const ON_Brep& b, int face, const ON_3dPoint& p0, const ON_3dPoint& p1, double tol);

}  // namespace dn
