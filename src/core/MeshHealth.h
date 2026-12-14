// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 54C (docs/commands/batch54_plan.md, "54C 导入的模型转 SDF"): a mesh's health before it is turned into an SDF (or
// printed, or Booleaned): how many separate shells, open (naked) edges, edges shared by more than two faces, faces that
// cut through each other, shells whose faces do not all face the same way, and open shells (a single layer with no
// thickness: a leaf, a card, cloth), with a Thickness to give such sheets (SDFFromObjects Thickness=).
//
// Points are taken as one where they are at the same place (an unwelded mesh is read as its shape). No Qt. Answers in
// English (for the AI client).

#include <string>

#include "opennurbs.h"

namespace dn {

struct MeshHealth {
    int faces = 0;              // triangles (a quad counts two)
    int shells = 0;             // pieces joined by edges
    int openEdges = 0;          // used by one face
    int nonManifoldEdges = 0;   // used by more than two
    int selfIntersections = 0;  // pairs of faces (not neighbours) that cut through each other (counted up to a limit)
    bool intersectionsCapped = false;
    int inconsistentShells = 0;  // shells where two faces on an edge run it the same way (normals flipped in places)
    int sheets = 0;             // open shells (no inside: need a Thickness to become a solid)
    double suggestedThickness = 0;  // for the sheets, at `cells` cells along the longest side (0: no sheets)
    double seconds = 0;
    bool closedSolid() const { return openEdges == 0 && nonManifoldEdges == 0 && inconsistentShells == 0 && faces > 0; }
    // "1 shell, 0 open edges, 0 non-manifold edges, 0 self-intersections, normals consistent; closed"
    std::string text() const;
};

// `cells`: the sampling the thickness is suggested for (a sheet must be a few cells thick to show).
MeshHealth meshHealth(const ON_Mesh& m, int cells = 64, int maxIntersections = 1000);

}  // namespace dn
