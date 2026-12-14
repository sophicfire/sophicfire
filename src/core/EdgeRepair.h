// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Edge repair (docs/commands/edge_repair.md): RebuildEdges, ExtractBadSrf, SplitEdge, MergeEdge, MergeAllEdges,
// JoinEdge; and (docs/commands/edge_trim_repair.md) RefitTrim, ReplaceEdge, RemoveAllNakedMicroEdges.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// RebuildEdges: every edge's curve made again from its trim on a face (the trim's (u, v) curve evaluated on the
// face's surface: exactly where the surface is flat in its parameters or along its own iso curves, else fitted to
// within a tenth of tol), the vertices put where their edges end, and the tolerances worked out again. Surfaces and
// trims are not changed. Null when the brep has no edges.
struct RebuildEdgesResult {
    std::unique_ptr<ON_Brep> brep;
    int edges = 0;
};
RebuildEdgesResult rebuildEdges(const ON_Brep& b, double tol);

// ExtractBadSrf: the faces that are not valid on their own (as Check judges them), each as a brep of its own, and the
// rest of the brep without them (null when none is left). `bad` is empty when every face is good.
struct ExtractBadResult {
    std::vector<std::unique_ptr<ON_Brep>> bad;
    std::unique_ptr<ON_Brep> rest;
};
ExtractBadResult extractBadFaces(const ON_Brep& b, double tol);

// SplitEdge: the edge cut in two at the point of it nearest `at` (faces unchanged). Null with `why` when the point
// falls on an end of the edge.
std::unique_ptr<ON_Brep> splitEdgeAt(const ON_Brep& b, int edge, const ON_3dPoint& at, double tol, std::string& why);

// MergeEdge: the edge and the edges continuing it smoothly (within angleTol at the joint) along the same faces, at
// vertices no other edge meets, made one. Returns how many edges were made one (0 or 1: nothing merged); `b` is
// compacted, and `edge` is the merged edge's index afterwards.
int mergeEdge(ON_Brep& b, int& edge, double angleTol);
// MergeAllEdges: the same for every edge. Returns how many edges were made into how many (0, 0: nothing merged).
std::pair<int, int> mergeAllEdges(ON_Brep& b, double angleTol);

// JoinEdge: how two naked edges lie to each other.
struct EdgeGap {
    enum class Kind { Joinable, NotEndToEnd, TooFar } kind = Kind::TooFar;
    double gap = 0;         // the farthest a point of one is from the other, ends included
    bool reversed = false;  // they run opposite ways
};
EdgeGap measureEdges(const ON_Curve& a, const ON_Curve& b);
// The two naked edges made one: edge `ea` of `a` and edge `eb` of `b`, or of `a` itself when `b` is null. Two breps
// become one. The joined edge keeps `ea`'s curve and records the gap as its tolerance. Null with `why` when it fails.
std::unique_ptr<ON_Brep> joinEdges(const ON_Brep& a, int ea, const ON_Brep* b, int eb, std::string& why);

// How far an edge strays from its faces: the farthest a point of one of its trims, put on the trim's face, lies from
// the edge's curve.
double edgeOffFaces(const ON_Brep& b, int edge);

// RefitTrim, ReplaceEdge: the brep with the edge changed, and how far the edge strayed from its faces before and after.
struct EdgeRefit {
    std::unique_ptr<ON_Brep> brep;
    double before = 0, after = 0;
    double distance = 0;  // ReplaceEdge: how far the curve lay from the faces (also when refused for it)
};
// RefitTrim: each trim of the edge made again from the edge itself (its points pulled into the face's (u, v) and fitted
// to within a tenth of tol; exactly on a plane), its ends kept where they were so the loops stay closed, and the edge's
// curve then made from the first trim, so the edge lies on its faces. Null with `why` when it cannot be done.
EdgeRefit refitTrim(const ON_Brep& b, int edge, double tol, std::string& why);
// ReplaceEdge: the curve, pulled onto the edge's faces, takes the edge's place (trims and edge). Its ends must meet the
// edge's ends, and it must lie within `reach` of every face; on a plane the face's plane grows when the new edge runs
// past it. Null with `why` (and `distance` set when the curve lies too far) when refused.
EdgeRefit replaceEdge(const ON_Brep& b, int edge, const ON_Curve& curve, double tol, double reach, std::string& why);

// RemoveAllNakedMicroEdges: in each brep, every naked edge shorter than `length` made one with a naked edge it meets
// (the one continuing it most smoothly). The edges that took one in are then joined to a naked edge lying within
// `length` of them, in the same brep or another of `in` (the two becoming one: absorbedInto). `out[i]` is the changed
// brep i (null when unchanged or absorbed).
struct MicroEdgesResult {
    std::vector<std::unique_ptr<ON_Brep>> out;
    std::vector<int> absorbedInto;  // -1, or the brep it was joined into
    int removed = 0;  // micro edges made one with a neighbour
    int kept = 0;     // micro edges that could not be (no naked edge meets them)
    int joined = 0;   // edges joined afterwards
};
MicroEdgesResult removeNakedMicroEdges(const std::vector<const ON_Brep*>& in, double length, double tol);

}  // namespace dn
