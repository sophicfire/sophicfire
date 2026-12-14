// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 34B (docs/commands/ai_freeform.md; the node batch's leftover, node_editor_gh.md N-G1 "还没做到"): 300 Voronoi
// cells mapped onto a curved four-point surface go straight into Surface Split (no Pull Curve) and cut it: one piece
// with 300 holes and the 300 cells, the areas adding up.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/SurfaceTools.h"
#include "core/nodes/DataTree.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;

namespace {

struct Session {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    Session() { ctx.model = &model; }
    void run() { ev.runAll(ctx); }
    const NodeState& st(NodeId id) const { return *g.state(id); }
};

Data nums(std::initializer_list<double> v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

// As tests/test_node_g1.cpp's mappedCells: `cells` Voronoi cells of a 40 x 40 square, scaled 0.6 about their centres,
// mapped onto a curved four-point surface, into Surface Split.
NodeId mappedCells(Session& s, int cells, NodeId& srfOut, NodeId& mapOut)
{
    const NodeId rect = s.g.add("curve.rect");
    s.g.setValue(rect, "X Size", nums({40}));
    s.g.setValue(rect, "Y Size", nums({40}));
    const NodeId pop = s.g.add("pop.2d");
    s.g.setValue(pop, "Count", {Value::integer(cells)});
    s.g.setValue(pop, "Seed", {Value::integer(7)});
    s.g.connect(rect, "Rectangle", pop, "Region");
    const NodeId vor = s.g.add("mesh.voronoi");
    s.g.connect(pop, "Population", vor, "Points");
    s.g.connect(rect, "Rectangle", vor, "Boundary");
    const NodeId pc = s.g.add("curve.polygon.center");
    s.g.connect(vor, "Cells", pc, "Polyline");
    const NodeId sc = s.g.add("xf.scale");
    s.g.connect(vor, "Cells", sc, "Geometry");
    s.g.connect(pc, "Area Center", sc, "Center");
    s.g.setValue(sc, "Factor", nums({0.6}));
    const NodeId fb = s.g.add("flat.bounds");
    s.g.connect(rect, "Rectangle", fb, "Geometry");
    const NodeId srf = s.g.add("sf.four_point");
    s.g.setValue(srf, "A", {Value::point(ON_3dPoint(0, 0, 0))});
    s.g.setValue(srf, "B", {Value::point(ON_3dPoint(60, 0, 25))});
    s.g.setValue(srf, "C", {Value::point(ON_3dPoint(60, 60, 0))});
    s.g.setValue(srf, "D", {Value::point(ON_3dPoint(0, 60, 25))});
    const NodeId map = s.g.add("morph.maptosrf");
    s.g.connect(sc, "Geometry", map, "Curve");
    s.g.connect(fb, "Box", map, "Source");
    s.g.connect(srf, "Surface", map, "Target");
    const NodeId split = s.g.add("x.surface_split");
    s.g.connect(srf, "Surface", split, "Surface");
    s.g.connect(map, "Curve", split, "Curves");
    srfOut = srf;
    mapOut = map;
    return split;
}

double areaOf(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    return b ? dn::brepArea(*b).value : 0;
}

}  // namespace

TEST(freeform_split_300_mapped_cells_without_pull_curve)
{
    for (int cells : {30, 300}) {
        Session s;
        NodeId srf = 0, map = 0;
        const NodeId split = mappedCells(s, cells, srf, map);
        const auto t0 = std::chrono::steady_clock::now();
        s.run();
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const NodeState& st = s.st(split);
        for (const std::string& w : st.warnings) std::printf("  warning: %s\n", w.c_str());
        if (!st.error.empty()) std::printf("  error: %s\n", st.error.c_str());
        const size_t pieces = st.outputs.empty() ? 0 : st.outputs[0].size();
        const size_t curves = s.st(map).outputs.empty() ? 0 : s.st(map).outputs[0].size();
        double area = 0, whole = 0;
        if (pieces)
            for (const Value& v : st.outputs[0]) area += v.asGeometry() ? areaOf(v.asGeometry()->get()) : 0;
        const NodeState& sst = s.st(srf);
        if (!sst.outputs.empty() && sst.outputs[0].size())
            for (const Value& v : sst.outputs[0]) whole += v.asGeometry() ? areaOf(v.asGeometry()->get()) : 0;
        std::printf("  %d cells (%zu mapped curves): %zu pieces in %.2f s, areas %.4f of %.4f\n", cells, curves, pieces, took, area, whole);
        CHECK(st.error.empty());
        CHECK(curves == size_t(cells));
        CHECK(pieces == curves + 1);
        CHECK(whole > 0 && std::abs(area - whole) < 1e-3 * whole);
        CHECK(took < testing::loadScaled(30));
    }
}

// The Building Panels node (facade.panels): a warped four-point surface in 6 x 4 flat quads with a joint; the count,
// the most warp and the types come out beside the panels.
TEST(freeform_node_building_panels)
{
    Session s;
    const NodeId srf = s.g.add("sf.four_point");
    s.g.setValue(srf, "A", {Value::point(ON_3dPoint(0, 0, 0))});
    s.g.setValue(srf, "B", {Value::point(ON_3dPoint(6000, 0, 600))});
    s.g.setValue(srf, "C", {Value::point(ON_3dPoint(6000, 4000, 0))});
    s.g.setValue(srf, "D", {Value::point(ON_3dPoint(0, 4000, 600))});
    const NodeId p = s.g.add("facade.panels");
    CHECK(s.g.connect(srf, "Surface", p, "Surface"));
    s.g.setValue(p, "U Count", {Value::integer(6)});
    s.g.setValue(p, "V Count", {Value::integer(4)});
    s.g.setValue(p, "Gap", nums({10}));
    s.run();
    const NodeState& st = s.st(p);
    for (const std::string& w : st.warnings) std::printf("  warning: %s\n", w.c_str());
    CHECK(st.error.empty());
    auto first = [&](size_t o) { return st.outputs.size() > o && !st.outputs[o].empty() ? st.outputs[o][0] : Value(); };
    CHECK(st.outputs.size() == 7 && st.outputs[0].size() == 24 && st.outputs[1].size() == 24);
    CHECK(first(4).asInteger() && *first(4).asInteger() == 24);
    CHECK(first(5).asNumber() && *first(5).asNumber() > 0);
    CHECK(first(6).asInteger() && *first(6).asInteger() >= 1 && *first(6).asInteger() <= 24);
}
