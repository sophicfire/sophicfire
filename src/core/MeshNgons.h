// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// AddNgonsToMesh, DeleteMeshNgons, PackSubDFaces and 3DFace (docs/commands/remesh_ngons.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// AddNgonsToMesh: faces next to each other (across a shared edge) lying flat to the first of them (normals within
// `angleDegrees`) grouped as one n-gon; faces already in an n-gon are left alone, groups with a hole in them too.
// Gives how many n-gons were added.
int addNgonsToMesh(ON_Mesh& mesh, double angleDegrees);

// DeleteMeshNgons: the n-gon groupings taken off (the faces stay as they are). Gives how many there were.
int deleteMeshNgons(ON_Mesh& mesh);

// PackSubDFaces: the faces numbered again so the faces of each connected piece come one after another (each piece
// walked out from its first face, neighbours in order), its points numbered in the order the faces use them.
struct PackResult {
    std::unique_ptr<ON_SubD> subd;
    int pieces = 0;
    std::string why;
};
PackResult packSubDFaces(const ON_SubD& subd);
// The pieces of a SubD's faces (faces sharing an edge), as lists of face indices (net order).
std::vector<std::vector<int>> subdPieces(const ON_SubD& subd);

// 3DFace: faces drawn point by point; a point within `tolerance` of one already drawn is that point.
struct FaceDrawing {
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;
    // Adds a face of 3 or 4 corners; false (nothing added) when corners fall together.
    bool add(const std::vector<ON_3dPoint>& corners, double tolerance);
    ON_Mesh mesh() const;
};

}  // namespace dn
