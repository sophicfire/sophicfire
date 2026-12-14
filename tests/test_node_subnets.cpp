// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, node editor card G (docs/commands/nodes.md, 子网): subnets (make, compute with trees, nest, rename a port,
// file, undo, explode), saved subnet nodes in the user nodes folder (two instances follow a change, unlock), and kinds
// that need the model's thread asked for through EvalContext::runOnMain.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

struct Session {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    Session() { ctx.model = &model; }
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

NodeId expression(Graph& g, const char* text, double x, double y)
{
    const NodeId id = g.add("expression", x, y);
    g.setValue(id, "Expression", {Value::text(text)});
    return id;
}

// series(0, 1, 3) -> B "x*2" -> C "x+1" -> D List Length and E "x" (E gives what C gave).
struct Chain {
    NodeId series, b, c, d, e;
};
Chain chain(Graph& g)
{
    Chain c;
    c.series = g.add("list.series", 0, 0);
    g.setValue(c.series, "Count", {Value::integer(3)});
    c.b = expression(g, "x*2", 240, 0);
    c.c = expression(g, "x+1", 480, 0);
    c.d = g.add("list.length", 720, 0);
    c.e = expression(g, "x", 720, 200);
    g.connect(c.series, "Series", c.b, "x");
    g.connect(c.b, "Result", c.c, "x");
    g.connect(c.c, "Result", c.d, "List");
    g.connect(c.c, "Result", c.e, "x");
    return c;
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

TEST(subnet_1_make_and_compute)
{
    Session s;
    const Chain c = chain(s.g);
    s.run();
    CHECK(same(s.numbers(c.e), {1, 3, 5}));
    std::string why;
    const NodeId sub = makeSubnet(s.g, {c.b, c.c}, "Twice Plus One", &why);
    CHECK(sub != 0);
    CHECK(!s.g.node(c.b) && !s.g.node(c.c));
    const Node* n = s.g.node(sub);
    CHECK(n && isSubnetNode(*n) && subnetTitle(*n) == "Twice Plus One");
    const NodeKind* k = s.g.kindOf(sub);
    CHECK(k && k->inputs.size() == 1 && k->outputs.size() == 1);
    CHECK(k && k->inputs[0].name == "x" && k->outputs[0].name == "Result");
    // The links that crossed the edge: series -> x outside; Result -> D and E (one output for both).
    CHECK(s.g.linkInto(sub, "x").has_value());
    CHECK(s.g.linkInto(c.d, "List") && s.g.linkInto(c.d, "List")->from == sub);
    CHECK(s.g.linkInto(c.e, "x") && s.g.linkInto(c.e, "x")->from == sub);
    s.run();
    CHECK(same(s.numbers(c.e), {1, 3, 5}));
    CHECK(same(s.numbers(c.d), {3}));
    // The computed inside is kept for the editor: B and C there have their results.
    const NodeState* st = s.g.state(sub);
    CHECK(st && st->inner && st->inner->node(c.b) && st->inner->state(c.b));
    CHECK(st && st->inner && st->inner->state(c.c) && st->inner->state(c.c)->outputs.size() == 1 && st->inner->state(c.c)->outputs[0].size() == 3);
    // Nothing selected: refused.
    CHECK(makeSubnet(s.g, {}, "x", &why) == 0 && !why.empty());
}

TEST(subnet_2_trees_and_nesting)
{
    Session s;
    const Chain c = chain(s.g);
    const NodeId sub = makeSubnet(s.g, {c.b, c.c}, "Inner");
    // Graft the subnet's input: three branches go in and come out, as they would without the subnet.
    s.g.setModifiers(sub, false, "x", ModGraft);
    s.run();
    CHECK(s.shape(c.e) == "{0;0}:1 {0;1}:1 {0;2}:1");
    CHECK(same(s.numbers(c.e), {1, 3, 5}));
    // Inside, the List Length counts per branch too (D is outside: 1 per branch).
    CHECK(same(s.numbers(c.d), {1, 1, 1}));
    // A subnet of the subnet and E: nested; the same results come out.
    const NodeId outer = makeSubnet(s.g, {sub, c.e}, "Outer");
    CHECK(outer != 0);
    const NodeKind* k = s.g.kindOf(outer);
    CHECK(k && k->inputs.size() == 1 && k->outputs.size() == 1);  // Result to D (E's result goes nowhere outside: no output)
    s.run();
    CHECK(same(s.numbers(c.d), {1, 1, 1}));
    Graph inner;
    CHECK(innerGraphOf(s.g, outer, inner));
    bool nested = false;
    for (const Node& n : inner.nodes()) nested = nested || isSubnetNode(n);
    CHECK(nested);
    // The file and back: the same graph computes the same.
    const std::string text = writeGraph(s.g);
    Session t;
    CHECK(readGraph(text, t.g));
    t.run();
    CHECK(same(t.numbers(c.d), {1, 1, 1}));
}

TEST(subnet_3_rename_undo_explode)
{
    Session s;
    const Chain c = chain(s.g);
    GraphUndo undo;
    undo.record(s.g, "Make Subnet");
    const NodeId sub = makeSubnet(s.g, {c.b, c.c}, "Sub");
    std::string why;
    CHECK(renameSubnetPort(s.g, sub, false, "x", "Numbers", &why));
    CHECK(s.g.linkInto(sub, "Numbers").has_value());
    CHECK(!renameSubnetPort(s.g, sub, true, "Result", "", &why));  // a name is needed
    CHECK(renameSubnetPort(s.g, sub, true, "Result", "Out", &why));
    CHECK(s.g.linkInto(c.e, "x") && s.g.linkInto(c.e, "x")->out == "Out");
    s.run();
    CHECK(same(s.numbers(c.e), {1, 3, 5}));
    // Changing the inside through setInnerGraph: B becomes x*3.
    Graph inner;
    CHECK(innerGraphOf(s.g, sub, inner));
    inner.setValue(c.b, "Expression", {Value::text("x*3")});
    CHECK(setInnerGraph(s.g, sub, inner));
    s.run();
    CHECK(same(s.numbers(c.e), {1, 4, 7}));
    // Explode: B and C (new ids) back in place, linked as before, the subnet gone.
    const size_t before = s.g.nodes().size();
    const std::vector<NodeId> added = explodeSubnet(s.g, sub, &why);
    CHECK(added.size() == 2);
    CHECK(s.g.nodes().size() == before + 1);
    CHECK(!s.g.node(sub));
    s.run();
    CHECK(same(s.numbers(c.e), {1, 4, 7}));
    CHECK(same(s.numbers(c.d), {3}));
    // Undo goes back to before the subnet: B and C with their own ids.
    CHECK(undo.undo(s.g));
    CHECK(s.g.node(c.b) && s.g.node(c.c));
    s.run();
    CHECK(same(s.numbers(c.e), {1, 3, 5}));
    // An input with its own value on the subnet (not linked) reaches the inside after an explode as a value.
    Session v;
    const NodeId x = expression(v.g, "x*10", 0, 0);
    const NodeId num = v.g.add("number", -200, 0);
    v.g.connect(num, "Value", x, "x");
    const NodeId only = makeSubnet(v.g, {x}, "One");
    v.g.disconnect(only, "x");
    v.g.setValue(only, "x", {Value::number(4)});
    v.run();
    const NodeKind* ko = v.g.kindOf(only);
    CHECK(ko && ko->outputs.empty());  // nothing outside took its result
    const auto back = explodeSubnet(v.g, only);
    CHECK(back.size() == 1);
    v.run();
    CHECK(!back.empty() && same(v.numbers(back[0]), {40}));
}

TEST(subnet_4_saved_nodes)
{
    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "dnurbs-subnet-assets-test";
    std::error_code ec;
    fs::remove_all(folder, ec);
    Session s;
    const Chain c = chain(s.g);
    const NodeId sub = makeSubnet(s.g, {c.b, c.c}, "Twice Plus One");
    std::string why;
    auto asset = assetFromSubnet(s.g, sub, &why);
    CHECK(asset.has_value());
    asset->category = "Math";
    asset->description = "x times two, plus one";
    asset->colour = 0x3080c0;
    const std::string key = saveAsset(folder.string(), *asset, &why);
    CHECK(key == "user:My Nodes/Twice_Plus_One");
    CHECK(fs::exists(folder / "Twice_Plus_One.dnnode"));
    const NodeKind* k = findKind(key);
    CHECK(k && k->colour == 0x3080c0 && k->inputs.size() == 1 && k->outputs.size() == 1);
    // The subnet becomes a node of the saved kind; a second one beside it.
    CHECK(useAsset(s.g, sub, key));
    CHECK(s.g.linkInto(c.e, "x") && s.g.linkInto(c.e, "x")->from == sub);
    const NodeId two = s.g.add(key, 300, 300);
    const NodeId e2 = expression(s.g, "x", 600, 300);
    s.g.connect(c.series, "Series", two, "x");
    s.g.connect(two, "Result", e2, "x");
    s.run();
    CHECK(same(s.numbers(c.e), {1, 3, 5}));
    CHECK(same(s.numbers(e2), {1, 3, 5}));
    // Read back from the folder (as at start-up): the pack lists it with its description.
    const auto packs = loadNodePacks(folder.string(), {});
    CHECK(!packs.empty() && packs[0].kinds.size() == 1 && packs[0].problems.empty());
    CHECK(userKindDescription(key) == "x times two, plus one");
    CHECK(assetOf(key) && assetOf(key)->category == "Math");
    // Unlock one, change its inside (x*5), save it again under the same name: both nodes of the kind follow.
    CHECK(unlockAsset(s.g, sub, &why));
    CHECK(isSubnetNode(*s.g.node(sub)) && s.g.node(sub)->prop("asset.from").rfind(key, 0) == 0);
    Graph inner;
    CHECK(innerGraphOf(s.g, sub, inner));
    inner.setValue(c.b, "Expression", {Value::text("x*5")});
    CHECK(setInnerGraph(s.g, sub, inner));
    auto again = assetFromSubnet(s.g, sub);
    CHECK(again.has_value());
    again->name = "Twice Plus One";
    const std::string key2 = saveAsset(folder.string(), *again, &why);
    CHECK(key2 == key);
    CHECK(assetOf(key) && assetOf(key)->version == 2);
    CHECK(useAsset(s.g, sub, key));
    refreshKindUsers(s.g, key);
    s.run();
    CHECK(same(s.numbers(c.e), {1, 6, 11}));
    CHECK(same(s.numbers(e2), {1, 6, 11}));
    // A subnet holding a saved node computes again when that kind changes.
    const NodeId holder = makeSubnet(s.g, {two}, "Holder");
    s.run();
    CHECK(s.g.state(holder) && !s.g.state(holder)->dirty);
    refreshKindUsers(s.g, key);
    CHECK(s.g.state(holder)->dirty);
    // A saved node is not exploded before it is unlocked.
    CHECK(explodeSubnet(s.g, sub, &why).empty() && !why.empty());
    fs::remove_all(folder, ec);
}

TEST(subnet_5_main_thread_kinds)
{
    // Pick from Model (it reads the model) asks runOnMain; the expression does not; inside a subnet the same holds.
    Session s;
    const NodeId pick = s.g.add("model.pick", 0, 0);
    const NodeId x = expression(s.g, "2", 200, 0);
    const NodeId sub = makeSubnet(s.g, {pick, x}, "Mixed");
    CHECK(sub != 0);
    int asked = 0;
    s.ctx.runOnMain = [&](const NodeKind& k, RunArgs& a, std::string& error) {
        ++asked;
        CHECK(needsMainThread(k));
        return k.run(a, error);
    };
    s.run();
    CHECK(asked == 1);
    const NodeKind* pk = findKind("model.pick");
    CHECK(pk && needsMainThread(*pk));
    const NodeKind* ek = findKind("expression");
    CHECK(ek && !needsMainThread(*ek));
    // The data stamp moves on edits that matter, not on moves.
    const auto stamp = s.g.dataRevision();
    s.g.move(sub, 50, 50);
    CHECK(s.g.dataRevision() == stamp);
    s.g.setValue(sub, "dummy", {});  // no such input: nothing
    CHECK(s.g.dataRevision() == stamp);
    s.g.markDirty(sub);
    CHECK(s.g.dataRevision() != stamp);
}
