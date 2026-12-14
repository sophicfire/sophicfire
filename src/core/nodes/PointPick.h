// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NPICK (docs/commands/node_point_pick.md): points picked on a node's preview, without baking anything into the
// model. The Pick Points node (pt.pick) keeps its picks in the node's setting "pick.points" (JSON text, saved with the
// graph): for a point of its input, the point's branch and place in it; for a point on geometry, where on it (a curve's
// normalised t, a polysurface face and its normalised u, v, a mesh face (or a SubD's smooth mesh face) and the point's
// barycentric weights) and a vertex by its number. Each pick keeps the position it had when picked: when its point or
// face is no longer there after the input changed, the nearest candidate to that position is taken instead (and the
// node warns). Points by Region (pt.pick.region) chooses points by a rule instead (below a height, in a box, near
// geometry, the lowest or highest few). No Qt here: the viewport pick mode (NodePointPickUi.h) and MCP use these.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/DataTree.h"
#include "core/nodes/NodeGraph.h"

namespace dn::nodes::pick {

constexpr const char* kPickKind = "pt.pick";
constexpr const char* kRegionKind = "pt.pick.region";
constexpr const char* kPicksProp = "pick.points";
constexpr const char* kInput = "Geometry";  // the Pick Points node's input

// Where one picked point is.
enum class On {
    Point,     // a point of the input: its branch path and place (item) in it
    Vertex,    // a vertex of a geometry item (curve ends and kinks, polysurface vertices, mesh and SubD vertices): `index`
    Curve,     // on a curve: a = t, 0..1 over its domain
    Face,      // on a surface or polysurface face `index`: a, b = u, v, 0..1 over the face's domains
    MeshFace,  // on mesh face `index` (a SubD: its smooth mesh's face): weights a, b, c of the corners of triangle `sub`
};
const char* onName(On on);  // "point", "vertex", "curve", "face", "meshface"

struct Pick {
    On on = On::Point;
    Path path{0};
    int item = 0;   // place of the input item in its branch
    int index = -1; // Vertex: the vertex; Face, MeshFace: the face
    int sub = 0;    // MeshFace: which triangle of a quad (0: corners 0 1 2, 1: corners 0 2 3)
    double a = 0, b = 0, c = 0;
    ON_3dPoint last = ON_3dPoint::UnsetPoint;  // where it was when picked
    bool onGeometry() const { return on == On::Curve || on == On::Face || on == On::MeshFace; }
};

std::string writePicks(const std::vector<Pick>& picks);
std::vector<Pick> readPicks(const std::string& text);

// A point that can be picked by itself: a point of the input, or a vertex of a geometry item (index >= 0).
struct Candidate {
    Path path{0};
    int item = 0;
    int index = -1;  // -1: the item is a point itself
    ON_3dPoint point;
};
// Every candidate of the input, branch after branch, item after item. Their place in this list is what Indices gives
// and what MCP's indices= take.
// Card NPICK-2 (the user, 12-07: lines from Mesh Edges offered each shared vertex once per line, so a box pick gave many
// copies): with `merge` > 0, a candidate within `merge` of an earlier one is left out (the first stays), so each place is
// offered once. Every function below that takes `merge` uses the candidates so merged; Indices count in that list.
std::vector<Candidate> candidates(const Tree& input, double merge = 0);
// The Pick Points node's merge distance: the model's tolerance while its Merge Coincident input is on (the default), else 0.
constexpr const char* kMergeInput = "Merge Coincident";
double mergeDistance(const Graph& g, NodeId id, double modelTolerance);
// A geometry item's vertices as candidates: a curve's ends and kinks (a polyline's corners; a closed curve's start once),
// a polysurface's vertices, a mesh's vertices (shared ones once), a SubD's vertices on its smooth surface.
std::vector<ON_3dPoint> vertexPoints(const ON_Geometry& g);
// A pick made from a candidate.
Pick pickOf(const Candidate& c);

// What the picks are on the input as it is now.
struct Resolved {
    std::vector<ON_3dPoint> points;   // one per pick, in order
    std::vector<int> indices;         // the candidate (index in candidates()) each pick is, -1 for a point on geometry
    std::vector<ON_3dPoint> rest;     // the input's points (not vertices) not picked
    int replaced = 0;                 // picks whose point or face was gone: the nearest candidate taken
    int lost = 0;                     // picks that could not be placed at all (no candidates left)
};
Resolved resolve(const std::vector<Pick>& picks, const Tree& input, double merge = 0);

// The point of the input's geometry (curves, surfaces, polysurfaces, meshes, SubD) nearest `q`, as a pick on it; or
// the nearest candidate when there is no such geometry. Nothing when the input is empty.
std::optional<Pick> pickOnNearest(const Tree& input, const ON_3dPoint& q, double merge = 0);
// The candidate nearest `q`, as a pick.
std::optional<Pick> pickNearestCandidate(const Tree& input, const ON_3dPoint& q, double merge = 0);

// ---- picking on screen (the viewport pick mode)
using Projector = std::function<ON_2dPoint(const ON_3dPoint&)>;  // world to screen pixels (NaN when not seen)
struct ScreenPick {
    Projector project;
    ON_Line ray;          // the view ray under the cursor (from the eye side)
    ON_2dPoint cursor;
    double tolerance = 8; // pixels
};
// A candidate within the tolerance of the cursor (the nearest on screen), else the nearest point of a curve within it,
// else where the ray first hits a surface, polysurface, mesh or SubD of the input. Nothing when none is there.
std::optional<Pick> pickAt(const Tree& input, const ScreenPick& s, double merge = 0);
// The candidates whose points lie in the screen rectangle between a and b.
std::vector<Pick> picksInRect(const Tree& input, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b, double merge = 0);
// The same place picked twice (the same candidate, or the same point on geometry within a little).
bool samePlace(const Pick& x, const Pick& y);
// Adds the pick unless it is there already; true when added.
bool addPick(std::vector<Pick>& picks, const Pick& p);

// Picks from candidate indices (as Indices gives them). Out-of-range ones are left out (`bad` counts them).
std::vector<Pick> picksFromIndices(const Tree& input, const std::vector<long long>& indices, int* bad = nullptr, double merge = 0);

// ---- Points by Region's rule (also for MCP): which of these points it takes, by index.
struct Region {
    std::string mode = "BelowZ";  // BelowZ, InBox, NearGeometry, LowestN, HighestN
    double z = 0, tolerance = 0.001, distance = 1;
    ON_BoundingBox box;           // InBox
    std::vector<const ON_Geometry*> near;  // NearGeometry: curves, surfaces, polysurfaces, meshes
    std::optional<ON_Plane> plane;          // NearGeometry: a plane too (or alone)
    long long count = 1;          // LowestN, HighestN
};
const std::vector<std::string>& regionModes();
// The indices of the points the rule takes, in the points' order (LowestN / HighestN: lowest or highest first; ties in
// the points' order). False and `why` when the rule cannot be used (an unknown mode, no box, nothing to be near).
bool regionIndices(const std::vector<ON_3dPoint>& points, const Region& r, std::vector<int>& out, std::string& why);
// Points of an input for Points by Region: points as they are, geometry items' vertices (vertexPoints; one point where
// several items share it, so lines meeting at a node give it once).
std::vector<ON_3dPoint> regionPoints(const Data& items, double tolerance);

}  // namespace dn::nodes::pick
