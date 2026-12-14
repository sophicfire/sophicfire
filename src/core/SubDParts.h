// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SubD parts for the node editor (docs/commands/subd_nodes_tiles.md): a SubD taken apart into its control net's
// points, edges and faces, parts picked by index, normal, area or a box, and the edits the SubD nodes make. Everything
// works on a SubDNet (SubDNet.h) copied from the SubD: nothing here touches a document. No Qt.
//
// Numbering: point i is the SubD's control point i (its vertex ids in order), face j its j-th face, and edge k the k-th
// of the net's edges sorted by their two points (SubDNet::edges()): the same numbers Deconstruct SubD gives.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/SubDNet.h"

namespace dn {

struct SubDParts {
    std::vector<ON_3dPoint> points;
    std::vector<std::pair<int, int>> edges;  // by edge number: its two points (smaller first)
    std::vector<bool> creased;               // by edge number: a crease (an open edge counts as one)
    std::vector<std::vector<int>> faces;     // each a loop of point numbers
    std::vector<ON_3dPoint> centers;
    std::vector<ON_3dVector> normals;        // unit
    std::vector<double> areas;
};
SubDParts subdParts(const SubDNet& net);

// Faces whose normal is within `angleDegrees` of `direction`.
std::vector<int> subdFacesByNormal(const SubDNet& net, const ON_3dVector& direction, double angleDegrees);
// Faces whose area is from `minArea` to `maxArea`.
std::vector<int> subdFacesByArea(const SubDNet& net, double minArea, double maxArea);
// Points inside the box; edges with both ends inside; faces with every corner inside.
struct SubDBoxParts {
    std::vector<int> points, edges, faces;
};
SubDBoxParts subdPartsInBox(const SubDNet& net, const ON_BoundingBox& box);
// Indices kept to 0..count-1 (a negative one counts from the end); others dropped, each kept once in the given order.
std::vector<int> validIndices(const std::vector<long long>& indices, int count);

// The points moved: point indices[i] by motions[i] (one motion for all when only one is given). False with `why`.
bool moveSubDPoints(SubDNet& net, const std::vector<int>& points, const std::vector<ON_3dVector>& motions, std::string* why = nullptr);
// The edges (by edge number) made creases (`on`) or smooth.
bool setSubDCreases(SubDNet& net, const std::vector<int>& edges, bool on, std::string* why = nullptr);
// Each face shrunk towards its middle by `fraction` (0..1, of the way to the middle) with a ring of four-sided faces
// round it. The faces keep their numbers (they become the inner ones). Gives the ring faces.
std::vector<int> insetSubDFaces(SubDNet& net, const std::vector<int>& faces, double fraction, std::string* why = nullptr);

// Index lists as text ("0,1,2,3"), and read back (commas, spaces or semicolons between numbers).
std::string indexListText(const std::vector<int>& list);
std::optional<std::vector<int>> readIndexList(const std::string& text);

}  // namespace dn
