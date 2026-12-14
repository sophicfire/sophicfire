// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 47C (docs/commands/tracery.md section 14): trimmed tracery bars. 47A's bar products are plain concentric offsets
// that cross where foils meet each other and the ring. Here the bars are worked out from the centre lines (the
// skeleton) as regions:
//   1. the centre lines (arcs, circles, segments) are cut at every crossing and touching point into a planar arrangement
//      (touching circles meet at one point; at a point where curves leave in one direction the more curved one turns
//      first), and its faces are traced;
//   2. every bounded face is an opening: its boundary is moved in by half the bar width, each arc to its concentric
//      circle, each segment parallel, and neighbours joined where they meet (the classic tracery mitre: foils and the
//      ring meet in sharp points, cusps come to a point where the eyes touch); an edge used up by the move is dropped and
//      its neighbours joined instead; where two moved edges do not meet (a centre line ending inside a face) a round end
//      of radius half the bar joins them; an opening used up entirely is left out;
//   3. the outside face's boundary moved out by half the bar is the frame's outer edge.
// The bars are the frame's outer edge less the openings: closed regions of exact arcs and lines. Moulding layers move
// the openings' boundaries in by less (w/2, w/2 - a, ... with a = w/(2·layers)), and the extrusion steps them: the
// widest bar lowest, the core tallest.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Tracery.h"

namespace dn::tracery {

// A closed loop of arcs and segments (ProductCurve pieces end to end, in order). Openings run counter-clockwise, the
// frame's outer edge too; islands (bar left inside an opening) clockwise.
struct BarLoop {
    std::vector<ProductCurve> edges;
    double area = 0;  // signed
};

struct BarRegions {
    std::vector<BarLoop> outer;                  // the frame's outer edge (one loop per separate frame)
    std::vector<std::vector<BarLoop>> openings;  // per moulding layer (0: the full bar width): the openings and islands
    int faces = 0;                               // bounded faces of the arrangement
    int vanished = 0;                            // openings too small for the bar (layer 0)
    std::string why;                             // set when nothing could be made
    bool ok() const { return why.empty() && !outer.empty(); }
};

// The bar regions of centre lines `skeleton` (the curves of a graph's products, their offsets left out) for bars `bar`
// wide in `layers` moulding layers.
BarRegions trimBars(const std::vector<ProductCurve>& skeleton, double bar, int layers);

// The skeleton of an evaluated graph: the centre lines of every product that is not construction (c_...).
std::vector<ProductCurve> skeletonOf(const Evaluation& e);

// A loop as one closed curve in 3D on the graph's plane (exact arcs and lines).
std::unique_ptr<ON_Curve> loopCurve(const Graph& g, const BarLoop& loop);
// Points along a loop in the plane (arcs every few degrees), for drawing and testing.
std::vector<Vec2> loopPoints(const BarLoop& loop, double degreesPerStep = 3);
// Whether a loop crosses itself (its sampled outline).
bool loopSelfCrosses(const BarLoop& loop);

// The bars as a Brep on the graph's plane: flat (depth 0: the region's faces, one per moulding band), or a closed
// solid `depth` thick along the plane's normal, stepped when there are layers. Null with `why` when it cannot be made.
std::unique_ptr<ON_Brep> barsBrep(const Graph& g, const BarRegions& r, double depth, double tol, std::string& why);

// The bar regions drawn as SVG (filled bars over the construction drawing's colours), `size` pixels wide.
std::string barsSvg(const Graph& g, const Evaluation& e, const BarRegions& r, int size = 800, bool construction = true);

// ---- card 47D (docs/commands/tracery.md section 15): pattern fields, cut and mapped

// Bars with a width of their own for every centre line (`halfWidths`, one each, all above 0): a frame wider than the
// bars, or bars that taper (Fade). Where a centre line runs on into one of another width the edge steps straight across.
BarRegions trimBars(const std::vector<ProductCurve>& skeleton, const std::vector<double>& halfWidths, int layers);

// The bars as a Brep from closed curves (any curves in the plane: exact loops, or loops a map has bent): flat, or
// extruded `depth` along the plane's normal, stepped by the layers (openings[k]: layer k's opening curves).
std::unique_ptr<ON_Brep> barsBrepFromCurves(const ON_Plane& plane, const std::vector<const ON_Curve*>& outer,
                                            const std::vector<std::vector<const ON_Curve*>>& openings, double depth, double tol, std::string& why);

// Whether a point lies inside a closed loop (exact arcs and segments), and its distance to a curve.
bool pointInLoop(const BarLoop& loop, Vec2 p);
double distanceToCurve(const ProductCurve& c, Vec2 p);

// The curves cut at every point where they cross or touch one another: the pieces between, each with the index of the
// curve it is part of (a curve given twice: the first). Arcs run counter-clockwise.
std::vector<std::pair<ProductCurve, int>> splitCurves(const std::vector<ProductCurve>& curves);

// A region (the points inside an odd number of `solid`'s loops: an outer edge, its openings, islands in them) split by
// the `cuts` curves into faces; the faces kept are those `keep` says yes to (a point inside each). Each face: its outer
// loop (counter-clockwise) and its holes.
struct RegionFace {
    BarLoop outer;
    std::vector<BarLoop> holes;
};
std::vector<RegionFace> splitRegion(const std::vector<BarLoop>& solid, const std::vector<ProductCurve>& cuts,
                                    const std::function<bool(Vec2)>& keep, std::string* why = nullptr);

}  // namespace dn::tracery
