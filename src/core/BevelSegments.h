// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card MTOOLS (docs/commands/model_tools.md): bevels with segments that the one-step bevels (SubDNet's bevelPoints,
// PolyEdit's bevelEdges) do not give.
//
// - A vertex bevel with segments: each picked point cut off `distance` along its edges, and the cut filled by a rounded
//   corner patch: rings of quads closing in on a small face in the middle (a quadratic profile from the cut out to the old
//   corner), so a SubD stays mostly quads. Works on any net of points and faces (a SubD's net, a polygon mesh).
// - A mesh bevel: a polygon mesh's edges (PolyEdit's bevel strips, then each strip cut into `segments` rows bent round a
//   quadratic profile through the old edge) or its vertices (the rounded corner patch), as a new ON_Mesh.
//
// Written from the plain geometric description of a bevel; our own construction and code.

#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Points `points` of the net (pts; faces as loops of point indices turning anticlockwise seen from outside) bevelled with
// `segments` (1: a flat cap face). Only points with a closed fan of faces round them are bevelled with segments > 1 (a
// point on an open edge gets the flat cap). Gives the new faces' indices; empty with `why`. Points no face uses are left
// in pts (the caller drops them). The rounded patch bulges out of the cut like a fillet: each ring point on a quadratic
// that leaves the old faces tangentially (towards the old corner) and ends level at a pole over the cut's middle.
// `splitSides`: each side of the cut split in `segments` too (rounder; the faces round the corner get the extra points:
// a mesh's are triangulated, a SubD's would become many-sided, so SubD leaves it off).
// `bulge`: how far the controls lean towards the old corner (0: flat, 1: through it). SubD Bevel runs it on the limit
// points and fits the cage to the result (a cage patch alone makes a knob on the round surface).
std::vector<int> bevelVerticesRound(std::vector<ON_3dPoint>& pts, std::vector<std::vector<int>>& faces, const std::vector<int>& points,
                                    double distance, int segments, std::string* why = nullptr, bool splitSides = false,
                                    double bulge = 0.55);

struct MeshBevelResult {
    bool ok = false;
    std::string why;
    ON_Mesh mesh;
    int done = 0;                         // edges or vertices bevelled
    int facesBefore = 0, facesAfter = 0;  // polygon faces (n-gons counted once)
};
// A mesh's edges (pairs of topology vertex indices) bevelled `width` wide with `segments` rows.
MeshBevelResult bevelMeshEdges(const ON_Mesh& mesh, const std::vector<std::pair<int, int>>& edges, double width, int segments);
// A mesh's topology vertices bevelled `distance` along their edges with `segments` rings.
MeshBevelResult bevelMeshVertices(const ON_Mesh& mesh, const std::vector<int>& vertices, double distance, int segments);

// The edges a bevel of `before` made or shortened, for its preview: those with an end `before` has no vertex at, the
// triangulation lines inside flat faces left out.
std::vector<ON_Line> bevelPreviewEdges(const ON_Mesh& before, const ON_Mesh& after);

}  // namespace dn
