// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41A (docs/commands/batch41_plan.md): batch-40 leftovers in the core. A node frozen inside a subnet keeps its
// result when what comes into the subnet changes (the inside is read again from the subnet's text on each run: its
// frozen nodes take what they had the last time). Undo / redo keeps a node's result when only its display props differ
// (a watched port's card, card 40K; a wire's look, card 40M), and not when a prop it computes with differs.
#include <cmath>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

struct Session41 {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    Session41() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::vector<double> numbers(NodeId id)
    {
        std::vector<double> v;
        const NodeState* s = g.state(id);
        if (!s || s->outputs.empty()) return v;
        for (const Value& x : s->outputs[0])
            if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
};

NodeId expression(Graph& g, const char* text, double x)
{
    const NodeId id = g.add("expression", x, 0);
    g.setValue(id, "Expression", {Value::text(text)});
    return id;
}

bool same(const std::vector<double>& a, std::initializer_list<double> b)
{
    if (a.size() != b.size()) return false;
    size_t i = 0;
    for (double x : b)
        if (std::abs(a[i++] - x) > 1e-9) return false;
    return true;
}

}  // namespace

TEST(nodes_41a_frozen_inside_subnet)
{
    Session41 s;
    const NodeId series = s.g.add("list.series", 0, 0);
    s.g.setValue(series, "Count", {Value::integer(3)});
    const NodeId b = expression(s.g, "x*2", 240), c = expression(s.g, "x+1", 480), e = expression(s.g, "x", 720);
    s.g.connect(series, "Series", b, "x");
    s.g.connect(b, "Result", c, "x");
    s.g.connect(c, "Result", e, "x");
    const NodeId sub = makeSubnet(s.g, {b, c}, "Inner");
    CHECK(sub != 0);
    s.run();
    CHECK(same(s.numbers(e), {1, 3, 5}));

    // Freeze B inside (as the editor does inside a subnet: the inner graph put back into the subnet's text).
    Graph inner;
    CHECK(innerGraphOf(s.g, sub, inner));
    CHECK(inner.setFrozen(b, true));
    CHECK(setInnerGraph(s.g, sub, inner));
    s.run();
    const NodeState* st = s.g.state(sub);
    CHECK(st && st->inner && st->inner->node(b) && st->inner->node(b)->frozen);
    const unsigned rb = st && st->inner && st->inner->state(b) ? st->inner->state(b)->revision : 0;
    CHECK(rb > 0);
    CHECK(same(s.numbers(e), {1, 3, 5}));

    // What comes into the subnet changes: B keeps [0, 2, 4] (its revision too), C computes from it, E sees 1, 3, 5.
    s.g.setValue(series, "Count", {Value::integer(5)});
    s.run();
    CHECK(same(s.numbers(e), {1, 3, 5}));
    st = s.g.state(sub);
    CHECK(st && st->inner && st->inner->state(b) && st->inner->state(b)->revision == rb);
    CHECK(st && st->inner && st->inner->state(c) && st->inner->state(c)->outputs.size() == 1 && st->inner->state(c)->outputs[0].size() == 3);
    // Twice more (each run reads the inside again from the text): still kept.
    s.g.setValue(series, "Count", {Value::integer(7)});
    s.run();
    CHECK(same(s.numbers(e), {1, 3, 5}));
    // Something else inside changes (C's expression): B stays frozen with its result, C computes from it.
    CHECK(innerGraphOf(s.g, sub, inner));
    inner.setValue(c, "Expression", {Value::text("x+2")});
    CHECK(setInnerGraph(s.g, sub, inner));
    s.run();
    CHECK(same(s.numbers(e), {2, 4, 6}));
    // Thawed: B computes from the seven numbers that come in now.
    CHECK(innerGraphOf(s.g, sub, inner));
    CHECK(inner.setFrozen(b, false));
    CHECK(setInnerGraph(s.g, sub, inner));
    s.run();
    CHECK(same(s.numbers(e), {2, 4, 6, 8, 10, 12, 14}));
    // A subnet whose last run failed (no inside kept) or a first run: the frozen node computes once, then is kept.
    Session41 f;
    const NodeId fs = f.g.add("list.series", 0, 0);
    f.g.setValue(fs, "Count", {Value::integer(2)});
    const NodeId fb = expression(f.g, "x*10", 240), fe = expression(f.g, "x", 480);
    f.g.connect(fs, "Series", fb, "x");
    f.g.connect(fb, "Result", fe, "x");
    const NodeId fsub = makeSubnet(f.g, {fb}, "One");
    CHECK(innerGraphOf(f.g, fsub, inner));
    CHECK(inner.setFrozen(fb, true));
    CHECK(setInnerGraph(f.g, fsub, inner));
    f.run();
    CHECK(same(f.numbers(fe), {0, 10}));
    f.g.setValue(fs, "Count", {Value::integer(4)});
    f.run();
    CHECK(same(f.numbers(fe), {0, 10}));
}

TEST(nodes_41a_display_props_keep_results)
{
    Session41 s;
    const NodeId a = s.g.add("number", 0, 0);
    s.g.setValue(a, "Value", {Value::number(3)});
    const NodeId b = expression(s.g, "x*2", 240), c = expression(s.g, "x+1", 480);
    s.g.connect(a, "Value", b, "x");
    s.g.connect(b, "Result", c, "x");
    s.run();
    const unsigned rb = s.g.state(b)->revision, rc = s.g.state(c)->revision;
    // As undo / redo does: the graph read again from its text, taking over the results of the one it replaces.
    auto replaced = [&](const std::string& key, const std::string& value) {
        Graph g2;
        CHECK(readGraph(writeGraph(s.g), g2));
        g2.setProp(b, key, value, false);
        Graph from = s.g;
        g2.adoptStates(from);
        return g2;
    };
    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{
             {"watch.out.Result", "12,-30"}, {"watch.in.x", "-140,0"}, {"wire.x", "hidden"}, {"wire.x", "faint"}}) {
        Graph g2 = replaced(key, value);
        const NodeState* sb = g2.state(b);
        const NodeState* sc = g2.state(c);
        CHECK(sb && !sb->dirty && sb->revision == rb);
        CHECK(sc && !sc->dirty && sc->revision == rc);
        CHECK(!g2.anyDirty());
    }
    // The other way: the display prop in the graph replaced, not in the new one.
    {
        s.g.setProp(b, "watch.out.Result", "12,-30", false);
        s.g.setProp(c, "wire.x", "hidden", false);
        Graph g2;
        CHECK(readGraph(writeGraph(s.g), g2));
        g2.setProp(b, "watch.out.Result", "", false);
        g2.setProp(c, "wire.x", "", false);
        g2.adoptStates(s.g);
        CHECK(!g2.anyDirty());
    }
    // A prop it computes with (its runs joined): computed again, and what follows it.
    Graph g3 = replaced("runs", "join");
    CHECK(g3.state(b) && g3.state(b)->dirty);
    CHECK(g3.state(c) && g3.state(c)->dirty);
    // Only the "watch." and "wire." families: a key that merely starts with "watch" is compared as before.
    Graph g4 = replaced("watched", "1");
    CHECK(g4.state(b) && g4.state(b)->dirty);
}
