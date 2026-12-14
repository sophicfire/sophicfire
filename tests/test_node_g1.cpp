// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-G1 (docs/commands/node_editor_gh.md, "修正轮（N-G）"): node safety and answers. Path Mapper's item index outside
// the list leaves that item out instead of failing the node; a point typed into a Plane input is the world XY plane
// there; a plane's text shows its X axis; the same error on many runs is one warning; a grafted input meeting a whole
// list is a note; one big object taken apart is refused before it is made, with advice for one object; Hard anchors
// under pressure hold point by point (what grows past them is the bulge); Surface Split gives up at the limits.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/nodes/DataTree.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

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
    size_t count(NodeId id, size_t o = 0) const
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o].size() : 0;
    }
};

struct KeepLimits {
    RunLimits was = runLimits();
    ~KeepLimits()
    {
        RunLimits def;
        setRunLimits(def);
        setRunLimits(was);
    }
};

Data nums(std::initializer_list<double> v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

std::string shape(const Tree& t)
{
    std::string s;
    for (const Branch& b : t.branches) s += (s.empty() ? "" : " ") + pathText(b.path) + ":" + std::to_string(b.items.size());
    return s;
}

}  // namespace

TEST(node_g1_path_mapper_index_outside_the_list)
{
    Tree t;
    t.at({0, 0}) = nums({1, 2, 3, 4});
    t.at({0, 1}) = nums({5, 6});
    Tree out;
    std::string why;
    int left = -1;
    // (i-1): the first item of each branch falls below 0 and is left out; the rest move down one.
    CHECK(mapPaths(t, "{a;b}(i)", "{a;b}(i-1)", out, &why, &left));
    CHECK(shape(out) == "{0;0}:3 {0;1}:1" && left == 0);  // card NODEGAP: below 0 is not counted
    CHECK(out.branches[0].items[0].asNumber() && *out.branches[0].items[0].asNumber() == 2);
    // The node: no error, the items mapped; card NODEGAP: items shifted below 0 are left out quietly (no warning).
    Session s;
    const NodeId n = s.g.add("number");
    s.g.setValue(n, "Value", nums({1, 2, 3, 4, 5}));
    const NodeId pm = s.g.add("tree.pathmapper");
    CHECK(s.g.connect(n, "Value", pm, "Tree"));
    s.g.setValue(pm, "Source", {Value::text("{a}(i)")});
    s.g.setValue(pm, "Target", {Value::text("{a}(i-1)")});
    s.run();
    CHECK(s.st(pm).error.empty());
    CHECK(s.count(pm) == 4);
    CHECK(s.st(pm).warnings.empty());
    // A target that cannot be read still fails the node.
    s.g.setValue(pm, "Target", {Value::text("{a}(j-1)")});
    s.run();
    CHECK(!s.st(pm).error.empty());
}

TEST(node_g1_point_typed_into_a_plane)
{
    // "30,0,0" typed where a plane is wanted: the world XY plane at that point.
    const auto v = convert(Value::text("30,0,0"), Type::Plane);
    CHECK(v && v->asPlane());
    if (v && v->asPlane()) {
        const ON_Plane& p = *v->asPlane();
        CHECK(p.origin.DistanceTo(ON_3dPoint(30, 0, 0)) < 1e-12);
        CHECK((p.xaxis - ON_3dVector::XAxis).Length() < 1e-12 && (p.zaxis - ON_3dVector::ZAxis).Length() < 1e-12);
    }
    CHECK(convert(Value::text("30,5"), Type::Plane).has_value());
    CHECK(!convert(Value::text("thirty"), Type::Plane).has_value());
    // A plane's text shows its X axis, so a turn shows; and it reads back.
    ON_Plane turned = ON_Plane::World_xy;
    turned.Rotate(ON_PI / 2, ON_3dVector::ZAxis);
    const std::string text = toText(Value::plane(turned));
    CHECK(text == "O(0,0,0) X(0,1,0) Z(0,0,1)");
    const auto back = convert(Value::text(text), Type::Plane);
    CHECK(back && back->asPlane() && (back->asPlane()->xaxis - ON_3dVector::YAxis).Length() < 1e-12);
    // Through the graph: a circle on plane "30,0,0".
    Session s;
    const NodeId c = s.g.add("crv.circle");
    CHECK(s.g.setValue(c, "Plane", {*v}));
    s.g.setValue(c, "Radius", nums({5}));
    s.run();
    CHECK(s.st(c).error.empty() && s.count(c) == 1);
    if (s.count(c) == 1) {
        const ON_BoundingBox bb = (*s.st(c).outputs[0][0].asGeometry())->BoundingBox();
        CHECK(std::abs(bb.Center().x - 30) < 1e-9);
    }
}

TEST(node_g1_repeated_warnings_merged)
{
    // 121 radii, 120 of them 0: one warning with how many runs and which, not 120 lines.
    Session s;
    const NodeId r = s.g.add("number");
    Data radii(120, Value::number(0));
    radii.push_back(Value::number(2));
    s.g.setValue(r, "Value", radii);
    const NodeId c = s.g.add("crv.circle");
    CHECK(s.g.connect(r, "Value", c, "Radius"));
    s.run();
    const NodeState& st = s.st(c);
    CHECK(st.error.empty());
    size_t lines = 0;
    std::string merged;
    for (const std::string& w : st.warnings) {
        if (w.find("Radius must be more than zero") != std::string::npos) ++lines, merged = w;
    }
    for (const std::string& w : st.warnings) std::printf("  warning: %s\n", w.c_str());
    CHECK(lines == 1);
    CHECK(merged.find("120 of 121 runs: Radius must be more than zero. (items 1, 2, 3, 4, 5, 6 ...)") == 0);
    // One run failing: as before.
    Session one;
    const NodeId r1 = one.g.add("number");
    one.g.setValue(r1, "Value", nums({0, 3}));
    const NodeId c1 = one.g.add("crv.circle");
    CHECK(one.g.connect(r1, "Value", c1, "Radius"));
    one.run();
    CHECK(!one.st(c1).warnings.empty() && one.st(c1).warnings[0] == "Item 1: Radius must be more than zero.");
}

TEST(node_g1_one_big_object_refused_before_it_is_made)
{
    KeepLimits keep;
    RunLimits l;
    l.runs = 1000;  // values: 10,000
    setRunLimits(l);
    Session s;
    // A 60 x 60 mesh plane: 3,721 points, 3,600 faces → 11,042 values from one mesh.
    const NodeId m = s.g.add("mesh.plane");
    s.g.setValue(m, "Width Count", {Value::integer(60)});
    s.g.setValue(m, "Height Count", {Value::integer(60)});
    const NodeId d = s.g.add("mesh.deconstruct");
    CHECK(s.g.connect(m, "Mesh", d, "Mesh"));
    s.run();
    const std::string& e = s.st(d).error;
    std::printf("  %s\n", e.c_str());
    CHECK(e.find("would make 11042 values") != std::string::npos);
    CHECK(e.find("grafting or flattening does not help") != std::string::npos);
    CHECK(e.find("Graft the input") == std::string::npos);
    CHECK(s.count(d) == 0);  // refused inside its one run, before making anything
    // Smaller, it computes.
    s.g.setValue(m, "Width Count", {Value::integer(20)});
    s.g.setValue(m, "Height Count", {Value::integer(20)});
    s.run();
    CHECK(s.st(d).error.empty() && s.count(d) == 441);
}

TEST(node_g1_values_limit_advice_by_case)
{
    KeepLimits keep;
    RunLimits l;
    l.runs = 100;  // values: 1,000
    setRunLimits(l);
    Session s;
    // One run making 2,000 numbers (a series): one object's advice.
    const NodeId one = s.g.add("list.series");
    s.g.setValue(one, "Count", nums({2000}));
    s.run();
    CHECK(s.st(one).error.find("grafting or flattening does not help") != std::string::npos);
    // Twenty runs of 60 each: the usual advice (graft, flatten).
    const NodeId counts = s.g.add("number");
    s.g.setValue(counts, "Value", Data(20, Value::number(60)));
    const NodeId many = s.g.add("list.series");
    CHECK(s.g.connect(counts, "Value", many, "Count"));
    s.run();
    CHECK(s.st(many).error.find("Stopped after") == 0);
    CHECK(s.st(many).error.find("Graft the input") != std::string::npos);
}

TEST(node_g1_hard_anchors_under_pressure_hold)
{
    // cmp_B 6-8 / 6b-9: a 100 × 100 plate (Boundary → Mesh Brep → Triangle Split 2: 32 faces, 16 points on its edge), Mesh
    // Springs keeping lengths (Factor -1), Hard anchors on the naked points, Pressure 0.02. Its box came out 108.86 wide.
    Session s;
    const NodeId rect = s.g.add("curve.rect");
    s.g.setValue(rect, "X Size", nums({100}));
    s.g.setValue(rect, "Y Size", nums({100}));
    const NodeId srf = s.g.add("sf.boundary");
    CHECK(s.g.connect(rect, "Rectangle", srf, "Curves"));
    const NodeId mb = s.g.add("mesh.from_brep");
    CHECK(s.g.connect(srf, "Surfaces", mb, "Geometry"));
    const NodeId split = s.g.add("mesh.triangle_split");
    CHECK(s.g.connect(mb, "Mesh", split, "Mesh"));
    s.g.setValue(split, "Level", {Value::integer(2)});
    const NodeId sp = s.g.add("phys.meshsprings");
    CHECK(s.g.connect(split, "Mesh", sp, "Mesh"));
    s.g.setValue(sp, "Factor", nums({-1}));
    const NodeId an = s.g.add("phys.anchor");
    CHECK(s.g.connect(sp, "Naked", an, "Point"));
    s.g.setValue(an, "Hard", {Value::boolean(true)});
    const NodeId pr = s.g.add("phys.pressure");
    CHECK(s.g.connect(split, "Mesh", pr, "Mesh"));
    s.g.setValue(pr, "Pressure", nums({0.02}));
    const NodeId sol = s.g.add("phys.solver");
    CHECK(s.g.connect(sp, "Goals", sol, "Goals"));
    CHECK(s.g.connect(an, "Goal", sol, "Goals 2"));
    CHECK(s.g.connect(pr, "Goals", sol, "Goals 3"));
    s.run();
    CHECK(s.st(sol).error.empty() && s.count(sol) == 1);
    CHECK(s.count(split) == 1 && s.count(sp, 2) == 16);
    if (s.count(sol) != 1 || s.count(split) != 1) return;
    const auto* before = ON_Mesh::Cast(s.st(split).outputs[0][0].asGeometry()->get());
    const auto* after = ON_Mesh::Cast(s.st(sol).outputs[0][0].asGeometry()->get());
    CHECK(before && after && before->VertexCount() == after->VertexCount());
    if (!before || !after) return;
    // Point by point: every naked point where it was; the box grows past the edge from points inside it.
    double edgeMoved = 0, out = 0;
    int edge = 0;
    for (int i = 0; i < before->VertexCount(); ++i) {
        const ON_3dPoint p = before->Vertex(i), q = after->Vertex(i);
        const bool onEdge = std::abs(std::abs(p.x) - 50) < 1e-6 || std::abs(std::abs(p.y) - 50) < 1e-6;
        if (onEdge) ++edge, edgeMoved = std::max(edgeMoved, p.DistanceTo(q));
        else out = std::max({out, std::abs(q.x) - 50, std::abs(q.y) - 50});
    }
    const ON_BoundingBox bb = after->BoundingBox();
    std::printf("  plate: %d edge points, moved at most %g; inside points reach %g past the edge; box %g x %g x %g\n", edge, edgeMoved, out,
                bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y, bb.m_max.z - bb.m_min.z);
    CHECK(edge == 16);
    CHECK(edgeMoved < 1e-9);
    CHECK(out > 3);  // the bulge overhangs the held edge: that is the 108.86
}

namespace {

// 2-6 in small: `cells` Voronoi cells of a 40 × 40 square, scaled 0.6 about their centres, mapped onto a curved
// four-point surface (Map to Surface moves their corners onto it; their straight sides cut under the bulge), straight
// into Surface Split (no Pull Curve).
NodeId mappedCells(Session& s, int cells, NodeId* mapped = nullptr)
{
    const NodeId rect = s.g.add("curve.rect");
    s.g.setValue(rect, "X Size", nums({40}));
    s.g.setValue(rect, "Y Size", nums({40}));
    const NodeId pop = s.g.add("pop.2d");
    s.g.setValue(pop, "Count", {Value::integer(cells)});
    s.g.setValue(pop, "Seed", {Value::integer(7)});
    CHECK(s.g.connect(rect, "Rectangle", pop, "Region"));
    const NodeId vor = s.g.add("mesh.voronoi");
    CHECK(s.g.connect(pop, "Population", vor, "Points"));
    CHECK(s.g.connect(rect, "Rectangle", vor, "Boundary"));
    const NodeId pc = s.g.add("curve.polygon.center");
    CHECK(s.g.connect(vor, "Cells", pc, "Polyline"));
    const NodeId sc = s.g.add("xf.scale");
    CHECK(s.g.connect(vor, "Cells", sc, "Geometry"));
    CHECK(s.g.connect(pc, "Area Center", sc, "Center"));
    s.g.setValue(sc, "Factor", nums({0.6}));
    const NodeId fb = s.g.add("flat.bounds");
    CHECK(s.g.connect(rect, "Rectangle", fb, "Geometry"));
    const NodeId srf = s.g.add("sf.four_point");
    s.g.setValue(srf, "A", {Value::point(ON_3dPoint(0, 0, 0))});
    s.g.setValue(srf, "B", {Value::point(ON_3dPoint(60, 0, 25))});
    s.g.setValue(srf, "C", {Value::point(ON_3dPoint(60, 60, 0))});
    s.g.setValue(srf, "D", {Value::point(ON_3dPoint(0, 60, 25))});
    const NodeId map = s.g.add("morph.maptosrf");
    CHECK(s.g.connect(sc, "Geometry", map, "Curve"));
    CHECK(s.g.connect(fb, "Box", map, "Source"));
    CHECK(s.g.connect(srf, "Surface", map, "Target"));
    const NodeId split = s.g.add("x.surface_split");
    CHECK(s.g.connect(srf, "Surface", split, "Surface"));
    CHECK(s.g.connect(map, "Curve", split, "Curves"));
    if (mapped) *mapped = map;
    return split;
}

}  // namespace

TEST(node_g1_surface_split_map_to_surface_without_pull)
{
    Session s;
    const NodeId split = mappedCells(s, 6);
    s.run();
    for (const std::string& w : s.st(split).warnings) std::printf("  split warning: %s\n", w.c_str());
    CHECK(s.st(split).error.empty());
    CHECK(s.count(split) == 7);  // the surface with 6 holes, and the 6 cells
}

TEST(node_g1_surface_split_gives_up_at_the_time_limit)
{
    KeepLimits keep;
    Session s;
    NodeId map = 0;
    const NodeId split = mappedCells(s, 80, &map);
    // Card 75D: the nodes before the split computed first, under the usual limits: with 0.01 s for every node, a loaded
    // machine stopped Map to Surface (or the Voronoi) instead, and the split never got to its own limit. Then only the
    // split runs, under 0.01 s.
    CHECK(s.g.disconnect(split, "Curves"));
    s.run();
    CHECK(s.st(map).error.empty() && s.count(map) == 80);
    RunLimits l;
    l.seconds = 0.01;
    setRunLimits(l);
    CHECK(s.g.connect(map, "Curve", split, "Curves"));
    const auto t0 = std::chrono::steady_clock::now();
    s.run();
    CHECK(s.st(map).error.empty() && s.count(map) == 80);  // not run again
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  split of 80 cells, 0.01 s limit: %.2f s, %s\n", took, s.st(split).error.c_str());
    CHECK(s.st(split).error.find("the time limit for one node") != std::string::npos);
    CHECK(s.count(split) == 0);
}

