// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// RetopoDraw (docs/commands/remesh_retopo.md): lines drawn on a reference object become the edges of a new, light SubD.
// Lines are polylines lying on the reference; where they cross (or one ends on another) is a point of the net; the net's
// cells of three or four sides are its faces; bigger cells are holes, which Fill lays out as a grid (the lines across it
// made from its sides). A Strip is one stroke made into a band of quads: two rails beside it and the rungs across.
//
// Our own code, from the card's description only (the ZRetopoIt plug-in's file is not opened).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class TriangleTree;
using RetopoLine = std::vector<ON_3dPoint>;

// A line pulled onto the reference: points about `step` apart, each the reference's nearest point.
RetopoLine retopoPull(const RetopoLine& line, const TriangleTree& ref, double step);

struct RetopoNet {
    std::vector<ON_3dPoint> pts;                 // the net's points (on the reference)
    std::vector<std::pair<int, int>> edges;      // between points
    std::vector<std::vector<int>> faces;         // 3 or 4 points, anticlockwise seen from outside the reference
    std::vector<std::vector<int>> holes;         // cells of more sides, the same way round
};

// The net of these lines. `tol`: how near lines must pass to cross; `symmetryX`: the lines mirrored across the world YZ
// plane are part of it (points near the plane put on it).
RetopoNet retopoNet(const std::vector<RetopoLine>& lines, const TriangleTree& ref, double tol, bool symmetryX = false);

// A strip: the stroke cut into `segments` equal pieces, rails `width` apart beside it; the lines it adds (two rails and
// segments + 1 rungs), on the reference.
std::vector<RetopoLine> retopoStrip(const RetopoLine& stroke, const TriangleTree& ref, int segments, double width);

// Fill: the hole of the net round `at` (the smallest one round it), laid out as a grid: four corners picked where it
// turns most with opposite sides of the same number of edges; the lines across it. Empty with `why` when there is no
// hole there or its edges are odd in number.
std::vector<RetopoLine> retopoFill(const RetopoNet& net, const ON_3dPoint& at, const TriangleTree& ref, std::string* why = nullptr);

// The net's faces as a mesh, or as a SubD (no creases; open edges' corners kept sharp).
ON_Mesh retopoMesh(const RetopoNet& net);
std::unique_ptr<ON_SubD> retopoSubD(const RetopoNet& net, std::string* why = nullptr);

}  // namespace dn
