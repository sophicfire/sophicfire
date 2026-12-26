// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): an input that takes its one link as it is reads the
// source's own tree (no copy), a whole-tree kind's too (TreeList), and the results stay what they were; of the many nodes
// a change at the head of a long chain touches, an answer lists the ones that say something (core/nodes/NodeAi.h,
// touchedRows) and counts the rest.
#include <algorithm>
#include <cmath>
#include <string>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeAi.h"
#include "core/nodes/NodeKinds.h"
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
};

bool has(const std::vector<NodeId>& v, NodeId x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// A chain: a slider, then `count` expressions "x+1", each taking the one before.
std::vector<NodeId> chain(Graph& g, int count)
{
    std::vector<NodeId> ids;
    ids.push_back(g.add("slider"));
    g.setValue(ids[0], "Value", {Value::number(2)});
    for (int i = 0; i < count; ++i) {
        const NodeId e = g.add("expression");
        g.setValue(e, "Expression", {Value::text("x+1")});
        g.connect(ids.back(), i == 0 ? "Value" : "Result", e, "x");
        ids.push_back(e);
    }
    return ids;
}

}  // namespace

TEST(nodes_nodeopt_1_an_input_reads_its_source_tree)
{
    Run r;
    Graph& g = r.g;
    const NodeId series = g.add("list.series");
    g.setValue(series, "Count", {Value::integer(4)});
    const NodeId length = g.add("list.length");
    const NodeId plus = g.add("expression");
    g.setValue(plus, "Expression", {Value::text("x*2")});
    CHECK(g.connect(series, "Series", length, "List"));
    CHECK(g.connect(series, "Series", plus, "x"));
    // Not computed yet: nothing to share.
    CHECK(!sharedInputTree(g, length, "List"));
    r.run();
    // One link: the source's own tree, not a copy; the same as inputTree gives.
    const NodeState* s = g.state(series);
    CHECK(s && s->trees.size() == 1);
    const std::shared_ptr<const Tree> shared = sharedInputTree(g, length, "List");
    CHECK(shared && shared.get() == &s->trees[0]);
    CHECK(shared && g.inputTree(length, "List").count() == shared->count() && shared->count() == 4);
    // Not linked, or no such input: none.
    CHECK(!sharedInputTree(g, series, "Count"));
    CHECK(!sharedInputTree(g, length, "Nothing"));
    // The results are what they were.
    CHECK(r.numbers(length).size() == 1 && r.numbers(length)[0] == 4);
    const std::vector<double> twice = r.numbers(plus);
    CHECK(twice.size() == 4 && twice[0] == 0 && twice[3] == 6);

    // Two links into the input: joined by inputTree, not shared.
    const NodeId more = g.add("list.series");
    g.setValue(more, "Count", {Value::integer(2)});
    CHECK(g.addLink(more, "Series", length, "List"));
    r.run();
    CHECK(!sharedInputTree(g, length, "List"));
    CHECK(r.numbers(length).size() == 1 && r.numbers(length)[0] == 6);

    // The pointer keeps the tree alive when the source is computed again.
    CHECK(shared->count() == 4);
    g.setValue(series, "Count", {Value::integer(7)});
    r.run();
    CHECK(shared->count() == 4);
    CHECK(g.state(series)->trees[0].count() == 7 && r.numbers(length)[0] == 9);
}

TEST(nodes_nodeopt_2_converted_and_modified_inputs_leave_the_source_alone)
{
    Run r;
    Graph& g = r.g;
    // Numbers into an Integer input (Series' Count): converted for the node, the source keeps its numbers.
    const NodeId n = g.add("slider");
    g.setValue(n, "Value", {Value::number(3)});
    const NodeId series = g.add("list.series");
    CHECK(g.connect(n, "Value", series, "Count"));
    // A grafted input: a tree of the node's own.
    const NodeId plus = g.add("expression");
    g.setValue(plus, "Expression", {Value::text("x+10")});
    CHECK(g.connect(series, "Series", plus, "x"));
    CHECK(g.setModifiers(plus, false, "x", ModGraft));
    r.run();
    const NodeState* sn = g.state(n);
    CHECK(sn && sn->trees.size() == 1 && sn->trees[0].count() == 1);
    CHECK(sn && sn->trees[0].branches[0].items[0].type() == Type::Number);
    CHECK(r.numbers(series).size() == 3);
    CHECK(r.shape(series) == "{0}:3");
    CHECK(r.shape(plus) == "{0;0}:1 {0;1}:1 {0;2}:1");
    const std::vector<double> v = r.numbers(plus);
    CHECK(v.size() == 3 && v[0] == 10 && v[2] == 12);
    // The value changed: the same again with the new count.
    g.setValue(n, "Value", {Value::number(5)});
    r.run();
    CHECK(r.shape(series) == "{0}:5" && r.numbers(plus).size() == 5);
    CHECK(g.state(n)->trees[0].branches[0].items[0].type() == Type::Number);
}

TEST(nodes_nodeopt_3_a_long_chain_lists_what_says_something)
{
    Run r;
    Graph& g = r.g;
    const std::vector<NodeId> ids = chain(g, 60);
    // A second chain the change does not reach.
    const NodeId apart = g.add("slider");
    r.run();
    CHECK(r.numbers(ids.back()).size() == 1 && r.numbers(ids.back())[0] == 62);
    auto before = graphFingerprints(g);

    // The head's value: all 61 are computed again; the head and the end are listed, the 59 between are counted.
    g.setValue(ids[0], "Value", {Value::number(5)});
    r.run();
    GraphChanges c = graphChanges(before, g);
    CHECK(c.changed.size() == 61 && c.unchanged == 1 && !has(c.changed, apart));
    TouchedRows t = touchedRows(before, g, c.changed, {ids[0]});
    CHECK(t.listed.size() == 2 && has(t.listed, ids[0]) && has(t.listed, ids.back()));
    CHECK(t.quiet.size() == 59 && t.troubled.empty());
    CHECK(idRanges(t.quiet) == std::to_string(ids[1]) + "-" + std::to_string(ids[59]));
    // Not named: the head is listed all the same (its value changed).
    t = touchedRows(before, g, c.changed, {});
    CHECK(t.listed.size() == 2 && has(t.listed, ids[0]));

    // A node in the middle fails (and the ones after it warn or fail): the first troubled ones are listed, the rest
    // counted apart from the quiet ones.
    before = graphFingerprints(g);
    g.setValue(ids[20], "Expression", {Value::text("x/0")});
    r.run();
    c = graphChanges(before, g);
    t = touchedRows(before, g, c.changed, {ids[20]});
    CHECK(has(t.listed, ids[20]));
    const NodeState* failed = g.state(ids[20]);
    CHECK(failed && !failed->error.empty());
    CHECK(t.listed.size() == 1 + kTouchedMost && t.troubled.size() == 40 - kTouchedMost && t.quiet.empty());
    CHECK(t.listed.size() + t.troubled.size() + t.quiet.size() == c.changed.size());
    for (NodeId id : t.quiet) {
        const NodeState* s = g.state(id);
        CHECK(s && s->error.empty() && s->warnings.empty());
    }

    // Mended: the node that failed is listed again (its setting changed), the end too.
    before = graphFingerprints(g);
    g.setValue(ids[20], "Expression", {Value::text("x+1")});
    r.run();
    c = graphChanges(before, g);
    t = touchedRows(before, g, c.changed, {});
    CHECK(has(t.listed, ids[20]) && has(t.listed, ids.back()));
    CHECK(t.troubled.empty());
    CHECK(t.listed.size() + t.quiet.size() == c.changed.size());

    // Forty touched nodes or fewer: all listed, as before the card.
    before = graphFingerprints(g);
    g.setValue(ids[25], "Expression", {Value::text("x+3")});
    r.run();
    c = graphChanges(before, g);
    CHECK(c.changed.size() == 36);
    t = touchedRows(before, g, c.changed, {ids[25]});
    CHECK(t.listed == c.changed && t.quiet.empty() && t.troubled.empty());
    before = graphFingerprints(g);
    g.setValue(ids[55], "Expression", {Value::text("x+2")});
    r.run();
    c = graphChanges(before, g);
    CHECK(c.changed.size() == 6);
    t = touchedRows(before, g, c.changed, {ids[55]});
    CHECK(t.listed.size() == 6 && t.quiet.empty() && t.troubled.empty());
    CHECK(t.listed == c.changed);
}

// 2026-12-25 (roadmap 16, item 5): the rows of nodes op=state. A small graph: every node. A large one: the troubled
// nodes, the starts and the ends, at most kStateMost of each; the others counted by kind.
TEST(nodes_nodeopt_6_state_rows_of_a_large_graph)
{
    Run r;
    Graph& g = r.g;
    const std::vector<NodeId> ids = chain(g, 40);
    r.run();
    StateRows s = stateRows(g);
    CHECK(s.listed.size() == 41 && s.rest.empty() && s.kinds.empty());  // 41 nodes: all of them
    CHECK(s.starts == 1 && s.ends == 1 && s.troubled == 0);

    // 200 more in a second chain: the two starts and the two ends are listed, the 237 between counted.
    const std::vector<NodeId> more = chain(g, 199);
    r.run();
    s = stateRows(g);
    CHECK(g.nodes().size() == 241);
    CHECK(s.listed.size() == 4 && has(s.listed, ids[0]) && has(s.listed, ids.back()) && has(s.listed, more[0]) && has(s.listed, more.back()));
    CHECK(s.rest.size() == 237 && s.kinds.size() == 1 && s.kinds[0].first == "expression" && s.kinds[0].second == 237);
    CHECK(s.listed.size() + s.rest.size() == g.nodes().size());
    CHECK(idRanges(s.rest) == std::to_string(ids[1]) + "-" + std::to_string(ids[39]) + ", " + std::to_string(more[1]) + "-" + std::to_string(more[198]));

    // A node in the middle fails, and the ones after it with it: the first kStateMost troubled ones are listed.
    g.setValue(more[100], "Expression", {Value::text("x/0")});
    r.run();
    s = stateRows(g);
    CHECK(s.troubled == 100 && has(s.listed, more[100]) && has(s.listed, more[100 + int(kStateMost) - 1]) && !has(s.listed, more[100 + int(kStateMost)]));
    // The twenty, the two starts and the two ends (the failing chain's end is listed as an end, past the twenty).
    CHECK(s.listed.size() == 4 + kStateMost && has(s.listed, more.back()) && s.listed.size() + s.rest.size() == g.nodes().size());

    // Mended: the four again.
    g.setValue(more[100], "Expression", {Value::text("x+1")});
    r.run();
    s = stateRows(g);
    CHECK(s.troubled == 0 && s.listed.size() == 4);
    // Every node asked for: a limit above the graph's size.
    CHECK(stateRows(g, 1000).listed.size() == g.nodes().size());
}

TEST(nodes_nodeopt_5_whole_tree_kinds_read_the_source_tree)
{
    Run r;
    Graph& g = r.g;
    const NodeId series = g.add("list.series");
    g.setValue(series, "Count", {Value::integer(4)});
    const NodeId graft = g.add("tree.graft");
    const NodeId flat = g.add("tree.flatten");
    const NodeId length = g.add("list.length");
    CHECK(g.connect(series, "Series", graft, "Tree"));
    CHECK(g.connect(graft, "Tree", flat, "Tree"));
    CHECK(g.connect(flat, "Tree", length, "List"));
    r.run();
    CHECK(r.shape(series) == "{0}:4");
    CHECK(r.shape(graft) == "{0;0}:1 {0;1}:1 {0;2}:1 {0;3}:1");
    CHECK(r.shape(flat) == "{0}:4");
    CHECK(r.numbers(length).size() == 1 && r.numbers(length)[0] == 4);
    // The tree a whole-tree kind is given is its source's own.
    const NodeState* s = g.state(series);
    CHECK(s && sharedInputTree(g, graft, "Tree").get() == &s->trees[0]);
    // Changed and computed again: the same shapes with the new count, the source's tree its own still.
    g.setValue(series, "Count", {Value::integer(6)});
    r.run();
    CHECK(r.shape(series) == "{0}:6" && r.shape(flat) == "{0}:6");
    CHECK(r.shape(graft) == "{0;0}:1 {0;1}:1 {0;2}:1 {0;3}:1 {0;4}:1 {0;5}:1");
    CHECK(r.numbers(length)[0] == 6);
    // A reversed input (a modifier) on a whole-tree kind: a tree of the node's own; the source keeps its order.
    CHECK(g.setModifiers(graft, false, "Tree", ModReverse));
    r.run();
    CHECK(r.shape(graft) == "{0;0}:1 {0;1}:1 {0;2}:1 {0;3}:1 {0;4}:1 {0;5}:1");
    CHECK(r.shape(flat) == "{0}:6");
    const std::vector<double> back = r.numbers(flat), kept = r.numbers(series);
    CHECK(back.size() == 6 && back[0] == 5 && back[5] == 0);
    CHECK(kept.size() == 6 && kept[0] == 0 && kept[5] == 5);
}

TEST(nodes_nodeopt_6_a_list_of_trees)
{
    const Tree a = Tree::list({Value::number(1)}), b = Tree::list({Value::number(2), Value::number(3)});
    TreeList l;
    CHECK(l.empty() && l.size() == 0 && l.begin() == l.end());
    l.add(a);
    l.add(b);
    CHECK(l.size() == 2 && !l.empty());
    CHECK(&l[0] == &a && &l.at(1) == &b && &l.front() == &a && &l.back() == &b);  // not copies
    size_t items = 0, trees = 0;
    for (const Tree& t : l) items += t.count(), ++trees;
    CHECK(items == 3 && trees == 2);
}

TEST(nodes_nodeopt_4_id_ranges)
{
    CHECK(idRanges({}) == "");
    CHECK(idRanges({7}) == "7");
    CHECK(idRanges({5, 3, 4, 9, 4}) == "3-5, 9");
    CHECK(idRanges({1, 3, 5, 7}, 2) == "1, 3 ...");
}
