// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 30D (docs/commands/ai_native_schema.md, acceptance row 11): a tree of several branches against one plain list of
// several items multiplies the runs (the third AI self-test made 125 boxes from 5 branches and 25 heights). The results
// stay as the matching rules make them; the node warns, and the warning says what to do.
#include <string>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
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
    // The warning about multiplied runs, or "" when there is none.
    std::string multiplied(NodeId id) const
    {
        const NodeState* s = g.state(id);
        if (!s) return {};
        for (const std::string& w : s->warnings)
            if (w.find(" runs. To pair them item by item") != std::string::npos) return w;
        return {};
    }
    size_t count(NodeId id, size_t o = 0) const
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o].size() : 0;
    }
};

Data nums(std::initializer_list<double> v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

}  // namespace

// Five branches of one number each (Graft) against a plain list of 25: 125 runs, the warning names both inputs and the
// numbers, and the results are the 125 the matching rules give. A plain list of 25 against 25: no warning.
TEST(node_pairing_warning_numbers)
{
    Session t;
    const NodeId five = t.g.add("list.series");
    t.g.setValue(five, "Count", nums({5}));
    const NodeId many = t.g.add("list.series");
    t.g.setValue(many, "Count", nums({25}));
    const NodeId add = t.g.add("math.add");
    CHECK(t.g.connect(five, "Series", add, "A"));
    CHECK(t.g.connect(many, "Series", add, "B"));
    CHECK(t.g.setModifiers(add, false, "A", ModGraft));
    t.run();
    // Card N-G1: A grafted on purpose is each item against all, as asked: a plain note, not a warning.
    CHECK(t.multiplied(add).empty() && t.g.state(add)->warnings.empty());
    CHECK(t.g.state(add)->notes.size() == 1 &&
          t.g.state(add)->notes[0] == "A is grafted: each of its 5 branches meets all 25 items of B (125 runs, every item against all).");
    CHECK(t.count(add) == 125);  // the results are not changed
    CHECK(t.g.state(add)->error.empty());
    // Five branches of one item each that come so from upstream (Graft Tree, not grafted here) against the 25: card
    // 77H (58K, Addition in the node book), a graft's shape is each item against all as well: the note, not the warning.
    // Branches of several items against a plain list still warn (node_pairing_warning_grid).
    const NodeId graft = t.g.add("tree.graft");
    CHECK(t.g.connect(five, "Series", graft, "Tree"));
    CHECK(t.g.connect(graft, "Tree", add, "A"));
    CHECK(t.g.setModifiers(add, false, "A", 0));
    t.run();
    CHECK(t.multiplied(add).empty() && t.g.state(add)->warnings.empty());
    CHECK(t.g.state(add)->notes.size() == 1);
    CHECK(t.count(add) == 125);
    CHECK(t.g.connect(five, "Series", add, "A"));

    // Flattened again: one list against one list, 25 runs, no warning (N-B: Flatten alone; Flatten and Graft together
    // would graft after flattening).
    CHECK(t.g.setModifiers(add, false, "A", ModFlatten));
    t.run();
    CHECK(t.multiplied(add).empty());
    CHECK(t.count(add) == 25);

    // Not grafted: two plain lists, no warning.
    CHECK(t.g.setModifiers(add, false, "A", 0));
    t.run();
    CHECK(t.multiplied(add).empty());

    // Branches against a single value (a constant): no warning, that is the usual way to give every item the same number.
    Session u;
    const NodeId s = u.g.add("list.series");
    u.g.setValue(s, "Count", nums({5}));
    const NodeId a = u.g.add("math.add");
    CHECK(u.g.connect(s, "Series", a, "A"));
    CHECK(u.g.setModifiers(a, false, "A", ModGraft));
    u.g.setValue(a, "B", nums({2}));
    u.run();
    CHECK(u.multiplied(a).empty());
    CHECK(u.count(a) == 5);
}

// Task 11 of the self-test, as an AI built it: a 5 × 5 grid's cells (a branch per column) extruded by 25 heights. 125
// extrusions and the warning; with Base flattened, 25 and no warning.
TEST(node_pairing_warning_grid)
{
    Session t;
    const NodeId grid = t.g.add("grid.square");
    t.g.setValue(grid, "Size", nums({10}));
    t.g.setValue(grid, "Extent X", nums({5}));
    t.g.setValue(grid, "Extent Y", nums({5}));
    const NodeId heights = t.g.add("list.series");
    t.g.setValue(heights, "Start", nums({5}));
    t.g.setValue(heights, "Count", nums({25}));
    const NodeId vec = t.g.add("vector");
    CHECK(t.g.connect(heights, "Series", vec, "Z"));
    const NodeId ex = t.g.add("sf.extrude");
    CHECK(t.g.connect(grid, "Cells", ex, "Base"));
    CHECK(t.g.connect(vec, "Vector", ex, "Direction"));
    t.run();
    const std::string w = t.multiplied(ex);
    if (w.empty()) std::printf("  grid: no warning; %zu extrusions\n", t.count(ex));
    CHECK(w.find("Base has 5 branches but Direction is one plain list of 25 items") == 0);
    CHECK(w.find("5 branches × 25 items → 125 runs") != std::string::npos);
    CHECK(t.count(ex) == 125);
    CHECK(t.g.setModifiers(ex, false, "Base", ModFlatten));
    t.run();
    CHECK(t.multiplied(ex).empty());
    CHECK(t.count(ex) == 25);
}

// The words AI clients read: Box from Two Points says its corners are world points and the plane only turns it; Pick
// from Model has a description (it had none).
TEST(node_pairing_warning_words)
{
    CHECK(findKind("sf.box_2pt") && findKind("model.pick"));  // the kinds (and their sentences) are made
    const std::string box = kindDescription("sf.box_2pt");
    CHECK(box.find("points in the world") != std::string::npos);
    CHECK(box.find("Plane only turns the box") != std::string::npos);
    const std::string pick = kindDescription("model.pick");
    CHECK(pick.find("nodes op=pick") != std::string::npos);
}
