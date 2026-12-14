// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-B of docs/commands/node_editor_gh.md (数据树和 Grasshopper 一样好用): each run's list in a branch of its own,
// empty items where a run could not compute, modifiers in order, Path Mapper arithmetic, values typed with ';' inside
// brackets, points typed where geometry is wanted, and graphs saved before version 3 computing what they did.
#include <cmath>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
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
    Tree tree(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        return s && o < s->trees.size() ? s->trees[o] : Tree{};
    }
};

std::string shape(const Tree& t)
{
    std::string s;
    for (const Branch& b : t.branches) s += (s.empty() ? "" : " ") + pathText(b.path) + ":" + std::to_string(b.items.size());
    return s;
}

Data nums(std::initializer_list<double> v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

bool warned(const NodeState* s, const char* words)
{
    if (!s) return false;
    for (const std::string& w : s->warnings)
        if (w.find(words) != std::string::npos) return true;
    return false;
}

// `count` circles of radius 1, 2, ... (one list {0}).
NodeId circles(Session& s, int count)
{
    const NodeId r = s.g.add("list.series"), c = s.g.add("crv.circle");
    s.g.setValue(r, "Start", nums({1}));
    s.g.setValue(r, "Count", {Value::integer(count)});
    s.g.connect(r, "Series", c, "Radius");
    return c;
}

// `count` open lines from the origin to (1,0,0), (2,0,0) ... (one list {0}).
NodeId lines(Session& s, int count)
{
    const NodeId r = s.g.add("list.series"), p = s.g.add("point"), l = s.g.add("crv.line");
    s.g.setValue(r, "Start", nums({1}));
    s.g.setValue(r, "Count", {Value::integer(count)});
    s.g.connect(r, "Series", p, "X");
    s.g.connect(p, "Point", l, "End");
    return l;
}

}  // namespace

TEST(runs_1_divide_six_curves_six_branches)
{
    // Acceptance row 4: 6 curves divided into 5 parts -> 6 branches of 6 points.
    Session s;
    const NodeId c = lines(s, 6), d = s.g.add("crv.divide");
    s.g.setValue(d, "Count", {Value::integer(5)});
    s.g.connect(c, "Line", d, "Curve");
    s.run();
    CHECK(s.g.state(d)->error.empty());
    CHECK(shape(s.tree(d)) == "{0;0}:6 {0;1}:6 {0;2}:6 {0;3}:6 {0;4}:6 {0;5}:6");
    // Branch k's points lie on line k (its end at x = k + 1).
    const Tree t = s.tree(d);
    for (size_t b = 0; b < t.branches.size(); ++b) {
        const ON_3dPoint* p = t.branches[b].items[5].asPoint();
        CHECK(p && std::abs(p->x - double(b + 1)) < 1e-9);
    }
    // The other list outputs follow; flattened, the points are as before (36, curve after curve).
    CHECK(shape(s.tree(d, 2)) == shape(t) && s.g.state(d)->outputs[0].size() == 36);
    // Closed curves: 5 points each, still a branch per curve.
    Session cs;
    const NodeId cc = circles(cs, 6), cd = cs.g.add("crv.divide");
    cs.g.setValue(cd, "Count", {Value::integer(5)});
    cs.g.connect(cc, "Circle", cd, "Curve");
    cs.run();
    CHECK(shape(cs.tree(cd)) == "{0;0}:5 {0;1}:5 {0;2}:5 {0;3}:5 {0;4}:5 {0;5}:5");
    // One curve: one run in the branch, no extra index.
    Session one;
    const NodeId c1 = lines(one, 1), d1 = one.g.add("crv.divide");
    one.g.setValue(d1, "Count", {Value::integer(5)});
    one.g.connect(c1, "Line", d1, "Curve");
    one.run();
    CHECK(shape(one.tree(d1)) == "{0}:6");
    // Already in branches (grafted curves): each run's list goes under its branch's path.
    s.g.setModifiers(d, false, "Curve", ModGraft);
    s.run();
    CHECK(shape(s.tree(d)) == "{0;0}:6 {0;1}:6 {0;2}:6 {0;3}:6 {0;4}:6 {0;5}:6");
    // A node that gives one item a run keeps one list (Curve Length of the 6 lines).
    const NodeId len = s.g.add("crv.length");
    s.g.connect(c, "Line", len, "Curve");
    s.run();
    CHECK(shape(s.tree(len)) == "{0}:6");
}

TEST(runs_2_control_points_explode_divide_surface)
{
    Session s;
    const NodeId c = circles(s, 3);
    const NodeId cp = s.g.add("curve.cpoints"), ex = s.g.add("curve.explode");
    s.g.connect(c, "Circle", cp, "Curve");
    s.g.connect(c, "Circle", ex, "Curve");
    s.run();
    // A circle's NURBS form has 9 control points: a branch per curve, not one list of 27.
    CHECK(shape(s.tree(cp)) == "{0;0}:9 {0;1}:9 {0;2}:9");
    CHECK(s.tree(ex).branches.size() == 3 && s.tree(ex).branches[2].path == Path({0, 2}));
    // Divide Surface: a branch per U column (V Count + 1 points each, v running along it).
    const NodeId pl = s.g.add("srf.plane"), dv = s.g.add("srf.divide");
    s.g.setValue(pl, "Width", nums({4}));
    s.g.setValue(pl, "Height", nums({2}));
    s.g.setValue(dv, "U Count", {Value::integer(4)});
    s.g.setValue(dv, "V Count", {Value::integer(2)});
    s.g.connect(pl, "Surface", dv, "Surface");
    s.run();
    CHECK(s.g.state(dv)->error.empty());
    CHECK(shape(s.tree(dv)) == "{0;0}:3 {0;1}:3 {0;2}:3 {0;3}:3 {0;4}:3");
    const Tree u = s.tree(dv, 2), v = s.tree(dv, 3);
    CHECK(u.branches[1].items[0].asNumber() && *u.branches[1].items[2].asNumber() == 0.25);  // one u along a column
    CHECK(*v.branches[1].items[2].asNumber() == 1.0 && *v.branches[3].items[1].asNumber() == 0.5);
}

TEST(runs_3_empty_items_keep_their_place)
{
    // Polygon Center's Area Center needs a closed polyline: the open ones leave an empty item, not a gap.
    Session s;
    const NodeId ln = lines(s, 3), poly = s.g.add("curve.polygon"), all = s.g.add("tree.merge");  // 3 open lines
    s.g.setValue(poly, "Radius", nums({2, 3}));  // 2 polygons: closed
    s.g.connect(ln, "Line", all, "A");
    s.g.connect(poly, "Polygon", all, "B");
    const NodeId pc = s.g.add("curve.polygon.center");
    s.g.connect(all, "Tree", pc, "Polyline");
    s.run();
    const NodeState* st = s.g.state(pc);
    CHECK(st->error.empty());
    CHECK(shape(s.tree(pc, 0)) == "{0}:5" && shape(s.tree(pc, 2)) == "{0}:5");
    const Data& area = st->outputs[2];
    CHECK(area.size() == 5 && area[0].empty() && area[2].empty() && area[3].asPoint() && area[4].asPoint());
    CHECK(warned(st, "3 of 5 runs gave nothing"));
    // Downstream an empty item gives an empty item (the place is kept), and the node does not fail.
    const NodeId pt = s.g.add("vec.deconstruct");
    s.g.connect(pc, "Area Center", pt, "Point");
    s.run();
    const NodeState* ds = s.g.state(pt);
    CHECK(ds && ds->error.empty() && ds->outputs[0].size() == 5 && ds->outputs[0][1].empty() && ds->outputs[0][4].asNumber());
    // A node that fails on one item leaves an empty item there too (Curve Length given a point among three lines).
    const NodeId mix = s.g.add("tree.merge"), len = s.g.add("crv.length");
    s.g.connect(ln, "Line", mix, "A");
    s.g.setValue(mix, "B", {Value::geometry(std::make_shared<ON_Point>(ON_3dPoint(1, 2, 3)))});
    s.g.connect(mix, "Tree", len, "Curve");
    s.run();
    const NodeState* ls = s.g.state(len);
    CHECK(ls->outputs[0].size() == 4 && ls->outputs[0][3].empty() && ls->outputs[0][2].asNumber() && !ls->warnings.empty());
}

TEST(runs_4_modifiers_in_order_and_hints)
{
    Session s;
    const NodeId r = s.g.add("list.series"), pt = s.g.add("point");
    s.g.setValue(r, "Count", {Value::integer(4)});
    s.g.connect(r, "Series", pt, "X");
    s.g.setModifiers(pt, false, "X", modifiersFromWords({"flatten", "graft"}));
    s.run();
    CHECK(shape(s.tree(pt)) == "{0;0}:1 {0;1}:1 {0;2}:1 {0;3}:1");
    // Two lists of different lengths: paired item by item, and the node says how to take each against all.
    const NodeId a = s.g.add("list.series"), b = s.g.add("list.series"), dist = s.g.add("point");
    s.g.setValue(a, "Count", {Value::integer(5)});
    s.g.setValue(b, "Count", {Value::integer(3)});
    s.g.connect(a, "Series", dist, "X");
    s.g.connect(b, "Series", dist, "Y");
    s.run();
    CHECK(warned(s.g.state(dist), "Graft X"));
    // X grafted here against a plain list: each against all, as asked; card N-G1: a note, not a warning.
    s.g.setModifiers(dist, false, "X", ModGraft);
    s.run();
    CHECK(!warned(s.g.state(dist), "Flatten X"));
    CHECK(s.g.state(dist)->notes.size() == 1 && s.g.state(dist)->notes[0].find("X is grafted: each of its 5 branches meets all 3 items of Y") == 0);
}

TEST(runs_5_path_mapper_arithmetic)
{
    Tree t;
    t.at({0, 0}) = nums({1, 2, 3, 4});
    t.at({0, 1}) = nums({5, 6});
    Tree out;
    std::string why;
    CHECK(mapPaths(t, "{a;b}", "{a;b-1}", out, &why) && shape(out) == "{0;-1}:4 {0;0}:2");
    CHECK(mapPaths(t, "{A;B;C;D}", "{A;D-1}", out, &why));  // nothing matches 4 parts: kept as is
    CHECK(shape(out) == "{0;0}:4 {0;1}:2");
    CHECK(mapPaths(t, "{a;b}(i)", "{b;i/2}", out, &why) && shape(out) == "{0;0}:2 {0;1}:2 {1;0}:2");
    CHECK(mapPaths(t, "{a;b}(i)", "{a;(b*10+i)%3}", out, &why) && shape(out) == "{0;0}:2 {0;1}:2 {0;2}:2");
    // An item index in the target places items: (i+1) leaves place 0 empty.
    CHECK(mapPaths(t, "{a;b}(i)", "{a;b}(i+1)", out, &why) && shape(out) == "{0;0}:5 {0;1}:3" && out.branches[0].items[0].empty());
    // Mistakes: a letter the source lacks, a division by zero, a source part that counts.
    CHECK(!mapPaths(t, "{a;b}", "{a;c-1}", out, &why) && why.find("\"c\"") != std::string::npos);
    CHECK(!mapPaths(t, "{a;b}", "{a;b/0}", out, &why) && !why.empty());
    CHECK(!mapPaths(t, "{a;b+1}", "{a}", out, &why));
    // The old forms still read: {a}(i) -> {i;a}, {a} -> {a+10}.
    Tree g;
    g.at({0}) = nums({1, 2});
    CHECK(mapPaths(g, "{a}(i)", "{i;a}", out) && shape(out) == "{0;0}:1 {1;0}:1");
    CHECK(mapPaths(g, "{a}", "{a+10}", out) && shape(out) == "{10}:2");
}

TEST(runs_6_typed_values)
{
    // ';' splits values, but not inside {} [] (): multi-level masks, rules.
    CHECK(splitValues("1; 2;3") == std::vector<std::string>({"1", "2", "3"}));
    CHECK(splitValues("{0;0;4};{0;?;4}") == std::vector<std::string>({"{0;0;4}", "{0;?;4}"}));
    CHECK(splitValues("{a;b} -> {b;a}").size() == 1 && splitValues(" ; ").empty());
    // "3,3,0" typed: a point for an input of any type, a point object where geometry is wanted.
    const Value p = readInput("3,3,0");
    CHECK(p.asPoint() && p.asPoint()->x == 3 && readInput("4").asInteger() && readInput("a,b").asText());
    const auto g = convert(Value::text("1,2,3"), Type::Geometry);
    CHECK(g && g->asGeometry() && ON_Point::Cast(g->asGeometry()->get()) && ON_Point::Cast(g->asGeometry()->get())->point.z == 3);
    // An empty item converts to any type as an empty item.
    CHECK(convert(Value{}, Type::Number) && convert(Value{}, Type::Number)->empty());
    // Find Similar Member takes a typed point as a point.
    Session s;
    const NodeId sim = s.g.add("sets.similar");
    s.g.setValue(sim, "Item", {readInput("3,3,0")});
    s.g.setValue(sim, "Set", {Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(3, 2.9, 0)), Value::point(ON_3dPoint(9, 9, 9))});
    s.run();
    CHECK(s.g.state(sim)->outputs[1].size() == 1 && *s.g.state(sim)->outputs[1][0].asInteger() == 1);
    // Load takes points typed as text.
    const NodeId load = s.g.add("phys.load");
    s.g.setValue(load, "Points", {Value::text("0,0,0"), Value::text("1,0,0")});
    s.run();
    CHECK(s.g.state(load)->error.empty() && s.g.state(load)->outputs[0].size() == 2);
}

TEST(runs_7_old_graphs_compute_what_they_did)
{
    // Acceptance row 5: a version 2 graph (6 circles divided, a Divide Surface, then a Polyline through the points
    // and Polygon Center) computes what it did: one list per branch, old point order, nothing in place of a gap.
    const std::string v2 = R"({"format": "dnurbs-nodes", "version": 2,
        "nodes": [{"id": 1, "kind": "list.series", "x": 0, "y": 0, "values": {"Start": [{"n": 1}], "Count": [{"i": 6}]}},
                  {"id": 2, "kind": "crv.circle", "x": 200, "y": 0},
                  {"id": 3, "kind": "crv.divide", "x": 400, "y": 0, "values": {"Count": [{"i": 5}]}},
                  {"id": 4, "kind": "crv.polyline", "x": 600, "y": 0},
                  {"id": 5, "kind": "srf.plane", "x": 0, "y": 200, "values": {"Width": [{"n": 4}], "Height": [{"n": 2}]}},
                  {"id": 6, "kind": "srf.divide", "x": 200, "y": 200, "values": {"U Count": [{"i": 4}], "V Count": [{"i": 2}]}},
                  {"id": 7, "kind": "list.length", "x": 400, "y": 200}],
        "links": [{"from": 1, "out": "Series", "to": 2, "in": "Radius"}, {"from": 2, "out": "Circle", "to": 3, "in": "Curve"},
                  {"from": 3, "out": "Points", "to": 4, "in": "Points"}, {"from": 5, "out": "Surface", "to": 6, "in": "Surface"},
                  {"from": 6, "out": "Points", "to": 7, "in": "List"}], "groups": []})";
    Session s;
    std::string why;
    CHECK(readGraph(v2, s.g, &why));
    CHECK(s.g.node(3)->prop("runs") == "join" && s.g.node(6)->prop("runs") == "join");
    CHECK(s.g.node(7)->prop("runs").empty());  // whole lists only: nothing to keep
    s.run();
    CHECK(shape(s.tree(3)) == "{0}:30" && shape(s.tree(4)) == "{0}:1");  // one polyline through all 30, as before
    CHECK(shape(s.tree(6)) == "{0}:15" && *s.g.state(7)->outputs[0][0].asInteger() == 15);
    // Divide Surface's old order: row by row in v, u running fastest.
    const Data& u = s.g.state(6)->outputs[2];
    CHECK(*u[1].asNumber() == 0.25 && *s.g.state(6)->outputs[3][5].asNumber() == 0.5);
    // Saved again: version 3 with the mark, read back unchanged (no second migration).
    const std::string v3 = writeGraph(s.g);
    CHECK(v3.find("\"version\": 3") != std::string::npos && v3.find("\"runs\": \"join\"") != std::string::npos);
    Session again;
    CHECK(readGraph(v3, again.g, &why) && writeGraph(again.g) == v3);
    // Switching the mark off gives each run its own branch.
    s.g.setProp(3, "runs", {});
    s.run();
    CHECK(shape(s.tree(3)).rfind("{0;0}:5 {0;1}:5", 0) == 0 && shape(s.tree(4)) == "{0;0}:1 {0;1}:1 {0;2}:1 {0;3}:1 {0;4}:1 {0;5}:1");
    // A version 2 file with "flatten" and "graft" on one port: what it computed then (flatten).
    const std::string fg = R"({"format": "dnurbs-nodes", "version": 2,
        "nodes": [{"id": 1, "kind": "point", "mods": {"in": {"X": ["flatten", "graft"]}}}], "links": [], "groups": []})";
    Session m;
    CHECK(readGraph(fg, m.g, &why) && m.g.modifiers(1, false, "X") == ModFlatten);
}
