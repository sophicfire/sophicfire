// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Where parts of a changed control net will lie on its smooth surface, worked out from the faces round them only (card
// 77P: the previews of Knife and of Inset on SubD faces while the mouse moves). The limit curve under a control edge
// depends on the control points round its two ends alone, so a patch two rings of faces wide gives it exactly.

#include <array>
#include <map>
#include <utility>
#include <vector>

#include "core/SubDNet.h"

namespace dn {

struct NetLimit {
    std::vector<std::vector<ON_3dPoint>> lines;  // one per edge given, from its first point to its second, at even steps
                                                 // of the edge's parameter (empty: no such edge)
    std::map<int, ON_3dPoint> points;            // the limit points of the edges' ends
};
// The limit curves of `edges` of the net, each in 2^levels pieces.
NetLimit netLimit(const SubDNet& net, const std::vector<std::pair<int, int>>& edges, int levels);

// One control face's part of the smooth surface with the place on the control face each point of it belongs to (the same
// parameters: a four-sided face bilinear, others by their four-sided parts).
struct FaceLimit {
    std::vector<ON_3dPoint> smooth, flat;
    std::vector<std::array<int, 3>> triangles;
};
FaceLimit faceLimit(const SubDNet& net, int face, int levels);

}  // namespace dn
