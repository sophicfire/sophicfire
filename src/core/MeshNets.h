// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card N-C of docs/commands/node_editor_gh.md (补节点): meshes from a pile of lines, bevelled points and edges, and
// lines without their duplicates. Our own code, written from the plain ideas: faces of a line network are the closed
// loops found by always turning to the next line round each point; a bevel cuts a corner or an edge off with a new face.

#include <string>
#include <vector>

#include "core/PolyMesh.h"
#include "opennurbs.h"

namespace dn {

// ---- a mesh from lines
struct LineMeshResult {
    PolyMesh mesh;                     // one face per closed loop; points shared
    std::vector<ON_Polyline> loops;    // each face as a closed polyline
    int dangling = 0;                  // lines left out because one of their ends touches nothing else
    int dropped = 0;                   // loops left out (more than maxSides corners, or the outside of the network)
};
// The ends of `lines` within `tolerance` of each other are one point; lines between the same two points count once.
// Round each point its lines are put in order (turning round the point's normal, fitted to its neighbours and made to
// agree across the network, pointing up where it can); each face is then the loop that always takes the next line on
// the right. Loops with more than `maxSides` corners, and the network's outside, are not faces.
LineMeshResult meshFromLines(const std::vector<ON_Line>& lines, double tolerance, int maxSides);

// ---- bevels
// Every point cut off: each face keeps its corners cut back `amount` (0..0.5) of the way along its edges, and every point
// gets a face of its own through those cuts (a point on the open edge: closed back to the point itself, so the outline
// stays). Parents: the face it came from; a point's face gets -1.
PolyMesh bevelPoints(const PolyMesh& pm, double amount);
// Every edge cut off: each face shrunk `amount` (0..1) of the way to its centre, a strip face along every edge between
// the shrunk faces, and a face round every point. Open edges keep the outline. Parents: the face it came from, -1 for
// strips and points.
PolyMesh bevelEdges(const PolyMesh& pm, double amount);

// ---- lines without duplicates
// The indices of `lines` kept: a line whose two ends are within `tolerance` of an earlier line's ends (either way round)
// is a duplicate and left out.
std::vector<int> uniqueLines(const std::vector<ON_Line>& lines, double tolerance);

}  // namespace dn
