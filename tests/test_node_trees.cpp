// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Data trees in the node graph (docs/commands/nodes.md, 数据; batch 22 card C): paths, port modifiers, the matching
// rules, the tree nodes, the file's version 2 and version 1 still read.
#include <cmath>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

void ensureTreeCommands()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

struct TreeSession {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    TreeSession() { ctx.model = &model; }
    void run() { ev.runAll(ctx); }
    Tree tree(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        return s && o < s->trees.size() ? s->trees[o] : Tree{};
    }
};

Data nums(std::initializer_list<double> v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}
Data T(const char* t) { return {Value::text(t)}; }

double numAt(const Data& d, size_t i)
{
    if (i >= d.size()) return NAN;
    const auto c = convert(d[i], Type::Number);
    return c ? *c->asNumber() : NAN;
}

// "{0;0}:3 {0;1}:3": each branch's path and how many items.
std::string shape(const Tree& t)
{
    std::string s;
    for (const Branch& b : t.branches) s += (s.empty() ? "" : " ") + pathText(b.path) + ":" + std::to_string(b.items.size());
    return s;
}

// A tree of numbers, branches given as {path, {items}}.
Tree make(std::initializer_list<std::pair<Path, std::initializer_list<double>>> bs)
{
    Tree t;
    for (const auto& [p, items] : bs) t.branches.push_back({p, nums(items)});
    return t;
}

}  // namespace

TEST(trees_1_paths)
{
    CHECK(pathText({0, 1}) == "{0;1}" && pathText({}) == "{}" && pathText({3}) == "{3}");
    CHECK(readPath("{0;1}") == Path({0, 1}) && readPath(" { 2 ; 5 } ") == Path({2, 5}) && readPath("4;0") == Path({4, 0}));
    CHECK(readPath("{}") == Path() && !readPath("{a;1}") && !readPath("{1;;2}") && !readPath("{1;2"));
    // A plain list is the tree of one branch {0}.
    const Tree t = Tree::list(nums({1, 2, 3}));
    CHECK(t.isList() && t.count() == 3 && shape(t) == "{0}:3" && t.flatten().size() == 3);
    Tree u;
    u.at({1}).push_back(Value::number(1));
    u.at({0}).push_back(Value::number(2));
    u.at({1}).push_back(Value::number(3));
    CHECK(shape(u) == "{1}:2 {0}:1" && u.find({0}) && !u.find({2}));
}

TEST(trees_2_modifiers)
{
    const Tree t = make({{{0}, {1, 2, 3}}, {{1}, {4, 5}}});
    // Graft: every item its own branch, its index added to the path.
    const Tree g = graftTree(t);
    CHECK(shape(g) == "{0;0}:1 {0;1}:1 {0;2}:1 {1;0}:1 {1;1}:1" && numAt(g.branches[3].items, 0) == 4);
    // Flatten: one branch {0}, items in order.
    const Tree f = flattenTree(t);
    CHECK(shape(f) == "{0}:5" && numAt(f.branches[0].items, 4) == 5);
    // Simplify: the leading parts all paths share are dropped (at least one part kept).
    CHECK(shape(simplifyTree(make({{{0, 2, 0}, {1}}, {{0, 2, 1}, {2}}}))) == "{0}:1 {1}:1");
    CHECK(shape(simplifyTree(make({{{0, 0, 5}, {1}}}))) == "{5}:1");
    CHECK(shape(simplifyTree(make({{{0, 1}, {1}}, {{1, 1}, {2}}}))) == "{0;1}:1 {1;1}:1");  // nothing shared
    // Reverse: the items of each branch backwards.
    const Tree r = reverseTree(t);
    CHECK(numAt(r.branches[0].items, 0) == 3 && numAt(r.branches[1].items, 0) == 5);
    // Several at once: Reverse, then Graft, then Simplify.
    const Tree all = applyModifiers(make({{{0}, {1, 2}}}), ModReverse | ModGraft | ModSimplify);
    CHECK(shape(all) == "{0}:1 {1}:1" && numAt(all.branches[0].items, 0) == 2);
    CHECK(modifierLetters(ModGraft | ModSimplify) == "GS");
    CHECK(modifiersFromWords(modifierWords(ModFlatten | ModReverse)) == (ModFlatten | ModReverse));
    // N-B: in the order given: flatten then graft does both (every item in a branch {0;i}); graft then flatten is flatten.
    CHECK(modifiersFromWords({"flatten", "graft"}) == (ModFlatten | ModGraft));
    CHECK(modifiersFromWords({"graft", "flatten"}) == ModFlatten);
    CHECK(shape(applyModifiers(t, ModFlatten | ModGraft)) == "{0;0}:1 {0;1}:1 {0;2}:1 {0;3}:1 {0;4}:1");
}

TEST(trees_3_matching_rules)
{
    TreeSession s;
    // Point: X grafted (3 branches of 1), Y a plain list of 4. Branch by branch, then the longest list in each:
    // 3 branches of 4 points; the outputs take the paths of X, the input with the most branches.
    const NodeId xs = s.g.add("list.range"), ys = s.g.add("list.series"), pt = s.g.add("point");
    s.g.setValue(xs, "End", nums({20}));
    s.g.setValue(xs, "Count", {Value::integer(3)});
    s.g.setValue(ys, "Count", {Value::integer(4)});
    s.g.connect(xs, "Range", pt, "X");
    s.g.connect(ys, "Series", pt, "Y");
    s.g.setModifiers(pt, false, "X", ModGraft);
    s.run();
    Tree t = s.tree(pt);
    CHECK(shape(t) == "{0;0}:4 {0;1}:4 {0;2}:4");
    CHECK(s.g.state(pt)->runs == 12 && s.g.state(pt)->outputs[0].size() == 12);
    const ON_3dPoint* p = t.branches[2].items[3].asPoint();
    CHECK(p && p->x == 20 && p->y == 3);
    // Two trees of different branch counts: the shorter repeats its last branch.
    const NodeId b = s.g.add("point");
    s.g.connect(xs, "Range", b, "X");
    s.g.connect(ys, "Series", b, "Y");
    s.g.setModifiers(b, false, "X", ModGraft);
    s.g.setModifiers(b, false, "Y", ModGraft | ModSimplify);  // 4 branches {0} .. {3}
    s.run();
    t = s.tree(b);
    CHECK(shape(t) == "{0}:1 {1}:1 {2}:1 {3}:1");  // Y has the most branches: its paths
    p = t.branches[3].items[0].asPoint();
    CHECK(p && p->x == 20 && p->y == 3);  // X's last branch (20) repeated
    // Output modifiers: Simplify on the first point node's output.
    s.g.setModifiers(pt, true, "Point", ModSimplify);
    s.run();
    CHECK(shape(s.tree(pt)) == "{0}:4 {1}:4 {2}:4");
    // A whole-list input gets the whole branch: List Length per branch.
    const NodeId len = s.g.add("list.length");
    s.g.connect(pt, "Point", len, "List");
    s.run();
    CHECK(shape(s.tree(len)) == "{0}:1 {1}:1 {2}:1" && numAt(s.tree(len).branches[1].items, 0) == 4);
    // Flatten on the input: one list of 12.
    s.g.setModifiers(len, false, "List", ModFlatten);
    s.run();
    CHECK(shape(s.tree(len)) == "{0}:1" && numAt(s.tree(len).branches[0].items, 0) == 12);
    // A tree node's result feeds an item-by-item node.
    TreeSession e;
    const NodeId m = e.g.add("tree.merge"), px = e.g.add("point");
    e.g.setValue(m, "A", nums({1, 2}));
    e.g.connect(m, "Tree", px, "X");
    e.run();
    CHECK(shape(e.tree(px)) == "{0}:2");
    // Plain lists behave as before: the longest list, and nothing at all when an input is empty.
    const NodeId ex = s.g.add("expression"), ser = s.g.add("list.series");
    s.g.setValue(ser, "Start", nums({1}));
    s.g.setValue(ser, "Count", {Value::integer(3)});
    s.g.setValue(ex, "Expression", T("x*2+1"));
    s.g.connect(ser, "Series", ex, "x");
    s.run();
    CHECK(shape(s.tree(ex)) == "{0}:3" && numAt(s.tree(ex).branches[0].items, 2) == 7);
}

TEST(trees_4_empty_branches)
{
    TreeSession s;
    // Branch {1} of X is empty: Point leaves it empty and says so; {0} and {2} are made.
    const NodeId mapper = s.g.add("tree.merge"), pt = s.g.add("point");
    s.g.setValue(mapper, "A", nums({1, 2}));
    s.g.setModifiers(mapper, false, "A", ModGraft);  // {0;0} {0;1}
    s.g.setValue(mapper, "B", nums({3}));
    s.g.setModifiers(mapper, false, "B", ModGraft);  // {0;0} joins: {0;0}:2
    s.run();
    CHECK(shape(s.tree(mapper)) == "{0;0}:2 {0;1}:1");
    // An empty branch on purpose: Tree Branch asking for a path that is not there.
    const NodeId br = s.g.add("tree.branch");
    s.g.connect(mapper, "Tree", br, "Tree");
    s.g.setValue(br, "Path", {Value::text("{0;0}"), Value::text("{7}"), Value::text("{0;1}")});
    s.run();
    CHECK(shape(s.tree(br)) == "{0;0}:2 {7}:0 {0;1}:1" && !s.g.state(br)->warnings.empty());
    s.g.connect(br, "Branch", pt, "X");
    s.run();
    CHECK(shape(s.tree(pt)) == "{0;0}:2 {7}:0 {0;1}:1" && s.g.state(pt)->error.empty() && !s.g.state(pt)->warnings.empty());
}

TEST(trees_5_tree_nodes)
{
    TreeSession s;
    const Tree grid = make({{{0}, {1, 2, 3}}, {{1}, {4, 5, 6}}});
    // A Merge node with the grid built from two lists gives the source tree for the rest.
    const NodeId src = s.g.add("tree.entwine");
    s.g.setValue(src, "A", nums({1, 2, 3}));
    s.g.setValue(src, "B", nums({4, 5, 6}));
    s.run();
    CHECK(shape(s.tree(src)) == shape(grid));
    auto through = [&](const char* kind, std::initializer_list<std::pair<const char*, Data>> values = {}) {
        const NodeId n = s.g.add(kind);
        s.g.connect(src, "Tree", n, s.g.kindOf(n)->inputs[0].name);
        for (const auto& [port, d] : values) s.g.setValue(n, port, d);
        s.run();
        return n;
    };
    CHECK(shape(s.tree(through("tree.graft"))) == "{0;0}:1 {0;1}:1 {0;2}:1 {1;0}:1 {1;1}:1 {1;2}:1");
    CHECK(shape(s.tree(through("tree.flatten"))) == "{0}:6");
    CHECK(shape(s.tree(through("tree.flatten", {{"Path", T("{3;1}")}}))) == "{3;1}:6");
    // Simplify after a graft.
    const NodeId gr = through("tree.graft");
    const NodeId simp = s.g.add("tree.simplify");
    s.g.connect(gr, "Tree", simp, "Tree");
    s.g.setModifiers(gr, true, "Tree", ModGraft);  // {a;b;0}
    s.run();
    CHECK(shape(s.tree(simp)) == "{0;0;0}:1 {0;1;0}:1 {0;2;0}:1 {1;0;0}:1 {1;1;0}:1 {1;2;0}:1");
    // Path Mapper: {a;b} -> {b;a} on the grafted grid; {a}(i) -> {i;a} on the grid itself.
    const NodeId pm = s.g.add("tree.pathmapper");
    s.g.setModifiers(gr, true, "Tree", 0);
    s.g.connect(gr, "Tree", pm, "Tree");
    s.run();
    CHECK(shape(s.tree(pm)) == "{0;0}:1 {1;0}:1 {2;0}:1 {0;1}:1 {1;1}:1 {2;1}:1");
    const NodeId pm2 = through("tree.pathmapper", {{"Source", T("{a}(i)")}, {"Target", T("{i;a}")}});
    CHECK(shape(s.tree(pm2)) == "{0;0}:1 {1;0}:1 {2;0}:1 {0;1}:1 {1;1}:1 {2;1}:1" && numAt(s.tree(pm2).branches[3].items, 0) == 4);
    const NodeId pm3 = through("tree.pathmapper", {{"Source", T("{a}")}, {"Target", T("{a+10}")}});
    CHECK(shape(s.tree(pm3)) == "{10}:3 {11}:3");
    const NodeId bad = through("tree.pathmapper", {{"Source", T("{a}")}, {"Target", T("{z}")}});
    CHECK(!s.g.state(bad)->error.empty());
    // Explode: each branch to an output.
    const NodeId ex = through("tree.explode");
    CHECK(shape(s.tree(ex, 0)) == "{0}:3" && shape(s.tree(ex, 1)) == "{1}:3" && s.tree(ex, 2).empty());
    CHECK(numAt(s.g.state(ex)->outputs[1], 0) == 4);
    // Merge: same paths join.
    const NodeId mg = s.g.add("tree.merge");
    s.g.connect(src, "Tree", mg, "A");
    s.g.setValue(mg, "B", nums({9}));  // {0}
    s.run();
    CHECK(shape(s.tree(mg)) == "{0}:4 {1}:3" && numAt(s.tree(mg).branches[0].items, 3) == 9);
    // Tree Branch, Tree Statistics.
    const NodeId tb = through("tree.branch", {{"Path", T("{1}")}});
    CHECK(shape(s.tree(tb)) == "{1}:3" && numAt(s.g.state(tb)->outputs[0], 0) == 4);
    const NodeId st = through("tree.stats");
    const NodeState* ss = s.g.state(st);
    CHECK(ss->outputs[0].size() == 2 && *ss->outputs[0][1].asText() == "{1}" && *ss->outputs[1][0].asInteger() == 3 &&
          *ss->outputs[2][0].asInteger() == 2);
    // Trim: {a;b} -> {a}, branches that meet join.
    const NodeId tr = s.g.add("tree.trim");
    s.g.connect(gr, "Tree", tr, "Tree");
    s.run();
    CHECK(shape(s.tree(tr)) == "{0}:3 {1}:3");
    // Flip Matrix: rows and columns.
    const NodeId fl = through("tree.flip");
    CHECK(shape(s.tree(fl)) == "{0}:2 {1}:2 {2}:2" && numAt(s.tree(fl).branches[2].items, 1) == 6);
    // Panel: passes its input on.
    const NodeId pn = through("panel");
    CHECK(shape(s.tree(pn)) == shape(grid));
}

TEST(trees_6_divide_three_circles)
{
    // The card's example: three circles, each divided into 4 points: 3 branches of 4.
    ensureTreeCommands();
    TreeSession s;
    const NodeId range = s.g.add("list.range"), circle = s.g.add("cmd:curve.circle"), divide = s.g.add("cmd:curve.divide");
    CHECK(circle && divide);
    if (!divide) return;
    s.g.setValue(range, "Start", nums({2}));
    s.g.setValue(range, "End", nums({6}));
    s.g.setValue(range, "Count", {Value::integer(3)});
    s.g.connect(range, "Range", circle, "Radius");
    s.g.connect(circle, "Result", divide, "Geometry");
    s.g.setValue(divide, "Steps", T("4"));
    // Without a graft: the three circles go in together, one list of 12 points.
    s.run();
    CHECK(s.g.state(divide)->error.empty());
    CHECK(shape(s.tree(divide)) == "{0}:12");
    // A list per circle: graft the circles (each its own branch), the command runs once per branch.
    s.g.setModifiers(divide, false, "Geometry", ModGraft);
    s.run();
    CHECK(shape(s.tree(divide)) == "{0;0}:4 {0;1}:4 {0;2}:4");
    // Each branch's points lie on its own circle.
    const Tree t = s.tree(divide);
    for (size_t b = 0; b < t.branches.size() && b < 3; ++b) {
        const auto* g = t.branches[b].items.empty() ? nullptr : t.branches[b].items[0].asGeometry();
        const ON_Point* pt = g ? ON_Point::Cast(g->get()) : nullptr;
        CHECK(pt && std::abs(ON_3dVector(pt->point).Length() - (2 + 2 * double(b))) < 1e-6);
    }
}

TEST(trees_7_file_version_3_2_and_1)
{
    Graph g;
    const NodeId a = g.add("list.range"), b = g.add("point", 200, 0), p = g.add("panel", 400, 0);
    g.connect(a, "Range", b, "X");
    g.connect(b, "Point", p, "Data");
    g.setModifiers(b, false, "X", ModGraft | ModReverse);
    g.setModifiers(b, true, "Point", ModSimplify);
    g.setSize(p, 260, 180);
    const std::string text = writeGraph(g);
    CHECK(text.find("\"version\": 3") != std::string::npos && text.find("\"graft\"") != std::string::npos);
    Graph back;
    std::string why;
    CHECK(readGraph(text, back, &why));
    CHECK(back.modifiers(b, false, "X") == (ModGraft | ModReverse) && back.modifiers(b, true, "Point") == ModSimplify);
    CHECK(back.node(p) && back.node(p)->w == 260 && back.node(p)->h == 180);
    CHECK(writeGraph(back) == text);
    // A version 1 file (batch 21) still reads: no modifiers, the same nodes and links.
    const std::string v1 = R"({"format": "dnurbs-nodes", "version": 1,
        "nodes": [{"id": 1, "kind": "list.range", "x": 0, "y": 0, "values": {"Count": [{"i": 3}]}},
                  {"id": 2, "kind": "point", "x": 200, "y": 0}],
        "links": [{"from": 1, "out": "Range", "to": 2, "in": "X"}], "groups": []})";
    TreeSession s;
    CHECK(readGraph(v1, s.g, &why));
    CHECK(s.g.nodes().size() == 2 && s.g.links().size() == 1 && s.g.modifiers(2, false, "X") == 0);
    s.run();
    CHECK(shape(s.tree(2)) == "{0}:3");
    // Version 4 is from a newer DNURBS.
    CHECK(!readGraph(R"({"format": "dnurbs-nodes", "version": 4})", s.g, &why) && why.find('4') != std::string::npos);
    // Undo brings modifiers back; changing one makes the node compute again.
    GraphUndo undo;
    s.run();
    undo.record(s.g, "Modifier");
    s.g.setModifiers(2, false, "X", ModGraft);
    CHECK(s.g.state(2)->dirty);
    s.run();
    CHECK(shape(s.tree(2)) == "{0;0}:1 {0;1}:1 {0;2}:1");
    CHECK(undo.undo(s.g) && s.g.modifiers(2, false, "X") == 0);
    s.run();
    CHECK(shape(s.tree(2)) == "{0}:3");
}
