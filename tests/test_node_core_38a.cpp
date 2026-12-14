// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 38A (docs/commands/batch38_nodes_from_gh.md): the node core. Several links into one input (joined in wiring order,
// shown and reordered, saved, op=build), and the Loop node that carries state from one iteration to the next (states,
// collected outputs, Loop Index, Loop Stop, Max Iterations, nesting, file). The JavaScript script node is tested with
// its engine in tests/code/test_code.cpp.
#include <cmath>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    Run() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::vector<double> numbers(NodeId id, size_t o = 0)
    {
        std::vector<double> v;
        const NodeState* s = g.state(id);
        if (!s || o >= s->outputs.size()) return v;
        for (const Value& x : s->outputs[o])
            if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
    std::string shape(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        std::string out;
        if (!s || o >= s->trees.size()) return out;
        for (const Branch& b : s->trees[o].branches) out += (out.empty() ? "" : " ") + pathText(b.path) + ":" + std::to_string(b.items.size());
        return out;
    }
    std::string error(NodeId id)
    {
        const NodeState* s = g.state(id);
        return s ? s->error : "no state";
    }
};

bool same(const std::vector<double>& a, std::initializer_list<double> b)
{
    if (a.size() != b.size()) return false;
    size_t i = 0;
    for (double x : b)
        if (std::abs(a[i++] - x) > 1e-9) return false;
    return true;
}

NodeId number(Graph& g, double v, double y = 0)
{
    const NodeId id = g.add("number", 0, y);
    g.setValue(id, "Value", {Value::number(v)});
    return id;
}

dn::json::Value parsed(const std::string& text) { return *dn::json::parse(text); }

// A node inside a loop or subnet: a Subnet Input / Output of this name and type.
NodeId io(Graph& inner, bool input, const std::string& name, double y, const char* type = "Any")
{
    Node n;
    n.kind = input ? kSubnetInput : kSubnetOutput;
    n.x = input ? 0 : 600;
    n.y = y;
    n.props["name"] = name;
    n.props["type"] = type;
    return inner.insert(std::move(n));
}

// A Loop node in `g` whose inside is `inner`.
NodeId loopNode(Graph& g, Graph& inner, const std::string& name)
{
    const NodeId id = g.add(kLoopKind, 400, 0);
    g.setProp(id, "name", name);
    setInnerGraph(g, id, inner);
    return id;
}

}  // namespace

// Acceptance 1: three outlines into one input all come in, in the order they were wired; the order can be changed.
TEST(node_38a_three_wires_into_one_input)
{
    Run r;
    NodeId rect[3];
    for (int i = 0; i < 3; ++i) {
        rect[i] = r.g.add("curve.rect", 0, 100.0 * i);
        r.g.setValue(rect[i], "X Size", {Value::number(10.0 * (i + 1))});
    }
    const NodeId len = r.g.add("crv.length", 300, 0);
    CHECK(r.g.connect(rect[0], "Rectangle", len, "Curve"));
    CHECK(r.g.addLink(rect[1], "Rectangle", len, "Curve"));
    CHECK(r.g.addLink(rect[2], "Rectangle", len, "Curve"));
    CHECK(r.g.linksInto(len, "Curve").size() == 3);
    CHECK(r.g.addLink(rect[2], "Rectangle", len, "Curve"));  // the same link again: still three
    CHECK(r.g.linksInto(len, "Curve").size() == 3);
    r.run();
    // Each rectangle's length (X Size 10, 20, 30 by 1): 22, 42, 62, in wiring order, as one list.
    CHECK(same(r.numbers(len), {22, 42, 62}));
    CHECK(r.shape(len) == "{0}:3");
    // Reordered: the third first.
    std::vector<Link> order = r.g.linksInto(len, "Curve");
    std::swap(order[0], order[2]);
    CHECK(r.g.reorderLinks(len, "Curve", order));
    r.run();
    CHECK(same(r.numbers(len), {62, 42, 22}));
    // A wrong order (a link missing) is refused.
    CHECK(!r.g.reorderLinks(len, "Curve", {order[0], order[1]}));
    // Saved and read back: the three links in the same order.
    Graph back;
    CHECK(readGraph(writeGraph(r.g), back));
    const auto wires = back.linksInto(len, "Curve");
    CHECK(wires.size() == 3 && wires[0].from == rect[2] && wires[1].from == rect[1] && wires[2].from == rect[0]);
    // connect replaces them all; disconnect(to, in) takes every link off.
    CHECK(r.g.connect(rect[1], "Rectangle", len, "Curve"));
    CHECK(r.g.linksInto(len, "Curve").size() == 1);
    CHECK(r.g.addLink(rect[0], "Rectangle", len, "Curve"));
    CHECK(r.g.disconnect(len, "Curve"));
    CHECK(r.g.linksInto(len, "Curve").empty());
    // A link that would make a cycle is refused by addLink too.
    const NodeId e = r.g.add("expression", 600, 0);
    const NodeId f = r.g.add("expression", 800, 0);
    CHECK(r.g.connect(e, "Result", f, "x"));
    CHECK(r.g.connect(number(r.g, 1), "Value", e, "x"));
    std::string why;
    CHECK(!r.g.addLink(f, "Result", e, "x", &why) && !why.empty());
}

// Lists join into one list; trees of several branches stay apart under each link's place {0;...} {1;...}.
TEST(node_38a_wires_join_lists_and_keep_trees_apart)
{
    Run r;
    const NodeId a = r.g.add("list.series", 0, 0);
    r.g.setValue(a, "Count", {Value::integer(2)});
    const NodeId b = r.g.add("list.series", 0, 100);
    r.g.setValue(b, "Start", {Value::number(10)});
    r.g.setValue(b, "Count", {Value::integer(3)});
    const NodeId pass = r.g.add("number", 300, 0);
    CHECK(r.g.connect(a, "Series", pass, "Value"));
    CHECK(r.g.addLink(b, "Series", pass, "Value"));
    r.run();
    CHECK(same(r.numbers(pass), {0, 1, 10, 11, 12}));
    // b grafted: a tree of three branches; with a's plain list they stay apart.
    r.g.setModifiers(b, true, "Series", ModGraft);
    r.run();
    CHECK(r.shape(pass) == "{0;0}:2 {1;0;0}:1 {1;0;1}:1 {1;0;2}:1");
    // A graph saved with one link per input reads as it was (the format did not change).
    Graph one;
    const NodeId s = one.add("list.series", 0, 0);
    const NodeId l = one.add("list.length", 300, 0);
    CHECK(one.connect(s, "Series", l, "List"));
    const std::string text = writeGraph(one);
    Graph back;
    CHECK(readGraph(text, back));
    CHECK(writeGraph(back) == text);
}

// op=build: several links into one input in one request all stay, in order; "add": true keeps an input's links from before.
TEST(node_38a_build_links_into_one_input)
{
    Graph g;
    BuildResult b = buildGraph(g, parsed(R"({"nodes": [{"name": "a", "kind": "curve.rect", "set": {"X Size": 10}},
                                                         {"name": "b", "kind": "curve.rect", "set": {"X Size": 20}},
                                                         {"name": "c", "kind": "curve.rect", "set": {"X Size": 30}},
                                                         {"name": "u", "kind": "crv.length"}],
                                              "links": ["a.Rectangle -> u.Curve", "b.Rectangle -> u.Curve", "c.Rectangle -> u.Curve"]})"));
    CHECK(b.ok);
    const NodeId u = findNamedNode(g, "u");
    CHECK(g.linksInto(u, "Curve").size() == 3);
    CHECK(g.linksInto(u, "Curve")[0].from == findNamedNode(g, "a"));
    // A later request: its first link into u.Curve replaces the three ...
    CHECK(buildGraph(g, parsed(R"({"links": ["a.Rectangle -> u.Curve"]})")).ok);
    CHECK(g.linksInto(u, "Curve").size() == 1);
    // ... unless it says add.
    CHECK(buildGraph(g, parsed(R"({"links": [{"from": "c", "out": "Rectangle", "to": "u", "in": "Curve", "add": true}]})")).ok);
    CHECK(g.linksInto(u, "Curve").size() == 2 && g.linksInto(u, "Curve")[1].from == findNamedNode(g, "c"));
    Run r;
    r.g = g;
    r.run();
    CHECK(same(r.numbers(u), {22, 62}));
}

// A Loop: a sum carried from one iteration to the next, each iteration's value collected, Loop Stop ending it.
TEST(node_38a_loop_carries_state)
{
    Run r;
    Graph inner;
    const NodeId sumIn = io(inner, true, "Sum", 0, "Number");
    const NodeId sumOut = io(inner, false, "Sum", 0, "Number");
    const NodeId seenOut = io(inner, false, "Seen", 100, "Number");
    const NodeId index = inner.insert(Node{0, kLoopIndex, 0, 200});
    const NodeId add = inner.add("expression", 300, 0);
    inner.setValue(add, "Expression", {Value::text("x + y")});
    CHECK(inner.connect(sumIn, "Value", add, "x"));
    CHECK(inner.connect(index, "Index", add, "y"));
    CHECK(inner.connect(add, "Result", sumOut, "Value"));
    CHECK(inner.connect(add, "Result", seenOut, "Value"));
    const NodeId lp = loopNode(r.g, inner, "Accumulate");
    const NodeKind* k = r.g.kindOf(lp);
    CHECK(k && isLoopNode(*r.g.node(lp)) && isSubnetNode(*r.g.node(lp)));
    CHECK(k && k->inputs.size() == 2 && k->inputs[0].name == kLoopMax && k->inputs[1].name == "Sum");
    CHECK(k && k->outputs.size() == 3 && k->outputs[2].name == kLoopCount);
    CHECK(loopStates(readSubnetPorts(r.g.node(lp)->prop(kSubnetPortsProp))) == std::vector<std::string>{"Sum"});
    r.g.setValue(lp, "Sum", {Value::number(100)});
    r.g.setValue(lp, kLoopMax, {Value::integer(5)});
    r.run();
    CHECK(r.error(lp).empty());
    // 100 + 0 + 1 + 2 + 3 + 4; each iteration's sum in a branch of its own.
    CHECK(same(r.numbers(lp, 0), {110}));
    CHECK(same(r.numbers(lp, 1), {100, 101, 103, 106, 110}));
    CHECK(r.shape(lp, 1) == "{0;0}:1 {1;0}:1 {2;0}:1 {3;0}:1 {4;0}:1");
    CHECK(same(r.numbers(lp, 2), {5}));
    // Loop Stop: stop once the sum passes 104; that iteration not kept.
    Graph in2;
    CHECK(innerGraphOf(r.g, lp, in2));
    const NodeId stop = in2.insert(Node{0, kLoopStop, 300, 200});
    const NodeId more = in2.add("expression", 300, 300);
    in2.setValue(more, "Expression", {Value::text("x > 104")});
    CHECK(in2.connect(add, "Result", more, "x"));
    CHECK(in2.connect(more, "Result", stop, "Stop"));
    CHECK(setInnerGraph(r.g, lp, in2));
    CHECK(isLoopNode(*r.g.node(lp)));  // still a loop after its inside changed
    r.g.setValue(lp, kLoopMax, {Value::integer(100)});
    r.run();
    CHECK(same(r.numbers(lp, 0), {103}));
    CHECK(same(r.numbers(lp, 2), {3}));
    // Keep: the iteration that says stop counts.
    CHECK(innerGraphOf(r.g, lp, in2));
    in2.setValue(stop, "Keep", {Value::boolean(true)});
    CHECK(setInnerGraph(r.g, lp, in2));
    r.run();
    CHECK(same(r.numbers(lp, 0), {106}));
    CHECK(same(r.numbers(lp, 1), {100, 101, 103, 106}));
    // Saved and read back, it computes the same.
    Run back;
    CHECK(readGraph(writeGraph(r.g), back.g));
    back.run();
    CHECK(same(back.numbers(lp, 0), {106}));
    CHECK(isLoopNode(*back.g.node(lp)));
}

// Loops nest: courses x bricks. The inner loop runs whole in each outer iteration; the outer carries the last brick's end.
TEST(node_38a_loops_nest)
{
    Run r;
    // Inner: End (state) grows by Step each iteration, 3 iterations; collects each end.
    Graph bricks;
    const NodeId endIn = io(bricks, true, "End", 0, "Number");
    const NodeId stepIn = io(bricks, true, "Step", 100, "Number");
    const NodeId endOut = io(bricks, false, "End", 0, "Number");
    const NodeId ends = io(bricks, false, "Ends", 100, "Number");
    const NodeId grow = bricks.add("expression", 300, 0);
    bricks.setValue(grow, "Expression", {Value::text("x + y")});
    CHECK(bricks.connect(endIn, "Value", grow, "x"));
    CHECK(bricks.connect(stepIn, "Value", grow, "y"));
    CHECK(bricks.connect(grow, "Result", endOut, "Value"));
    CHECK(bricks.connect(grow, "Result", ends, "Value"));
    // Outer: End (state) goes through the inner loop; Step is 1 + the course's index.
    Graph courses;
    const NodeId cEndIn = io(courses, true, "End", 0, "Number");
    const NodeId cEndOut = io(courses, false, "End", 0, "Number");
    const NodeId cAll = io(courses, false, "All", 100, "Number");
    const NodeId cIndex = courses.insert(Node{0, kLoopIndex, 0, 200});
    const NodeId step = courses.add("expression", 200, 200);
    courses.setValue(step, "Expression", {Value::text("x + 1")});
    CHECK(courses.connect(cIndex, "Index", step, "x"));
    const NodeId innerLoop = loopNode(courses, bricks, "Bricks");
    courses.setValue(innerLoop, kLoopMax, {Value::integer(3)});
    CHECK(courses.connect(cEndIn, "Value", innerLoop, "End"));
    CHECK(courses.connect(step, "Result", innerLoop, "Step"));
    CHECK(courses.connect(innerLoop, "End", cEndOut, "Value"));
    CHECK(courses.connect(innerLoop, "Ends", cAll, "Value"));
    const NodeId outer = loopNode(r.g, courses, "Courses");
    r.g.setValue(outer, kLoopMax, {Value::integer(2)});
    r.g.setValue(outer, "End", {Value::number(0)});
    r.run();
    CHECK(r.error(outer).empty());
    // Course 0: 1 2 3; course 1 starts at 3, steps 2: 5 7 9.
    CHECK(same(r.numbers(outer, 0), {9}));
    CHECK(same(r.numbers(outer, 1), {1, 2, 3, 5, 7, 9}));
    CHECK(r.shape(outer, 1) == "{0;0;0}:1 {0;1;0}:1 {0;2;0}:1 {1;0;0}:1 {1;1;0}:1 {1;2;0}:1");
    // Max Iterations 0: nothing runs, a state comes out as it went in.
    r.g.setValue(outer, kLoopMax, {Value::integer(0)});
    r.run();
    CHECK(same(r.numbers(outer, 0), {0}));
    CHECK(same(r.numbers(outer, 2), {0}));
}

// Loop Index and Loop Stop outside a loop say so, and an empty Loop is a node like a subnet.
TEST(node_38a_loop_parts_outside_a_loop)
{
    Run r;
    const NodeId i = r.g.add(kLoopIndex, 0, 0);
    const NodeId l = r.g.add(kLoopKind, 300, 0);
    CHECK(i && l && isLoopNode(*r.g.node(l)));
    r.run();
    CHECK(same(r.numbers(i), {0}));
    CHECK(!r.g.state(i)->warnings.empty());
    CHECK(subnetTitle(*r.g.node(l)) == "Loop");
    CHECK(r.error(l).empty());
}

// Through op=build: a Loop filled with "inside" (its ports subnet.in / subnet.out by port name), set and computed.
TEST(node_38a_build_a_loop)
{
    Graph g;
    const BuildResult b = buildGraph(g, parsed(R"({"nodes": [
        {"name": "acc", "kind": "loop", "inside": {
            "nodes": [{"name": "sum_in", "kind": "subnet.in", "port": "Sum", "type": "Number"},
                      {"name": "sum_out", "kind": "subnet.out", "port": "Sum", "type": "Number"},
                      {"name": "seen", "kind": "subnet.out", "port": "Seen"},
                      {"name": "i", "kind": "loop.index"},
                      {"name": "add", "kind": "maths.evaluate", "set": {"Expression": "s + i"}},
                      {"name": "big", "kind": "maths.evaluate", "set": {"Expression": "s > 104"}},
                      {"name": "stop", "kind": "loop.stop"}],
            "links": ["sum_in.Value -> add.s", "i.Index -> add.i", "add.Result -> sum_out.Value", "add.Result -> seen.Value",
                      "add.Result -> big.s", "big.Result -> stop.Stop"]},
         "set": {"Max Iterations": 50, "Sum": 100}}]})"));
    CHECK(b.ok);
    if (!b.ok) std::printf("    build: %s\n", b.error.c_str());
    const NodeId acc = findNamedNode(g, "acc");
    CHECK(acc && isLoopNode(*g.node(acc)));
    Run r;
    r.g = g;
    r.run();
    const NodeKind* k = r.g.kindOf(acc);
    CHECK(k && k->outputIndex("Sum") >= 0 && k->outputIndex("Seen") >= 0 && k->inputIndex("Sum") == 1);
    if (k && k->outputIndex("Sum") >= 0 && k->outputIndex("Seen") >= 0) {
        CHECK(same(r.numbers(acc, size_t(k->outputIndex("Sum"))), {103}));
        CHECK(same(r.numbers(acc, size_t(k->outputIndex("Seen"))), {100, 101, 103}));
    }
    // Outside a node's inside, subnet inputs are refused; port goes only on them.
    Graph h;
    CHECK(!buildGraph(h, parsed(R"({"nodes": [{"name": "x", "kind": "subnet.in"}]})")).ok);
    CHECK(!buildGraph(h, parsed(R"({"nodes": [{"name": "x", "kind": "loop", "inside": {"nodes": [{"name": "n", "kind": "number", "port": "A"}]}}]})")).ok);
}
